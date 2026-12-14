// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// A MIDI FX example (midi_fx.h) as a CLAP plug-in and a VST2 one: one library with both entry points, named .clap or .so.
// What makes it a MIDI FX to a host:
//   CLAP: the note-effect feature, a note port in and one out, no audio ports; notes out through out_events.
//   VST2: yes to "sendVstMidiEvent", not a synth; notes out through audioMasterProcessEvents.
#include "midi_fx.h"

#include <clap/clap.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

// A MIDI message as an event: a note on with no velocity is an off.
void read_midi(const uint8_t* bytes, Event& e) {
    using Kind = Event::Kind;
    const int status = bytes[0] & 0xf0;
    e.channel = bytes[0] & 0x0f;
    e.key = bytes[1] & 0x7f;
    if (status == 0x90 && bytes[2]) { e.kind = Kind::On; e.velocity = (bytes[2] & 0x7f) / 127.0; }
    else if (status == 0x80 || status == 0x90) e.kind = Kind::Off;
    else if (status == 0xb0 && (bytes[1] == 120 || bytes[1] == 123)) e.kind = Kind::AllOff;
}

// --- CLAP ---

struct ClapPlugin {
    clap_plugin plugin {};
    const clap_host* host = nullptr;
    const sample_screen_host_t* screen_host = nullptr;
    const clap_host_params* host_params = nullptr;
    std::unique_ptr<Effect> effect {make_effect()};
};
ClapPlugin& clap_of(const clap_plugin* p) { return *static_cast<ClapPlugin*>(p->plugin_data); }
Effect& clap_effect(const void* p) { return *clap_of(static_cast<const clap_plugin*>(p)).effect; }

const char* const clap_features[] {CLAP_PLUGIN_FEATURE_NOTE_EFFECT, nullptr};
const clap_plugin_descriptor clap_descriptor {CLAP_VERSION_INIT, info.clap_id, info.name, "Sample Plugin SDK", "", "", "", "1.0.0", info.description, clap_features};

struct ClapOut final : Out {
    const clap_output_events* list;
    explicit ClapOut(const clap_output_events* l) : list(l) {}
    bool send(const Event& e) override {
        if (e.raw) return list->try_push(list, static_cast<const clap_event_header*>(e.raw));
        clap_event_note note {};
        note.header = {sizeof(note), e.at, CLAP_CORE_EVENT_SPACE_ID, uint16_t(e.kind == Event::Kind::On ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF), 0};
        note.note_id = e.id; note.port_index = e.port; note.channel = e.channel; note.key = e.key;
        note.velocity = e.velocity;
        return list->try_push(list, &note.header);
    }
};

Transport clap_transport(const clap_event_transport* t) {
    constexpr uint32_t needed = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_IS_PLAYING;
    if (!t || (t->flags & needed) != needed) return {};
    auto beats = [](clap_beattime place) { return double(place) / double(CLAP_BEATTIME_FACTOR); };
    const bool loops = t->flags & CLAP_TRANSPORT_IS_LOOP_ACTIVE;
    return {true, beats(t->song_pos_beats), t->tempo, loops ? beats(t->loop_start_beats) : 0, loops ? beats(t->loop_end_beats) : 0};
}
bool clap_value(Effect& effect, const clap_event_header* h) {
    if (h->space_id != CLAP_CORE_EVENT_SPACE_ID || h->type != CLAP_EVENT_PARAM_VALUE) return false;
    const auto& v = *reinterpret_cast<const clap_event_param_value*>(h);
    if (v.param_id < uint32_t(info.count)) effect.set(int(v.param_id), float(v.value));
    return true;
}

