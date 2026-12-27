// Native MIDI input for Retake on Windows (winmm) and Linux (zero-dependency stub).
// Per-device lock-free SPSC rings (audio thread + UI/recording thread) with monotonic ns timestamps,
// merged in timestamp order on the consumer side so the WinMM callback takes zero locks.
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RT_MIDI_MAX_SOURCES 32u
#define RT_MIDI_RING 1024u
#define RT_MIDI_MASK (RT_MIDI_RING - 1u)

typedef struct {
    _Atomic uint32_t head;
    _Atomic uint32_t tail;
    uint32_t msg[RT_MIDI_RING];
    uint64_t time_ns[RT_MIDI_RING];
} rt_midi_ring;

static rt_midi_ring g_audio_q[RT_MIDI_MAX_SOURCES];
static rt_midi_ring g_ui_q[RT_MIDI_MAX_SOURCES];
static _Atomic int g_open = 0;
static _Atomic int g_disabled = 0;

static void ring_reset_all(void) {
    for (uint32_t s = 0; s < RT_MIDI_MAX_SOURCES; s++) {
        atomic_store_explicit(&g_audio_q[s].head, 0u, memory_order_relaxed);
        atomic_store_explicit(&g_audio_q[s].tail, 0u, memory_order_relaxed);
        atomic_store_explicit(&g_ui_q[s].head, 0u, memory_order_relaxed);
        atomic_store_explicit(&g_ui_q[s].tail, 0u, memory_order_relaxed);
    }
}

#ifdef _WIN32
static void ring_push_one(rt_midi_ring *q, uint32_t packed, uint64_t t_ns) {
    uint32_t h = atomic_load_explicit(&q->head, memory_order_relaxed);
    uint32_t next = (h + 1u) & RT_MIDI_MASK;
    if (next == atomic_load_explicit(&q->tail, memory_order_acquire)) return;
    q->msg[h] = packed;
    q->time_ns[h] = t_ns;
    atomic_store_explicit(&q->head, next, memory_order_release);
}
#endif

static uint64_t rings_poll_merged(rt_midi_ring *qs, uint32_t *msgs, uint64_t *times, size_t cap) {
    uint32_t tails[RT_MIDI_MAX_SOURCES];
    uint32_t heads[RT_MIDI_MAX_SOURCES];
    uint32_t active[RT_MIDI_MAX_SOURCES];
    uint32_t active_n = 0;
    for (uint32_t s = 0; s < RT_MIDI_MAX_SOURCES; s++) {
        uint32_t t = atomic_load_explicit(&qs[s].tail, memory_order_relaxed);
        uint32_t h = atomic_load_explicit(&qs[s].head, memory_order_acquire);
        tails[s] = t;
        heads[s] = h;
        if (t != h) active[active_n++] = s;
    }
    if (active_n == 0) return 0;

    // Fast path: single active device (common case).
    if (active_n == 1) {
        uint32_t s = active[0];
        uint32_t t = tails[s];
        uint32_t h = heads[s];
        uint64_t count = 0;
        while (t != h && count < cap) {
            if (msgs) msgs[count] = qs[s].msg[t];
            if (times) times[count] = qs[s].time_ns[t];
            count++;
            t = (t + 1u) & RT_MIDI_MASK;
        }
        atomic_store_explicit(&qs[s].tail, t, memory_order_release);
        return count;
    }

    // Multi-device k-way merge preserving timestamp order across concurrent devices.
    uint8_t dirty[RT_MIDI_MAX_SOURCES];
    memset(dirty, 0, sizeof(dirty));
    uint64_t count = 0;
    while (count < cap && active_n > 0) {
        uint32_t best_pos = 0;
        uint32_t best_slot = active[0];
        uint64_t best_ts = qs[best_slot].time_ns[tails[best_slot]];
        for (uint32_t i = 1; i < active_n; i++) {
            uint32_t s = active[i];
            uint64_t ts = qs[s].time_ns[tails[s]];
            if (ts < best_ts) {
                best_ts = ts;
                best_slot = s;
                best_pos = i;
            }
        }
        uint32_t t = tails[best_slot];
        if (msgs) msgs[count] = qs[best_slot].msg[t];
        if (times) times[count] = best_ts;
        count++;
        t = (t + 1u) & RT_MIDI_MASK;
        tails[best_slot] = t;
        dirty[best_slot] = 1;
        if (t == heads[best_slot]) {
            for (uint32_t i = best_pos + 1; i < active_n; i++) active[i - 1] = active[i];
            active_n--;
        }
    }
    for (uint32_t s = 0; s < RT_MIDI_MAX_SOURCES; s++) {
        if (dirty[s]) atomic_store_explicit(&qs[s].tail, tails[s], memory_order_release);
    }
    return count;
}

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>

typedef struct {
    int in_use;
    HMIDIIN handle;
    char name[128];
} win_midi_dev;

