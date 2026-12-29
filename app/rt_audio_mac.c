// Retake audio output for macOS (CoreAudio). rt_core.h holds the ring and the API.
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/semaphore.h>
#include <mach/thread_policy.h>
#include <sys/mman.h>

#include <stdatomic.h>

typedef struct {
    AudioUnit unit;
    _Atomic AudioDeviceID id;
    _Atomic int silent; // RETAKE_AUDIO=null: the device runs, and gets only silence (tests)
} rt_device;
typedef semaphore_t rt_wake;

#include "rt_core.h"

static uint64_t host_to_ns(uint64_t t) {
    static mach_timebase_info_data_t timebase;
    if (!timebase.denom) mach_timebase_info(&timebase);
    return (uint64_t)((__uint128_t)t * timebase.numer / timebase.denom);
}
static uint64_t now_ns(void) { return host_to_ns(mach_absolute_time()); }

static int wake_init(rt_wake *w) {
    now_ns(); // reads the timebase here, before the callback needs it
    return semaphore_create(mach_task_self(), w, SYNC_POLICY_FIFO, 0) == KERN_SUCCESS ? 0 : -1;
}
static void wake_free(rt_wake *w) { semaphore_destroy(mach_task_self(), *w); }
static void wake_signal(rt_wake *w) { semaphore_signal(*w); }
static void wake_wait(rt_wake *w, uint64_t timeout_ns) {
    mach_timespec_t ts = {(unsigned int)(timeout_ns / 1000000000ull), (clock_res_t)(timeout_ns % 1000000000ull)};
    semaphore_timedwait(*w, ts);
}
static void keep_in_memory(void *p, size_t size) { mlock(p, size); }

static OSStatus render_cb(void *ctx, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts,
                          UInt32 bus, UInt32 n, AudioBufferList *io) {
    (void)flags; (void)bus;
    uint64_t now = now_ns();
    uint64_t present = (ts->mFlags & kAudioTimeStampHostTimeValid) ? host_to_ns(ts->mHostTime) : now;
    device_callback(ctx, io->mBuffers[0].mData, n, now, present);
    if (atomic_load_explicit(&((rt_audio *)ctx)->dev.silent, memory_order_relaxed))
        memset(io->mBuffers[0].mData, 0, (size_t)n * 2 * sizeof(float));
    return noErr;
}

static int32_t device_start(rt_audio *a) { return a->dev.unit ? AudioOutputUnitStart(a->dev.unit) : -1; }
static void device_stop(rt_audio *a) { if (a->dev.unit) AudioOutputUnitStop(a->dev.unit); }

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
    AudioDeviceID id = atomic_load_explicit(&a->dev.id, memory_order_acquire);
    if (!id) return noErr;
    for (UInt32 i = 0; i < n; i++) {
        if (addrs[i].mSelector == kAudioDeviceProcessorOverload) {
            atomic_fetch_add(&a->overloads, 1);
        } else if (addrs[i].mSelector == kAudioHardwarePropertyDefaultOutputDevice) {
            if (atomic_load_explicit(&a->want_default_device, memory_order_acquire)) {
                AudioDeviceID d = 0;
                UInt32 size = sizeof d;
                AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr_default, 0, NULL, &size, &d);
                if (d != id) atomic_store(&a->lost, 1);
            }
        } else {
            UInt32 alive = 0, size = sizeof alive;
            OSStatus e = AudioObjectGetPropertyData(id, &addr_alive, 0, NULL, &size, &alive);
            if (e != noErr || !alive) atomic_store(&a->lost, 1);
        }
        wake_signal(&a->wake); // a waiting producer learns about the loss now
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
    if (!a->dev.unit) return;
    AudioOutputUnitStop(a->dev.unit);
    AudioDeviceID id = atomic_exchange_explicit(&a->dev.id, 0, memory_order_acq_rel);
    AudioObjectRemovePropertyListener(kAudioObjectSystemObject, &addr_default, device_notice, a);
    if (id) {
        AudioObjectRemovePropertyListener(id, &addr_alive, device_notice, a);
        AudioObjectRemovePropertyListener(id, &addr_overload, device_notice, a);
    }
    AudioUnitUninitialize(a->dev.unit);
    AudioComponentInstanceDispose(a->dev.unit);
    a->dev.unit = NULL;
}