clap_process_status clap_process(const clap_plugin* p, const clap_process* process) {
    auto& s = clap_of(p);
    auto& effect = *s.effect;
    ClapOut out(process->out_events);
    effect.begin(out);
    effect.transport(out, 0, clap_transport(process->transport));
    for (uint32_t i = 0, n = process->in_events->size(process->in_events); i < n; ++i) { // in time order
        const auto* h = process->in_events->get(process->in_events, i);
        effect.run(out, h->time);
        if (clap_value(effect, h) || h->space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
        if (h->type == CLAP_EVENT_TRANSPORT) {
            effect.transport(out, h->time, clap_transport(reinterpret_cast<const clap_event_transport*>(h)));
            continue;
        }
        Event e;
        e.at = h->time;
        e.raw = h;
        if (h->type == CLAP_EVENT_NOTE_ON || h->type == CLAP_EVENT_NOTE_OFF || h->type == CLAP_EVENT_NOTE_CHOKE) {
            const auto& note = *reinterpret_cast<const clap_event_note*>(h);
            e.kind = h->type == CLAP_EVENT_NOTE_ON ? Event::Kind::On : h->type == CLAP_EVENT_NOTE_OFF ? Event::Kind::Off : Event::Kind::Choke;
            e.port = note.port_index; e.channel = note.channel; e.key = note.key; e.id = note.note_id;
            e.velocity = note.velocity;
        } else if (h->type == CLAP_EVENT_MIDI) { // a host may send notes this way too
            const auto& midi = *reinterpret_cast<const clap_event_midi*>(h);
            e.port = int16_t(midi.port_index);
            read_midi(midi.data, e);
        }
        effect.event(out, e);
    }
    effect.run(out, process->frames_count);
    effect.end_block(process->frames_count);
    if (effect.wants_draw(process->frames_count) && s.screen_host) s.screen_host->redraw(s.host, 0);
    return CLAP_PROCESS_CONTINUE; // Pulse and Drum Euclid play with nothing coming in
}

uint32_t clap_note_count(const clap_plugin*, bool) { return 1; }
bool clap_note_info(const clap_plugin*, uint32_t index, bool input, clap_note_port_info* port) {
    if (index != 0) return false;
    *port = {};
    port->id = input ? 0 : 1;
    port->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; // MIDI: controllers and key pressure
    port->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::snprintf(port->name, sizeof(port->name), "%s", input ? "Notes In" : "Notes Out");
    return true;
}
const clap_plugin_note_ports clap_note_ports {clap_note_count, clap_note_info};

uint32_t clap_param_count(const clap_plugin*) { return uint32_t(info.count); }
bool clap_param_get(const clap_plugin*, uint32_t index, clap_param_info* out) {
    if (index >= uint32_t(info.count)) return false;
    const auto& p = info.params[index];
    *out = {};
    out->id = index;
    out->flags = CLAP_PARAM_IS_AUTOMATABLE | (p.stepped ? uint32_t(CLAP_PARAM_IS_STEPPED) : 0u);
    std::snprintf(out->name, sizeof(out->name), "%s", p.name);
    out->min_value = p.min;
    out->max_value = p.max;
    out->default_value = p.initial;
    return true;
}
bool clap_param_value(const clap_plugin* p, clap_id id, double* out) {
    if (id >= uint32_t(info.count)) return false;
    *out = clap_effect(p).value(int(id));
    return true;
}
bool clap_value_text(const clap_plugin*, clap_id id, double v, char* out, uint32_t size) {
    if (id >= uint32_t(info.count)) return false;
    info.params[id].text(float(v), out, size);
    return true;
}
// A text it shows itself ("A01", "C4", "Up"), by trying each whole value's, or a number.
bool clap_text_value(const clap_plugin*, clap_id id, const char* s, double* out) {
    if (id >= uint32_t(info.count)) return false;
    const auto& p = info.params[id];
    char shown[16];
    for (float v = p.min; v <= p.max; ++v) {
        p.text(v, shown, sizeof(shown));
        if (!std::strcmp(s, shown)) { *out = v; return true; }
    }
    char* end = nullptr;
    const double number = std::strtod(s, &end);
    if (end == s || !std::isfinite(number)) return false;
    *out = number;
    return true;
}
void clap_flush(const clap_plugin* p, const clap_input_events* in, const clap_output_events*) {
    for (uint32_t i = 0, n = in->size(in); i < n; ++i) clap_value(clap_effect(p), in->get(in, i));
}
const clap_plugin_params clap_params {clap_param_count, clap_param_get, clap_param_value, clap_value_text, clap_text_value, clap_flush};

// A stream may take or give fewer bytes than asked for: again from there, until all are through, it ends (0) or fails (-1).
bool clap_save(const clap_plugin* p, const clap_ostream* out) {
    float v[param_most];
    const size_t size = size_t(info.count) * sizeof(float);
    for (int n = 0; n < info.count; ++n) v[n] = clap_effect(p).value(n);
    for (size_t done = 0; done < size;) {
        const int64_t n = out->write(out, reinterpret_cast<const char*>(v) + done, size - done);
        if (n <= 0) return false;
        done += size_t(n);
    }
    return true;
}
bool clap_load(const clap_plugin* p, const clap_istream* in) {
    float v[param_most];
    const size_t size = size_t(info.count) * sizeof(float);
    for (size_t done = 0; done < size;) {
        const int64_t n = in->read(in, reinterpret_cast<char*>(v) + done, size - done);
        if (n <= 0) return false;
        done += size_t(n);
    }
    for (int n = 0; n < info.count; ++n) clap_effect(p).set(n, v[n]);
    return true;
}
const clap_plugin_state clap_state {clap_save, clap_load};

bool clap_screen_draw(const void* p, const sample_screen_frame_t* frame) { return clap_effect(p).draw(frame); }
bool clap_screen_input(const void* p, const sample_screen_input_t* in) {
    auto& s = clap_of(static_cast<const clap_plugin*>(p));
    bool changed = false;
    const bool used = s.effect->input(in, changed);
    if (changed && s.host_params) s.host_params->rescan(s.host, CLAP_PARAM_RESCAN_VALUES); // the host reads its values again
    return used;
}
void clap_screen_controls(const void* p, uint32_t ids[3]) { clap_effect(p).controls(ids); }
const sample_screen_t clap_screen {clap_screen_draw, clap_screen_input, clap_screen_controls};

const void* clap_extension(const clap_plugin*, const char* id) { // no audio ports extension: it has none
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS)) return &clap_note_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &clap_params;
    if (!std::strcmp(id, CLAP_EXT_STATE)) return &clap_state;
    if (!std::strcmp(id, SAMPLE_SCREEN_CLAP)) return &clap_screen;
    return nullptr;
}