// Fixed-index device table: each open handle keeps its slot index in dwInstance for its entire
// lifetime so win_midi_cb pushes lock-free into its dedicated SPSC rings without racing refresh.
static win_midi_dev g_devs[RT_MIDI_MAX_SOURCES];
static char g_filter_name[128] = {0};
static SRWLOCK g_dev_lock = SRWLOCK_INIT;
static _Atomic uint64_t g_qpc_hz = 0;

static uint64_t midi_now_ns(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    uint64_t hz = atomic_load_explicit(&g_qpc_hz, memory_order_relaxed);
    if (!hz) {
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        hz = freq.QuadPart > 0 ? (uint64_t)freq.QuadPart : 1ull;
        atomic_store_explicit(&g_qpc_hz, hz, memory_order_relaxed);
    }
    uint64_t s = (uint64_t)t.QuadPart / hz;
    uint64_t rest = (uint64_t)t.QuadPart % hz;
    return s * 1000000000ull + rest * 1000000000ull / hz;
}

static void CALLBACK win_midi_cb(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2) {
    (void)h; (void)p2;
    if (msg == MIM_DATA) {
        uint8_t status = (uint8_t)(p1 & 0xFFu);
        if (status >= 0x80u && status < 0xF0u) {
            uint32_t slot = (uint32_t)inst;
            if (slot < RT_MIDI_MAX_SOURCES) {
                uint64_t t_ns = midi_now_ns();
                uint32_t packed = (uint32_t)(p1 & 0x00FFFFFFu);
                ring_push_one(&g_audio_q[slot], packed, t_ns);
                ring_push_one(&g_ui_q[slot], packed, t_ns);
            }
        }
    }
}

static void win_close_all_locked(void) {
    for (uint32_t s = 0; s < RT_MIDI_MAX_SOURCES; s++) {
        if (g_devs[s].in_use) {
            midiInStop(g_devs[s].handle);
            midiInClose(g_devs[s].handle);
            g_devs[s].handle = NULL;
            g_devs[s].name[0] = '\0';
            g_devs[s].in_use = 0;
        }
    }
}

static void win_refresh_sources_locked(void) {
    UINT n = midiInGetNumDevs();
    char (*names)[128] = n ? calloc(n, sizeof *names) : NULL;
    uint8_t *ok = n ? calloc(n, 1) : NULL;
    uint8_t *matched = n ? calloc(n, 1) : NULL;
    if (n && (!names || !ok || !matched)) {
        free(names);
        free(ok);
        free(matched);
        return;
    }
    for (UINT i = 0; i < n; i++) {
        MIDIINCAPSW caps;
        if (midiInGetDevCapsW((UINT_PTR)i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
        int used = WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, names[i], (int)sizeof(names[i]), NULL, NULL);
        if (used > 1) ok[i] = 1;
    }
    // Keep already-open devices in their fixed slots; close removed or filtered-out ones.
    for (uint32_t s = 0; s < RT_MIDI_MAX_SOURCES; s++) {
        if (!g_devs[s].in_use) continue;
        UINT cur_id = 0;
        int alive = 0;
        if (midiInGetID(g_devs[s].handle, &cur_id) == MMSYSERR_NOERROR &&
            cur_id < n && ok[cur_id] && !matched[cur_id] &&
            strcmp(names[cur_id], g_devs[s].name) == 0 &&
            (!g_filter_name[0] || strcmp(g_devs[s].name, g_filter_name) == 0)) {
            alive = 1;
            matched[cur_id] = 1;
        }
        if (!alive) {
            midiInStop(g_devs[s].handle);
            midiInClose(g_devs[s].handle);
            g_devs[s].handle = NULL;
            g_devs[s].name[0] = '\0';
            g_devs[s].in_use = 0;
        }
    }
    // Open newly attached matching devices into free fixed slots (never resetting ring indices
    // while consumers may be polling, so SPSC invariants hold with zero locks).
    for (UINT i = 0; i < n; i++) {
        if (!ok[i] || matched[i]) continue;
        if (g_filter_name[0] && strcmp(names[i], g_filter_name) != 0) continue;
        uint32_t free_slot = RT_MIDI_MAX_SOURCES;
        for (uint32_t s = 0; s < RT_MIDI_MAX_SOURCES; s++) {
            if (!g_devs[s].in_use) { free_slot = s; break; }
        }
        if (free_slot >= RT_MIDI_MAX_SOURCES) break;
        HMIDIIN handle = NULL;
        if (midiInOpen(&handle, i, (DWORD_PTR)win_midi_cb, (DWORD_PTR)free_slot, CALLBACK_FUNCTION) == MMSYSERR_NOERROR) {
            g_devs[free_slot].handle = handle;
            memcpy(g_devs[free_slot].name, names[i], sizeof(g_devs[free_slot].name));
            g_devs[free_slot].in_use = 1;
            midiInStart(handle);
        }
    }
    free(names);
    free(ok);
    free(matched);
}

int32_t rt_midi_open(void) {
    AcquireSRWLockExclusive(&g_dev_lock);
    if (atomic_load_explicit(&g_open, memory_order_relaxed)) {
        ReleaseSRWLockExclusive(&g_dev_lock);
        return 0;
    }
    const char *env = getenv("RETAKE_MIDI");
    if (env && strcmp(env, "null") == 0) {
        atomic_store_explicit(&g_disabled, 1, memory_order_relaxed);
        atomic_store_explicit(&g_open, 1, memory_order_release);
        ReleaseSRWLockExclusive(&g_dev_lock);
        return 0;
    }
    LARGE_INTEGER freq;
    if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
        atomic_store_explicit(&g_qpc_hz, (uint64_t)freq.QuadPart, memory_order_relaxed);
    }
    memset(g_devs, 0, sizeof(g_devs));
    ring_reset_all();
    atomic_store_explicit(&g_disabled, 0, memory_order_relaxed);
    win_refresh_sources_locked();
    atomic_store_explicit(&g_open, 1, memory_order_release);
    ReleaseSRWLockExclusive(&g_dev_lock);
    return 0;
}

