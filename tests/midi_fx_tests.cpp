// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The MIDI FX examples (examples/midi-fx) as a host runs them, through their CLAP and VST2 entry points: what they say
// they are, each event at its frame and in time order, an end for every note, the transport's start, stop and jumps,
// blocks of 1 to 128 frames, and of up to 4096 for Drum Euclid. Prints "midi fx ok". Usage: midi_fx_tests BUILD_DIR
#include <clap/clap.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {
int failures = 0;
std::string where; // the plug-in and format being tried
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s: CHECK(%s)\n", __FILE__, __LINE__, where.c_str(), #x); ++failures; } } while (0)

// A MIDI message at a frame: what goes in and, with the frame counted from the run's start, what came out.
struct Message {
    int64_t at; int status, data1, data2;
    int32_t id = -1; // a CLAP note's
    bool operator==(const Message& o) const { return at == o.at && status == o.status && data1 == o.data1 && data2 == o.data2; }
};
using Messages = std::vector<Message>;
struct Transport { bool playing = false; double beats = 0, tempo = 120, loop_from = 0, loop_to = 0; }; // the loop's range: equal, none

struct Plugin {
    virtual ~Plugin() = default;
    // A block; what came out, its frames from the block's start. `later`: the transport again, at that frame (CLAP).
    Messages block(unsigned frames, const Messages& in, const Transport& transport, int later_at = -1, Transport later = {}) { return process(frames, in, transport, later_at, later); }
    virtual Messages process(unsigned frames, const Messages& in, const Transport& transport, int later_at, Transport later) = 0;
    virtual void set(int index, float value) = 0; // 0..1
    virtual std::string text(int index, float value) = 0; // what it calls that value, 0..1
    virtual void set_raw(int index, float value) = 0;         // as it is, finite or not
    virtual double get(int index) = 0;                        // in the format's own range
    virtual void reset() = 0;                     // CLAP: reset(); VST2: off and on
    bool clap = false;
    double rate = 48000;
};

