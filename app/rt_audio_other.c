// Retake audio output for Linux (PulseAudio or PipeWire, ALSA, JACK) and Windows (WASAPI),
// through miniaudio. rt_core.h holds the ring and the API.
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_API static
#define MINIAUDIO_IMPLEMENTATION
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "vendor/miniaudio.h"
#pragma clang diagnostic pop

#ifdef _WIN32
#include <windows.h>
typedef HANDLE rt_wake;
#else
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <time.h>
typedef sem_t rt_wake;
#endif

#include <stdatomic.h>

typedef struct {
    ma_context context;
    ma_device device;
    _Atomic int is_open;
    _Atomic int playing; // a stop that nobody asked for means that the device is gone
    _Atomic int name_lock;
    char name[MA_MAX_DEVICE_NAME_LENGTH + 1];
    size_t name_len;
} rt_device;

static void name_lock_acquire(_Atomic int *l) {
    while (atomic_exchange_explicit(l, 1, memory_order_acquire)) {
#ifdef _WIN32
        SwitchToThread();
#else
        sched_yield();
#endif
    }
}

static void name_lock_release(_Atomic int *l) {
    atomic_store_explicit(l, 0, memory_order_release);
}

#include "rt_core.h"

#ifdef _WIN32

static uint64_t now_ns(void) {
    LARGE_INTEGER t, hz;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&hz);
    uint64_t s = (uint64_t)t.QuadPart / (uint64_t)hz.QuadPart, rest = (uint64_t)t.QuadPart % (uint64_t)hz.QuadPart;
    return s * 1000000000ull + rest * 1000000000ull / (uint64_t)hz.QuadPart;
}
static int wake_init(rt_wake *w) { return (*w = CreateSemaphoreW(NULL, 0, 0x7fffffff, NULL)) ? 0 : -1; }
static void wake_free(rt_wake *w) { CloseHandle(*w); }
static void wake_signal(rt_wake *w) { ReleaseSemaphore(*w, 1, NULL); }
static void wake_wait(rt_wake *w, uint64_t timeout_ns) { WaitForSingleObject(*w, (DWORD)((timeout_ns + 999999) / 1000000)); }
static void keep_in_memory(void *p, size_t size) { VirtualLock(p, size); }

int32_t rt_audio_realtime_thread(uint32_t period_frames) {
    (void)period_frames;
    return SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL) ? 0 : -1;
}

#else

static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static int wake_init(rt_wake *w) { return sem_init(w, 0, 0); }
static void wake_free(rt_wake *w) { sem_destroy(w); }
static void wake_signal(rt_wake *w) { sem_post(w); }
static void wake_wait(rt_wake *w, uint64_t timeout_ns) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    uint64_t ns = (uint64_t)t.tv_nsec + timeout_ns;
    t.tv_sec += (time_t)(ns / 1000000000ull);
    t.tv_nsec = (long)(ns % 1000000000ull);
    sem_timedwait(w, &t);
}
static void keep_in_memory(void *p, size_t size) { (void)mlock(p, size); }

// Many systems refuse this to a normal user. The larger buffer below covers that case.
int32_t rt_audio_realtime_thread(uint32_t period_frames) {
    (void)period_frames;
    struct sched_param p = {.sched_priority = 10};
    return pthread_setschedparam(pthread_self(), SCHED_RR, &p);
}

#endif

// The queue must hold more than the device asks for at once. Shared-mode devices often ask for
// 10 ms, which is more than the target that suits CoreAudio.
static void need_queue(rt_audio *a, uint64_t request) {
    uint64_t need = request * 2 + 128;
    if (need > RT_CAP / 2) need = RT_CAP / 2;
    if (need > atomic_load_explicit(&a->target, memory_order_relaxed))
        atomic_store_explicit(&a->target, (uint32_t)need, memory_order_relaxed);
}

static void data_cb(ma_device *d, void *out, const void *in, ma_uint32 n) {
    (void)in;
    rt_audio *a = d->pUserData;
    uint64_t now = now_ns();
    need_queue(a, n);
    device_callback(a, out, n, now, now);
}

static void notice_cb(const ma_device_notification *n) {
    rt_audio *a = n->pDevice->pUserData;
    if (n->type == ma_device_notification_type_stopped && atomic_load(&a->dev.playing)) {
        atomic_store(&a->lost, 1);
        wake_signal(&a->wake); // a waiting producer learns about the loss now
    }
}

