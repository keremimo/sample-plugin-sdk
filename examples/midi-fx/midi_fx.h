// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// What the three MIDI FX examples, Octaver (octaver.cpp), Pulse (pulse.cpp) and Drum Euclid (drum_euclid.cpp), have in
// common. MIT licensed: copy any of it. docs/midi-fx.md has the rules they keep to.
//
//   - Event, Out: a note or another message in a block, and where the plug-in sends its own;
//   - Notes: what the plug-in has sounding, so that each note it starts is ended;
//   - Steps: the host's transport as steps of one length, for a plug-in that plays by itself;
//   - Effect: what an example is to its formats (formats.cpp: CLAP and VST2) and to its screen (screen.cpp).
//
// All of it but the values and the screen belongs to the audio thread. Nothing here allocates or locks.
#pragma once
#include <sample_screen.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

struct Event {
    enum class Kind { On, Off, Choke, AllOff, Other }; // AllOff: the controllers All Notes Off and All Sound Off
    uint32_t at = 0; // the frame in the block
    Kind kind = Kind::Other;
    int16_t port = 0, channel = 0, key = 0; // -1 in an end: any
    int32_t id = -1;                        // CLAP's note id; -1: none
    double velocity = 0;                    // 0..1
    const void* raw = nullptr;              // as the host gave it: sent on like that. Null: one of the plug-in's own
};

struct Out {
    virtual bool send(const Event& event) = 0; // in time order; false: the host had no room for it
protected:
    ~Out() = default;
};

// The notes the plug-in has sounding: those it passed on and those of its own. A key of a channel has one note of its
// own at most, and none where one that came in plays: without note ids (MIDI, VST2) an end says only its key.
class Notes {
public:
    // At a block's start: the ends still owed, after reset() or from a block the host had no room in.
    void begin(Out& out) {
        for (unsigned n = count; n-- > 0;) if (notes[n].owed) end(out, 0, n);
    }
    // An event that came in, on as it is. A note's end also ends what the plug-in started for it.
    void pass(Out& out, const Event& event);
    // A note of the plug-in's own. `from`: the one that came in it goes with, whose end ends it; its port and channel are
    // this one's. False: not played, as its key is taken.
    bool start(Out& out, uint32_t at, const Event& from, int key, double velocity);
    void end_own(Out& out, uint32_t at) {
        for (unsigned n = count; n-- > 0;) if (notes[n].own) end(out, at, n);
    }
    void end_own(Out& out, uint32_t at, int key) { // the one on that key alone
        for (unsigned n = count; n-- > 0;) if (notes[n].own && notes[n].key == key) end(out, at, n);
    }
    // All of them at the next block's start: reset() has nowhere to send them.
    void reset() { for (unsigned n = 0; n < count; ++n) notes[n].owed = true; }
    // For the screen, a bit a key: those that came in [0, 1] and the plug-in's own [2, 3].
    std::array<uint64_t, 4> keys() const;

private:
    struct Note {
        Event from;
        int16_t key = 0;
        bool own = false, owed = false;
        bool on(const Event& e, int k) const { return key == k && from.port == e.port && from.channel == e.channel; }
    };
    void end(Out& out, uint32_t at, unsigned n) {
        auto& note = notes[n];
        Event off;
        off.at = at; off.kind = Event::Kind::Off;
        off.port = note.from.port; off.channel = note.from.channel; off.key = note.key;
        off.id = note.own ? -1 : note.from.id;
        if (out.send(off)) notes[n] = notes[--count];
        else note.owed = true;
    }
    std::array<Note, 512> notes {};
    unsigned count = 0;
};

// The host's transport from a frame on.
struct Transport {
    bool playing = false;
    double beats = 0, tempo = 120; // quarter notes from the song's top; BPM
    double loop_from = 0, loop_to = 0; // the loop the host plays, counted as beats; equal: none, or it does not say
};

// The transport as steps of one length: each comes once, at its frame, also where the tempo changes or the place jumps.
// In a block: transport(), then for each step with next_frame() before `until` its notes and took(), then ran(until).
class Steps {
public:
    explicit Steps(double beats) : length(beats) {}
    const double length; // in quarter notes
    bool playing = false;
    int64_t next = 0; // the step to play next, from the song's top. Counted, not worked out each block: none is played twice or left out
    double place() const { return double(next) * length; } // the next step's, in quarter notes
    // The next step as the song counts it: the one on the loop's end is the loop's top. `next` goes round only when the
    // host's place does, a block later. For what depends on which step it is: a ring, a choice by chance, a picture.
    int64_t number() const {
        const double past = place() - loop_to;
        if (loop_to <= loop_from || from_beats >= loop_to || past < -length / 16) return next;
        return step_from(loop_from + std::fmod(std::max(past, 0.0), loop_to - loop_from));
    }
    // The first frame at or after a place, and not before what has run. The hundredth: a place worked out a hair past a
    // frame is that frame's.
    double frame_of(double place) const { return std::max(double(done), base + std::ceil((place - beats) / per_frame - 0.01)); }
    double next_frame() const { return frame_of(place()); }
    // The transport from a frame on. Returns how far a locate or a loop moved the place: the place a note ends at moves
    // with it, so that the note lasts as long as it would have.
    double transport(uint32_t at, const Transport& t, double rate);
    void took() { last_beats = place(); ++next; }
    void ran(uint32_t until) { done = until; }
    void end_block(uint32_t frames) {
        beats += (frames - base) * per_frame;
        base = done = 0;
    }

private:
    int64_t step_from(double place) const { return int64_t(std::ceil((place - 0.01 * per_frame) / length)); } // the first at or after it
    uint32_t base = 0, done = 0;       // the transport was last heard at frame `base`; the frames before `done` have run
    double beats = 0, per_frame = 0;   // the place at `base`, and how far a frame moves it
    double last_beats = 0, from_beats = 0; // the last step's place; where the last block began
    double loop_from = 0, loop_to = 0;     // as Transport's
};

