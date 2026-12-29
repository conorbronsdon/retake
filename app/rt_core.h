// The part of the audio output that every platform shares. One backend file includes it, after
// it defined `rt_device` and `rt_wake`, and then defines the static functions below.
//
// One producer thread writes interleaved stereo f32 frames at 48 kHz into a single-producer
// single-consumer ring. The device callback reads the ring. The callback does not allocate,
// lock, do I/O, or call into Blood.
#pragma once
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RT_RATE 48000.0
#define RT_CAP 32768u // frames, power of two
#define RT_MASK (RT_CAP - 1u)
#define RT_MAX_SLICE 4096u

// Must match `retake.audio.Stats` field for field.
typedef struct {
    uint64_t callbacks;
    uint64_t frames_out;      // frames handed to the device, silence included
    uint64_t position;        // stream frames consumed from the ring
    uint64_t written;         // stream frames accepted by write
    uint64_t underruns;       // callbacks that found too little audio
    uint64_t underrun_frames; // silent frames inserted by those callbacks
    uint64_t overloads;       // HAL processor overload notices
    uint64_t late_callbacks;  // host-time gap above 2.5 callback periods
    uint64_t max_gap_ns;      // longest time between two callbacks
    uint64_t max_request;     // largest callback, in frames
    uint64_t output_delay_ns; // last callback: presentation time minus now, plus device latency
    uint64_t mark_latency_ns; // change-to-speaker time of the last mark, 0 until heard
    uint64_t device_frames;
    uint64_t device_rate;
    uint64_t lost;
    uint64_t running;
    uint64_t device_latency_ns; // the part of output_delay_ns that the hardware reports
    uint64_t producer_blocks; // timed only during a capture probe
    uint64_t producer_late;
    uint64_t producer_max_ns;
} rt_stats;

typedef struct rt_audio {
    float ring[RT_CAP * 2];
    _Atomic uint64_t head; // written by the producer
    _Atomic uint64_t tail; // written by the callback

    rt_device dev;
    rt_wake wake;
    int offline; // no device: tests drive the callback path with rt_audio_pull
    _Atomic uint32_t target;
    uint32_t want_device_frames;
    char want_device_name[128];
    _Atomic int want_default_device;
    float ceiling;

    _Atomic int running, want_running, lost, primed;
    _Atomic uint64_t callbacks, frames_out, underruns, underrun_frames;
    _Atomic uint64_t overloads, late, max_gap_ns, max_request, last_cb_ns, started_ns;
    _Atomic uint64_t output_delay_ns;
    _Atomic uint64_t mark_seq, mark_ns, mark_pos, mark_pos_seq, mark_lat_seq, mark_latency_ns;
    _Atomic uint64_t device_latency_ns, device_frames, device_rate;

    uint64_t work_start_ns; // producer thread only, excludes sleep waiting for space
    _Atomic uint64_t producer_blocks, producer_late, producer_max_ns;
    float *capture; // what the callback emitted; allocated while stopped
    uint64_t capture_cap;
    _Atomic uint64_t capture_len;
} rt_audio;

// ---- what a backend defines ----

static uint64_t now_ns(void);
static int wake_init(rt_wake *w); // 0 is success
static void wake_free(rt_wake *w);
static void wake_signal(rt_wake *w); // called on the callback thread
static void wake_wait(rt_wake *w, uint64_t timeout_ns);
static void keep_in_memory(void *p, size_t size); // no page fault in the callback
static int32_t device_open(rt_audio *a); // the system default device; 0 is success
static int32_t device_start(rt_audio *a);
static void device_stop(rt_audio *a); // also without an open device
static void device_close(rt_audio *a); // also without an open device

// ---- the callback path ----

// Device buffers may be larger than requested. Keep two callbacks and another
// 128 frames in reserve when a backend needs more space than configured.
static void need_queue(rt_audio *a, uint64_t request) {
    uint64_t need = request * 2 + 128;
    if (need > RT_CAP / 2) need = RT_CAP / 2;
    if (need > atomic_load_explicit(&a->target, memory_order_relaxed))
        atomic_store_explicit(&a->target, (uint32_t)need, memory_order_relaxed);
}

