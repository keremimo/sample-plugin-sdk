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
    double end_beats = 0, start_beats = 0, from_beats = 0; // its end; the last start; where the last block began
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
        // Against where it would be had it gone on. Half a step ahead, or behind where the last block began: it was moved
        // (a locate, a loop). Less is the tempo's change.
        const double expected = beats + (at - base) * per_frame, moved = t.beats - expected, last = expected - from_beats;
        per_frame = std::clamp(t.tempo, 1.0, 999.0) / 60 / rate;
        if (!playing) {
            next = step_from(t.beats);
            start_beats = -1e9; // none yet
        } else if (moved > step_beats / 2 || -moved > std::max(last, step_beats / 16)) {
            next = step_from(t.beats);
            // A host says its place once a block: a loop that came round inside the last one had its top there. A step
            // passed since is played now, unless it was played as the one at the loop's end.
            const double passed = t.beats - double(next - 1) * step_beats;
            if (moved < 0 && passed <= last && std::fabs(expected - start_beats - passed) > step_beats / 16) --next;
            end_beats += moved; // its note lasts as long as it would have
            start_beats += moved;
        }
        playing = true;
        beats = from_beats = t.beats;
        base = at;
    }
    int64_t step_from(double place) const { return int64_t(std::ceil((place - 0.01 * per_frame) / step_beats)); } // the first at or after it
    void run(Out& out, uint32_t until) override {
        while (playing) {
            const double on = frame_of(double(next) * step_beats), off = sounding ? frame_of(end_beats) : on;
            if (std::min(on, off) >= until) break;
            stop(out, uint32_t(std::min(on, off))); // its end, or the next start: after a jump that may come first
            if (off < on) continue;
            Event from; // no note that came in
            sounding = notes.start(out, uint32_t(on), from, int(value(0)), 100 / 127.0);
            start_beats = double(next) * step_beats;
            end_beats = start_beats + value(1) / 100 * step_beats;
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