struct Clap final : Plugin {
    const clap_plugin_entry* entry = nullptr;
    const clap_plugin_descriptor* descriptor = nullptr;
    const clap_plugin* plugin = nullptr;
    const clap_plugin_params* params = nullptr;
    clap_host host {};
    std::vector<clap_event_param_value> values;
    Messages sent;
    uint32_t frames = 0;
    int refuse = 0; // this many events are not taken
    bool raw = false;                   // notes go in as raw MIDI
    std::vector<clap_event_note> queued; // for the end of the next block: what a Message cannot say
    void end(uint32_t at, uint16_t type, int16_t key, int16_t channel, int32_t id) {
        clap_event_note n {};
        n.header = {sizeof(n), at, CLAP_CORE_EVENT_SPACE_ID, type, 0};
        n.note_id = id; n.port_index = key < 0 ? int16_t(-1) : int16_t(0); n.channel = channel; n.key = key;
        queued.push_back(n);
    }
    Clap(void* library, double r) {
        clap = true; rate = r;
        entry = static_cast<const clap_plugin_entry*>(dlsym(library, "clap_entry"));
        entry->init("");
        auto* factory = static_cast<const clap_plugin_factory*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
        CHECK(factory->get_plugin_count(factory) == 1);
        descriptor = factory->get_plugin_descriptor(factory, 0);
        host.clap_version = CLAP_VERSION_INIT;
        host.name = "test"; host.vendor = host.url = host.version = "";
        host.get_extension = [](const clap_host*, const char*) -> const void* { return nullptr; }; // no screens here
        host.request_restart = host.request_process = host.request_callback = [](const clap_host*) {};
        plugin = factory->create_plugin(factory, &host, descriptor->id);
        CHECK(plugin && plugin->init(plugin));
        params = static_cast<const clap_plugin_params*>(plugin->get_extension(plugin, CLAP_EXT_PARAMS));
        CHECK(plugin->activate(plugin, rate, 1, 4096) && plugin->start_processing(plugin));
    }
    ~Clap() override { plugin->stop_processing(plugin); plugin->deactivate(plugin); plugin->destroy(plugin); entry->deinit(); }
    void set(int index, float value) override {
        clap_param_info info {};
        CHECK(params->get_info(plugin, uint32_t(index), &info));
        clap_event_param_value v {};
        v.header = {sizeof(v), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        v.param_id = info.id; v.note_id = -1; v.port_index = v.channel = v.key = -1;
        v.value = info.min_value + double(value) * (info.max_value - info.min_value);
        values.push_back(v);
    }
    void set_raw(int index, float value) override { set(index, 0); values.back().value = value; }
    double get(int index) override { double v = -1; CHECK(params->get_value(plugin, uint32_t(index), &v)); return v; }
    std::string text(int index, float value) override {
        clap_param_info info {};
        char out[64] {};
        CHECK(params->get_info(plugin, uint32_t(index), &info));
        CHECK(params->value_to_text(plugin, info.id, info.min_value + double(value) * (info.max_value - info.min_value), out, sizeof(out)));
        return out;
    }
    void reset() override { plugin->reset(plugin); }
    static clap_event_transport transport_of(const Transport& t, uint32_t at) {
        clap_event_transport e {};
        e.header = {sizeof(e), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0};
        e.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | (t.playing ? uint32_t(CLAP_TRANSPORT_IS_PLAYING) : 0u);
        e.song_pos_beats = clap_beattime(std::llround(t.beats * double(CLAP_BEATTIME_FACTOR)));
        e.tempo = t.tempo;
        e.loop_start_beats = clap_beattime(std::llround(t.loop_from * double(CLAP_BEATTIME_FACTOR)));
        e.loop_end_beats = clap_beattime(std::llround(t.loop_to * double(CLAP_BEATTIME_FACTOR)));
        if (t.loop_to > t.loop_from) e.flags |= CLAP_TRANSPORT_IS_LOOP_ACTIVE;
        return e;
    }
    Messages process(unsigned count, const Messages& in, const Transport& t, int later_at, Transport later) override {
        union Any { clap_event_header header; clap_event_note note; clap_event_midi midi; clap_event_param_value value; clap_event_transport transport; };
        std::vector<Any> events;
        for (const auto& v : values) { Any a; a.value = v; events.push_back(a); }
        values.clear();
        bool told = later_at < 0;
        auto tell = [&] { Any a; a.transport = transport_of(later, uint32_t(later_at)); events.push_back(a); told = true; };
        for (const auto& m : in) {
            if (!told && m.at >= later_at) tell();
            const int kind = m.status & 0xf0;
            Any a {};
            if (!raw && (kind == 0x80 || kind == 0x90)) {
                a.note = {};
                a.note.header = {sizeof(a.note), uint32_t(m.at), CLAP_CORE_EVENT_SPACE_ID, uint16_t(kind == 0x90 ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF), 0};
                a.note.note_id = m.id; a.note.channel = int16_t(m.status & 15); a.note.key = int16_t(m.data1); a.note.velocity = m.data2 / 127.0;
            } else {
                a.midi = {};
                a.midi.header = {sizeof(a.midi), uint32_t(m.at), CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0};
                a.midi.data[0] = uint8_t(m.status); a.midi.data[1] = uint8_t(m.data1); a.midi.data[2] = uint8_t(m.data2);
            }
            events.push_back(a);
        }
        if (!told) tell();
        for (const auto& n : queued) { Any a {}; a.note = n; events.push_back(a); }
        queued.clear();
        clap_input_events list {&events, [](const clap_input_events* l) { return uint32_t(static_cast<std::vector<Any>*>(l->ctx)->size()); },
                                [](const clap_input_events* l, uint32_t n) -> const clap_event_header* { return &(*static_cast<std::vector<Any>*>(l->ctx))[n].header; }};
        clap_output_events out {this, [](const clap_output_events* l, const clap_event_header* e) {
            auto& self = *static_cast<Clap*>(l->ctx);
            if (self.refuse > 0) { --self.refuse; return false; }
            CHECK(e->space_id == CLAP_CORE_EVENT_SPACE_ID && e->time < self.frames);
            if (e->type == CLAP_EVENT_NOTE_ON || e->type == CLAP_EVENT_NOTE_OFF || e->type == CLAP_EVENT_NOTE_CHOKE) { // a choke is an end
                const auto& n = *reinterpret_cast<const clap_event_note*>(e);
                const bool on = e->type == CLAP_EVENT_NOTE_ON;
                CHECK(e->size == sizeof(n) && (!on || (n.port_index == 0 && n.channel >= 0 && n.key >= 0)));
                self.sent.push_back({int64_t(e->time), (on ? 0x90 : 0x80) | std::max<int>(n.channel, 0), n.key, on ? int(std::lround(n.velocity * 127)) : 0, n.note_id});
            } else {
                CHECK(e->type == CLAP_EVENT_MIDI);
                const auto& m = *reinterpret_cast<const clap_event_midi*>(e);
                self.sent.push_back({int64_t(e->time), m.data[0], m.data[1], m.data[2]});
            }
            return true;
        }};
        auto now = transport_of(t, 0);
        clap_process p {};
        p.steady_time = -1; p.frames_count = frames = count; p.transport = &now; p.in_events = &list; p.out_events = &out;
        sent.clear();
        CHECK(plugin->process(plugin, &p) != CLAP_PROCESS_ERROR);
        return sent;
    }
};

// The VST 2.4 binary interface's few parts used here.
struct AEffect;
using Vst2Host = intptr_t (*)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
struct AEffect {
    int32_t magic;
    intptr_t (*dispatcher)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
    void (*process)(AEffect*, float**, float**, int32_t);
    void (*setParameter)(AEffect*, int32_t, float);
    float (*getParameter)(AEffect*, int32_t);
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t resvd1, resvd2;
    int32_t initialDelay, realQualities, offQualities;
    float ioRatio;
    void* object;
    void* user;
    int32_t uniqueID, version;
    void (*processReplacing)(AEffect*, float**, float**, int32_t);
    void (*processDoubleReplacing)(AEffect*, double**, double**, int32_t);
    char future[56];
};
struct MidiEvent { int32_t type, size, delta, flags, length, offset; unsigned char data[4]; char detune, off_velocity, r1, r2; };
struct EventList { int32_t count; intptr_t reserved; MidiEvent* events[2]; };
struct TimeInfo { double samples, rate, nanos, ppq, tempo, bar, loop_start, loop_end; int32_t num, denom, smpte, smpte_rate, clock, flags; };

struct Vst2 final : Plugin {
    AEffect* effect = nullptr;
    TimeInfo time {};
    Messages sent;
    int32_t frames = 0;
    bool in_block = false;
    static inline Vst2* self = nullptr;
    static intptr_t host(AEffect*, int32_t op, int32_t, intptr_t, void* ptr, float) {
        if (op == 1) return 2400;            // audioMasterVersion
        if (op == 7) return intptr_t(&self->time); // audioMasterGetTime
        if (op != 8) return 0;               // audioMasterProcessEvents
        CHECK(self->in_block);
        const auto& list = *static_cast<const EventList*>(ptr);
        for (int32_t n = 0; n < list.count; ++n) {
            const auto& e = *const_cast<MidiEvent* const*>(list.events)[n];
            CHECK(e.type == 1 && e.size == 32 && e.delta >= 0 && e.delta < self->frames);
            self->sent.push_back({e.delta, e.data[0], e.data[1], (e.data[0] & 0xf0) == 0x80 ? 0 : e.data[2]});
        }
        return 1;
    }
    Vst2(void* library, double r) {
        rate = r;
        self = this;
        effect = reinterpret_cast<AEffect* (*)(Vst2Host)>(dlsym(library, "VSTPluginMain"))(&host);
        call(0);
        call(10, 0, 0, nullptr, float(rate));
        call(11, 0, 4096);
        call(12, 0, 1);
        call(71);
    }
    ~Vst2() override { call(72); call(12, 0, 0); call(1); }
    intptr_t call(int32_t op, int32_t index = 0, intptr_t value = 0, void* ptr = nullptr, float opt = 0) { return effect->dispatcher(effect, op, index, value, ptr, opt); }
    void set(int index, float value) override { effect->setParameter(effect, index, value); }
    void set_raw(int index, float value) override { set(index, value); }
    double get(int index) override { return effect->getParameter(effect, index); }
    std::string text(int index, float value) override {
        char out[64] {};
        set(index, value);
        call(7, index, 0, out);
        CHECK(std::strlen(out) < 8); // what a host has room for
        return out;
    }
    void reset() override { call(72); call(12, 0, 0); call(12, 0, 1); call(71); }
    Messages process(unsigned count, const Messages& in, const Transport& t, int, Transport) override {
        self = this;
        frames = int32_t(count);
        std::vector<MidiEvent> events;
        for (const auto& m : in) events.push_back({1, sizeof(MidiEvent), int32_t(m.at), 0, 0, 0, {uint8_t(m.status), uint8_t(m.data1), uint8_t(m.data2), 0}, 0, 0, 0, 0});
        std::vector<intptr_t> list(2 + events.size() + 1);
        *reinterpret_cast<int32_t*>(list.data()) = int32_t(events.size());
        for (size_t n = 0; n < events.size(); ++n) list[2 + n] = intptr_t(&events[n]);
        sent.clear();
        in_block = true;
        if (!events.empty()) call(25, 0, 0, list.data());
        time.ppq = t.beats; time.tempo = t.tempo; time.rate = rate;
        time.loop_start = t.loop_from; time.loop_end = t.loop_to;
        time.flags = (1 << 9) | (1 << 10) | (t.playing ? 2 : 0) | (t.loop_to > t.loop_from ? (1 << 2) | (1 << 12) : 0); // the place and the tempo hold; it plays; it loops, in a range that holds
        effect->processReplacing(effect, nullptr, nullptr, frames); // no audio ports
        in_block = false;
        return sent;
    }
};

// Time order, each on on a free key, each off for a note that plays. With `all_over`, none is left.
void balanced(const Messages& out, bool all_over) {
    int playing[16][128] {}, left = 0;
    bool order = true, clean = true;
    int64_t last = 0;
    for (const auto& m : out) {
        order = order && m.at >= last;
        last = m.at;
        int& key = playing[m.status & 15][m.data1];
        if ((m.status & 0xf0) == 0x90) { clean = clean && !key; key = 1; ++left; }
        if ((m.status & 0xf0) == 0x80) { clean = clean && key; key = 0; --left; }
    }
    CHECK(order);
    CHECK(clean);
    if (all_over) CHECK(left == 0);
}

Messages notes_of(const Messages& all, int key) {
    Messages out;
    for (const auto& m : all) if (((m.status & 0xf0) == 0x90 || (m.status & 0xf0) == 0x80) && m.data1 == key) out.push_back(m);
    return out;
}

// `frames` of it in blocks of `size`, the transport as `at` gives it for a frame; out with frames from the start.
Messages run(Plugin& p, int64_t frames, unsigned size, const Messages& in, const std::function<Transport(int64_t)>& at) {
    Messages out;
    size_t next = 0;
    for (int64_t start = 0; start < frames; start += size) {
        const unsigned count = unsigned(std::min<int64_t>(size, frames - start));
        Messages now;
        for (; next < in.size() && in[next].at < start + count; ++next) { now.push_back(in[next]); now.back().at -= start; }
        for (auto m : p.block(count, now, at(start))) { m.at += start; out.push_back(m); }
    }
    return out;
}
Transport stopped(int64_t) { return {}; }
std::function<Transport(int64_t)> plays(const Plugin& p, double tempo, double from = 0) {
    const double rate = p.rate;
    return [=](int64_t frame) { return Transport {true, from + double(frame) * tempo / 60 / rate, tempo}; };
}

using Open = std::function<std::unique_ptr<Plugin>(double rate)>;
const unsigned sizes[] {1, 2, 3, 7, 16, 32, 64, 100, 127, 128};

void octaver(const Open& open) {
    auto p = open(48000);
    // The note goes on as it is, the second one an octave up at the same frame, softer. Both end at the note's end.
    auto out = p->block(128, {{10, 0x90, 60, 100}, {50, 0x80, 60, 0}}, {});
    CHECK((out.size() == 4 && out[0] == Message {10, 0x90, 60, 100} && out[1].at == 10 && out[1].data1 == 72 && out[1].data2 > 0 && out[1].data2 < 100));
    CHECK((notes_of(out, 60).back() == Message {50, 0x80, 60, 0} && notes_of(out, 72).back() == Message {50, 0x80, 72, 0}));
    balanced(out, true);
    // Turned down while a note is held: the key that was started ends, not the one it would start now.
    out = p->block(64, {{0, 0x90, 60, 100}}, {});
    p->set(0, 0.0f);
    auto more = p->block(64, {{5, 0x80, 60, 0}, {9, 0x90, 60, 100}, {20, 0x80, 60, 0}}, {});
    CHECK((notes_of(more, 72) == Messages {{5, 0x80, 72, 0}}));
    CHECK(notes_of(more, 48).size() == 2);
    for (auto m : more) { m.at += 64; out.push_back(m); }
    balanced(out, true);
    p->set(0, 1.0f);
    // No key there: the note alone.
    CHECK((p->block(64, {{0, 0x90, 120, 100}, {9, 0x80, 120, 0}}, {}) == Messages {{0, 0x90, 120, 100}, {9, 0x80, 120, 0}}));
    // Its second note on a key that is played too: the played one has the key, and keeps it.
    out = p->block(128, {{0, 0x90, 60, 100}, {10, 0x90, 72, 90}, {20, 0x80, 60, 0}, {30, 0x80, 72, 0}}, {});
    balanced(out, true);
    CHECK((notes_of(out, 72).back() == Message {30, 0x80, 72, 0} && notes_of(out, 72).size() == 4));
    out = p->block(128, {{0, 0x90, 72, 100}, {10, 0x90, 60, 90}, {20, 0x80, 60, 0}, {30, 0x80, 72, 0}}, {});
    balanced(out, true);
    CHECK(notes_of(out, 72).size() == 2);
    // Two channels are two notes.
    out = p->block(128, {{0, 0x90, 60, 100}, {0, 0x91, 60, 100}, {20, 0x80, 60, 0}, {30, 0x81, 60, 0}}, {});
    CHECK(out.size() == 8);
    balanced(out, true);
    // What it has no use for goes on as it came, in its place.
    out = p->block(128, {{3, 0xb0, 1, 64}, {4, 0x90, 60, 100}, {5, 0xa0, 60, 33}, {6, 0xe0, 1, 2}, {7, 0x80, 60, 0}}, {});
    CHECK((out.size() == 7 && out[0] == Message {3, 0xb0, 1, 64} && out[3] == Message {5, 0xa0, 60, 33} && out[4] == Message {6, 0xe0, 1, 2}));
    // More than a host sends in a block: nothing hangs.
    Messages many;
    for (int n = 0; n < 1400; ++n) many.push_back({n / 12, n % 2 ? 0x80 : 0x90, 30 + n / 2 % 40, n % 2 ? 0 : 100});
    out = p->block(128, many, {});
    CHECK(out.size() == 2800);
    balanced(out, true);
    if (p->clap) { // note ids: two notes on one key, each ended by its own
        out = p->block(128, {{0, 0x90, 60, 100, 1}, {10, 0x90, 64, 100, 2}, {20, 0x80, 64, 0, 2}, {30, 0x80, 60, 0, 1}}, {});
        balanced(out, true);
        CHECK(out[0].id == 1 && out.back().at == 30);
    }
}

void pulse(const Open& open) {
    for (const double rate : {44100.0, 48000.0})
        for (const double tempo : {120.0, 97.0, 250.0})
            for (const unsigned size : sizes) {
                auto p = open(rate);
                // Two seconds from the top: a note on the first frame at or after each 1/8, and an end before the next.
                const auto out = run(*p, int64_t(rate * 2), size, {}, plays(*p, tempo));
                balanced(out, false);
                const double eighth = rate * 30 / tempo;
                size_t step = 0;
                bool right = true;
                for (const auto& m : out) if ((m.status & 0xf0) == 0x90) { right = right && m.at == int64_t(std::ceil(double(step) * eighth - 0.01)); ++step; }
                CHECK(right);
                CHECK(step == size_t(std::ceil(rate * 2 / eighth - 0.0001)));
            }
    auto p = open(48000); // 120 BPM: an eighth is 12000 frames
    CHECK(run(*p, 48000, 128, {}, stopped).empty()); // the transport stopped: nothing of its own, and notes in go on
    CHECK((p->block(64, {{7, 0x90, 50, 80}, {9, 0x80, 50, 0}}, {}) == Messages {{7, 0x90, 50, 80}, {9, 0x80, 50, 0}}));
    // Started between two steps: from the next one.
    auto out = run(*p, 12000, 128, {}, plays(*p, 120, 0.1));
    CHECK((out.size() >= 1 && out[0].at == 9600 && out[0].status == 0x90));
    // Stopped on that note: it ends at once, none starts.
    auto after = run(*p, 48000, 128, {}, stopped);
    const int own = out[0].data1;
    if (out.size() == 1) CHECK((after == Messages {{0, 0x80, own, 0}}));
    else CHECK(after.empty());
    // The place jumps under a note: it lasts as long as it would have, or to the next start, on an 1/8 of the new place.
    for (const float gate : {1.0f, 0.0f}) {
        p->set(1, gate); // the whole step, or a tenth
        out = run(*p, 12000 * 2 + 1000, 100, {}, plays(*p, 120));
        CHECK(out.back().at == 24000 && out.back().status == 0x90);
        auto jumped = run(*p, 12000, 100, {}, plays(*p, 120, 8.25)); // half a step before 8.5
        CHECK((jumped.size() >= 2 && jumped[0] == Message {gate > 0 ? 6000 : 200, 0x80, own, 0} && jumped[1].at == 6000 && jumped[1].status == 0x90));
        p->reset();
        run(*p, 100, 100, {}, stopped);
    }
    // A loop of one beat that comes round inside a block: no step twice or left out, and its notes not cut short.
    p->set(1, 1.0f);
    out.clear();
    for (int64_t at = 0; at < 24000 * 4; at += 100) {
        const double beats = double(at + 50) / 24000;
        for (auto m : p->block(100, {}, {true, beats - std::floor(beats), 120})) { m.at += at; out.push_back(m); }
    }
    balanced(out, false);
    int64_t last = -50;
    unsigned ons = 0, good = 0;
    for (const auto& m : out) if ((m.status & 0xf0) == 0x90) { good += m.at == last + 12000; last = m.at; ++ons; }
    CHECK(ons == 8 && good == 8 && out.size() == 15); // the first one is at the top that was passed before the run
    // Shorter loops, and one that is no whole number of steps: the step at the top comes round each time, once.
    struct { double beats; int starts; } const loops[] {{0.125, 63}, {0.25, 31}, {0.5, 16}, {0.75, 21}};
    for (const auto& loop : loops)
        for (const unsigned size : {1u, 100u, 128u}) {
            p->reset();
            run(*p, 100, 100, {}, stopped);
            out.clear();
            int starts = 0;
            for (int64_t at = 0; at < 24000 * 8; at += size) {
                for (auto m : p->block(size, {}, {true, std::fmod(double(at + 50) / 24000, loop.beats), 120})) { m.at += at; out.push_back(m); starts += (m.status & 0xf0) == 0x90; }
            }
            balanced(out, false);
            if (size == 1 && loop.beats != 0.5) CHECK(starts == loop.starts + (loop.beats != 0.75)); // the last top is heard of too
            else CHECK(starts == loop.starts);
        }
    // Moved to just before a step with the note turned meanwhile: the one that sounds ends before the next starts.
    p->reset();
    run(*p, 100, 100, {}, stopped);
    run(*p, 25000, 100, {}, plays(*p, 120));
    p->set(0, 40 / 127.0f);
    out = run(*p, 2400, 100, {}, plays(*p, 120, 8.45));
    CHECK((out.size() == 2 && out[0] == Message {1200, 0x80, own, 0} && out[1].at == 1200 && out[1].status == 0x90 && out[1].data1 == 40));
    p->set(0, float(own) / 127.0f);
    p->reset();
    run(*p, 100, 100, {}, stopped);
    // The tempo changed under a note: no note twice, none left.
    double beats = 0;
    out.clear();
    int steps = 0;
    for (int64_t at = 0; at < 96000; at += 128) {
        const double tempo = at / 8000 % 2 ? 240 : 60;
        for (auto m : p->block(128, {}, {true, beats, tempo})) { m.at += at; out.push_back(m); steps += (m.status & 0xf0) == 0x90; }
        beats += 128 * tempo / 60 / 48000;
    }
    balanced(out, false);
    CHECK(steps == int(std::ceil(beats * 2)));
    p->reset();
    run(*p, 100, 100, {}, stopped);
    // Its own key played by hand: the hand has it, and the end of that note is the hand's.
    out = run(*p, 48000, 128, {{500, 0x90, own, 70}, {30000, 0x80, own, 0}}, plays(*p, 120));
    balanced(out, false);
    CHECK((notes_of(out, own)[1] == Message {500, 0x80, own, 0} && notes_of(out, own)[2] == Message {500, 0x90, own, 70} && notes_of(out, own)[3] == Message {30000, 0x80, own, 0}));
    if (p->clap) { // the transport inside a block
        p->reset();
        run(*p, 100, 100, {}, stopped);
        out = p->block(128, {}, {}, 40, {true, 4, 120});
        CHECK(out.size() == 1 && out[0].at == 40);
        out = p->block(128, {{70, 0x90, 20, 1}, {70, 0x80, 20, 0}}, {true, 4 + 88.0 / 24000, 120}, 40, {});
        CHECK((out.size() == 3 && out[0] == Message {40, 0x80, own, 0}));
    }
}

// Drum Euclid's lane `n` (0 to 2): what it plays and with which pad's key.
void lane(Plugin& p, int n, int steps, int hits, int turn, int pad = 36, int velocity = 100, int chance = 100) {
    const float values[6] {(steps - 1) / 15.0f, hits / 16.0f, turn / 15.0f, (pad - 36) / 91.0f, (velocity - 1) / 126.0f, chance / 100.0f};
    for (int v = 0; v < 6; ++v) p.set(n * 6 + v, values[v]);
}
Messages starts_of(const Messages& all, int key) {
    Messages out = notes_of(all, key);
    out.erase(std::remove_if(out.begin(), out.end(), [](const Message& m) { return (m.status & 0xf0) != 0x90; }), out.end());
    return out;
}

void drum_euclid(const Open& open) {
    constexpr int64_t step = 6000, bar = 16 * step; // frames of a 1/16 at 120 BPM and 48000
    using Steps = std::vector<int>;
    // The steps of a bar that a lane plays.
    auto plays_on = [&](int steps, int hits, int turn) {
        auto p = open(48000);
        lane(*p, 0, steps, hits, turn);
        lane(*p, 1, 16, 0, 0);
        lane(*p, 2, 16, 0, 0);
        const auto out = run(*p, bar, 128, {}, plays(*p, 120));
        Steps on;
        for (const auto& m : starts_of(out, 36)) { CHECK(m.at % step == 0); on.push_back(int(m.at / step)); }
        CHECK(out.size() == on.size() * 2); // no other lane's
        return on;
    };
    CHECK((plays_on(16, 4, 0) == Steps {0, 4, 8, 12} && plays_on(16, 4, 4) == Steps {0, 4, 8, 12} && plays_on(16, 4, 1) == Steps {3, 7, 11, 15}));
    CHECK((plays_on(8, 3, 0) == Steps {0, 3, 6, 8, 11, 14})); // 3 in 8, twice
    CHECK((plays_on(5, 2, 0) == Steps {0, 3, 5, 8, 10, 13, 15})); // a lane of its own length
    CHECK(plays_on(16, 0, 0).empty() && plays_on(1, 0, 0).empty());
    CHECK(plays_on(8, 16, 0).size() == 16 && plays_on(8, 8, 3).size() == 16 && plays_on(1, 1, 15).size() == 16);

    // As it opens, a bar: A01 on the beats, A02 on the second and fourth, A03 on each 1/8. Half a step each, and the
    // same in blocks of any size.
    Messages expected;
    for (int n = 0; n < 16; ++n) {
        const bool on[3] {n % 4 == 0, n % 8 == 4, n % 2 == 0};
        for (int k = 0; k < 3; ++k) if (on[k]) expected.push_back({n * step, 0x90, 36 + k, 100});
        for (int k = 0; k < 3; ++k) if (on[k]) expected.push_back({n * step + step / 2, 0x80, 36 + k, 0});
    }
    for (const unsigned size : {1u, 7u, 64u, 1000u, 4096u}) {
        auto p = open(48000);
        CHECK(run(*p, bar, size, {}, plays(*p, 120)) == expected);
        CHECK(run(*p, bar, size, {}, stopped).empty());
    }
    // A pad's values say its name.
    auto p = open(48000);
    CHECK(p->text(3, 0) == "A01" && p->text(3, 15 / 91.0f) == "A16" && p->text(3, 16 / 91.0f) == "B01" && p->text(3, 1) == "F12" && p->text(9, 1 / 91.0f) == "A02");
    CHECK(p->text(0, 1) == "16" && p->text(4, 1) == "127" && p->text(5, 1) == "100 %");

    // CHANCE: some of the steps, the same ones each time from the top and in any block, others in the next lane.
    Messages first;
    for (const unsigned size : {64u, 64u, 4096u}) {
        p = open(48000);
        lane(*p, 0, 16, 16, 0, 36, 100, 50);
        lane(*p, 1, 16, 16, 0, 37, 100, 50);
        lane(*p, 2, 16, 16, 0, 38, 100, 0);
        for (int pass = 0; pass < 2; ++pass) {
            const auto out = run(*p, 4 * bar, size, {}, plays(*p, 120));
            balanced(out, true);
            if (first.empty()) first = out;
            CHECK(out == first);
            run(*p, 100, 100, {}, stopped);
        }
    }
    Steps chosen[2];
    for (int k = 0; k < 2; ++k) for (const auto& m : starts_of(first, 36 + k)) chosen[k].push_back(int(m.at / step));
    CHECK(chosen[0].size() > 20 && chosen[0].size() < 44 && chosen[1].size() > 20 && chosen[1].size() < 44 && chosen[0] != chosen[1]);
    CHECK(starts_of(first, 38).empty());

    // A loop of one bar that comes round inside a block: each step once, none cut short. Then a stop inside a note.
    for (const unsigned size : {100u, 128u, 4096u}) {
        p = open(48000);
        Messages out;
        int64_t at = 0;
        for (; at < 4 * bar + 500; at += size)
            for (auto m : p->block(size, {}, {true, std::fmod(double(at + 50) / 24000, 4), 120})) { m.at += at; out.push_back(m); }
        const auto beats = starts_of(out, 36);
        CHECK(beats.size() == 16);
        for (size_t n = 0; n < beats.size(); ++n) CHECK(beats[n].at == int64_t(n + 1) * 4 * step - 50);
        for (auto m : p->block(100, {}, {})) { CHECK(m.at == 0); m.at += at; out.push_back(m); }
        balanced(out, true);
        CHECK(p->block(100, {}, {}).empty());
    }

    // The end of a loop inside a block, with a lane that does not fit the loop. A host that sends the loop's range: the
    // step on its end is the top's, so each pass is the same. One that sends none: it is played as the one after the loop
    // (the 17th), and is out before the host says that it was the top.
    for (const bool range : {true, false})
        for (const unsigned size : {1u, 112u, 128u, 700u, 4096u})
            for (const int from : {0, 1}) // the loop: the first bar, or the second, where step 16 of the song is step 1 of the ring
                for (const int chance : {100, 50}) {
                    p = open(48000);
                    lane(*p, 0, 5, chance == 100 ? 2 : 5, 0, 36, 100, chance);
                    lane(*p, 1, 16, 0, 0);
                    lane(*p, 2, 16, 0, 0);
                    Messages out;
                    int64_t at = 0;
                    for (; at < (from + 4) * bar - 4096; at += size) {
                        const double gone = double(at) / 24000, place = gone < from * 4 ? gone : from * 4 + std::fmod(gone, 4);
                        for (auto m : p->block(size, {}, {true, place, 120, range ? from * 4.0 : 0, range ? from * 4 + 4.0 : 0})) { m.at += at; out.push_back(m); }
                    }
                    Steps passes[5];
                    for (const auto& m : starts_of(out, 36)) { CHECK(m.at % step == 0); if (m.at < 5 * bar) passes[m.at / bar].push_back(int(m.at % bar / step)); }
                    const Steps first = passes[from];
                    if (chance == 100) CHECK((first == (from ? Steps {2, 4, 7, 9, 12, 14} : Steps {0, 3, 5, 8, 10, 13, 15})));
                    if (range) CHECK(passes[from + 1] == first && passes[from + 2] == first);
                    else if (size != 1 && size != 128 && chance == 100 && !from) CHECK((passes[1] == Steps {3, 5, 8, 10, 13, 15} && passes[2] == passes[1]));
                    for (auto m : p->block(100, {}, {})) { m.at += at; out.push_back(m); }
                    balanced(out, true);
                }

    // Not run for less than half a step (a bypass), with a step in between: that one is left out, not played late. Ahead
    // by up to two blocks may be a tempo change or swing: the step is played at once.
    for (const int64_t gap : {500, 2000, 122, 250}) {
        p = open(48000);
        lane(*p, 0, 16, 16, 0);
        lane(*p, 1, 16, 0, 0);
        lane(*p, 2, 16, 0, 0);
        run(*p, 5888, 128, {}, plays(*p, 120)); // to just before the second step
        const auto next = starts_of(run(*p, 8000, 128, {}, plays(*p, 120, double(5888 + gap) / 24000)), 36);
        if (gap > 2 * 128) CHECK((next == Messages {{2 * step - 5888 - gap, 0x90, 36, 100}}));
        else CHECK((next == Messages {{0, 0x90, 36, 100}, {2 * step - 5888 - gap, 0x90, 36, 100}}));
    }

    // The place a little back over a step that has played, then ahead to just before it: it does not play again.
    p = open(48000);
    lane(*p, 0, 16, 16, 0);
    run(*p, 6016, 16, {}, plays(*p, 120));
    for (const int64_t at : {5900, 5990, 6006}) CHECK(starts_of(p->block(16, {}, {true, double(at) / 24000, 120}), 36).empty());

    // Two lanes on one pad: one start on a frame, with its own end.
    p = open(48000);
    lane(*p, 1, 16, 8, 0, 36, 60);
    lane(*p, 2, 16, 0, 0);
    auto out = run(*p, bar, 64, {}, plays(*p, 120));
    CHECK(out.size() == 16);
    for (size_t n = 0; n < out.size() / 2; ++n) {
        CHECK((out[n * 2] == Message {int64_t(n) * 2 * step, 0x90, 36, n % 2 ? 60 : 100})); // the first lane's, where both play
        CHECK((out[n * 2 + 1] == Message {int64_t(n) * 2 * step + step / 2, 0x80, 36, 0}));
    }
    // One lane's note taken over by the other's after a jump: it lasts as long as any.
    p = open(48000);
    lane(*p, 0, 16, 1, 0);
    lane(*p, 1, 16, 1, 15); // on the second step
    lane(*p, 2, 16, 0, 0);
    run(*p, 1000, 100, {}, plays(*p, 120));
    out = run(*p, step, 100, {}, plays(*p, 120, 0.24));
    CHECK((out == Messages {{240, 0x80, 36, 0}, {240, 0x90, 36, 100}, {240 + step / 2, 0x80, 36, 0}}));

    // Its values turned while a note sounds: that note ends on its own key, at its time.
    for (int value = 0; value < 6; ++value) {
        p = open(48000);
        lane(*p, 1, 16, 0, 0);
        lane(*p, 2, 16, 0, 0);
        out = p->block(1000, {}, {true, 0, 120});
        CHECK((out == Messages {{0, 0x90, 36, 100}}));
        p->set(value, value == 2 || value == 3 ? 1.0f : 0.0f);
        CHECK((p->block(3000, {}, {true, 1000 / 24000.0, 120}) == Messages {{2000, 0x80, 36, 0}}));
    }
    // A note played by hand on a lane's pad goes on as it came, and has the pad until it ends.
    p = open(48000);
    out = run(*p, bar, 128, {{1000, 0x90, 36, 70}, {7 * step, 0x80, 36, 0}}, plays(*p, 120));
    balanced(out, true);
    const auto hand = notes_of(out, 36);
    CHECK((hand.size() == 8 && hand[1] == Message {1000, 0x80, 36, 0} && hand[2] == Message {1000, 0x90, 36, 70} && hand[3] == Message {7 * step, 0x80, 36, 0}));

    // All of it at once, at random: blocks of 1 to 4096 frames, notes by hand on its pads, values, tempo, jumps, stops
    // and resets. Each start has its end.
    std::mt19937 random(11);
    for (int go = 0; go < 20; ++go) {
        p = open(go % 2 ? 44100 : 48000);
        out.clear();
        bool held[128] {};
        Transport t;
        int64_t at = 0;
        for (int n = 0; n < 1500; ++n) {
            const unsigned size = random() % 3 ? 1 + random() % 4096 : 1 + random() % 64;
            if (random() % 12 == 0) t.playing = !t.playing;
            if (random() % 12 == 0) t.beats = (random() % 1000) / 37.0 - 4; // before the top too
            if (random() % 12 == 0) t.tempo = 20 + random() % 980;
            if (random() % 40 == 0) { p->reset(); std::fill(std::begin(held), std::end(held), false); } // it ends those too
            if (random() % 2 == 0) p->set(int(random() % 18), (random() % 101) / 100.0f);
            if (random() % 4 == 0) p->set(int(random() % 3) * 6 + 3, (random() % 4) / 91.0f); // often on one pad
            Messages in;
            if (random() % 4 == 0) { const int key = 36 + int(random() % 4); in.push_back({random() % size, held[key] ? 0x80 : 0x90, key, held[key] ? 0 : 90}); held[key] = !held[key]; }
            for (auto m : p->block(size, in, t)) { m.at += at; out.push_back(m); }
            at += size;
            if (t.playing) t.beats += size * t.tempo / 60 / p->rate;
        }
        Messages ends;
        for (int key = 0; key < 128; ++key) if (held[key]) ends.push_back({0, 0x80, key, 0});
        for (auto m : p->block(64, ends, {})) { m.at += at; out.push_back(m); }
        CHECK(out.size() > 1000);
        balanced(out, true);
    }
}

// A value that is no number is refused: the one before stays, and it plays on.
void finite(const Open& open, int values) {
    auto p = open(48000);
    for (int n = 0; n < values; ++n) {
        p->set(n, 1.0f);
        p->block(16, {}, {});
        const double before = p->get(n);
        for (const float bad : {NAN, INFINITY, -INFINITY}) {
            p->set_raw(n, bad);
            p->block(16, {}, {true, 0, 120});
            CHECK(p->get(n) == before);
        }
    }
    p->block(128, {}, {});
}

// Each of them: notes as they come for some seconds, the transport started, stopped and moved. The same events at the
// same frames whatever the block's size; every note ended.
void any(const Open& open) {
    Messages first;
    for (const unsigned size : sizes) {
        auto p = open(44100);
        std::mt19937 random(7);
        Messages in;
        int held[128] {};
        int64_t at = 0;
        for (int n = 0; n < 2000; ++n) {
            at += random() % 120; // often on one frame
            const int key = 40 + int(random() % 40);
            in.push_back(held[key] ? Message {at, 0x80, key, 0} : Message {at, 0x90, key, 1 + int(random() % 127)});
            held[key] ^= 1;
        }
        for (int key = 0; key < 128; ++key) if (held[key]) in.push_back({at, 0x80, key, 0});
        // The transport changes at a piece's start: a block's start in each of these sizes.
        const int64_t piece = 64 * 100 * 3, pieces = at / piece + 1;
        if (piece % size) continue;
        const auto out = run(*p, (pieces + 1) * piece, size, in, [&](int64_t frame) {
            const int64_t n = frame / piece;
            if (n % 3 == 2 || n >= pieces) return Transport {};
            return Transport {true, double(n % 4) * 3.1 + double(frame - n * piece) * 120 / 60 / 44100, 120};
        });
        balanced(out, true);
        if (first.empty()) first = out;
        CHECK(!first.empty() && out == first);
    }
    // Reset, All Notes Off and All Sound Off (what a host sends as it bypasses a plug-in): what it has sounding ends.
    for (int way = 0; way < 3; ++way) {
        auto p = open(48000);
        auto out = p->block(128, {{0, 0x90, 50, 100}, {1, 0x90, 55, 100}}, {true, 0, 120});
        CHECK(out.size() >= 3);
        Messages in;
        if (way == 0) p->reset();
        else in.push_back({0, 0xb0, way == 1 ? 123 : 120, 0});
        for (auto m : p->block(128, in, {})) {
            CHECK(m.at == 0);
            m.at += 128;
            out.push_back(m);
        }
        balanced(out, true);
        CHECK(p->block(128, {}, {}).empty());
    }
}

void clap_says(void* library, const char* id, int values) {
    Clap p(library, 48000);
    CHECK(!std::strcmp(p.descriptor->id, id));
    bool note_effect = false, other = false;
    for (auto* f = p.descriptor->features; *f; ++f) {
        note_effect = note_effect || !std::strcmp(*f, CLAP_PLUGIN_FEATURE_NOTE_EFFECT);
        other = other || !std::strcmp(*f, CLAP_PLUGIN_FEATURE_INSTRUMENT) || !std::strcmp(*f, CLAP_PLUGIN_FEATURE_AUDIO_EFFECT);
    }
    CHECK(note_effect && !other);
    auto* ports = static_cast<const clap_plugin_note_ports*>(p.plugin->get_extension(p.plugin, CLAP_EXT_NOTE_PORTS));
    for (const bool input : {true, false}) {
        clap_note_port_info info {};
        CHECK(ports && ports->count(p.plugin, input) == 1 && ports->get(p.plugin, 0, input, &info));
        CHECK(info.supported_dialects == (CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI) && info.preferred_dialect == CLAP_NOTE_DIALECT_CLAP);
    }
    auto* audio = static_cast<const clap_plugin_audio_ports*>(p.plugin->get_extension(p.plugin, CLAP_EXT_AUDIO_PORTS));
    CHECK(!audio || (audio->count(p.plugin, true) == 0 && audio->count(p.plugin, false) == 0));
    // Its values, saved and read back.
    CHECK(p.params->count(p.plugin) == uint32_t(values));
    p.set(1, 1.0f);
    p.block(16, {}, {});
    double set = 0, read = 0;
    CHECK(p.params->get_value(p.plugin, 1, &set));
    std::vector<uint8_t> bytes;
    clap_ostream to {&bytes, [](const clap_ostream* s, const void* data, uint64_t size) {
        auto* from = static_cast<const uint8_t*>(data);
        static_cast<std::vector<uint8_t>*>(s->ctx)->insert(static_cast<std::vector<uint8_t>*>(s->ctx)->end(), from, from + size);
        return int64_t(size);
    }};
    auto* state = static_cast<const clap_plugin_state*>(p.plugin->get_extension(p.plugin, CLAP_EXT_STATE));
    CHECK(state && state->save(p.plugin, &to));
    Clap q(library, 48000);
    clap_istream from {&bytes, [](const clap_istream* s, void* data, uint64_t size) {
        auto& b = *static_cast<std::vector<uint8_t>*>(s->ctx);
        size = std::min<uint64_t>(size, b.size());
        std::memcpy(data, b.data(), size);
        b.erase(b.begin(), b.begin() + int64_t(size));
        return int64_t(size);
    }};
    CHECK(state->load(q.plugin, &from) && q.params->get_value(q.plugin, 1, &read) && read == set);
    // Ends that name a note by its id, its key or its channel alone, and a choke. The second notes end with them, and
    // nothing is left for an All Notes Off to end.
    Clap w(library, 48000);
    const bool adds = !std::strcmp(id, "sample-plugin-sdk.octaver");
    struct { uint16_t type; int16_t key, channel; int32_t id; bool first, second; } const ends[] {
        {CLAP_EVENT_NOTE_OFF, -1, -1, 1, true, false}, {CLAP_EVENT_NOTE_CHOKE, -1, 0, 2, false, true}, {CLAP_EVENT_NOTE_OFF, 60, -1, -1, true, false},
        {CLAP_EVENT_NOTE_CHOKE, 60, 0, 1, true, false}, {CLAP_EVENT_NOTE_OFF, 60, 0, 2, false, false}, {CLAP_EVENT_NOTE_OFF, -1, 1, -1, false, false},
        {CLAP_EVENT_NOTE_OFF, -1, 0, -1, true, true}, {CLAP_EVENT_NOTE_CHOKE, -1, -1, -1, true, true},
    };
    for (const auto& e : ends) {
        w.block(64, {{0, 0x90, 60, 100, 1}, {0, 0x90, 64, 100, 2}}, {});
        w.end(9, e.type, e.key, e.channel, e.id);
        auto out = w.block(64, {}, {});
        CHECK(std::count_if(out.begin(), out.end(), [&](const Message& m) { return m.data1 == e.key && m.status >> 4 == 8 && m.at == 9; }) == 1); // passed on
        CHECK(notes_of(out, 72).size() == size_t(adds && e.first) && notes_of(out, 76).size() == size_t(adds && e.second));
        out = w.block(64, {{0, 0xb0, 123, 0}}, {}); // ends what is left, and no more
        CHECK(notes_of(out, 60).size() == size_t(!e.first) && notes_of(out, 64).size() == size_t(!e.second));
        CHECK(notes_of(out, 72).size() == size_t(adds && !e.first) && notes_of(out, 76).size() == size_t(adds && !e.second));
        CHECK(w.block(64, {{0, 0xb0, 123, 0}}, {}).size() == 1);
    }
    // Notes as raw MIDI, as a host may send them; a start with no velocity is an end.
    w.raw = true;
    auto midi = w.block(64, {{3, 0x90, 60, 100}, {8, 0x80, 60, 0}, {9, 0x90, 60, 90}, {20, 0x90, 60, 0}}, {});
    CHECK(midi.size() == (adds ? 8u : 4u) && notes_of(midi, 72).size() == (adds ? 4u : 0u));
    CHECK((midi.front() == Message {3, 0x90, 60, 100} && midi.back().at == 20));
    midi.erase(std::remove(midi.begin(), midi.end(), Message {20, 0x90, 60, 0}), midi.end());
    midi.push_back({20, 0x80, 60, 0});
    balanced(midi, true);
    CHECK(w.block(64, {{0, 0xb0, 123, 0}}, {}).size() == 1);
    // A host with no room: an end it did not take comes again in the next block.
    q.block(64, {{0, 0x90, 60, 100}}, {});
    q.refuse = 2;
    q.block(64, {{0, 0x80, 60, 0}}, {});
    q.refuse = 0;
    const auto late = q.block(64, {}, {});
    CHECK(!late.empty() && late[0].at == 0 && notes_of(late, 60).size() == 1);
}

// Its values through streams that move a few bytes at a time, as CLAP lets a host do, and through ones that end early
// (0) or fail (-1): those are refused, and the plug-in keeps its values.
void clap_state(void* library, int count = 0) {
    struct Stream {
        std::vector<uint8_t> bytes;
        uint64_t step = 3;
        size_t room = SIZE_MAX, at = 0; // after `room` bytes `stopped` is the answer
        int64_t stopped = 0;
        uint64_t next(uint64_t size, size_t done) const { return std::min<uint64_t>({size, step, room - std::min(room, done)}); }
    };
    auto save = [](const clap_ostream* o, const void* data, uint64_t size) {
        auto& s = *static_cast<Stream*>(o->ctx);
        const uint64_t n = s.next(size, s.bytes.size());
        auto* from = static_cast<const uint8_t*>(data);
        s.bytes.insert(s.bytes.end(), from, from + n);
        return n ? int64_t(n) : s.stopped;
    };
    auto load = [](const clap_istream* i, void* data, uint64_t size) {
        auto& s = *static_cast<Stream*>(i->ctx);
        const uint64_t n = std::min<uint64_t>(s.next(size, s.at), s.bytes.size() - s.at);
        std::memcpy(data, s.bytes.data() + s.at, n);
        s.at += n;
        return n ? int64_t(n) : s.stopped;
    };
    Clap p(library, 48000), q(library, 48000);
    auto* state = static_cast<const clap_plugin_state*>(p.plugin->get_extension(p.plugin, CLAP_EXT_STATE));
    CHECK(state);
    if (!state) return;
    auto values = [](Clap& c) {
        std::vector<double> out(c.params->count(c.plugin));
        for (uint32_t n = 0; n < out.size(); ++n) { clap_param_info info {}; CHECK(c.params->get_info(c.plugin, n, &info) && c.params->get_value(c.plugin, info.id, &out[n])); }
        return out;
    };
    for (uint32_t n = 0; n < p.params->count(p.plugin); ++n) p.set(int(n), n % 2 ? 1.0f : 0.0f);
    clap_input_events in {&p.values, [](const clap_input_events* l) { return uint32_t(static_cast<decltype(p.values)*>(l->ctx)->size()); },
                          [](const clap_input_events* l, uint32_t n) -> const clap_event_header* { return &(*static_cast<decltype(p.values)*>(l->ctx))[n].header; }};
    clap_output_events none {nullptr, [](const clap_output_events*, const clap_event_header*) { return true; }};
    p.params->flush(p.plugin, &in, &none);
    const auto set = values(p), fresh = values(q);
    CHECK(set != fresh);
    Stream whole;
    clap_ostream to {&whole, save};
    CHECK(state->save(p.plugin, &to) && !whole.bytes.empty());
    for (const int64_t stopped : {0, -1}) {
        Stream cut;
        cut.room = 5; cut.stopped = stopped;
        clap_ostream full {&cut, save};
        CHECK(!state->save(p.plugin, &full) && cut.bytes.size() == 5);
        Stream part;
        part.bytes = whole.bytes; part.room = 5; part.stopped = stopped;
        clap_istream ends {&part, load};
        CHECK(!state->load(q.plugin, &ends) && values(q) == fresh);
    }
    clap_istream from {&whole, load};
    CHECK(state->load(q.plugin, &from) && values(q) == set);
    if (count) CHECK(whole.bytes.size() == size_t(count) * 4); // a MIDI FX example's: each value, no more
}

// Each text it shows, read back as the value it stands for; a number too. And a saved state with values that are none.
void clap_texts(void* library) {
    Clap p(library, 48000);
    const uint32_t count = p.params->count(p.plugin);
    for (uint32_t n = 0; n < count; ++n) {
        clap_param_info info {};
        CHECK(p.params->get_info(p.plugin, n, &info));
        for (double v = info.min_value; v <= info.max_value; ++v) {
            char text[64] {};
            double read = -1;
            CHECK(p.params->value_to_text(p.plugin, info.id, v, text, sizeof(text)));
            CHECK(p.params->text_to_value(p.plugin, info.id, text, &read) && read == v);
        }
        double read = -1;
        CHECK(p.params->text_to_value(p.plugin, info.id, "1", &read) && read == 1);
        for (const char* none : {"", "x", "nan", "inf"}) CHECK(!p.params->text_to_value(p.plugin, info.id, none, &read));
    }
    double read = -1;
    CHECK(!p.params->text_to_value(p.plugin, count, "1", &read));
    std::vector<float> bad(count, NAN);
    size_t at = 0;
    std::pair<std::vector<float>*, size_t*> saved {&bad, &at};
    clap_istream from {&saved, [](const clap_istream* s, void* data, uint64_t size) {
        auto& [bytes, at] = *static_cast<std::pair<std::vector<float>*, size_t*>*>(s->ctx);
        std::memcpy(data, reinterpret_cast<const char*>(bytes->data()) + *at, size);
        *at += size;
        return int64_t(size);
    }};
    std::vector<double> before;
    for (uint32_t n = 0; n < count; ++n) before.push_back(p.get(int(n)));
    static_cast<const clap_plugin_state*>(p.plugin->get_extension(p.plugin, CLAP_EXT_STATE))->load(p.plugin, &from);
    for (uint32_t n = 0; n < count; ++n) CHECK(p.get(int(n)) == before[n]);
    p.block(128, {}, {true, 0, 120});
}

// What Octaver saved before the examples could have more than two values: Octave down, Level 35.
void octaver_state(void* library) {
    static const uint8_t saved[8] {0, 0, 0, 0, 0, 0, 0x0c, 0x42};
    Clap p(library, 48000);
    size_t at = 0;
    clap_istream from {&at, [](const clap_istream* s, void* data, uint64_t size) {
        size_t& at = *static_cast<size_t*>(s->ctx);
        size = std::min<uint64_t>(size, sizeof(saved) - at);
        std::memcpy(data, saved + at, size);
        at += size;
        return int64_t(size);
    }};
    auto* state = static_cast<const clap_plugin_state*>(p.plugin->get_extension(p.plugin, CLAP_EXT_STATE));
    double octave = -1, level = -1;
    CHECK(state && state->load(p.plugin, &from));
    CHECK(p.params->get_value(p.plugin, 0, &octave) && octave == 0 && p.params->get_value(p.plugin, 1, &level) && level == 35);
}

void vst2_says(void* library, int32_t id, int values) {
    Vst2 p(library, 48000);
    CHECK(p.effect->magic == 0x56737450 && p.effect->uniqueID == id && p.effect->numParams == values);
    CHECK(p.effect->flags == 1 << 4); // can replace; no synth, no editor
    CHECK(p.effect->numInputs == 0 && p.effect->numOutputs == 0);
    for (const char* yes : {"sendVstEvents", "sendVstMidiEvent", "receiveVstEvents", "receiveVstMidiEvent", "sampleScreen"}) CHECK(p.call(51, 0, 0, const_cast<char*>(yes)) == 1);
    CHECK(p.call(51, 0, 0, const_cast<char*>("bypass")) == 0);
    // Frames outside the block go to its nearest end; events out of order are put in order.
    const auto out = p.block(64, {{70, 0x80, 60, 0}, {-3, 0x90, 60, 100}}, {});
    CHECK((out.size() >= 2 && out.front().at == 0 && out.back().at == 63));
    balanced(out, true);
    // A start with no velocity is an end: the second note's too, and nothing is left to end.
    const auto quiet = p.block(64, {{0, 0x90, 60, 100}, {30, 0x90, 60, 0}}, {});
    CHECK(std::count(quiet.begin(), quiet.end(), Message {30, 0x90, 60, 0}) == 1);
    CHECK(notes_of(quiet, 72).empty() || notes_of(quiet, 72).back() == (Message {30, 0x80, 72, 0}));
    CHECK(p.block(64, {{0, 0xb0, 123, 0}}, {}).size() == 1);
}
} // namespace

