// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// The examples' screen (include/sample_screen.h, docs/screens.md): the page or the strip of a chain's slot at the size
// the host gives, with the example's name, its picture and its knobs. Octaver and Pulse have two, on K1 and K2; Minus /
// Plus pick one, the wheel turns it, Push puts it back to its default. Drum Euclid has three at a time, shown as numbers,
// and its own use of the wheel (drum_euclid.cpp). As examples/screen-example, which explains more.
#include "midi_fx.h"

#include <cstdio>
#include <cstring>

void Canvas::fill(int x, int y, int fw, int fh, uint32_t c) {
    for (int j = std::max(0, y); j < std::min(h, y + fh); ++j)
        for (int i = std::max(0, x); i < std::min(w, x + fw); ++i) px[j * stride + i] = c;
}
void Canvas::disc(float cx, float cy, float r, uint32_t c) {
    for (int y = int(cy - r); y <= int(cy + r); ++y)
        for (int x = int(cx - r); x <= int(cx + r); ++x)
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) dot(x, y, c);
}
void Canvas::arc(float cx, float cy, float r, float t, float a0, float a1, uint32_t c) {
    for (int y = int(cy - r - t); y <= int(cy + r + t); ++y)
        for (int x = int(cx - r - t); x <= int(cx + r + t); ++x) {
            float dx = x - cx, dy = y - cy, d = std::sqrt(dx * dx + dy * dy);
            if (std::fabs(d - r) > t / 2) continue;
            float a = std::atan2(dx, -dy);
            if (a >= a0 && a <= a1) dot(x, y, c);
        }
}
void Canvas::line(float x0, float y0, float x1, float y1, uint32_t c) {
    int steps = int(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))) + 1;
    for (int s = 0; s <= steps; ++s) {
        float t = float(s) / float(steps);
        int x = int(std::lround(x0 + (x1 - x0) * t)), y = int(std::lround(y0 + (y1 - y0) * t));
        dot(x, y, c); dot(x, y + 1, c);
    }
}
// 5 x 7 letters at twice their size.
void Canvas::print(int x, int y, const char* s, uint32_t c) {
    static const char* const chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789%.-#";
    static const uint8_t glyphs[][7] {
        {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},
        {31,16,16,30,16,16,16},{14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},{7,2,2,2,2,18,12},
        {17,18,20,24,20,18,17},{16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{17,17,25,21,19,17,17},{14,17,17,17,17,17,14},
        {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},
        {17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},{17,17,17,10,4,4,4},
        {31,1,2,4,8,16,31},{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{31,2,4,2,1,17,14},
        {2,6,10,18,31,2,2},{31,16,30,1,1,17,14},{6,8,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
        {14,17,17,15,1,2,12},{24,25,2,4,8,19,3},{0,0,0,0,0,12,12},{0,0,0,31,0,0,0},{10,10,31,10,31,10,10},
    };
    for (; *s; ++s, x += 12) {
        const char* at = std::strchr(chars, *s);
        if (!at || !*s) continue;
        const uint8_t* g = glyphs[at - chars];
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (g[row] >> (4 - col) & 1) fill(x + col * 2, y + row * 2, 2, 2, c);
    }
}
int text_width(const char* s) { return int(std::strlen(s)) * 12 - 2; }

void key_text(float key, char* out, size_t size) {
    static const char* const names[12] {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int k = int(key);
    std::snprintf(out, size, "%s%d", names[k % 12], k / 12 - 1);
}
void percent_text(float value, char* out, size_t size) { std::snprintf(out, size, "%d %%", int(std::lround(value))); }

namespace {
// A knob: its track, its value's arc in the track's colour, a pointer; the knob in hand underlined; where the pot sits
// marked while the pot has not reached the value (the page's only pickup mark: the host draws none over it).
void knob(Canvas& g, float cx, float cy, float r, float v, uint32_t colour, bool focused, int16_t pot, bool live, const char* label) {
    const float a0 = -2.356f, a1 = 2.356f, at = a0 + (a1 - a0) * v;
    g.disc(cx, cy, r - 4, well);
    g.arc(cx, cy, r, 3, a0, a1, frame_line);
    g.arc(cx, cy, r, 3, a0, at, colour);
    g.line(cx + std::sin(at) * (r * 0.25f), cy - std::cos(at) * (r * 0.25f), cx + std::sin(at) * (r - 6), cy - std::cos(at) * (r - 6), text);
    if (pot >= 0 && !live) { // a ring outside the track, where the pot is
        const float p = a0 + (a1 - a0) * (pot / 127.0f), px = cx + std::sin(p) * (r + 6), py = cy - std::cos(p) * (r + 6);
        g.disc(px, py, 4, text);
        g.disc(px, py, 2, bg);
    }
    g.print(int(cx) - text_width(label) / 2, int(cy + r + 8), label, focused ? text : dim);
    if (focused) g.fill(int(cx) - text_width(label) / 2, int(cy + r + 24), text_width(label), 2, colour);
}

// A value as a number: its label, the number and a bar, with the same mark where the pot sits. 40 pixels tall.
void number(Canvas& g, int cx, int y, int w, float v, const char* shown, uint32_t colour, int16_t pot, bool live, const char* label) {
    const int x = cx - w / 2;
    g.print(cx - text_width(label) / 2, y, label, dim);
    g.print(cx - text_width(shown) / 2, y + 18, shown, text);
    g.fill(x, y + 37, w, 3, frame_line);
    g.fill(x, y + 37, int(float(w) * v), 3, colour);
    if (pot >= 0 && !live) {
        const float px = std::round(float(x) + float(w) * (pot / 127.0f)), py = float(y) + 38;
        g.disc(px, py, 4, text);
        g.disc(px, py, 2, bg);
    }
}

float share(int n, float v) { return (v - info.params[n].min) / (info.params[n].max - info.params[n].min); }
} // namespace

bool Effect::draw(const sample_screen_frame_t* frame) {
    Drawn now;
    now.picture = picture_state();
    shift = frame->shift != 0;
    knobs(now.knobs, shift);
    for (int n = 0; n < info.count; ++n) now.values[n] = value(n);
    for (int k = 0; k < 3; ++k) if (now.knobs[k] >= 0) { now.pots[k] = frame->pots[k]; now.live[k] = frame->pots_live[k]; }
    now.colour = frame->colour & 0xffffffu;
    now.focus = focus;
    if (!frame->redraw_all && now == drawn) return false;
    drawn = now;

    Canvas g {frame->pixels, int(frame->width), int(frame->height), int(frame->stride)};
    g.fill(0, 0, g.w, g.h, bg);
    const auto capitals = [](char* s) { for (; *s; ++s) if (*s >= 'a' && *s <= 'z') *s = char(*s - 32); };
    char shown[24];
    std::snprintf(shown, sizeof(shown), "%s", info.name);
    capitals(shown);
    g.print(10, 8, shown, text);
    heading(shown, sizeof(shown));
    capitals(shown);
    g.print(g.w - 10 - text_width(shown), 8, shown, now.colour);
    // The knobs sit on the area's bottom; the picture takes what is left above them, and is left out when too little is.
    const bool strip = frame->area == SAMPLE_SCREEN_STRIP;
    const float r = strip ? 14 : 18, ky = float(g.h) - (strip ? 48 : 58);
    const bool numbers = focus < 0;
    const int ny = g.h - 48, room = numbers ? ny - 6 - 28 : int(ky - r) - 10 - 32;
    if (numbers) picture(g, 0, 28, g.w, room, now.colour);
    else if (room >= 12) picture(g, 10, 32, g.w - 20, room, now.colour);
    const float gap = std::min(102.0f, float(g.w) / 3.0f); // K1 to K3, where the pots are
    for (int k = 0; k < 3; ++k) {
        const int n = now.knobs[k];
        if (n < 0) continue;
        const float cx = float(g.w) / 2 + gap * float(k - 1), v = share(n, now.values[n]);
        if (numbers) {
            info.params[n].text(now.values[n], shown, sizeof(shown));
            number(g, int(cx), ny, int(gap) - 20, v, shown, now.colour, now.pots[k], now.live[k] != 0, info.params[n].label);
        } else {
            knob(g, cx, ky, r, v, now.colour, n == focus, now.pots[k], now.live[k] != 0, info.params[n].label);
        }
    }
    return true;
}

void Effect::controls(uint32_t ids[3]) const {
    int turns[3];
    knobs(turns, shift);
    for (int k = 0; k < 3; ++k) ids[k] = turns[k] < 0 ? SAMPLE_SCREEN_NO_CONTROL : uint32_t(turns[k]); // both formats' ID is the index
}

bool Effect::input(const sample_screen_input_t* in, bool& changed) {
    const auto& p = info.params[focus];
    changed = in->kind == SAMPLE_SCREEN_WHEEL || in->kind == SAMPLE_SCREEN_PUSH;
    if (in->kind == SAMPLE_SCREEN_WHEEL) set(focus, value(focus) + float(in->value)); // a step, or one per cent
    else if (in->kind == SAMPLE_SCREEN_PUSH) set(focus, p.initial);
    else if (in->kind == SAMPLE_SCREEN_STEP) focus = std::clamp(focus + in->value, 0, info.count - 1);
    else return false;
    return true;
}

bool Effect::wants_draw(uint32_t frames) {
    since_asked += std::min(frames, uint32_t(rate));
    if (since_asked < uint32_t(rate * 0.03)) return false;
    const auto now = picture_state();
    if (now == asked) return false;
    asked = now;
    since_asked = 0;
    return true;
}