const clap_plugin* clap_create(const clap_plugin_factory*, const clap_host* host, const char* id) {
    if (std::strcmp(id, clap_descriptor.id)) return nullptr;
    auto* s = new ClapPlugin;
    s->host = host;
    auto& p = s->plugin;
    p.desc = &clap_descriptor;
    p.plugin_data = s;
    p.init = [](const clap_plugin* p) {
        auto& s = clap_of(p);
        s.screen_host = static_cast<const sample_screen_host_t*>(s.host->get_extension(s.host, SAMPLE_SCREEN_CLAP_HOST)); // null elsewhere
        s.host_params = static_cast<const clap_host_params*>(s.host->get_extension(s.host, CLAP_EXT_PARAMS));
        return true;
    };
    p.destroy = [](const clap_plugin* p) { delete &clap_of(p); };
    p.activate = [](const clap_plugin* p, double rate, uint32_t, uint32_t) { clap_effect(p).rate = rate; return true; };
    p.deactivate = [](const clap_plugin*) {};
    p.start_processing = [](const clap_plugin*) { return true; };
    p.stop_processing = [](const clap_plugin* p) { clap_effect(p).reset(); };
    p.reset = [](const clap_plugin* p) { clap_effect(p).reset(); };
    p.process = clap_process;
    p.get_extension = clap_extension;
    p.on_main_thread = [](const clap_plugin*) {};
    return &p;
}
uint32_t clap_factory_count(const clap_plugin_factory*) { return 1; }
const clap_plugin_descriptor* clap_factory_descriptor(const clap_plugin_factory*, uint32_t i) { return i == 0 ? &clap_descriptor : nullptr; }
const clap_plugin_factory clap_factory {clap_factory_count, clap_factory_descriptor, clap_create};

