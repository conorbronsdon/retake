// Real queue and watchdog with deterministic hardware callbacks and clock.
#include <assert.h>
#include <stdio.h>
typedef int rt_wake;
typedef int rt_device;
#include "../../app/rt_core.h"

static uint64_t clock_ns = 10000000000ull;
static uint64_t now_ns(void) { return clock_ns; }
static int wake_init(rt_wake *w) { return 0; }
static void wake_free(rt_wake *w) {}
static void wake_signal(rt_wake *w) {}
static void wake_wait(rt_wake *w, uint64_t ns) { clock_ns += ns; }
static void keep_in_memory(void *p, size_t size) {}
static int32_t device_open(rt_audio *a) { need_queue(a, 1024); return 0; }
static int32_t device_start(rt_audio *a) { return 0; }
static void device_stop(rt_audio *a) {}
static void device_close(rt_audio *a) {}

// Host requests need not be multiples of the producer period. A 44.1 kHz
// device can alternate between adjacent request sizes on the 48 kHz clock.
static float sample(uint64_t frame) {
    return (float)(1 + frame % 997) / 1024.0f;
}

static void periods(uint32_t period, uint32_t rate) {
    const uint32_t block = (period * 48000 + rate / 2) / rate;
    const uint32_t target = period * 3;
    const uint64_t capture = RT_CAP + 17;
    rt_audio *a = rt_audio_open(target, period, 1, 0);
    assert(a);
    atomic_store(&a->target, target); // override the large-device stub above
    assert(rt_audio_capture_start(a, capture) == 0);
    assert(rt_audio_start(a) == 0);
    float in[2 * 560], out[2 * 560];
    uint64_t written = 0, played = 0;
    for (uint64_t tick = 1; tick <= 2048; ++tick) {
        while (rt_audio_wait(a, block, 0) >= block) {
            for (uint32_t i = 0; i < block; ++i) {
                in[2*i] = sample(written+i);
                in[2*i+1] = -in[2*i];
            }
            assert(rt_audio_write(a, in, 2 * block) == block);
            written += block;
        }
        uint32_t n = (uint32_t)(tick * period * 48000 / rate - played);
        assert(n && n <= 560 && written >= played + n);
        clock_ns += (uint64_t)period * 1000000000 / rate;
        device_callback(a, out, n, clock_ns, clock_ns);
        for (uint32_t i = 0; i < n; ++i) {
            assert(out[2*i] == sample(played+i) && out[2*i+1] == -out[2*i]);
        }
        played += n;
    }
    rt_stats st = {0};
    rt_audio_stats(a, &st);
    assert(st.position == played && st.written == written && st.callbacks == 2048);
    assert(st.producer_blocks == written / block && !st.producer_late);
    assert(!st.underruns && !st.underrun_frames && !st.late_callbacks);
    assert(rt_audio_capture_read(a, RT_CAP-3, out, 1120) == 20);
    for (int i = 0; i < 20; ++i) {
        assert(out[2*i] == sample(RT_CAP-3+i) && out[2*i+1] == -out[2*i]);
    }
    assert(rt_audio_capture_read(a, capture, out, 1120) == 0);
    rt_audio_close(a);
}

int main(void) {
    for (uint32_t period = 64; period <= 512; period *= 2) {
        periods(period, 44100);
        periods(period, 48000);
        periods(period, 96000);
    }
    puts("ok   12 device rate and buffer combinations across ring wrap and capture limits");
    rt_audio *a = rt_audio_open(192, 64, 1, 0);
    assert(a && rt_audio_wait(a, 64, 0) == 2176);
    float data[2176 * 2] = {0.25f, -0.5f};
    float out[1024 * 2];
    assert(rt_audio_write(a, data, 2176 * 2) == 2176);
    assert(rt_audio_start(a) == 0);
    device_callback(a, out, 1024, clock_ns, clock_ns);
    assert(out[0] == 0.25f && out[1] == -0.5f);
    assert(rt_audio_write(a, data, 1024 * 2) == 1024);
    // The sink requests an initial fill and takes two seconds to wake.
    assert(rt_audio_wait(a, 64, 2000000) == 0 && !atomic_load(&a->lost));
    device_callback(a, out, 1024, clock_ns, clock_ns);
    assert(rt_audio_write(a, data, 1024 * 2) == 1024);
    clock_ns += 1100000000ull;
    device_callback(a, out, 1024, clock_ns, clock_ns);
    assert(rt_audio_write(a, data, 1024 * 2) == 1024);
    assert(rt_audio_wait(a, 64, 400000) == 0 && !atomic_load(&a->lost));
    assert(rt_audio_wait(a, 64, 101000) == 0 && atomic_load(&a->lost));
    assert(!atomic_load(&a->underruns));
    // A replacement device that never calls back must also time out.
    assert(rt_audio_reopen(a) == 0 && !atomic_load(&a->lost));
    assert(rt_audio_write(a, data, 2176 * 2) == 2176);
    assert(rt_audio_wait(a, 64, 3001000) == 0 && atomic_load(&a->lost));
    rt_audio_close(a);
    // A new period after negotiation grows the queue only when necessary.
    a = rt_audio_open(192, 64, 1, 0);
    atomic_store(&a->target, 192);
    assert(rt_audio_capture_start(a, 1024) == 0);
    assert(rt_audio_start(a) == 0);
    assert(rt_audio_wait(a, 64, 0) == 192);
    clock_ns += 500000;
    rt_audio_write(a, data, 128);
    device_callback(a, out, 64, clock_ns, clock_ns);
    assert(rt_audio_wait(a, 64, 0) == 192);
    clock_ns += 1400000;
    rt_audio_write(a, data, 128);
    device_callback(a, out, 512, clock_ns, clock_ns);
    assert(rt_audio_wait(a, 64, 0) == 1152);
    rt_stats st = {0};
    rt_audio_stats(a, &st);
    assert(st.producer_blocks == 2 && st.producer_late == 1 && st.producer_max_ns == 1400000);
    assert(st.underruns == 1 && st.underrun_frames == 448);
    rt_audio_close(a);
    puts("ok   producer deadlines and queue growth after a device period change");
    puts("ok   large callbacks, slow device start, disconnect and unresponsive replacement");
    return 0;
}
