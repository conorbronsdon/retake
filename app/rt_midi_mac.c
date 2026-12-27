// Native CoreMIDI input for Retake on macOS.
// Two independent lock-free SPSC rings (audio thread + UI/recording thread), each storing
// packed 3-byte MIDI messages and CoreMIDI host timestamps converted to monotonic nanoseconds.
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RT_MIDI_RING 4096u
#define RT_MIDI_MASK (RT_MIDI_RING - 1u)
#define RT_MIDI_MAX_SOURCES 64

typedef struct {
    _Atomic uint32_t head;
    _Atomic uint32_t tail;
    uint32_t msg[RT_MIDI_RING];
    uint64_t time_ns[RT_MIDI_RING];
} rt_midi_ring;

typedef struct {
    MIDIClientRef client;
    MIDIPortRef port;
    MIDIEndpointRef connected[RT_MIDI_MAX_SOURCES];
    uint32_t connected_count;
    char filter_name[128];
    int open;
    int disabled;
    rt_midi_ring audio_q;
    rt_midi_ring ui_q;
} rt_midi_state;

static rt_midi_state g_midi = {0};
static pthread_mutex_t g_midi_lock = PTHREAD_MUTEX_INITIALIZER;

static uint64_t midi_host_to_ns(uint64_t t) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    if (!t) t = mach_absolute_time();
    return (uint64_t)((__uint128_t)t * tb.numer / tb.denom);
}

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

static int msg_data_bytes(uint8_t status) {
    switch (status & 0xF0u) {
        case 0x80u: case 0x90u: case 0xA0u: case 0xB0u: case 0xE0u: return 2;
        case 0xC0u: case 0xD0u: return 1;
        default: return 0;
    }
}

static void parse_bytes(const uint8_t *data, size_t len, uint64_t t_ns) {
    uint8_t running = 0;
    int in_sysex = 0;
    int sys_skip = 0; // remaining data bytes to ignore for 0xF1/0xF2/0xF3
    uint8_t msg_data[2] = {0, 0};
    int have = 0;
    int need = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i];
        // System Real-Time bytes (0xF8..0xFF) may interleave inside any message without
        // disturbing the message in progress or running status.
        if (b >= 0xF8u) continue;
        if (b == 0xF0u) {
            in_sysex = 1;
            running = 0;
            sys_skip = 0;
            have = 0;
            need = 0;
            continue;
        }
        if (b == 0xF7u) {
            in_sysex = 0;
            running = 0;
            sys_skip = 0;
            have = 0;
            need = 0;
            continue;
        }
        if (in_sysex) {
            if (!(b & 0x80u)) continue;
            // Unexpected non-RT status byte terminates SysEx and is processed below.
            in_sysex = 0;
        }
        if (b >= 0xF1u && b <= 0xF6u) {
            running = 0;
            have = 0;
            need = 0;
            if (b == 0xF1u || b == 0xF3u) sys_skip = 1;
            else if (b == 0xF2u) sys_skip = 2;
            else sys_skip = 0;
            continue;
        }
        if (b & 0x80u) {
            // New channel status byte: cancels any truncated message and updates running status.
            running = b;
            sys_skip = 0;
            have = 0;
            need = msg_data_bytes(running);
            continue;
        }
        // Data byte (0x00..0x7F).
        if (sys_skip > 0) {
            sys_skip--;
            continue;
        }
        if (!running || need == 0) continue;
        msg_data[have++] = b;
        if (have == need) {
            uint8_t d1 = msg_data[0];
            uint8_t d2 = (need == 2) ? msg_data[1] : 0;
            uint32_t packed = (uint32_t)running | ((uint32_t)d1 << 8) | ((uint32_t)d2 << 16);
            ring_push_one(&g_midi.audio_q, packed, t_ns);
            ring_push_one(&g_midi.ui_q, packed, t_ns);
            have = 0;
        }
    }
}

static void midi_read_cb(const MIDIPacketList *list, void *read_ref, void *src_ref) {
    (void)read_ref; (void)src_ref;
    const MIDIPacket *pkt = &list->packet[0];
    for (UInt32 i = 0; i < list->numPackets; i++) {
        if (pkt->length > 0) {
            uint64_t t_ns = midi_host_to_ns(pkt->timeStamp);
            parse_bytes(pkt->data, pkt->length, t_ns);
        }
        pkt = MIDIPacketNext(pkt);
    }
}