// --- VST2 ---
// The VST 2.4 binary interface as far as these plug-ins need it, as in examples/screen-example, with its MIDI events and
// transport. Steinberg's withdrawn SDK is not used.

struct Vst2Effect;
using Vst2Host = intptr_t (*)(Vst2Effect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);
struct Vst2Effect {
    int32_t magic;
    intptr_t (*dispatcher)(Vst2Effect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);
    void* process_accumulating;
    void (*set_parameter)(Vst2Effect*, int32_t index, float value);
    float (*get_parameter)(Vst2Effect*, int32_t index);
    int32_t programs, params, inputs, outputs, flags;
    intptr_t reserved1, reserved2;
    int32_t initial_delay, real_qualities, off_qualities;
    float io_ratio;
    void* object;
    void* user;
    int32_t unique_id, version;
    void (*process_replacing)(Vst2Effect*, float** inputs, float** outputs, int32_t frames);
    void (*process_double_replacing)(Vst2Effect*, double** inputs, double** outputs, int32_t frames);
    char future[56];
};
struct Vst2Midi { // 32 bytes
    int32_t type, size, at, flags, length, offset; // type 1: MIDI; at: the frame in the block
    uint8_t bytes[4];
    char detune, off_velocity, reserved1, reserved2;
};
template <int room> struct Vst2Events { // a count, then that many pointers
    int32_t count;
    intptr_t reserved;
    Vst2Midi* events[room];
};
struct Vst2Time {
    double samples, rate, nanoseconds, beats, tempo, bar_start, loop_start, loop_end;
    int32_t numerator, denominator, smpte_offset, smpte_rate, to_clock, flags;
};
constexpr int32_t vst2_magic = ('V' << 24) | ('s' << 16) | ('t' << 8) | 'P';
constexpr int32_t vst2_can_replace = 1 << 4;
constexpr int32_t vst2_playing = 1 << 1, vst2_loops = 1 << 2, vst2_has_beats = 1 << 9, vst2_has_tempo = 1 << 10, vst2_has_loop = 1 << 12;
enum : int32_t { eff_open = 0, eff_close = 1, eff_get_param_label = 6, eff_get_param_display = 7, eff_get_param_name = 8,
                 eff_set_sample_rate = 10, eff_mains_changed = 12, eff_process_events = 25, eff_get_effect_name = 45,
                 eff_get_vendor_string = 47, eff_get_product_string = 48, eff_vendor_specific = 50, eff_can_do = 51,
                 eff_get_vst_version = 58, eff_stop_process = 72 };
enum : int32_t { host_automate = 0, host_get_time = 7, host_process_events = 8, host_vendor_specific = 35, host_can_do = 37 };

struct Vst2Plugin {
    Vst2Effect effect {};
    Vst2Host host = nullptr;
    bool screens = false; // the host takes a screen: ask it for draws
    std::unique_ptr<Effect> fx {make_effect()};
    std::array<Vst2Midi, 2048> in {}; // the block's, in time order, until it is processed
    int in_count = 0;
    std::array<Vst2Midi, 512> out {};
    Vst2Events<512> out_list {};

    void take(const Vst2Midi& event);
};
Vst2Plugin& vst2_of(Vst2Effect* e) { return *static_cast<Vst2Plugin*>(e->object); }
Vst2Plugin& vst2_of(const void* e) { return vst2_of(static_cast<Vst2Effect*>(const_cast<void*>(e))); }