static void max_store(_Atomic uint64_t *a, uint64_t v) {
    if (v > atomic_load_explicit(a, memory_order_relaxed))
        atomic_store_explicit(a, v, memory_order_relaxed);
}

// Real-time path, shared by the device callback and the offline test pull.
static void consume(rt_audio *a, float *out, uint32_t n, uint64_t present_ns) {
    uint64_t tail = atomic_load_explicit(&a->tail, memory_order_relaxed);
    uint64_t head = atomic_load_explicit(&a->head, memory_order_acquire);
    uint64_t avail = head - tail;
    uint32_t take = avail < n ? (uint32_t)avail : n;
    float ceil = a->ceiling;

    for (uint32_t i = 0; i < take * 2; i++) {
        float s = a->ring[((tail * 2) + i) & (RT_CAP * 2 - 1)];
        // A NaN fails both comparisons and becomes silence.
        out[i] = (s >= -ceil && s <= ceil) ? s : (s > ceil ? ceil : (s < -ceil ? -ceil : 0.0f));
    }
    if (take < n) {
        memset(out + take * 2, 0, (size_t)(n - take) * 2 * sizeof(float));
        if (atomic_load_explicit(&a->primed, memory_order_relaxed)) {
            atomic_fetch_add_explicit(&a->underruns, 1, memory_order_relaxed);
            atomic_fetch_add_explicit(&a->underrun_frames, n - take, memory_order_relaxed);
        }
    }
    atomic_store_explicit(&a->tail, tail + take, memory_order_release);

    uint64_t s1 = atomic_load_explicit(&a->mark_seq, memory_order_acquire);
    if ((s1 & 1u) == 0 && s1 != 0) {
        uint64_t lseq = atomic_load_explicit(&a->mark_lat_seq, memory_order_relaxed);
        if (lseq != s1) {
            uint64_t mark = atomic_load_explicit(&a->mark_ns, memory_order_relaxed);
            uint64_t pseq = atomic_load_explicit(&a->mark_pos_seq, memory_order_acquire);
            uint64_t pos = atomic_load_explicit(&a->mark_pos, memory_order_relaxed);
            uint64_t s2 = atomic_load_explicit(&a->mark_seq, memory_order_acquire);
            if (s1 == s2 && mark && pseq == s1 && pos != UINT64_MAX && pos < tail + take && pos >= tail) {
                uint64_t at = present_ns + (uint64_t)((pos - tail) * (1e9 / RT_RATE)) +
                              atomic_load_explicit(&a->device_latency_ns, memory_order_relaxed);
                atomic_store_explicit(&a->mark_latency_ns, at > mark ? at - mark : 0, memory_order_relaxed);
                atomic_store_explicit(&a->mark_lat_seq, s1, memory_order_release);
            }
        }
    }

    uint64_t len = atomic_load_explicit(&a->capture_len, memory_order_relaxed);
    if (len < a->capture_cap) {
        uint64_t room = a->capture_cap - len;
        uint32_t m = room < n ? (uint32_t)room : n;
        memcpy(a->capture + len * 2, out, (size_t)m * 2 * sizeof(float));
        atomic_store_explicit(&a->capture_len, len + m, memory_order_release);
    }

    atomic_fetch_add_explicit(&a->callbacks, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&a->frames_out, n, memory_order_relaxed);
    max_store(&a->max_request, n);
}

// The device callback: `present_ns` is when the first frame reaches the hardware.
static void device_callback(rt_audio *a, float *out, uint32_t n, uint64_t now, uint64_t present_ns) {
    // A device can change its request after startup. A target smaller than
    // two requests leaves no scheduling margin even when the mixer is fast.
    if ((uint64_t)n * 2 > atomic_load_explicit(&a->target, memory_order_relaxed))
        need_queue(a, n);
    uint64_t prev = atomic_load_explicit(&a->last_cb_ns, memory_order_relaxed);
    if (prev) {
        uint64_t gap = now - prev;
        max_store(&a->max_gap_ns, gap);
        if (gap > (uint64_t)(n * 2.5e9 / RT_RATE))
            atomic_fetch_add_explicit(&a->late, 1, memory_order_relaxed);
    }
    atomic_store_explicit(&a->last_cb_ns, now, memory_order_relaxed);
    atomic_store_explicit(&a->output_delay_ns,
                          (present_ns > now ? present_ns - now : 0) +
                              atomic_load_explicit(&a->device_latency_ns, memory_order_relaxed),
                          memory_order_relaxed);
    consume(a, out, n, present_ns);
    wake_signal(&a->wake);
}