struct Param {
    const char* name;
    const char* label; // on the screen, in capitals
    float min, max, initial;
    bool stepped; // whole numbers only
    void (*text)(float value, char* out, size_t size); // 7 characters at most: VST2's limit
};
constexpr int param_most = 18; // the most an example has

struct Info {
    const char* name;
    const char* clap_id;
    int32_t vst2_id;
    const char* description;
    int count; // of its params
    Param params[param_most];
};
extern const Info info; // the example's

struct Canvas;

struct Effect {
    virtual ~Effect() = default;
    // --- A block, in this order: begin(), then each event and transport at its frame with run() up to it before, then
    // run() to the block's end, and end_block().
    void begin(Out& out) { notes.begin(out); }
    virtual void run(Out&, uint32_t until) { (void) until; } // the plug-in's own notes at the frames before `until`
    virtual void event(Out& out, const Event& event) { notes.pass(out, event); }
    virtual void transport(Out&, uint32_t at, const Transport&) { (void) at; }
    virtual void end_block(uint32_t frames) { (void) frames; }
    virtual void reset() { notes.reset(); }
    // Whether to ask the host for a draw: what it shows changed, at most every 30 ms.
    bool wants_draw(uint32_t frames);

    // --- The screen's thread ---
    bool draw(const sample_screen_frame_t* frame); // screen.cpp
    virtual bool input(const sample_screen_input_t* in, bool& changed); // `changed`: the value in hand moved
    void controls(uint32_t ids[3]) const; // the knobs as the host asks for them
    virtual void knobs(int out[3], bool shift) const { (void) shift; out[0] = 0; out[1] = 1; out[2] = -1; } // the parameter each turns; -1: none
    virtual void heading(char* out, size_t size) const { info.params[focus].text(value(focus), out, size); } // at the top right
    virtual std::array<uint64_t, 4> picture_state() const = 0;  // what the picture shows; any thread
    virtual void picture(Canvas& g, int x, int y, int w, int h, uint32_t colour) const = 0;

    float value(int n) const { return values[n].load(std::memory_order_relaxed); }
    void set(int n, float v) {
        if (!std::isfinite(v)) return; // from a host or a saved state: the value before stays
        const auto& p = info.params[n];
        v = std::clamp(v, p.min, p.max);
        values[n].store(p.stepped ? std::round(v) : v, std::memory_order_relaxed);
    }
    Effect() { for (int n = 0; n < info.count; ++n) set(n, info.params[n].initial); }

    std::atomic<float> values[param_most] {};
    double rate = 48000;
    Notes notes;
    int focus = 0; // the knob in hand, which the wheel turns; -1: none, and the screen shows the values as numbers

private:
    std::array<uint64_t, 4> asked {}; // the picture at the last ask
    uint32_t since_asked = 0;
    bool shift = false; // held, as the last frame said
    struct Drawn {
        std::array<uint64_t, 4> picture {};
        float values[param_most] {};
        int knobs[3] {};
        int16_t pots[3] {};
        uint8_t live[3] {};
        uint32_t colour = 0;
        int focus = -1;
        bool operator==(const Drawn& o) const {
            return picture == o.picture && std::equal(values, values + param_most, o.values) && std::equal(knobs, knobs + 3, o.knobs)
                && std::equal(pots, pots + 3, o.pots) && std::equal(live, live + 3, o.live) && colour == o.colour && focus == o.focus;
        }
    } drawn;
};
Effect* make_effect(); // the example's

// "C4", "F#3": key 60 is C4.
void key_text(float key, char* out, size_t size);
void percent_text(float value, char* out, size_t size); // "70 %"

// --- Drawing (screen.cpp), as examples/screen-example does it: pixels are 0x00RRGGBB ---

constexpr uint32_t bg = 0x10131a, frame_line = 0x2a2f3a, text = 0xe8ecf2, dim = 0x7a8290, well = 0x1b2029;

struct Canvas {
    uint32_t* px;
    int w, h, stride;
    void fill(int x, int y, int fw, int fh, uint32_t c);
    void dot(int x, int y, uint32_t c) { if (x >= 0 && y >= 0 && x < w && y < h) px[y * stride + x] = c; }
    void disc(float cx, float cy, float r, uint32_t c);
    void arc(float cx, float cy, float r, float t, float a0, float a1, uint32_t c); // radians, 0 up, clockwise
    void line(float x0, float y0, float x1, float y1, uint32_t c);
    void print(int x, int y, const char* s, uint32_t c); // capitals, digits and signs, 14 pixels tall, 12 a character
};
int text_width(const char* s);