bool vst2_is_off(const Vst2Midi& m) { Event e; read_midi(m.bytes, e); return e.kind == Event::Kind::Off || e.kind == Event::Kind::AllOff; }
// Full, an end takes the place of the last event that is not one, so that no note is left on.
void Vst2Plugin::take(const Vst2Midi& event) {
    if (in_count == int(in.size())) {
        int n = in_count - 1;
        while (n >= 0 && vst2_is_off(in[size_t(n)])) --n;
        if (n < 0 || !vst2_is_off(event)) return;
        std::copy(in.begin() + n + 1, in.begin() + in_count, in.begin() + n);
        --in_count;
    }
    int n = in_count++;
    for (; n > 0 && in[size_t(n - 1)].at > event.at; --n) in[size_t(n)] = in[size_t(n - 1)];
    in[size_t(n)] = event;
}

struct Vst2Out final : Out {
    Vst2Plugin& plugin;
    explicit Vst2Out(Vst2Plugin& p) : plugin(p) { plugin.out_list.count = 0; }
    bool send(const Event& e) override {
        auto& list = plugin.out_list;
        if (list.count == int(plugin.out.size())) flush();
        auto& midi = plugin.out[size_t(list.count)];
        midi = {};
        if (e.raw) midi = *static_cast<const Vst2Midi*>(e.raw);
        else {
            midi.bytes[0] = uint8_t((e.kind == Event::Kind::On ? 0x90 : 0x80) | e.channel);
            midi.bytes[1] = uint8_t(e.key);
            midi.bytes[2] = e.kind == Event::Kind::On ? uint8_t(std::clamp(std::lround(e.velocity * 127), 1L, 127L)) : uint8_t(0);
        }
        midi.type = 1;
        midi.size = sizeof(midi);
        midi.at = int32_t(e.at);
        list.events[list.count++] = &midi;
        return true; // a host does not say that it had no room
    }
    void flush() {
        if (plugin.out_list.count) plugin.host(&plugin.effect, host_process_events, 0, 0, &plugin.out_list, 0);
        plugin.out_list.count = 0;
    }
};

Transport vst2_transport(const Vst2Time* t) {
    constexpr int32_t needed = vst2_playing | vst2_has_beats | vst2_has_tempo, loop = vst2_loops | vst2_has_loop;
    if (!t || (t->flags & needed) != needed) return {};
    const bool loops = (t->flags & loop) == loop;
    return {true, t->beats, t->tempo, loops ? t->loop_start : 0, loops ? t->loop_end : 0};
}
// The notes go out from here, not from eff_process_events: only here is the block's length known, and its transport set.
void vst2_process(Vst2Effect* e, float**, float**, int32_t frames) {
    auto& s = vst2_of(e);
    auto& fx = *s.fx;
    if (frames <= 0) return;
    Vst2Out out(s);
    fx.begin(out);
    const auto* time = reinterpret_cast<const Vst2Time*>(s.host(e, host_get_time, 0, vst2_has_beats | vst2_has_tempo, nullptr, 0));
    fx.transport(out, 0, vst2_transport(time));
    for (int n = 0; n < s.in_count; ++n) {
        const auto& midi = s.in[size_t(n)];
        Event event;
        event.at = uint32_t(std::clamp(midi.at, 0, frames - 1));
        event.raw = &midi;
        read_midi(midi.bytes, event);
        fx.run(out, event.at);
        fx.event(out, event);
    }
    s.in_count = 0;
    fx.run(out, uint32_t(frames));
    fx.end_block(uint32_t(frames));
    out.flush();
    if (fx.wants_draw(uint32_t(frames)) && s.screens) s.host(e, host_vendor_specific, SAMPLE_SCREEN_VST2, 0, nullptr, 0);
}

// VST2's values are 0..1.
float vst2_get(Vst2Effect* e, int32_t n) {
    if (n < 0 || n >= info.count) return 0;
    const auto& p = info.params[n];
    return (vst2_of(e).fx->value(n) - p.min) / (p.max - p.min);
}
void vst2_set(Vst2Effect* e, int32_t n, float v) {
    if (n >= 0 && n < info.count) vst2_of(e).fx->set(n, info.params[n].min + v * (info.params[n].max - info.params[n].min));
}