static rt_audio *create(uint32_t target, uint32_t device_frames, float ceiling) {
    if (target < 64 || target > RT_CAP / 2 || !(ceiling > 0.0f)) return NULL;
    rt_audio *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->target = target;
    a->want_device_frames = device_frames;
    atomic_store_explicit(&a->want_default_device, 1, memory_order_relaxed);
    a->ceiling = ceiling;
    atomic_store_explicit(&a->mark_pos, UINT64_MAX, memory_order_relaxed);
    atomic_store_explicit(&a->mark_seq, 0, memory_order_relaxed);
    atomic_store_explicit(&a->mark_pos_seq, 0, memory_order_relaxed);
    atomic_store_explicit(&a->mark_lat_seq, 0, memory_order_relaxed);
    if (wake_init(&a->wake) != 0) {
        free(a);
        return NULL;
    }
    keep_in_memory(a, sizeof *a);
    return a;
}

static void destroy(rt_audio *a) {
    wake_free(&a->wake);
    free(a->capture);
    free(a);
}

// ---- API ----

rt_audio *rt_audio_open(uint32_t target, uint32_t device_frames, float ceiling, uint32_t offline) {
    rt_audio *a = create(target, device_frames, ceiling);
    if (!a) return NULL;
    a->offline = offline != 0;
    if (!a->offline && device_open(a) != 0) {
        destroy(a);
        return NULL;
    }
    return a;
}

static void mark_begin(rt_audio *a, uint64_t ts) {
    uint64_t s = atomic_load_explicit(&a->mark_seq, memory_order_relaxed);
    for (;;) {
        if (s & 1u) { s = atomic_load_explicit(&a->mark_seq, memory_order_relaxed); continue; }
        if (atomic_compare_exchange_weak_explicit(&a->mark_seq, &s, s + 1u,
                                                  memory_order_acq_rel, memory_order_relaxed))
            break;
    }
    atomic_store_explicit(&a->mark_ns, ts, memory_order_relaxed);
    atomic_store_explicit(&a->mark_pos, UINT64_MAX, memory_order_relaxed);
    atomic_store_explicit(&a->mark_pos_seq, 0, memory_order_relaxed);
    atomic_store_explicit(&a->mark_seq, s + 2u, memory_order_release);
}

static void stop_device(rt_audio *a) {
    if (!a->offline) device_stop(a);
    atomic_store(&a->running, 0);
}

int32_t rt_audio_start(rt_audio *a) {
    atomic_store(&a->want_running, 1);
    if (!a->offline) {
        atomic_store(&a->last_cb_ns, 0);
        int32_t e = device_start(a);
        if (e != 0) return e;
        atomic_store(&a->started_ns, now_ns());
    }
    atomic_store(&a->running, 1);
    return 0;
}

static int32_t reopen_after_stop(rt_audio *a, int want) {
    atomic_store(&a->tail, atomic_load(&a->head));
    atomic_store(&a->primed, 0);
    a->work_start_ns = 0;
    mark_begin(a, 0);
    if (!a->offline) {
        int32_t e = device_open(a);
        if (e != 0) { atomic_store(&a->lost, 1); return e; }
    }
    if (want) {
        int32_t e = rt_audio_start(a);
        if (e != 0) { atomic_store(&a->lost, 1); return e; }
    }
    atomic_store(&a->lost, 0);
    return 0;
}

void rt_audio_stop(rt_audio *a) {
    atomic_store(&a->want_running, 0);
    stop_device(a);
}

