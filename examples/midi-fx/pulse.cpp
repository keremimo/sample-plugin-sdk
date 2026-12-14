// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// Pulse: a MIDI FX that plays notes of its own. While the host's transport plays it starts its note on each 1/8, with no
// note coming in; notes that do come in go on as they are. Note: the key. Gate: how much of the 1/8 the note lasts.
//
// Its screen: the bar's eight steps, the one that sounds lit.
#include "midi_fx.h"

#include <cstdio>

namespace {
constexpr double step_beats = 0.5; // an 1/8, in quarter notes
void gate_text(float v, char* out, size_t size) { std::snprintf(out, size, "%d %%", int(std::lround(v))); }

struct Pulse final : Effect {
    // The transport as last heard: the place at frame `base`, and how far a frame moves it.
    bool playing = false;
    uint32_t base = 0, done = 0; // done: the notes before that frame are out
    double beats = 0, per_frame = 0;
    int64_t next = 0;      // the step to play next. Counted, not worked out each block: none is played twice or left out
    bool sounding = false; // its note, until end_beats
    double end_beats = 0;
    std::atomic<int> lit {-1}; // the step that sounds, for the screen

    // The first frame at or after a place, and not before `done`. The hundredth: a place worked out a hair past a frame is
    // that frame's.
    double frame_of(double place) const { return std::max(double(done), base + std::ceil((place - beats) / per_frame - 0.01)); }

    void transport(Out& out, uint32_t at, const Transport& t) override {
        if (!t.playing) {
            stop(out, at);
            playing = false;
            return;
        }
        // Where it would be had it gone on. Half a step off: it was moved (a loop, a locate). Less is the tempo's change.
        // A host says its place once a block, so a loop that comes round inside one is heard of at the next: the step at
        // its end has then been played as the one at its top, and its note lasts as long as it would have.
        const double moved = t.beats - (beats + (at - base) * per_frame);
        per_frame = std::clamp(t.tempo, 1.0, 999.0) / 60 / rate;
        if (!playing || std::fabs(moved) > step_beats / 2) {
            if (playing) end_beats += moved;
            next = int64_t(std::ceil((t.beats - 0.01 * per_frame) / step_beats));
        }
        playing = true;
        beats = t.beats;
        base = at;
    }
    void run(Out& out, uint32_t until) override {
        while (playing) {
            const double on = frame_of(double(next) * step_beats), off = sounding ? frame_of(end_beats) : on;
            if (std::min(on, off) >= until) break;
            if (off <= on) stop(out, uint32_t(off)); // the end before the next start, at one frame too
            if (off < on || on >= until) continue;
            Event from; // no note that came in
            sounding = notes.start(out, uint32_t(on), from, int(value(0)), 100 / 127.0);
            end_beats = (double(next) + value(1) / 100) * step_beats;
            if (sounding) lit.store(int(((next % 8) + 8) % 8), std::memory_order_relaxed);
            ++next;
        }
        done = until;
    }
    void end_block(uint32_t frames) override {
        beats += (frames - base) * per_frame;
        base = done = 0;
    }
    void reset() override {
        Effect::reset();
        playing = sounding = false;
        lit.store(-1, std::memory_order_relaxed);
    }
    void stop(Out& out, uint32_t at) {
        notes.end_own(out, at);
        sounding = false;
        lit.store(-1, std::memory_order_relaxed);
    }

    std::array<uint64_t, 4> picture_state() const override { return {uint64_t(lit.load(std::memory_order_relaxed) + 1)}; }
    void picture(Canvas& g, int x, int y, int w, int h, uint32_t colour) const override {
        const int step = lit.load(std::memory_order_relaxed), cell = w / 8, left = x + (w - cell * 8) / 2;
        for (int n = 0; n < 8; ++n) {
            g.fill(left + n * cell, y, cell - 4, h, well);
            g.fill(left + n * cell, y, int(float(cell - 4) * value(1) / 100), h, n == step ? colour : n % 2 ? frame_line : dim);
        }
    }
};
} // namespace

const Info info {"Pulse", "sample-plugin-sdk.pulse", ('S' << 24) | ('p' << 16) | ('P' << 8) | 'l', "A MIDI FX: a note of its own on each 1/8",
                 {{"Note", "NOTE", 0, 127, 60, true, key_text}, {"Gate", "GATE", 10, 100, 50, false, gate_text}}};
Effect* make_effect() { return new Pulse; }