static int device_has_output(AudioDeviceID d) {
    AudioObjectPropertyAddress p = {kAudioDevicePropertyStreamConfiguration, kAudioDevicePropertyScopeOutput,
                                    kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(d, &p, 0, NULL, &size) != noErr || size < sizeof(AudioBufferList)) return 0;
    AudioBufferList *list = malloc(size);
    if (!list) return 0;
    int ch = 0;
    if (AudioObjectGetPropertyData(d, &p, 0, NULL, &size, list) == noErr) {
        for (UInt32 i = 0; i < list->mNumberBuffers; i++) ch += (int)list->mBuffers[i].mNumberChannels;
    }
    free(list);
    return ch > 0;
}

static uint64_t copy_device_name(AudioDeviceID d, uint8_t *out, size_t len) {
    if (!d || !out || !len) return 0;
    AudioObjectPropertyAddress name = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
                                       kAudioObjectPropertyElementMain};
    CFStringRef s = NULL;
    UInt32 size = sizeof s;
    if (AudioObjectGetPropertyData(d, &name, 0, NULL, &size, &s) != noErr || !s) return 0;
    CFIndex used = 0;
    CFStringGetBytes(s, CFRangeMake(0, CFStringGetLength(s)), kCFStringEncodingUTF8, '?', false,
                     out, (CFIndex)len, &used);
    CFRelease(s);
    return (uint64_t)used;
}

static AudioDeviceID find_output_device_by_name(const char *want) {
    if (!want || !want[0]) return 0;
    AudioObjectPropertyAddress p = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                    kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &p, 0, NULL, &size) != noErr || size == 0) return 0;
    UInt32 n = size / (UInt32)sizeof(AudioDeviceID);
    AudioDeviceID *ids = malloc(size);
    if (!ids) return 0;
    AudioDeviceID found = 0;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &p, 0, NULL, &size, ids) == noErr) {
        for (UInt32 i = 0; i < n; i++) {
            if (!device_has_output(ids[i])) continue;
            uint8_t buf[128];
            uint64_t m = copy_device_name(ids[i], buf, sizeof(buf) - 1);
            buf[m] = '\0';
            if (strcmp((const char *)buf, want) == 0) { found = ids[i]; break; }
        }
    }
    free(ids);
    return found;
}

uint64_t rt_audio_output_count(void) {
    AudioObjectPropertyAddress p = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                    kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &p, 0, NULL, &size) != noErr || size == 0) return 0;
    UInt32 n = size / (UInt32)sizeof(AudioDeviceID);
    AudioDeviceID *ids = malloc(size);
    if (!ids) return 0;
    uint64_t count = 0;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &p, 0, NULL, &size, ids) == noErr) {
        for (UInt32 i = 0; i < n; i++) {
            if (device_has_output(ids[i])) count++;
        }
    }
    free(ids);
    return count;
}

uint64_t rt_audio_output_name(uint64_t index, uint8_t *out, size_t len) {
    AudioObjectPropertyAddress p = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                    kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &p, 0, NULL, &size) != noErr || size == 0) return 0;
    UInt32 n = size / (UInt32)sizeof(AudioDeviceID);
    AudioDeviceID *ids = malloc(size);
    if (!ids) return 0;
    uint64_t seen = 0, used = 0;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &p, 0, NULL, &size, ids) == noErr) {
        for (UInt32 i = 0; i < n; i++) {
            if (!device_has_output(ids[i])) continue;
            if (seen == index) { used = copy_device_name(ids[i], out, len); break; }
            seen++;
        }
    }
    free(ids);
    return used;
}

