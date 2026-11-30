// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The process companion screens run in (sample_companion.h), and the host's end of it. The helper is a binary that
// calls companion_helper_main(): the host's own binary started again with companion_helper_arg (a main() that checks
// for it first), or tools/companion-helper. It loads one companion library at a time and draws one screen at a time
// (companion_protocol.h). CompanionHost starts it when a screen first needs it, asks it to draw with a time limit, and
// kills it when it crashes, hangs, floods or answers what it should not. Only one thread uses a CompanionHost at a
// time. Linux and macOS.
#pragma once
#include "sample_host/companion_protocol.h"
#include <chrono>
#include <string>
#include <sys/types.h>
#include <vector>

namespace sample_host {

// The argument that makes a host's own binary run as the helper.
constexpr const char* companion_helper_arg = "--sample-companion-helper";

// This process's binary: /proc/self/exe on Linux, its path on macOS.
std::string self_path();

class CompanionHost {
public:
    // `program`: the binary to start; `args`: its arguments after its name.
    explicit CompanionHost(std::string program = self_path(), std::vector<std::string> args = {companion_helper_arg});
    ~CompanionHost();
    CompanionHost(const CompanionHost&) = delete;
    CompanionHost& operator=(const CompanionHost&) = delete;

    // Started, if it is not, with the shared block mapped. False with `why`.
    bool start(std::string& why);
    bool running() const { return pid > 0; }
    companion::Block* block() { return shared; }
    // The screen for `session`, made from `library` with `params` handles, unless it is the one open now (its
    // parameters' copies must be in block() already). False with `why`: the helper is stopped then.
    bool open(uint32_t session, const std::string& library, uint32_t params, std::string& why);
    uint32_t open_session() const { return session_open; }
    // Sends `request` and waits up to `limit` for the answer `answer` (its session's). The screen's own requests that
    // come meanwhile go to requests(). False with `why` (no answer in time, the helper gone, a message out of place):
    // the helper is stopped then.
    bool ask(const companion::Message& request, companion::Op answer, companion::Message& out,
             std::chrono::milliseconds limit, std::string& why);
    // The screen's requests sent between asks (an animation's redraw), without waiting. False: stopped (why).
    bool pump(std::string& why);
    // Edit, Program and Redraw messages received, oldest first, for whoever reads them; cleared by the reader.
    std::vector<companion::Message>& requests() { return got; }
    void close_session(uint32_t session); // its screen destroyed in the helper (no answer)
    void stop();                          // killed and waited for
    // How many datagrams the helper may send for one ask before it counts as a flood.
    static constexpr unsigned flood = 192;

private:
    bool receive(companion::Message& m, int wait_ms, bool& none, std::string& why);
    bool accept(const companion::Message& m, std::string& why);
    std::string program;
    std::vector<std::string> args;
    pid_t pid = -1;
    int socket = -1;
    companion::Block* shared = nullptr;
    uint32_t session_open = 0;
    uint32_t params_open = 0;
    std::vector<companion::Message> got;
};

// The helper's own main: the socket on fd 3, the shared block on fd 4. It looks up SAMPLE_COMPANION_ENTRY in a
// library, then each name in `other_entries` (a null-terminated list, or null), for libraries built against an
// earlier header with the same table (Melodee's: "melodee_companion_entry"). Returns when the host goes.
int companion_helper_main(const char* const* other_entries = nullptr);

} // namespace sample_host