static uint64_t copy_source_name(MIDIEndpointRef src, uint8_t *out, size_t len) {
    if (!src || !out || !len) return 0;
    CFStringRef s = NULL;
    if (MIDIObjectGetStringProperty(src, kMIDIPropertyDisplayName, &s) != noErr || !s) {
        if (MIDIObjectGetStringProperty(src, kMIDIPropertyName, &s) != noErr || !s) return 0;
    }
    CFIndex used = 0;
    CFStringGetBytes(s, CFRangeMake(0, CFStringGetLength(s)), kCFStringEncodingUTF8, '?', false,
                     out, (CFIndex)len, &used);
    CFRelease(s);
    return (uint64_t)used;
}

static void disconnect_all_sources(void) {
    if (!g_midi.port) return;
    for (uint32_t i = 0; i < g_midi.connected_count; i++) {
        MIDIPortDisconnectSource(g_midi.port, g_midi.connected[i]);
    }
    g_midi.connected_count = 0;
}

static void disconnect_source_locked(MIDIEndpointRef ep) {
    if (!g_midi.port || !ep) return;
    uint32_t keep = 0;
    for (uint32_t j = 0; j < g_midi.connected_count; j++) {
        if (g_midi.connected[j] == ep) {
            MIDIPortDisconnectSource(g_midi.port, ep);
        } else {
            g_midi.connected[keep++] = g_midi.connected[j];
        }
    }
    g_midi.connected_count = keep;
}

static void connect_all_sources_locked(void) {
    if (!g_midi.port) return;
    ItemCount n = MIDIGetNumberOfSources();
    MIDIEndpointRef present[RT_MIDI_MAX_SOURCES];
    uint32_t present_count = 0;
    for (ItemCount i = 0; i < n && present_count < RT_MIDI_MAX_SOURCES; i++) {
        MIDIEndpointRef src = MIDIGetSource(i);
        if (!src) continue;
        if (g_midi.filter_name[0]) {
            uint8_t buf[128];
            uint64_t m = copy_source_name(src, buf, sizeof(buf) - 1);
            buf[m] = '\0';
            if (strcmp((const char *)buf, g_midi.filter_name) != 0) continue;
        }
        present[present_count++] = src;
    }
    // Prune disconnected / missing / filtered-out endpoints so slots never leak.
    uint32_t keep = 0;
    for (uint32_t j = 0; j < g_midi.connected_count; j++) {
        MIDIEndpointRef ep = g_midi.connected[j];
        int still_there = 0;
        for (uint32_t k = 0; k < present_count; k++) {
            if (present[k] == ep) { still_there = 1; break; }
        }
        if (still_there) {
            g_midi.connected[keep++] = ep;
        } else {
            MIDIPortDisconnectSource(g_midi.port, ep);
        }
    }
    g_midi.connected_count = keep;
    for (uint32_t k = 0; k < present_count; k++) {
        MIDIEndpointRef src = present[k];
        int already = 0;
        for (uint32_t j = 0; j < g_midi.connected_count; j++) {
            if (g_midi.connected[j] == src) { already = 1; break; }
        }
        if (!already && g_midi.connected_count < RT_MIDI_MAX_SOURCES) {
            if (MIDIPortConnectSource(g_midi.port, src, NULL) == noErr) {
                g_midi.connected[g_midi.connected_count++] = src;
            }
        }
    }
}

void rt_midi_set_source(const uint8_t *name, size_t len) {
    pthread_mutex_lock(&g_midi_lock);
    size_t copy = len < sizeof(g_midi.filter_name) - 1 ? len : sizeof(g_midi.filter_name) - 1;
    if (name && copy > 0) memcpy(g_midi.filter_name, name, copy);
    g_midi.filter_name[copy] = '\0';
    if (g_midi.open && !g_midi.disabled) {
        disconnect_all_sources();
        connect_all_sources_locked();
    }
    pthread_mutex_unlock(&g_midi_lock);
}

static void midi_notify_cb(const MIDINotification *msg, void *ref) {
    (void)ref;
    if (msg->messageID != kMIDIMsgSetupChanged &&
        msg->messageID != kMIDIMsgObjectAdded &&
        msg->messageID != kMIDIMsgObjectRemoved) {
        return;
    }
    pthread_mutex_lock(&g_midi_lock);
    if (g_midi.open && !g_midi.disabled) {
        if (msg->messageID == kMIDIMsgObjectRemoved &&
            msg->messageSize >= sizeof(MIDIObjectAddRemoveNotification)) {
            const MIDIObjectAddRemoveNotification *ar = (const MIDIObjectAddRemoveNotification *)msg;
            if (ar->childType == kMIDIObjectType_Source) {
                disconnect_source_locked((MIDIEndpointRef)ar->child);
            }
        }
        connect_all_sources_locked();
    }
    pthread_mutex_unlock(&g_midi_lock);
}