// Opens the unit on the requested device (or the system default device when empty).
static int32_t device_open(rt_audio *a) {
    const char *want = getenv("RETAKE_AUDIO");
    atomic_store_explicit(&a->dev.silent, (want && strcmp(want, "null") == 0) ? 1 : 0, memory_order_relaxed);
    AudioDeviceID picked = a->want_device_name[0] ? find_output_device_by_name(a->want_device_name) : 0;
    AudioComponentDescription desc = {kAudioUnitType_Output,
                                      picked ? kAudioUnitSubType_HALOutput : kAudioUnitSubType_DefaultOutput,
                                      kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent comp = AudioComponentFindNext(NULL, &desc);
    if (!comp) return -1;
    OSStatus e = AudioComponentInstanceNew(comp, &a->dev.unit);
    if (e != noErr) { a->dev.unit = NULL; return e; }
    if (picked) {
        if ((e = AudioUnitSetProperty(a->dev.unit, kAudioOutputUnitProperty_CurrentDevice,
                                      kAudioUnitScope_Global, 0, &picked, sizeof picked)))
            goto fail;
    }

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

    if ((e = AudioUnitSetProperty(a->dev.unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f)) ||
        (e = AudioUnitSetProperty(a->dev.unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &slice, sizeof slice)) ||
        (e = AudioUnitSetProperty(a->dev.unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb)))
        goto fail;
    // Ask for a small device buffer. A device may refuse; the stats report the result.
    AudioUnitSetProperty(a->dev.unit, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &frames, sizeof frames);
    if ((e = AudioUnitInitialize(a->dev.unit))) goto fail;

    AudioDeviceID id = 0;
    UInt32 size = sizeof id;
    if ((e = AudioUnitGetProperty(a->dev.unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &id, &size)))
        goto fail;
    AudioObjectPropertyAddress rate = {kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal,
                                       kAudioObjectPropertyElementMain};
    Float64 hz = 0;
    size = sizeof hz;
    AudioObjectGetPropertyData(id, &rate, 0, NULL, &size, &hz);
    atomic_store_explicit(&a->device_rate, (uint64_t)hz, memory_order_relaxed);
    uint64_t actual = device_u32(id, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal);
    atomic_store_explicit(&a->device_frames, actual, memory_order_relaxed);
    // CoreAudio may keep its own period. Size the 48 kHz queue before the
    // producer primes it, without changing latency on a low-latency device.
    uint64_t period = (uint64_t)(actual * RT_RATE / (hz > 0 ? hz : RT_RATE) + 0.5);
    if (period * 2 > atomic_load(&a->target)) need_queue(a, period);

    uint64_t lat = device_u32(id, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput);
    AudioObjectPropertyAddress streams = {kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput,
                                          kAudioObjectPropertyElementMain};
    AudioStreamID ids[8];
    size = sizeof ids;
    if (AudioObjectGetPropertyData(id, &streams, 0, NULL, &size, ids) == noErr && size >= sizeof ids[0])
        lat += device_u32(ids[0], kAudioStreamPropertyLatency, kAudioObjectPropertyScopeGlobal);
    atomic_store_explicit(&a->device_latency_ns, hz > 0 ? (uint64_t)(lat * 1e9 / hz) : 0, memory_order_relaxed);

    atomic_store_explicit(&a->dev.id, id, memory_order_release);
    AudioObjectAddPropertyListener(kAudioObjectSystemObject, &addr_default, device_notice, a);
    AudioObjectAddPropertyListener(id, &addr_alive, device_notice, a);
    AudioObjectAddPropertyListener(id, &addr_overload, device_notice, a);
    return 0;
fail:
    atomic_store_explicit(&a->dev.id, 0, memory_order_release);
    AudioComponentInstanceDispose(a->dev.unit);
    a->dev.unit = NULL;
    return e;
}

// Gives the calling thread a time-constraint (real-time) schedule.
int32_t rt_audio_realtime_thread(uint32_t period_frames) {
    mach_timebase_info_data_t timebase;
    mach_timebase_info(&timebase);
    double ticks_per_ns = (double)timebase.denom / timebase.numer;
    double period = period_frames * 1e9 / RT_RATE * ticks_per_ns;
    thread_time_constraint_policy_data_t p = {(uint32_t)period, (uint32_t)(period * 0.5), (uint32_t)period, 1};
    mach_port_t self = mach_thread_self();
    kern_return_t result = thread_policy_set(self, THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&p,
                                             THREAD_TIME_CONSTRAINT_POLICY_COUNT);
    mach_port_deallocate(mach_task_self(), self);
    return result;
}

// UTF-8 name of the device in use, without a terminator. Returns the bytes written.
uint64_t rt_audio_device_name(rt_audio *a, uint8_t *out, size_t len) {
    if (a->offline || !len) return 0;
    AudioDeviceID id = atomic_load_explicit(&a->dev.id, memory_order_acquire);
    if (!id) return 0;
    return copy_device_name(id, out, len);
}
