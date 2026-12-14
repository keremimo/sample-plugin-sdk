// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// Drum Euclid: a MIDI FX that plays a drum kit by itself. Three lanes, each with one pad, play while the host's transport
// plays; notes that come in go on as they are. A lane is a ring of 1 to 16 steps of a 1/16 (Steps) with its hits as even
// as they can be (Hits), turned by some steps (Turn). Pad, Velocity and Chance say what a hit plays and how often.
//
// K1 to K3 turn the first three of the lane in hand, with SHIFT the other three; the wheel and Minus / Plus pick the lane.
// Its screen: the lanes as rings, a dot a step from the top on, filled where it plays, the one that sounds lit.
#include "midi_fx.h"

#include <cstdio>

namespace {
constexpr int lanes = 3;
enum { STEPS, HITS, TURN, PAD, VELOCITY, CHANCE, lane_params }; // a lane's parameters; lane n's start at n * lane_params

// Whether step `step` of `steps` plays, with `hits` of them as even as can be: turn 0 has one on the first.
bool euclid(int step, int steps, int hits, int turn) { return (step + turn) % steps * hits % steps < hits; }

// 0 to 99 for a step of a lane. Worked out from the two alone, so that each start from the song's top plays the same.
int dice(int64_t step, int lane) {
    uint32_t x = uint32_t(step) * lanes + uint32_t(lane) + 0x9e3779b9u;
    for (int n = 0; n < 2; ++n) x = (x ^ (x >> 16)) * 0x45d9f3bu;
    return int((x ^ (x >> 16)) % 100);
}

void number_text(float v, char* out, size_t size) { std::snprintf(out, size, "%d", int(v)); }
// A host's drum pads: 16 a bank, note 36 is A01, 127 is F12.
void pad_text(float v, char* out, size_t size) {
    const int pad = std::clamp(int(v), 36, 127) - 36;
    std::snprintf(out, size, "%c%02d", 'A' + pad / 16, pad % 16 + 1);
}

struct DrumEuclid final : Effect {
    struct Lane {
        bool sounding = false; // its note, on `key` until end_beats: PAD may have been turned since it started
        int key = 0;
        double end_beats = 0;
        std::atomic<int> lit {-1}; // the step of its ring that sounds, for the screen
    };
    Steps steps {0.25}; // a 1/16, in quarter notes
    std::array<Lane, lanes> lane;
    std::atomic<int> in_hand {0};
    DrumEuclid() { focus = -1; }

    int of(int n, int param) const { return int(value(n * lane_params + param)); }

    // --- The audio thread ---
    void transport(Out& out, uint32_t at, const Transport& t) override {
        const double moved = steps.transport(at, t, rate);
        for (auto& l : lane) {
            l.end_beats += moved;
            if (!steps.playing) stop(out, at, l);
        }
    }
    void run(Out& out, uint32_t until) override {
        while (steps.playing) { // the next frame with an end or a step: its ends first
            const double step = steps.next_frame();
            double at = step;
            for (const auto& l : lane) if (l.sounding) at = std::min(at, steps.frame_of(l.end_beats));
            if (at >= until) break;
            for (auto& l : lane) if (l.sounding && steps.frame_of(l.end_beats) <= at) stop(out, uint32_t(at), l);
            if (step <= at) play_step(out, uint32_t(at));
        }
        steps.ran(until);
    }
    void play_step(Out& out, uint32_t at) {
        std::array<bool, 128> taken {}; // the pads hit at this step: two lanes on one pad are one hit, the first lane's
        for (int n = 0; n < lanes; ++n) {
            auto& l = lane[size_t(n)];
            // The step's number counts from the song's top. Its limit: where a loop ends inside a block, the host says so
            // only in the next one, and the step on the loop's end was played as the one after the loop, not as its top.
            // That is heard with a ring that does not fit the loop, or with CHANCE. A host that sends the loop's range
            // (CLAP loop_start_beats and loop_end_beats, VST2 cycleStartPos and cycleEndPos) lets a plug-in number it
            // as the top; this example does not read them.
            const int count = of(n, STEPS), place = int((steps.next % count + count) % count), key = of(n, PAD);
            if (!euclid(place, count, of(n, HITS), of(n, TURN)) || dice(steps.next, n) >= of(n, CHANCE) || taken[size_t(key)]) continue;
            for (auto& other : lane) if (&other == &l || other.key == key) stop(out, at, other); // still on after a jump
            l.sounding = notes.start(out, at, Event {}, key, of(n, VELOCITY) / 127.0); // not where a note that came in plays
            if (!l.sounding) continue;
            taken[size_t(key)] = true;
            l.key = key;
            l.end_beats = steps.place() + steps.length / 2;
            l.lit.store(place, std::memory_order_relaxed);
        }
        steps.took();
    }
    void stop(Out& out, uint32_t at, Lane& l) {
        if (l.sounding) notes.end_own(out, at, l.key);
        silence(l);
    }
    static void silence(Lane& l) {
        l.sounding = false;
        l.lit.store(-1, std::memory_order_relaxed);
    }
    void end_block(uint32_t frames) override { steps.end_block(frames); }
    void reset() override {
        Effect::reset(); // ends what sounds
        steps.playing = false;
        for (auto& l : lane) silence(l);
    }