int32_t rt_midi_open(void) {
    pthread_mutex_lock(&g_midi_lock);
    if (g_midi.open) { pthread_mutex_unlock(&g_midi_lock); return 0; }
    midi_host_to_ns(0); // initialize mach timebase before callback runs
    const char *env = getenv("RETAKE_MIDI");
    if (env && strcmp(env, "null") == 0) {
        g_midi.disabled = 1;
        g_midi.open = 1;
        pthread_mutex_unlock(&g_midi_lock);
        return 0;
    }
    atomic_store(&g_midi.audio_q.head, 0);
    atomic_store(&g_midi.audio_q.tail, 0);
    atomic_store(&g_midi.ui_q.head, 0);
    atomic_store(&g_midi.ui_q.tail, 0);
    g_midi.connected_count = 0;
    OSStatus e = MIDIClientCreate(CFSTR("Retake"), midi_notify_cb, NULL, &g_midi.client);
    if (e != noErr) { pthread_mutex_unlock(&g_midi_lock); return (int32_t)e; }
    e = MIDIInputPortCreate(g_midi.client, CFSTR("Retake In"), midi_read_cb, NULL, &g_midi.port);
    if (e != noErr) {
        MIDIClientDispose(g_midi.client);
        g_midi.client = 0;
        pthread_mutex_unlock(&g_midi_lock);
        return (int32_t)e;
    }
    g_midi.open = 1;
    connect_all_sources_locked();
    pthread_mutex_unlock(&g_midi_lock);
    return 0;
}

void rt_midi_close(void) {
    pthread_mutex_lock(&g_midi_lock);
    if (!g_midi.open) { pthread_mutex_unlock(&g_midi_lock); return; }
    MIDIPortRef port = g_midi.port;
    MIDIClientRef client = g_midi.client;
    int disabled = g_midi.disabled;
    if (!disabled) disconnect_all_sources();
    g_midi.port = 0;
    g_midi.client = 0;
    g_midi.open = 0;
    g_midi.disabled = 0;
    pthread_mutex_unlock(&g_midi_lock);
    // Dispose outside g_midi_lock so any in-flight CoreMIDI notification callback cannot deadlock.
    if (!disabled) {
        if (port) MIDIPortDispose(port);
        if (client) MIDIClientDispose(client);
    }
}

uint64_t rt_midi_sources(void) {
    pthread_mutex_lock(&g_midi_lock);
    if (!g_midi.open || g_midi.disabled) { pthread_mutex_unlock(&g_midi_lock); return 0; }
    connect_all_sources_locked();
    uint64_t count = (uint64_t)MIDIGetNumberOfSources();
    pthread_mutex_unlock(&g_midi_lock);
    return count;
}

uint64_t rt_midi_source_name(uint64_t index, uint8_t *out, size_t len) {
    if (!g_midi.open || g_midi.disabled || !out || !len) return 0;
    ItemCount n = MIDIGetNumberOfSources();
    if (index >= (uint64_t)n) return 0;
    return copy_source_name(MIDIGetSource((ItemCount)index), out, len);
}

uint64_t rt_midi_poll_audio(uint32_t *msgs, size_t cap, uint64_t *times, size_t tcap) {
    if (!g_midi.open || g_midi.disabled || !msgs || !cap) return 0;
    size_t lim = (times && tcap < cap) ? tcap : cap;
    return ring_poll_one(&g_midi.audio_q, msgs, times, lim);
}

uint64_t rt_midi_poll_ui(uint32_t *msgs, size_t cap, uint64_t *times, size_t tcap) {
    if (!g_midi.open || g_midi.disabled || !msgs || !cap) return 0;
    size_t lim = (times && tcap < cap) ? tcap : cap;
    return ring_poll_one(&g_midi.ui_q, msgs, times, lim);
}

uint64_t rt_midi_poll(uint32_t *out, size_t cap) {
    return rt_midi_poll_ui(out, cap, NULL, 0);
}
