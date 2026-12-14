// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// Octaver: a MIDI FX that changes notes. Each note goes on as it came, with a second one an octave above or below at the
// same frame, and both end together. Octave: up or down. Level: the second one's velocity, a share of the first's.
//
// Its screen: a keyboard of seven octaves with the notes that came in and the ones it added.
#include "midi_fx.h"

#include <cstdio>

namespace {
void octave_text(float v, char* out, size_t size) { std::snprintf(out, size, "%s", v > 0 ? "Up" : "Down"); }
void level_text(float v, char* out, size_t size) { std::snprintf(out, size, "%d %%", int(std::lround(v))); }

struct Octaver final : Effect {
    std::atomic<uint64_t> lit[4] {}; // Notes::keys(), for the screen

    void event(Out& out, const Event& e) override {
        notes.pass(out, e); // the note itself, its end with the second one's, and all else
        if (e.kind == Event::Kind::On) notes.start(out, e.at, e, e.key + (value(0) > 0 ? 12 : -12), e.velocity * value(1) / 100);
    }
    void end_block(uint32_t) override {
        const auto keys = notes.keys();
        for (size_t n = 0; n < 4; ++n) lit[n].store(keys[n], std::memory_order_relaxed);
    }

    std::array<uint64_t, 4> picture_state() const override {
        std::array<uint64_t, 4> keys {};
        for (size_t n = 0; n < 4; ++n) keys[n] = lit[n].load(std::memory_order_relaxed);
        return keys;
    }
    void picture(Canvas& g, int x, int y, int w, int h, uint32_t colour) const override {
        constexpr int first = 24, octaves = 7; // C1 to B7
        static const int white[7] {0, 2, 4, 5, 7, 9, 11}, black[5] {1, 3, 6, 8, 10}, after[5] {1, 2, 4, 5, 6}; // after that many white ones
        const auto keys = picture_state();
        const auto shade = [&](int key, uint32_t off) {
            const uint64_t bit = uint64_t(1) << (key % 64);
            return keys[size_t(key / 64)] & bit ? colour : keys[size_t(2 + key / 64)] & bit ? text : off;
        };
        const int kw = w / (octaves * 7), left = x + (w - kw * octaves * 7) / 2;
        const int legend = h >= 50 ? 24 : 0, kh = h - legend; // what the two colours are, with room for it
        for (int o = 0; o < octaves; ++o) {
            const int at = left + o * 7 * kw, key = first + o * 12;
            for (int n = 0; n < 7; ++n) g.fill(at + n * kw, y, kw - 1, kh, shade(key + white[n], dim));
            for (int n = 0; n < 5; ++n) {
                g.fill(at + after[n] * kw - kw / 2, y, kw - 1, kh * 3 / 5, bg);
                g.fill(at + after[n] * kw - kw / 2, y, kw - 2, kh * 3 / 5 - 1, shade(key + black[n], well));
            }
        }
        if (!legend) return;
        g.fill(left, y + h - 14, 14, 14, colour);
        g.print(left + 20, y + h - 14, "IN", dim);
        g.fill(left + 64, y + h - 14, 14, 14, text);
        g.print(left + 84, y + h - 14, "ADDED", dim);
    }
};
} // namespace

const Info info {"Octaver", "sample-plugin-sdk.octaver", ('S' << 24) | ('p' << 16) | ('O' << 8) | 'c', "A MIDI FX: each note with a second one an octave away",
                 {{"Octave", "OCTAVE", 0, 1, 1, true, octave_text}, {"Level", "LEVEL", 0, 100, 70, false, level_text}}};
Effect* make_effect() { return new Octaver; }