    // --- The screen ---
    void knobs(int out[3], bool shift) const override {
        for (int k = 0; k < 3; ++k) out[k] = in_hand.load(std::memory_order_relaxed) * lane_params + (shift ? PAD : STEPS) + k;
    }
    bool input(const sample_screen_input_t* in, bool&) override {
        if (in->kind != SAMPLE_SCREEN_WHEEL && in->kind != SAMPLE_SCREEN_STEP) return false;
        in_hand.store(std::clamp(in_hand.load(std::memory_order_relaxed) + in->value, 0, lanes - 1), std::memory_order_relaxed);
        return true;
    }
    void heading(char* out, size_t size) const override { std::snprintf(out, size, "LANE %d", in_hand.load(std::memory_order_relaxed) + 1); }
    std::array<uint64_t, 4> picture_state() const override {
        std::array<uint64_t, 4> state {uint64_t(in_hand.load(std::memory_order_relaxed))};
        for (size_t n = 0; n < lanes; ++n) state[n + 1] = uint64_t(lane[n].lit.load(std::memory_order_relaxed) + 1);
        return state;
    }
    void picture(Canvas& g, int x, int y, int w, int h, uint32_t colour) const override {
        if (h < 56) return; // no room for a ring around its pad's name
        const int cell = std::min(w / lanes, 102), left = x + (w - cell * lanes) / 2;
        const float size = float(std::min(cell - 6, h)) / 2, dot = size / 9, ring = size - dot - 1; // the lit dot is a pixel larger
        for (int n = 0; n < lanes; ++n) {
            const int cx = left + cell * n + cell / 2, cy = y + h / 2, count = of(n, STEPS), lit = lane[size_t(n)].lit.load(std::memory_order_relaxed);
            const uint32_t shade = n == in_hand.load(std::memory_order_relaxed) ? colour : dim;
            for (int s = 0; s < count; ++s) {
                const float turn = 6.2832f * float(s) / float(count);
                const float dx = std::round(float(cx) + ring * std::sin(turn)), dy = std::round(float(cy) - ring * std::cos(turn));
                const bool plays = euclid(s, count, of(n, HITS), of(n, TURN));
                g.disc(dx, dy, s == lit ? dot + 1 : dot, s == lit ? text : shade);
                if (!plays && s != lit) g.disc(dx, dy, dot - 1, bg);
            }
            char name[8];
            pad_text(value(n * lane_params + PAD), name, sizeof(name));
            g.print(cx - text_width(name) / 2, cy - 7, name, shade);
        }
    }
};
} // namespace

// VST2 cuts the names to 7 characters: the lane's number comes first.
#define LANE(n, pad, hits, turn) \
    {n " Steps", "STEPS", 1, 16, 16, true, number_text}, {n " Hits", "HITS", 0, 16, hits, true, number_text}, {n " Turn", "TURN", 0, 15, turn, true, number_text}, \
    {n " Pad", "PAD", 36, 127, pad, true, pad_text}, {n " Velocity", "VEL", 1, 127, 100, true, number_text}, {n " Chance", "CHANCE", 0, 100, 100, true, percent_text}

const Info info {"Drum Euclid", "sample-plugin-sdk.drum-euclid", ('S' << 24) | ('p' << 16) | ('D' << 8) | 'E', "A MIDI FX: three Euclidean lanes that play a kit's pads",
                 lanes * lane_params, {LANE("1", 36, 4, 0), LANE("2", 37, 2, 12), LANE("3", 38, 8, 0)}};
Effect* make_effect() { return new DrumEuclid; }
