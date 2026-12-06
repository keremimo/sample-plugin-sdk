// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The host's side of sample_screen.h, for a host's own CLAP and VST2 code: finding a plug-in's screen, answering the
// plug-in's calls back, and getting the picture to an RGB565 panel. Header only, no CLAP or VST2 headers needed: the
// plug-in types are template parameters. docs/hosting.md shows where each call goes.
#pragma once
#include <sample_screen.h>
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace sample_host {

// A screen table with every call: anything else counts as no screen.
inline bool screen_complete(const sample_screen_t* screen) {
    return screen && screen->draw && screen->input && screen->controls;
}

// CLAP: the plug-in's screen, from its get_extension(); null none. `Plugin`: clap_plugin_t.
template <class Plugin> const sample_screen_t* clap_screen(const Plugin* plugin) {
    if (!plugin || !plugin->get_extension) return nullptr;
    auto* screen = static_cast<const sample_screen_t*>(plugin->get_extension(plugin, SAMPLE_SCREEN_CLAP));
    return screen_complete(screen) ? screen : nullptr;
}

// CLAP: whether the host's get_extension(id) is asking for the screen host table (return a sample_screen_host_t).
inline bool clap_screen_host_id(const char* id) { return id && !std::strcmp(id, SAMPLE_SCREEN_CLAP_HOST); }
// CLAP: whether it is asking for version 2 of it (return a sample_screen_host_2_t). A host with pad lights may answer
// both IDs with one sample_screen_host_2_t: version 1's calls are its first two.
inline bool clap_screen_host_2_id(const char* id) { return id && !std::strcmp(id, SAMPLE_SCREEN_CLAP_HOST_2); }

// VST2: the plug-in's screen; null none. `dispatch(opcode, index, value, ptr)` calls the plug-in's dispatcher. The
// vendor call is made only after the plug-in said it has a screen, so another plug-in's answer to it is never taken.
template <class Dispatch> const sample_screen_t* vst2_screen(Dispatch dispatch) {
    constexpr int32_t effCanDo = 51, effVendorSpecific = 50;
    if (dispatch(effCanDo, 0, intptr_t(0), (void*) SAMPLE_SCREEN_VST2_CANDO) != 1) return nullptr;
    auto* screen = reinterpret_cast<const sample_screen_t*>(dispatch(effVendorSpecific, int32_t(SAMPLE_SCREEN_VST2), intptr_t(0), nullptr));
    return screen_complete(screen) ? screen : nullptr;
}

// VST2: the host's audioMasterCanDo (37) answer for `text`: 1 for the screen, for keys when `keys` (the host hands
// MUTE and ERASE to a page) and for pad lights when `pads`; 0 for anything else, so the host's other answers stay its
// own.
inline intptr_t vst2_host_can_do(const char* text, bool keys, bool pads = false) {
    if (!text) return 0;
    if (!std::strcmp(text, SAMPLE_SCREEN_VST2_CANDO)) return 1;
    if (keys && !std::strcmp(text, SAMPLE_SCREEN_VST2_KEYS_CANDO)) return 1;
    if (pads && !std::strcmp(text, SAMPLE_SCREEN_VST2_PADS_CANDO)) return 1;
    return 0;
}

// VST2: what a plug-in's audioMasterVendorSpecific (35) call is.
enum class Vst2ScreenCall { None, Redraw, Keys, Pads };
inline Vst2ScreenCall vst2_host_vendor(int32_t index) {
    if (index == int32_t(SAMPLE_SCREEN_VST2)) return Vst2ScreenCall::Redraw; // value: SAMPLE_SCREEN_RUN or 0
    if (index == int32_t(SAMPLE_SCREEN_VST2_KEYS)) return Vst2ScreenCall::Keys; // value: SAMPLE_SCREEN_KEY_ bits
    if (index == int32_t(SAMPLE_SCREEN_VST2_PADS)) return Vst2ScreenCall::Pads; // ptr: 16 colours, or null
    return Vst2ScreenCall::None;
}

// Whether a host may give `area` (SAMPLE_SCREEN_PAGE or _STRIP) at `width` x `height`: sample_screen.h's limits.
inline bool screen_size_ok(uint32_t area, uint32_t width, uint32_t height) {
    const uint32_t least = area == SAMPLE_SCREEN_STRIP ? SAMPLE_SCREEN_MIN_STRIP_HEIGHT : SAMPLE_SCREEN_MIN_PAGE_HEIGHT;
    return (area == SAMPLE_SCREEN_PAGE || area == SAMPLE_SCREEN_STRIP) && width >= SAMPLE_SCREEN_MIN_WIDTH
        && width <= SAMPLE_SCREEN_MAX_WIDTH && height >= least && height <= SAMPLE_SCREEN_MAX_HEIGHT;
}

// The pots as a frame gives them: where each sits (0..127, -1 not known) and whether it drives its value yet.
inline void frame_pots(sample_screen_frame_t& frame, const int pots[3], const bool live[3]) {
    for (unsigned k = 0; k < 3; ++k) {
        frame.pots[k] = int16_t(std::clamp(pots[k], -1, 127));
        frame.pots_live[k] = live[k] ? 1 : 0;
    }
}

// A changed rectangle, in pixels; empty when w or h is 0.
struct ScreenRect {
    unsigned x = 0, y = 0, w = 0, h = 0;
    bool empty() const { return !w || !h; }
};

// The rectangle where `now` differs from `before` (both `width` x `height`, `stride` pixels a row, 0x00RRGGBB, the
// top byte ignored).
inline ScreenRect changed_rect(const uint32_t* now, const uint32_t* before, unsigned width, unsigned height, unsigned stride) {
    unsigned x0 = width, y0 = height, x1 = 0, y1 = 0;
    for (unsigned y = 0; y < height; ++y) {
        const uint32_t* a = now + size_t(y) * stride;
        const uint32_t* b = before + size_t(y) * stride;
        for (unsigned x = 0; x < width; ++x)
            if ((a[x] ^ b[x]) & 0xffffffu) {
                x0 = std::min(x0, x); x1 = std::max(x1, x + 1);
                y0 = std::min(y0, y); y1 = std::max(y1, y + 1);
            }
    }
    if (x1 <= x0 || y1 <= y0) return {};
    return {x0, y0, x1 - x0, y1 - y0};
}

// One pixel as the MPC Sample's panel takes it.
inline uint16_t rgb565(uint32_t rgb) {
    return uint16_t(((rgb >> 8) & 0xf800u) | ((rgb >> 5) & 0x07e0u) | ((rgb >> 3) & 0x001fu));
}

// `rect` of `pixels` into `out` (the panel's buffer, `out_stride` a row), each pixel at the same place.
inline void to_rgb565(const uint32_t* pixels, unsigned stride, ScreenRect rect, uint16_t* out, unsigned out_stride) {
    for (unsigned y = rect.y; y < rect.y + rect.h; ++y)
        for (unsigned x = rect.x; x < rect.x + rect.w; ++x) out[size_t(y) * out_stride + x] = rgb565(pixels[size_t(y) * stride + x]);
}

} // namespace sample_host
