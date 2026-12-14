// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Steps (examples/midi-fx/midi_fx.h) with a host whose place does not move at its tempo. Prints "steps ok".
#include "../examples/midi-fx/midi_fx.h"

#include <cstdio>

namespace {
// A place with 75 % swing: the first 1/16 of each two lasts three times as long as the second, so the place moves at two
// thirds of the tempo, then at twice the tempo.
double swung(double beats) {
    const double pair = std::floor(beats / 0.5) * 0.5, x = beats - pair;
    return pair + (x < 0.375 ? x / 1.5 : 0.25 + (x - 0.375) * 2);
}
} // namespace

int main() {
    int failures = 0;
    constexpr uint32_t block = 128;
    for (const double length : {0.125, 0.0625, 0.25}) // 1/32, 1/64 and 1/16
        for (const double rate : {44100.0, 48000.0})
            for (const double tempo : {60.0, 90.0, 97.0, 120.0, 133.0, 174.0, 200.0}) {
                Steps steps {length};
                int64_t taken = 0;
                bool once = true;
                double place = 0;
                for (double frame = 0; frame < rate * 20; frame += block) {
                    place = swung(frame * tempo / 60 / rate);
                    steps.transport(0, {true, place, tempo}, rate);
                    for (; steps.next_frame() < block; ++taken) {
                        once = once && steps.next == taken;
                        steps.took();
                    }
                    steps.ran(block);
                    steps.end_block(block);
                }
                if (once && double(taken) * length >= place) continue;
                std::fprintf(stderr, "steps of %g at %g BPM, %g Hz: %lld taken of %g\n", length, tempo, rate, (long long) taken, std::ceil(place / length));
                ++failures;
            }
    if (failures) { std::printf("steps: %d failed\n", failures); return 1; }
    std::printf("steps ok\n");
    return 0;
}
