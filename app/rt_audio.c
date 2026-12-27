// Retake audio output bridge for macOS (CoreAudio).
//
// One producer thread writes interleaved stereo f32 frames at 48 kHz into a
// single-producer single-consumer ring. The CoreAudio render callback reads the
// ring. The callback does not allocate, lock, do I/O, or call into Blood.
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/semaphore.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#include <sys/mman.h>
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
} rt_stats;

typedef struct rt_audio {
    float ring[RT_CAP * 2];
    _Atomic uint64_t head; // written by the producer
    _Atomic uint64_t tail; // written by the callback

    AudioUnit unit;
    AudioDeviceID device;
    semaphore_t wake;
    int offline; // no device: tests drive the callback path with rt_audio_pull
    uint32_t target;
    uint32_t want_device_frames;
    float ceiling;

    _Atomic int running, lost, primed;
    _Atomic uint64_t callbacks, frames_out, underruns, underrun_frames;
    _Atomic uint64_t overloads, late, max_gap_ns, max_request, last_cb_ns;
    _Atomic uint64_t output_delay_ns, mark_ns, mark_pos, mark_latency_ns;
    uint64_t device_latency_ns, device_frames, device_rate;

    float *capture; // what the callback emitted; allocated while stopped
    uint64_t capture_cap;
    _Atomic uint64_t capture_len;
} rt_audio;

static mach_timebase_info_data_t timebase;

