// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A companion screen (sample_companion.h) for one plug-in instance. It keeps the copies of the plug-in's parameters
// the screen reads, read through CompanionPlugin on the host's screen thread (never the audio thread), and hands them
// to the helper process (companion_host.h) with each draw. What the screen asks for (a value, a program) waits in
// take() for the host, which makes the change as a pot turn does. A screen that crashes, hangs or misbehaves stops for
// good: running() turns false and the host shows its own pages again.
#pragma once
#include "sample_host/companion_package.h"
#include "sample_host/companion_protocol.h"
#include <sample_screen.h>
#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace sample_host {

class CompanionHost;

// The plug-in as the session reads it, by the plug-in's own parameter index. Called on the screen thread only.
class CompanionPlugin {
public:
    virtual ~CompanionPlugin() = default;
    virtual int param_count() const = 0;
    virtual std::string param_name(int index) const = 0;
    virtual float param_default(int index) const = 0;   // 0..1
    virtual int param_positions(int index) const = 0;   // how many positions it has; 0 continuous or not said
    virtual float param_value(int index) const = 0;     // 0..1
    virtual std::string param_text(int index, float value) const = 0;
    virtual int program_count() const = 0;
    virtual int current_program() const = 0;            // -1 none
    virtual std::string program_name(int program) const = 0;
};

// A package found by the host, matched to a plug-in instance.
struct CompanionPackage {
    std::string folder;  // its folder's name
    std::string library; // the library the helper loads (a copy, where the host copies plug-ins)
    CompanionManifest manifest;
};

// What a companion asked for: a parameter's value, or a program (the plug-in's own number for it).
struct CompanionRequest {
    bool program = false;
    int index = 0;   // a parameter's index, or the program
    float value = 0; // 0..1
};

class CompanionSession {
public:
    // `session`: a number no other screen in this run has.
    CompanionSession(const CompanionPlugin& plugin, CompanionHost& host, CompanionPackage package, uint32_t session);

    bool running() const { return !stopped.load(std::memory_order_acquire); }
    // As sample_screen_t's draw() and input(): `changed` / `used` set. Returns false only while it cannot run now.
    bool draw(const sample_screen_frame_t& frame, bool& changed);
    bool input(const sample_screen_input_t& input, bool& used);
    // The parameters K1-K3 turn, as the plug-in numbers them, -1 none.
    std::array<int, 3> controls() const { return turns; }
    // It asked for a draw since the last call, or a copy moved.
    bool take_redraw();

    // The requests waiting (any thread): the newest value for each parameter, the last program asked for.
    void take(std::vector<CompanionRequest>& out);
    const CompanionPackage& package() const { return pack; }
    std::string stop_reason() const;
    // Its screen destroyed in the helper (the screen thread kept out).
    void close();

    static constexpr auto draw_limit = std::chrono::milliseconds(500); // a draw takes 2 ms; past this it counts as hung
    static constexpr auto refresh_gap = std::chrono::milliseconds(50); // the copies read again twenty times a second

private:
    bool fail(const std::string& why);
    bool ensure_open(bool& fresh);
    bool refresh(bool texts);
    void write_block();
    bool collect();
    template <class Fill> bool send(companion::Op op, companion::Op answer, Fill fill, companion::Message& reply);

    const CompanionPlugin& plugin;
    CompanionHost& host;
    const CompanionPackage pack;
    const uint32_t session;
    std::vector<int> indices;                        // by handle: the plug-in's parameter, -1 none
    std::vector<sample_companion_param_t> copies;    // by handle (screen thread)
    sample_companion_program_t program {};
    int program_total = 1;
    std::array<int, 3> turns {-1, -1, -1};
    std::chrono::steady_clock::time_point refreshed {};
    std::atomic<bool> redraw {true}, stopped {false};
    mutable std::mutex requests_lock; // the two below and `reason`
    std::map<int, float> edits;       // by parameter index
    int picked = -1;
    std::string reason;
};

} // namespace sample_host
