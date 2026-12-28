// Feed the platform's input handler directly. No controller, audio hardware,
// administrator access or global input events are needed.
#include <assert.h>
#include <stdio.h>
#ifdef __APPLE__
#include "../../app/rt_midi_mac.c"
#else
#include "../../app/rt_midi_other.c"
#endif

static void feed(void) {
#ifdef __APPLE__
    // A real CoreMIDI packet with interleaved clock, running status and SysEx.
    MIDIPacketList list = {0};
    uint8_t bytes[] = {0x90, 60, 0xf8, 100, 60, 0, 0xf0, 1, 2, 0xf7, 0xb1, 74, 91};
    MIDIPacket *first_packet = MIDIPacketListInit(&list);
    assert(MIDIPacketListAdd(&list, sizeof list, first_packet, mach_absolute_time(),
                             sizeof bytes, bytes));
    g_midi.open = 1;
    midi_read_cb(&list, NULL, NULL);
#elif defined(_WIN32)
    atomic_store(&g_open, 1);
    win_midi_cb(NULL, MIM_DATA, 0, 0x643c90, 0);
    win_midi_cb(NULL, MIM_DATA, 0, 0xf8, 0); // ignore clock
    win_midi_cb(NULL, MIM_DATA, 0, 0x003c90, 0);
    win_midi_cb(NULL, MIM_DATA, 1, 0x5b4ab1, 0);
#else
    // The Linux backend has no physical input. Exercise its two consumers
    // and timestamp merge with two out-of-order simulated sources.
    atomic_store(&g_open, 1);
    for (int i = 0; i < 2; i++) {
        rt_midi_ring *q = i == 0 ? g_ui_q : g_audio_q;
        q[1].msg[0] = 0x643c90; q[1].time_ns[0] = 100;
        q[1].msg[1] = 0x003c90; q[1].time_ns[1] = 200;
        q[0].msg[0] = 0x5b4ab1; q[0].time_ns[0] = 300;
        atomic_store(&q[1].head, 2);
        atomic_store(&q[0].head, 1);
    }
#endif
}

int main(void) {
    uint32_t audio[4], ui[4];
    uint64_t ta[4], tu[4];
    feed();
    assert(rt_midi_poll_audio(audio, 4, ta, 1) == 1);
    assert(rt_midi_poll_ui(ui, 4, tu, 4) == 3);
    assert(rt_midi_poll_audio(audio + 1, 3, ta + 1, 3) == 2);
    assert(ui[0] == 0x643c90 && ui[1] == 0x003c90 && ui[2] == 0x5b4ab1);
    assert(tu[0] && tu[0] <= tu[1] && tu[1] <= tu[2]);
    for (int i = 0; i < 3; i++) assert(audio[i] == ui[i] && ta[i] == tu[i]);
    assert(rt_midi_poll_audio(audio, 4, ta, 4) == 0);
    assert(rt_midi_poll_ui(ui, 4, tu, 4) == 0);
    // Source changes must not retain a previous name or truncate UTF-8 bytes.
    rt_midi_close();
    const uint8_t name[] = "Clavier M\xc3\xa9lodie";
    rt_midi_set_source(name, sizeof name - 1);
#if defined(__APPLE__)
    assert(strcmp(g_midi.filter_name, (const char *)name) == 0);
#elif defined(_WIN32)
    assert(strcmp(g_filter_name, (const char *)name) == 0);
#endif
    rt_midi_set_source(NULL, 0);
#ifdef __APPLE__
    assert(g_midi.filter_name[0] == 0);
#elif defined(_WIN32)
    assert(g_filter_name[0] == 0);
#endif
    assert(rt_midi_poll_ui(ui, 4, tu, 4) == 0);
    puts("ok   native MIDI messages delivered once to recording and audio in timestamp order");
}