static int32_t device_open(rt_audio *a) {
#ifdef _WIN32
    ma_backend order[] = {ma_backend_wasapi, ma_backend_dsound, ma_backend_winmm};
#else
    ma_backend order[] = {ma_backend_pulseaudio, ma_backend_alsa, ma_backend_jack};
#endif
    // RETAKE_AUDIO=null plays into nothing, in real time: for tests on a computer without sound.
    const char *want = getenv("RETAKE_AUDIO");
    ma_backend nothing[] = {ma_backend_null};
    int silent = want && strcmp(want, "null") == 0;
    // The timer-driven null backend drains several periods in a burst on
    // shared CI hosts. Give it scheduling headroom without raising the
    // latency of a musician's output device.
    if (silent && atomic_load(&a->target) < 4096) atomic_store(&a->target, 4096);

    ma_device_config c = ma_device_config_init(ma_device_type_playback);
    c.playback.format = ma_format_f32;
    c.playback.channels = 2;
    c.sampleRate = (ma_uint32)RT_RATE;
    c.periodSizeInFrames = a->want_device_frames < 256 ? 256 : a->want_device_frames;
    c.performanceProfile = ma_performance_profile_low_latency;
    c.noFixedSizedCallback = MA_TRUE;
    c.noPreSilencedOutputBuffer = MA_TRUE;
    c.noClip = MA_TRUE; // consume() limits every sample
    c.dataCallback = data_cb;
    c.notificationCallback = notice_cb;
    c.pUserData = a;
    c.pulse.pStreamNamePlayback = "Retake";

    // A backend can start without a device. Then the next one gets a chance.
    size_t count = silent ? 1 : sizeof order / sizeof order[0];
    ma_result e = MA_NO_DEVICE;
    for (size_t i = 0; i < count; i++) {
        ma_context_config cc = ma_context_config_init();
        cc.threadPriority = ma_thread_priority_realtime;
        cc.pulse.pApplicationName = "Retake";
        e = ma_context_init(silent ? nothing : &order[i], 1, &cc, &a->dev.context);
        if (e != MA_SUCCESS) continue;
        c.playback.pDeviceID = NULL;
        if (!silent && a->want_device_name[0]) {
            ma_device_info *pInfo = NULL;
            ma_uint32 pCount = 0;
            if (ma_context_get_devices(&a->dev.context, &pInfo, &pCount, NULL, NULL) == MA_SUCCESS) {
                for (ma_uint32 j = 0; j < pCount; j++) {
                    if (strcmp(pInfo[j].name, a->want_device_name) == 0) {
                        c.playback.pDeviceID = &pInfo[j].id;
                        break;
                    }
                }
            }
        }
        e = ma_device_init(&a->dev.context, &c, &a->dev.device);
        if (e == MA_SUCCESS) break;
        ma_context_uninit(&a->dev.context);
    }
    if (e != MA_SUCCESS) return e;

    ma_device *d = &a->dev.device;
    name_lock_acquire(&a->dev.name_lock);
    size_t n = strlen(d->playback.name);
    if (n > sizeof(a->dev.name) - 1) n = sizeof(a->dev.name) - 1;
    memcpy(a->dev.name, d->playback.name, n);
    a->dev.name[n] = '\0';
    a->dev.name_len = n;
    atomic_store_explicit(&a->dev.is_open, 1, memory_order_release);
    name_lock_release(&a->dev.name_lock);

    uint64_t rate = d->playback.internalSampleRate ? d->playback.internalSampleRate : (uint64_t)RT_RATE;
    uint64_t period = d->playback.internalPeriodSizeInFrames, periods = d->playback.internalPeriods;
    atomic_store_explicit(&a->device_rate, rate, memory_order_relaxed);
    atomic_store_explicit(&a->device_frames, period, memory_order_relaxed);
    atomic_store_explicit(&a->device_latency_ns, period * periods * 1000000000ull / rate, memory_order_relaxed);
    need_queue(a, period * (uint64_t)RT_RATE / rate);
    return 0;
}

static int32_t device_start(rt_audio *a) {
    if (!atomic_load_explicit(&a->dev.is_open, memory_order_acquire)) return -1;
    atomic_store(&a->dev.playing, 1);
    ma_result e = ma_device_start(&a->dev.device);
    if (e != MA_SUCCESS) atomic_store(&a->dev.playing, 0);
    return e;
}

static void device_stop(rt_audio *a) {
    atomic_store(&a->dev.playing, 0);
    if (atomic_load_explicit(&a->dev.is_open, memory_order_acquire)) ma_device_stop(&a->dev.device);
}

static void device_close(rt_audio *a) {
    if (!atomic_load_explicit(&a->dev.is_open, memory_order_acquire)) return;
    atomic_store(&a->dev.playing, 0);
    name_lock_acquire(&a->dev.name_lock);
    atomic_store_explicit(&a->dev.is_open, 0, memory_order_release);
    a->dev.name[0] = '\0';
    a->dev.name_len = 0;
    name_lock_release(&a->dev.name_lock);
    ma_device_uninit(&a->dev.device);
    ma_context_uninit(&a->dev.context);
}

// UTF-8 name of the device in use, without a terminator. Returns the bytes written.
uint64_t rt_audio_device_name(rt_audio *a, uint8_t *out, size_t len) {
    if (a->offline || !out || !len) return 0;
    name_lock_acquire(&a->dev.name_lock);
    uint64_t n = 0;
    if (atomic_load_explicit(&a->dev.is_open, memory_order_relaxed)) {
        n = a->dev.name_len < len ? a->dev.name_len : len;
        if (n) memcpy(out, a->dev.name, n);
    }
    name_lock_release(&a->dev.name_lock);
    return n;
}

uint64_t rt_audio_output_count(void) {
    ma_context ctx;
    if (ma_context_init(NULL, 0, NULL, &ctx) != MA_SUCCESS) return 0;
    ma_device_info *pInfo = NULL;
    ma_uint32 pCount = 0;
    uint64_t n = 0;
    if (ma_context_get_devices(&ctx, &pInfo, &pCount, NULL, NULL) == MA_SUCCESS) n = pCount;
    ma_context_uninit(&ctx);
    return n;
}

uint64_t rt_audio_output_name(uint64_t index, uint8_t *out, size_t len) {
    if (!out || !len) return 0;
    ma_context ctx;
    if (ma_context_init(NULL, 0, NULL, &ctx) != MA_SUCCESS) return 0;
    ma_device_info *pInfo = NULL;
    ma_uint32 pCount = 0;
    uint64_t used = 0;
    if (ma_context_get_devices(&ctx, &pInfo, &pCount, NULL, NULL) == MA_SUCCESS && index < pCount) {
        size_t n = strlen(pInfo[index].name);
        if (n > len) n = len;
        memcpy(out, pInfo[index].name, n);
        used = n;
    }
    ma_context_uninit(&ctx);
    return used;
}
