// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// Pulse: a MIDI FX that plays notes of its own. While the host's transport plays it starts its note on each 1/8, with no
// note coming in; notes that do come in go on as they are. Note: the key. Gate: how much of the 1/8 the note lasts.
//
// Its screen: the bar's eight steps, the one that sounds lit.
#include "midi_fx.h"

namespace {
struct Pulse final : Effect {
    Steps steps {0.5};     // an 1/8, in quarter notes
    bool sounding = false; // its note, until end_beats
    double end_beats = 0;
    std::atomic<int> lit {-1}; // the step that sounds, for the screen

    void transport(Out& out, uint32_t at, const Transport& t) override {
        end_beats += steps.transport(at, t, rate);
        if (!steps.playing) stop(out, at);
    }
    void run(Out& out, uint32_t until) override {
        while (steps.playing) {
            const double on = steps.next_frame(), off = sounding ? steps.frame_of(end_beats) : on;
            if (std::min(on, off) >= until) break;
            stop(out, uint32_t(std::min(on, off))); // its end, or the next start: after a jump that may come first
            if (off < on) continue;
            Event from; // no note that came in
            sounding = notes.start(out, uint32_t(on), from, int(value(0)), 100 / 127.0);
            end_beats = steps.place() + value(1) / 100 * steps.length;
            if (sounding) lit.store(int(((steps.number() % 8) + 8) % 8), std::memory_order_relaxed);
            steps.took();
        }
        steps.ran(until);
    }
    void end_block(uint32_t frames) override { steps.end_block(frames); }
    void reset() override {
        Effect::reset();
        steps.playing = sounding = false;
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

const Info info {"Pulse", "sample-plugin-sdk.pulse", ('S' << 24) | ('p' << 16) | ('P' << 8) | 'l', "A MIDI FX: a note of its own on each 1/8", 2,
                 {{"Note", "NOTE", 0, 127, 60, true, key_text}, {"Gate", "GATE", 10, 100, 50, false, percent_text}}};
Effect* make_effect() { return new Pulse; }