void rt_audio_close(rt_audio *a) {
    if (!a->offline) device_close(a);
    destroy(a);
}

// Call from the producer thread, or while no producer runs. Queued audio is
// dropped, so `position` jumps forward to `written`.
int32_t rt_audio_reopen(rt_audio *a) {
    int want = atomic_load(&a->want_running) || atomic_load(&a->running);
    stop_device(a);
    if (!a->offline) device_close(a);
    return reopen_after_stop(a, want);
}

// Reconfigures output device (empty name = System Default) and buffer size on the producer thread.
int32_t rt_audio_configure(rt_audio *a, const uint8_t *name, size_t len, uint32_t device_frames, uint32_t target_frames) {
    int want = atomic_load(&a->want_running) || atomic_load(&a->running);
    stop_device(a);
    if (!a->offline) device_close(a);
    size_t copy = len < sizeof(a->want_device_name) - 1 ? len : sizeof(a->want_device_name) - 1;
    if (name && copy > 0) memcpy(a->want_device_name, name, copy);
    a->want_device_name[copy] = '\0';
    atomic_store_explicit(&a->want_default_device, copy == 0 ? 1 : 0, memory_order_release);
    if (device_frames >= 32 && device_frames <= RT_MAX_SLICE) a->want_device_frames = device_frames;
    if (target_frames >= 64 && target_frames <= RT_CAP / 2) atomic_store(&a->target, target_frames);
    return reopen_after_stop(a, want);
}

static uint64_t writable(rt_audio *a) {
    uint64_t fill = atomic_load_explicit(&a->head, memory_order_relaxed) -
                    atomic_load_explicit(&a->tail, memory_order_acquire);
    uint64_t target = atomic_load_explicit(&a->target, memory_order_relaxed);
    return fill < target ? target - fill : 0;
}

// Blocks until at least `min_frames` fit below the target fill, the device is
// lost, or the timeout ends. Returns the frames that fit.
uint64_t rt_audio_wait(rt_audio *a, uint32_t min_frames, uint32_t timeout_us) {
    uint64_t deadline = now_ns() + (uint64_t)timeout_us * 1000;
    for (;;) {
        uint64_t n = writable(a);
        if (n >= min_frames && n > 0) {
            if (a->capture) a->work_start_ns = now_ns();
            return n;
        }
        uint64_t now = now_ns();
        if (atomic_load(&a->lost) || now >= deadline) {
            // PulseAudio can request an initial fill, then pause while its
            // sink wakes up. Also detect devices that never call back at all.
            uint64_t last = atomic_load(&a->last_cb_ns);
            if (!a->offline && atomic_load(&a->running) &&
                now > atomic_load(&a->started_ns) + 3000000000ull && now > last + 500000000ull)
                atomic_store(&a->lost, 1);
            return n;
        }
        wake_wait(&a->wake, deadline - now);
    }
}

// Appends interleaved stereo samples. Returns the frames accepted (up to the
// ring size, so a producer may run ahead of the target).
uint64_t rt_audio_write(rt_audio *a, const float *samples, size_t len) {
    uint64_t head = atomic_load_explicit(&a->head, memory_order_relaxed);
    uint64_t tail = atomic_load_explicit(&a->tail, memory_order_acquire);
    uint64_t room = RT_CAP - (head - tail);
    uint64_t n = len / 2 < room ? len / 2 : room;
    for (uint64_t i = 0; i < n * 2; i++)
        a->ring[(head * 2 + i) & (RT_CAP * 2 - 1)] = samples[i];
    if (n) {
        uint64_t s1 = atomic_load_explicit(&a->mark_seq, memory_order_acquire);
        if ((s1 & 1u) == 0 && s1 != 0) {
            uint64_t ns = atomic_load_explicit(&a->mark_ns, memory_order_relaxed);
            uint64_t pseq = atomic_load_explicit(&a->mark_pos_seq, memory_order_relaxed);
            uint64_t s2 = atomic_load_explicit(&a->mark_seq, memory_order_acquire);
            if (s1 == s2 && ns != 0 && pseq != s1) {
                atomic_store_explicit(&a->mark_pos, head, memory_order_relaxed);
                atomic_store_explicit(&a->mark_pos_seq, s1, memory_order_release);
            }
        }
        atomic_store_explicit(&a->head, head + n, memory_order_release);
        atomic_store_explicit(&a->primed, 1, memory_order_relaxed);
        if (a->work_start_ns) {
            uint64_t elapsed = now_ns() - a->work_start_ns;
            a->work_start_ns = 0;
            atomic_fetch_add_explicit(&a->producer_blocks, 1, memory_order_relaxed);
            if (elapsed > n * 1000000000ull / 48000)
                atomic_fetch_add_explicit(&a->producer_late, 1, memory_order_relaxed);
            max_store(&a->producer_max_ns, elapsed);
        }
    }
    return n;
}

