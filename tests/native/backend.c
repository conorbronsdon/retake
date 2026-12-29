// Feed the production platform callback directly, without opening a device.
#ifdef __APPLE__
#include "../../app/rt_audio_mac.c"
#else
#include "../../app/rt_audio_other.c"
#endif
#include <assert.h>
#include <stdio.h>

static void deliver(rt_audio *a, float *out, uint32_t frames) {
#ifdef __APPLE__
    AudioBufferList io = {0};
    io.mNumberBuffers = 1;
    io.mBuffers[0] = (AudioBuffer){2, (UInt32)(frames * 2 * sizeof(float)), out};
    AudioTimeStamp ts = {0};
    ts.mFlags = kAudioTimeStampHostTimeValid;
    ts.mHostTime = mach_absolute_time();
    assert(render_cb(a, NULL, &ts, 0, frames, &io) == noErr);
#else
    a->dev.device.pUserData = a;
    data_cb(&a->dev.device, out, NULL, frames);
#endif
}

int main(void) {
    rt_audio *a = rt_audio_open(192, 64, 0.75f, 1);
    assert(a && rt_audio_capture_start(a, 128) == 0);
    assert(rt_audio_start(a) == 0);
    float samples[128] = {0.25f, -0.5f, 2.0f, -2.0f};
    float out[128], captured[256];
    assert(rt_audio_write(a, samples, 128) == 64);
    deliver(a, out, 64);
    assert(out[0] == 0.25f && out[1] == -0.5f && out[2] == 0.75f && out[3] == -0.75f);
    assert(rt_audio_write(a, samples, 128) == 64);
#ifdef __APPLE__
    // Silent mode mutes the hardware buffer only, preserving the signal for inspection.
    atomic_store(&a->dev.silent, 1);
#endif
    deliver(a, out, 64);
    assert(rt_audio_capture_read(a, 0, captured, 256) == 128);
    assert(captured[0] == 0.25f && captured[1] == -0.5f);
    assert(memcmp(captured, captured + 128, sizeof out) == 0);
    rt_stats st = {0};
    rt_audio_stats(a, &st);
    assert(st.callbacks == 2 && st.position == 128 && !st.underruns && !st.lost);
#ifdef __APPLE__
    for (size_t i = 0; i < 128; i++) assert(out[i] == 0);
    atomic_store(&a->dev.id, 1);
    assert(device_notice(1, 1, &addr_overload, a) == noErr);
    rt_audio_stats(a, &st);
    assert(st.overloads == 1 && !st.lost);
#else
    assert(memcmp(out, captured, sizeof out) == 0);
    ma_device_notification notice = {0};
    notice.pDevice = &a->dev.device;
    notice.type = ma_device_notification_type_stopped;
    // A deliberate stop must not masquerade as an unplugged device.
    notice_cb(&notice);
    assert(!atomic_load(&a->lost));
    atomic_store(&a->dev.playing, 1);
    notice_cb(&notice);
    assert(atomic_load(&a->lost));
#endif
    rt_audio_close(a);
    puts("ok   platform callback, captured stereo, limiter ceiling and device notices");
    return 0;
}