int main(int argc, char** argv) {
    const std::string folder = argc > 1 ? argv[1] : "build";
    struct { const char* name; const char* id; int32_t unique; int values; void (*test)(const Open&); } const examples[] {
        {"octaver", "sample-plugin-sdk.octaver", 0x53704f63, 2, octaver}, // 'SpOc'
        {"pulse", "sample-plugin-sdk.pulse", 0x5370506c, 2, pulse},       // 'SpPl'
        {"drum_euclid", "sample-plugin-sdk.drum-euclid", 0x53704445, 18, drum_euclid}, // 'SpDE'
    };
    for (const auto& e : examples) {
        for (const bool clap : {true, false}) {
            where = std::string(e.name) + (clap ? ".clap" : ".so");
            void* library = dlopen((folder + "/" + where).c_str(), RTLD_NOW | RTLD_LOCAL);
            if (!library) { std::fprintf(stderr, "%s\n", dlerror()); ++failures; continue; }
            if (clap) { clap_says(library, e.id, e.values); clap_state(library, e.values); clap_texts(library); }
            else vst2_says(library, e.unique, e.values);
            const Open open = [=](double rate) -> std::unique_ptr<Plugin> {
                if (clap) return std::make_unique<Clap>(library, rate);
                return std::make_unique<Vst2>(library, rate);
            };
            if (clap && e.test == octaver) octaver_state(library);
            e.test(open);
            finite(open, e.values);
            any(open);
        }
    }
    where = "screen-example.clap"; // an audio effect: its state alone
    if (void* library = dlopen((folder + "/" + where).c_str(), RTLD_NOW | RTLD_LOCAL)) clap_state(library);
    else { std::fprintf(stderr, "%s\n", dlerror()); ++failures; }
    if (failures) { std::printf("midi fx: %d failed\n", failures); return 1; }
    std::printf("midi fx ok\n");
    return 0;
}