// Latency probe: call when a control changes. The next written frame carries the change.
void rt_audio_mark(rt_audio *a) {
    mark_begin(a, now_ns());
}

void rt_audio_stats(rt_audio *a, rt_stats *s) {
    s->producer_blocks = atomic_load(&a->producer_blocks);
    s->producer_late = atomic_load(&a->producer_late);
    s->producer_max_ns = atomic_load(&a->producer_max_ns);
    s->callbacks = atomic_load(&a->callbacks);
    s->frames_out = atomic_load(&a->frames_out);
    s->position = atomic_load(&a->tail);
    s->written = atomic_load(&a->head);
    s->underruns = atomic_load(&a->underruns);
    s->underrun_frames = atomic_load(&a->underrun_frames);
    s->overloads = atomic_load(&a->overloads);
    s->late_callbacks = atomic_load(&a->late);
    s->max_gap_ns = atomic_load(&a->max_gap_ns);
    s->max_request = atomic_load(&a->max_request);
    s->output_delay_ns = atomic_load(&a->output_delay_ns);
    uint64_t c1 = atomic_load_explicit(&a->mark_seq, memory_order_acquire);
    uint64_t lseq = atomic_load_explicit(&a->mark_lat_seq, memory_order_acquire);
    uint64_t lat = atomic_load_explicit(&a->mark_latency_ns, memory_order_relaxed);
    uint64_t c2 = atomic_load_explicit(&a->mark_seq, memory_order_acquire);
    s->mark_latency_ns = (c1 == c2 && (c1 & 1u) == 0 && lseq == c1) ? lat : 0;
    s->device_frames = atomic_load_explicit(&a->device_frames, memory_order_relaxed);
    s->device_rate = atomic_load_explicit(&a->device_rate, memory_order_relaxed);
    s->lost = (uint64_t)atomic_load(&a->lost);
    s->running = (uint64_t)atomic_load(&a->running);
    s->device_latency_ns = atomic_load_explicit(&a->device_latency_ns, memory_order_relaxed);
}

// Records what the callback emits. Allowed once per handle, while stopped.
int32_t rt_audio_capture_start(rt_audio *a, uint64_t frames) {
    if (atomic_load(&a->running) || a->capture) return -1;
    a->capture = calloc(frames, 2 * sizeof(float));
    if (!a->capture) return -1;
    memset(a->capture, 0, frames * 2 * sizeof(float));
    a->capture_cap = frames;
    return 0;
}

// Copies captured frames from `from`. Returns the frames copied.
uint64_t rt_audio_capture_read(rt_audio *a, uint64_t from, float *out, size_t len) {
    uint64_t have = atomic_load_explicit(&a->capture_len, memory_order_acquire);
    if (from >= have) return 0;
    uint64_t n = have - from < len / 2 ? have - from : len / 2;
    memcpy(out, a->capture + from * 2, n * 2 * sizeof(float));
    return n;
}

// Offline devices only: runs the callback path once for `len / 2` frames.
void rt_audio_pull(rt_audio *a, float *out, size_t len) {
    if (!a->offline) return;
    consume(a, out, (uint32_t)(len / 2), now_ns());
    wake_signal(&a->wake);
}

// Monotonic clock in nanoseconds, matching the audio callback and CoreMIDI timestamps.
uint64_t rt_audio_now_ns(void) { return now_ns(); }