static uint64_t host_to_ns(uint64_t t) {
    return (uint64_t)((__uint128_t)t * timebase.numer / timebase.denom);
}
static uint64_t now_ns(void) { return host_to_ns(mach_absolute_time()); }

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

    uint64_t mark = atomic_load_explicit(&a->mark_ns, memory_order_acquire);
    if (mark) {
        uint64_t pos = atomic_load_explicit(&a->mark_pos, memory_order_acquire);
        if (pos != UINT64_MAX && pos < tail + take && pos >= tail) {
            uint64_t at = present_ns + (uint64_t)((pos - tail) * (1e9 / RT_RATE)) + a->device_latency_ns;
            atomic_store_explicit(&a->mark_latency_ns, at > mark ? at - mark : 0, memory_order_relaxed);
            atomic_store_explicit(&a->mark_ns, 0, memory_order_release);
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

static OSStatus render_cb(void *ctx, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts,
                          UInt32 bus, UInt32 n, AudioBufferList *io) {
    (void)flags; (void)bus;
    rt_audio *a = ctx;
    uint64_t now = now_ns();
    uint64_t prev = atomic_load_explicit(&a->last_cb_ns, memory_order_relaxed);
    if (prev) {
        uint64_t gap = now - prev;
        max_store(&a->max_gap_ns, gap);
        if (gap > (uint64_t)(n * 2.5e9 / RT_RATE))
            atomic_fetch_add_explicit(&a->late, 1, memory_order_relaxed);
    }
    atomic_store_explicit(&a->last_cb_ns, now, memory_order_relaxed);

    uint64_t present = (ts->mFlags & kAudioTimeStampHostTimeValid) ? host_to_ns(ts->mHostTime) : now;
    atomic_store_explicit(&a->output_delay_ns,
                          (present > now ? present - now : 0) + a->device_latency_ns,
                          memory_order_relaxed);
    consume(a, io->mBuffers[0].mData, n, present);
    semaphore_signal(a->wake);
    return noErr;
}

// ---- device notices (HAL notification thread) ----

static const AudioObjectPropertyAddress addr_default = {
    kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
static const AudioObjectPropertyAddress addr_alive = {
    kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
static const AudioObjectPropertyAddress addr_overload = {
    kAudioDeviceProcessorOverload, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};

static OSStatus device_notice(AudioObjectID obj, UInt32 n, const AudioObjectPropertyAddress *addrs, void *ctx) {
    (void)obj;
    rt_audio *a = ctx;
    for (UInt32 i = 0; i < n; i++) {
        if (addrs[i].mSelector == kAudioDeviceProcessorOverload) {
            atomic_fetch_add(&a->overloads, 1);
        } else if (addrs[i].mSelector == kAudioHardwarePropertyDefaultOutputDevice) {
            AudioDeviceID d = 0;
            UInt32 size = sizeof d;
            AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr_default, 0, NULL, &size, &d);
            if (d != a->device) atomic_store(&a->lost, 1);
        } else {
            UInt32 alive = 0, size = sizeof alive;
            OSStatus e = AudioObjectGetPropertyData(a->device, &addr_alive, 0, NULL, &size, &alive);
            if (e != noErr || !alive) atomic_store(&a->lost, 1);
        }
        semaphore_signal(a->wake); // a waiting producer learns about the loss now
    }
    return noErr;
}

static uint32_t device_u32(AudioDeviceID d, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope) {
    AudioObjectPropertyAddress p = {sel, scope, kAudioObjectPropertyElementMain};
    UInt32 v = 0, size = sizeof v;
    if (AudioObjectGetPropertyData(d, &p, 0, NULL, &size, &v) != noErr) return 0;
    return v;
}

static void device_close(rt_audio *a) {
    if (!a->unit) return;
    AudioOutputUnitStop(a->unit);
    AudioObjectRemovePropertyListener(kAudioObjectSystemObject, &addr_default, device_notice, a);
    if (a->device) {
        AudioObjectRemovePropertyListener(a->device, &addr_alive, device_notice, a);
        AudioObjectRemovePropertyListener(a->device, &addr_overload, device_notice, a);
    }
    AudioUnitUninitialize(a->unit);
    AudioComponentInstanceDispose(a->unit);
    a->unit = NULL;
    a->device = 0;
}

// Opens the unit that plays on the system default device.
static int32_t device_open(rt_audio *a) {
    AudioComponentDescription desc = {kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput,
                                      kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent comp = AudioComponentFindNext(NULL, &desc);
    if (!comp) return -1;
    OSStatus e = AudioComponentInstanceNew(comp, &a->unit);
    if (e != noErr) { a->unit = NULL; return e; }

    AudioStreamBasicDescription f = {0};
    f.mSampleRate = RT_RATE;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    f.mBytesPerPacket = f.mBytesPerFrame = 2 * sizeof(float);
    f.mFramesPerPacket = 1;
    f.mChannelsPerFrame = 2;
    f.mBitsPerChannel = 32;
    AURenderCallbackStruct cb = {render_cb, a};
    UInt32 slice = RT_MAX_SLICE, frames = a->want_device_frames;

    if ((e = AudioUnitSetProperty(a->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f)) ||
        (e = AudioUnitSetProperty(a->unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &slice, sizeof slice)) ||
        (e = AudioUnitSetProperty(a->unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb)))
        goto fail;
    // Ask for a small device buffer. A device may refuse; the stats report the result.
    AudioUnitSetProperty(a->unit, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &frames, sizeof frames);
    if ((e = AudioUnitInitialize(a->unit))) goto fail;

    UInt32 size = sizeof a->device;
    if ((e = AudioUnitGetProperty(a->unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &a->device, &size)))
        goto fail;
    AudioObjectPropertyAddress rate = {kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal,
                                       kAudioObjectPropertyElementMain};
    Float64 hz = 0;
    size = sizeof hz;
    AudioObjectGetPropertyData(a->device, &rate, 0, NULL, &size, &hz);
    a->device_rate = (uint64_t)hz;
    a->device_frames = device_u32(a->device, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal);

    uint64_t lat = device_u32(a->device, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput);
    AudioObjectPropertyAddress streams = {kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput,
                                          kAudioObjectPropertyElementMain};
    AudioStreamID ids[8];
    size = sizeof ids;
    if (AudioObjectGetPropertyData(a->device, &streams, 0, NULL, &size, ids) == noErr && size >= sizeof ids[0])
        lat += device_u32(ids[0], kAudioStreamPropertyLatency, kAudioObjectPropertyScopeGlobal);
    a->device_latency_ns = hz > 0 ? (uint64_t)(lat * 1e9 / hz) : 0;

    AudioObjectAddPropertyListener(kAudioObjectSystemObject, &addr_default, device_notice, a);
    AudioObjectAddPropertyListener(a->device, &addr_alive, device_notice, a);
    AudioObjectAddPropertyListener(a->device, &addr_overload, device_notice, a);
    return 0;
fail:
    AudioComponentInstanceDispose(a->unit);
    a->unit = NULL;
    return e;
}

static rt_audio *create(uint32_t target, uint32_t device_frames, float ceiling) {
    mach_timebase_info(&timebase);
    if (target < 64 || target > RT_CAP / 2 || !(ceiling > 0.0f)) return NULL;
    rt_audio *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->target = target;
    a->want_device_frames = device_frames;
    a->ceiling = ceiling;
    atomic_store(&a->mark_pos, UINT64_MAX);
    if (semaphore_create(mach_task_self(), &a->wake, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS) {
        free(a);
        return NULL;
    }
    mlock(a, sizeof *a); // no page fault in the callback
    return a;
}

static void destroy(rt_audio *a) {
    semaphore_destroy(mach_task_self(), a->wake);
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

int32_t rt_audio_start(rt_audio *a) {
    if (!a->offline) {
        if (!a->unit) return -1;
        atomic_store(&a->last_cb_ns, 0);
        OSStatus e = AudioOutputUnitStart(a->unit);
        if (e != noErr) return e;
    }
    atomic_store(&a->running, 1);
    return 0;
}

void rt_audio_stop(rt_audio *a) {
    if (a->unit) AudioOutputUnitStop(a->unit);
    atomic_store(&a->running, 0);
}

void rt_audio_close(rt_audio *a) {
    device_close(a);
    destroy(a);
}

// Call from the producer thread, or while no producer runs. Queued audio is
// dropped, so `position` jumps forward to `written`.
int32_t rt_audio_reopen(rt_audio *a) {
    int was_running = atomic_load(&a->running);
    rt_audio_stop(a);
    if (!a->offline) device_close(a);
    atomic_store(&a->tail, atomic_load(&a->head));
    atomic_store(&a->primed, 0);
    atomic_store(&a->mark_ns, 0);
    if (!a->offline) {
        int32_t e = device_open(a);
        if (e != 0) { atomic_store(&a->lost, 1); return e; }
    }
    atomic_store(&a->lost, 0);
    return was_running ? rt_audio_start(a) : 0;
}

static uint64_t writable(rt_audio *a) {
    uint64_t fill = atomic_load_explicit(&a->head, memory_order_relaxed) -
                    atomic_load_explicit(&a->tail, memory_order_acquire);
    return fill < a->target ? a->target - fill : 0;
}

// Blocks until at least `min_frames` fit below the target fill, the device is
// lost, or the timeout ends. Returns the frames that fit.
uint64_t rt_audio_wait(rt_audio *a, uint32_t min_frames, uint32_t timeout_us) {
    uint64_t deadline = now_ns() + (uint64_t)timeout_us * 1000;
    for (;;) {
        uint64_t n = writable(a);
        if (n >= min_frames && n > 0) return n;
        uint64_t now = now_ns();
        if (atomic_load(&a->lost) || now >= deadline) {
            // A device that stops calling back without a notice is also lost.
            uint64_t last = atomic_load(&a->last_cb_ns);
            if (!a->offline && atomic_load(&a->running) && last && now > last + 500000000ull)
                atomic_store(&a->lost, 1);
            return n;
        }
        uint64_t left = deadline - now;
        mach_timespec_t ts = {(unsigned int)(left / 1000000000ull), (clock_res_t)(left % 1000000000ull)};
        semaphore_timedwait(a->wake, ts);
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
        if (atomic_load_explicit(&a->mark_ns, memory_order_relaxed) &&
            atomic_load_explicit(&a->mark_pos, memory_order_relaxed) == UINT64_MAX)
            atomic_store_explicit(&a->mark_pos, head, memory_order_release);
        atomic_store_explicit(&a->head, head + n, memory_order_release);
        atomic_store_explicit(&a->primed, 1, memory_order_relaxed);
    }
    return n;
}

// Latency probe: call when a control changes. The next written frame carries the change.
void rt_audio_mark(rt_audio *a) {
    atomic_store(&a->mark_latency_ns, 0);
    atomic_store(&a->mark_ns, 0);
    atomic_store(&a->mark_pos, UINT64_MAX);
    atomic_store(&a->mark_ns, now_ns());
}

void rt_audio_stats(rt_audio *a, rt_stats *s) {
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
    s->mark_latency_ns = atomic_load(&a->mark_latency_ns);
    s->device_frames = a->device_frames;
    s->device_rate = a->device_rate;
    s->lost = (uint64_t)atomic_load(&a->lost);
    s->running = (uint64_t)atomic_load(&a->running);
    s->device_latency_ns = a->device_latency_ns;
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
    semaphore_signal(a->wake);
}

// Gives the calling thread a time-constraint (real-time) schedule.
int32_t rt_audio_realtime_thread(uint32_t period_frames) {
    mach_timebase_info(&timebase);
    double ticks_per_ns = (double)timebase.denom / timebase.numer;
    double period = period_frames * 1e9 / RT_RATE * ticks_per_ns;
    thread_time_constraint_policy_data_t p = {(uint32_t)period, (uint32_t)(period * 0.5), (uint32_t)period, 1};
    return thread_policy_set(mach_thread_self(), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&p,
                             THREAD_TIME_CONSTRAINT_POLICY_COUNT);
}

// UTF-8 name of the device in use, without a terminator. Returns the bytes written.
uint64_t rt_audio_device_name(rt_audio *a, uint8_t *out, size_t len) {
    if (a->offline || !a->device || !len) return 0;
    AudioObjectPropertyAddress name = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
                                       kAudioObjectPropertyElementMain};
    CFStringRef s = NULL;
    UInt32 size = sizeof s;
    if (AudioObjectGetPropertyData(a->device, &name, 0, NULL, &size, &s) != noErr || !s) return 0;
    CFIndex used = 0;
    CFStringGetBytes(s, CFRangeMake(0, CFStringGetLength(s)), kCFStringEncodingUTF8, '?', false,
                     out, (CFIndex)len, &used);
    CFRelease(s);
    return (uint64_t)used;
}