void rt_midi_close(void) {
    AcquireSRWLockExclusive(&g_dev_lock);
    if (!atomic_load_explicit(&g_open, memory_order_relaxed)) {
        ReleaseSRWLockExclusive(&g_dev_lock);
        return;
    }
    win_close_all_locked();
    atomic_store_explicit(&g_open, 0, memory_order_release);
    atomic_store_explicit(&g_disabled, 0, memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_dev_lock);
}

uint64_t rt_midi_sources(void) {
    AcquireSRWLockExclusive(&g_dev_lock);
    if (!atomic_load_explicit(&g_open, memory_order_relaxed) ||
        atomic_load_explicit(&g_disabled, memory_order_relaxed)) {
        ReleaseSRWLockExclusive(&g_dev_lock);
        return 0;
    }
    if (!g_filter_name[0]) win_refresh_sources_locked();
    uint64_t count = (uint64_t)midiInGetNumDevs();
    ReleaseSRWLockExclusive(&g_dev_lock);
    return count;
}

uint64_t rt_midi_source_name(uint64_t index, uint8_t *out, size_t len) {
    if (!atomic_load_explicit(&g_open, memory_order_acquire) ||
        atomic_load_explicit(&g_disabled, memory_order_relaxed) || !out || !len) return 0;
    MIDIINCAPSW caps;
    if (midiInGetDevCapsW((UINT_PTR)index, &caps, sizeof caps) != MMSYSERR_NOERROR) return 0;
    int used = WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, (char *)out, (int)len, NULL, NULL);
    return used > 1 ? (uint64_t)(used - 1) : 0;
}

void rt_midi_set_source(const uint8_t *name, size_t len) {
    AcquireSRWLockExclusive(&g_dev_lock);
    size_t copy = len < sizeof(g_filter_name) - 1 ? len : sizeof(g_filter_name) - 1;
    if (name && copy > 0) memcpy(g_filter_name, name, copy);
    g_filter_name[copy] = '\0';
    if (atomic_load_explicit(&g_open, memory_order_relaxed) &&
        !atomic_load_explicit(&g_disabled, memory_order_relaxed)) {
        win_close_all_locked();
        win_refresh_sources_locked();
    }
    ReleaseSRWLockExclusive(&g_dev_lock);
}

#else
int32_t rt_midi_open(void) {
    if (atomic_load_explicit(&g_open, memory_order_acquire)) return 0;
    const char *env = getenv("RETAKE_MIDI");
    atomic_store_explicit(&g_disabled, (env && strcmp(env, "null") == 0) ? 1 : 0, memory_order_relaxed);
    ring_reset_all();
    atomic_store_explicit(&g_open, 1, memory_order_release);
    return 0;
}

void rt_midi_close(void) {
    atomic_store_explicit(&g_open, 0, memory_order_release);
    atomic_store_explicit(&g_disabled, 0, memory_order_relaxed);
}
uint64_t rt_midi_sources(void) { return 0; }
uint64_t rt_midi_source_name(uint64_t index, uint8_t *out, size_t len) { (void)index; (void)out; (void)len; return 0; }
void rt_midi_set_source(const uint8_t *name, size_t len) { (void)name; (void)len; }
#endif

uint64_t rt_midi_poll_audio(uint32_t *msgs, size_t cap, uint64_t *times, size_t tcap) {
    if (!atomic_load_explicit(&g_open, memory_order_acquire) ||
        atomic_load_explicit(&g_disabled, memory_order_relaxed) || !msgs || !cap) return 0;
    size_t lim = (times && tcap < cap) ? tcap : cap;
    return rings_poll_merged(g_audio_q, msgs, times, lim);
}

uint64_t rt_midi_poll_ui(uint32_t *msgs, size_t cap, uint64_t *times, size_t tcap) {
    if (!atomic_load_explicit(&g_open, memory_order_acquire) ||
        atomic_load_explicit(&g_disabled, memory_order_relaxed) || !msgs || !cap) return 0;
    size_t lim = (times && tcap < cap) ? tcap : cap;
    return rings_poll_merged(g_ui_q, msgs, times, lim);
}

uint64_t rt_midi_poll(uint32_t *out, size_t cap) {
    return rt_midi_poll_ui(out, cap, NULL, 0);
}