bool vst2_screen_draw(const void* e, const sample_screen_frame_t* frame) { return vst2_of(e).fx->draw(frame); }
bool vst2_screen_input(const void* e, const sample_screen_input_t* in) {
    auto& s = vst2_of(e);
    bool changed = false;
    const bool used = s.fx->input(in, changed);
    if (changed) s.host(&s.effect, host_automate, s.fx->focus, 0, nullptr, vst2_get(&s.effect, s.fx->focus)); // the host hears the new value
    return used;
}
void vst2_screen_controls(const void* e, uint32_t ids[3]) { vst2_of(e).fx->controls(ids); }
const sample_screen_t vst2_screen {vst2_screen_draw, vst2_screen_input, vst2_screen_controls};

// Text to the host, cut to fit: VST2 gives names and values 8 bytes, the rest 64.
void vst2_copy(void* ptr, const char* s, size_t size = 64) { if (ptr) std::snprintf(static_cast<char*>(ptr), size, "%s", s); }

intptr_t vst2_dispatch(Vst2Effect* e, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt) {
    auto& s = vst2_of(e);
    const bool param = index >= 0 && index < info.count;
    switch (opcode) {
    case eff_open:
        s.screens = s.host(e, host_can_do, 0, 0, (void*) SAMPLE_SCREEN_VST2_CANDO, 0) == 1;
        return 0;
    case eff_close: delete &s; return 0;
    case eff_set_sample_rate: s.fx->rate = opt; return 0;
    case eff_mains_changed: if (value) return 0; [[fallthrough]]; // off
    case eff_stop_process: s.fx->reset(); s.in_count = 0; return 0;
    case eff_process_events: {
        if (!ptr) return 0;
        const auto& list = *static_cast<const Vst2Events<1>*>(ptr);
        Vst2Midi* const* events = list.events;
        for (int32_t n = 0; n < list.count; ++n) if (events[n] && events[n]->type == 1) s.take(*events[n]); // SysEx is left out
        return 1;
    }
    case eff_get_param_name: if (param) vst2_copy(ptr, info.params[index].name, 8); return 0;
    case eff_get_param_label: vst2_copy(ptr, "", 8); return 0;
    case eff_get_param_display:
        if (param && ptr) info.params[index].text(s.fx->value(index), static_cast<char*>(ptr), 8);
        return 0;
    case eff_get_effect_name: case eff_get_product_string: vst2_copy(ptr, info.name); return 1;
    case eff_get_vendor_string: vst2_copy(ptr, "Sample Plugin SDK"); return 1;
    case eff_can_do:
        for (const char* yes : {"sendVstEvents", "sendVstMidiEvent", "receiveVstEvents", "receiveVstMidiEvent", SAMPLE_SCREEN_VST2_CANDO})
            if (ptr && !std::strcmp(static_cast<const char*>(ptr), yes)) return 1;
        return 0;
    case eff_vendor_specific: return index == SAMPLE_SCREEN_VST2 ? reinterpret_cast<intptr_t>(&vst2_screen) : 0;
    case eff_get_vst_version: return 2400;
    default: return 0;
    }
}

} // namespace

extern "C" {
// CLAP: declared by clap/entry.h, exported by it.
const clap_plugin_entry clap_entry {
    CLAP_VERSION_INIT,
    [](const char*) { return true; },
    [] {},
    [](const char* id) -> const void* { return !std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &clap_factory : nullptr; },
};

// VST2.
__attribute__((visibility("default"))) Vst2Effect* VSTPluginMain(Vst2Host host) {
    auto* s = new Vst2Plugin;
    s->host = host;
    auto& e = s->effect;
    e.magic = vst2_magic;
    e.dispatcher = vst2_dispatch;
    e.set_parameter = vst2_set;
    e.get_parameter = vst2_get;
    e.params = info.count;
    e.flags = vst2_can_replace; // not a synth; no audio in or out
    e.object = s;
    e.unique_id = info.vst2_id;
    e.version = 1;
    e.process_replacing = vst2_process;
    return &e;
}
}
