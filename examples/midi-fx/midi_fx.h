// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// What the two MIDI FX examples, Octaver (octaver.cpp) and Pulse (pulse.cpp), have in common. MIT licensed: copy any of
// it. docs/midi-fx.md has the rules they keep to.
//
//   - Event, Out: a note or another message in a block, and where the plug-in sends its own;
//   - Notes: what the plug-in has sounding, so that each note it starts is ended;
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
};

struct Param {
    const char* name;
    const char* label; // on the screen, in capitals
    float min, max, initial;
    bool stepped; // whole numbers only
    void (*text)(float value, char* out, size_t size); // 7 characters at most: VST2's limit
};
constexpr int param_count = 2;

struct Info {
    const char* name;
    const char* clap_id;
    int32_t vst2_id;
    const char* description;
    Param params[param_count];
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
    bool input(const sample_screen_input_t* in, bool& changed); // `changed`: a value moved
    virtual std::array<uint64_t, 4> picture_state() const = 0;  // what the picture shows; any thread
    virtual void picture(Canvas& g, int x, int y, int w, int h, uint32_t colour) const = 0;

    float value(int n) const { return values[n].load(std::memory_order_relaxed); }
    void set(int n, float v) {
        const auto& p = info.params[n];
        v = std::clamp(v, p.min, p.max);
        values[n].store(p.stepped ? std::round(v) : v, std::memory_order_relaxed);
    }
    Effect() { for (int n = 0; n < param_count; ++n) set(n, info.params[n].initial); }

    std::atomic<float> values[param_count];
    double rate = 48000;
    Notes notes;
    int focus = 0; // the knob in hand

private:
    std::array<uint64_t, 4> asked {}; // the picture at the last ask
    uint32_t since_asked = 0;
    struct Drawn {
        std::array<uint64_t, 4> picture {};
        float values[param_count] {};
        int16_t pots[param_count] {};
        uint8_t live[param_count] {};
        uint32_t colour = 0;
        int focus = -1;
        bool operator==(const Drawn& o) const {
            return picture == o.picture && std::equal(values, values + param_count, o.values) && std::equal(pots, pots + param_count, o.pots)
                && std::equal(live, live + param_count, o.live) && colour == o.colour && focus == o.focus;
        }
    } drawn;
};
Effect* make_effect(); // the example's

// "C4", "F#3": key 60 is C4.
void key_text(float key, char* out, size_t size);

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
