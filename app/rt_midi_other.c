// Native MIDI input for Retake on Windows (winmm) and Linux (zero-dependency stub).
// Two independent lock-free SPSC rings (audio thread + UI/recording thread) with monotonic ns timestamps.
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RT_MIDI_RING 4096u
#define RT_MIDI_MASK (RT_MIDI_RING - 1u)

typedef struct {
    _Atomic uint32_t head;
    _Atomic uint32_t tail;
    uint32_t msg[RT_MIDI_RING];
    uint64_t time_ns[RT_MIDI_RING];
} rt_midi_ring;

static rt_midi_ring g_audio_q = {0};
static rt_midi_ring g_ui_q = {0};
static int g_open = 0;
static int g_disabled = 0;

static void ring_push_one(rt_midi_ring *q, uint32_t packed, uint64_t t_ns) {
    uint32_t h = atomic_load_explicit(&q->head, memory_order_relaxed);
    uint32_t next = (h + 1u) & RT_MIDI_MASK;
    if (next == atomic_load_explicit(&q->tail, memory_order_acquire)) return;
    q->msg[h] = packed;
    q->time_ns[h] = t_ns;
    atomic_store_explicit(&q->head, next, memory_order_release);
}

static uint64_t ring_poll_one(rt_midi_ring *q, uint32_t *msgs, uint64_t *times, size_t cap) {
    uint64_t count = 0;
    uint32_t t = atomic_load_explicit(&q->tail, memory_order_relaxed);
    uint32_t h = atomic_load_explicit(&q->head, memory_order_acquire);
    while (t != h && count < cap) {
        if (msgs) msgs[count] = q->msg[t];
        if (times) times[count] = q->time_ns[t];
        count++;
        t = (t + 1u) & RT_MIDI_MASK;
    }
    atomic_store_explicit(&q->tail, t, memory_order_release);
    return count;
}

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>

#define RT_MIDI_MAX_DEVS 32
static HMIDIIN g_devs[RT_MIDI_MAX_DEVS];
static uint32_t g_dev_count = 0;
static char g_filter_name[128] = {0};

static uint64_t midi_now_ns(void) {
    LARGE_INTEGER t, hz;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&hz);
    uint64_t s = (uint64_t)t.QuadPart / (uint64_t)hz.QuadPart, rest = (uint64_t)t.QuadPart % (uint64_t)hz.QuadPart;
    return s * 1000000000ull + rest * 1000000000ull / (uint64_t)hz.QuadPart;
}

static void CALLBACK win_midi_cb(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2) {
    (void)h; (void)inst; (void)p2;
    if (msg == MIM_DATA) {
        uint8_t status = (uint8_t)(p1 & 0xFFu);
        if (status >= 0x80u && status < 0xF0u) {
            uint64_t t_ns = midi_now_ns();
            uint32_t packed = (uint32_t)(p1 & 0x00FFFFFFu);
            ring_push_one(&g_audio_q, packed, t_ns);
            ring_push_one(&g_ui_q, packed, t_ns);
        }
    }
}

static void win_connect_sources(void) {
    UINT n = midiInGetNumDevs();
    for (UINT i = 0; i < n && g_dev_count < RT_MIDI_MAX_DEVS; i++) {
        if (g_filter_name[0]) {
            MIDIINCAPSW caps;
            if (midiInGetDevCapsW((UINT_PTR)i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
            char utf8[128];
            int used = WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, utf8, (int)sizeof(utf8), NULL, NULL);
            if (used <= 1 || strcmp(utf8, g_filter_name) != 0) continue;
        }
        HMIDIIN handle = NULL;
        if (midiInOpen(&handle, i, (DWORD_PTR)win_midi_cb, 0, CALLBACK_FUNCTION) == MMSYSERR_NOERROR) {
            midiInStart(handle);
            g_devs[g_dev_count++] = handle;
        }
    }
}

int32_t rt_midi_open(void) {
    if (g_open) return 0;
    const char *env = getenv("RETAKE_MIDI");
    if (env && strcmp(env, "null") == 0) { g_disabled = 1; g_open = 1; return 0; }
    atomic_store(&g_audio_q.head, 0);
    atomic_store(&g_audio_q.tail, 0);
    atomic_store(&g_ui_q.head, 0);
    atomic_store(&g_ui_q.tail, 0);
    g_dev_count = 0;
    win_connect_sources();
    g_open = 1;
    return 0;
}

void rt_midi_close(void) {
    if (!g_open) return;
    for (uint32_t i = 0; i < g_dev_count; i++) {
        midiInStop(g_devs[i]);
        midiInClose(g_devs[i]);
    }
    g_dev_count = 0;
    g_open = 0;
    g_disabled = 0;
}

uint64_t rt_midi_sources(void) {
    if (!g_open || g_disabled) return 0;
    return (uint64_t)midiInGetNumDevs();
}

uint64_t rt_midi_source_name(uint64_t index, uint8_t *out, size_t len) {
    if (!g_open || g_disabled || !out || !len) return 0;
    MIDIINCAPSW caps;
    if (midiInGetDevCapsW((UINT_PTR)index, &caps, sizeof caps) != MMSYSERR_NOERROR) return 0;
    int used = WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, (char *)out, (int)len, NULL, NULL);
    return used > 1 ? (uint64_t)(used - 1) : 0;
}

void rt_midi_set_source(const uint8_t *name, size_t len) {
    size_t copy = len < sizeof(g_filter_name) - 1 ? len : sizeof(g_filter_name) - 1;
    if (name && copy > 0) memcpy(g_filter_name, name, copy);
    g_filter_name[copy] = '\0';
    if (!g_open || g_disabled) return;
    for (uint32_t i = 0; i < g_dev_count; i++) {
        midiInStop(g_devs[i]);
        midiInClose(g_devs[i]);
    }
    g_dev_count = 0;
    win_connect_sources();
}

#else
int32_t rt_midi_open(void) {
    if (g_open) return 0;
    const char *env = getenv("RETAKE_MIDI");
    if (env && strcmp(env, "null") == 0) g_disabled = 1;
    atomic_store(&g_audio_q.head, 0);
    atomic_store(&g_audio_q.tail, 0);
    atomic_store(&g_ui_q.head, 0);
    atomic_store(&g_ui_q.tail, 0);
    g_open = 1;
    return 0;
}

void rt_midi_close(void) { g_open = 0; g_disabled = 0; }
uint64_t rt_midi_sources(void) { return 0; }
uint64_t rt_midi_source_name(uint64_t index, uint8_t *out, size_t len) { (void)index; (void)out; (void)len; return 0; }
void rt_midi_set_source(const uint8_t *name, size_t len) { (void)name; (void)len; }
#endif

uint64_t rt_midi_poll_audio(uint32_t *msgs, size_t cap, uint64_t *times, size_t tcap) {
    if (!g_open || g_disabled || !msgs || !cap) return 0;
    size_t lim = (times && tcap < cap) ? tcap : cap;
    return ring_poll_one(&g_audio_q, msgs, times, lim);
}

uint64_t rt_midi_poll_ui(uint32_t *msgs, size_t cap, uint64_t *times, size_t tcap) {
    if (!g_open || g_disabled || !msgs || !cap) return 0;
    size_t lim = (times && tcap < cap) ? tcap : cap;
    return ring_poll_one(&g_ui_q, msgs, times, lim);
}

uint64_t rt_midi_poll(uint32_t *out, size_t cap) {
    return rt_midi_poll_ui(out, cap, NULL, 0);
}
