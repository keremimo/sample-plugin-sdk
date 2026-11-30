// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A companion screen that misbehaves on purpose, for tests/run.sh: the environment's SAMPLE_FIXTURE says
// how, at its second draw. ok: draws a band and asks for nothing; crash; exit; hang; flood (thousands of datagrams);
// garbage (a datagram of the wrong size); badedit (an edit for a handle it does not list); edit (asks for handle 1 at
// 0.25); abi (refuses the host).
#include <sample_host/companion_protocol.h>
#include <sample_companion.h>
#include <cstdlib>
#include <cstring>
#include <new>
#include <sys/socket.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 // macOS: the helper ignores SIGPIPE
#endif

namespace {
struct Fixture { const sample_companion_host_t* host; int draws = 0; };
const char* mode() { const char* m = std::getenv("SAMPLE_FIXTURE"); return m ? m : "ok"; }
bool is(const char* m) { return !std::strcmp(mode(), m); }
void raw(sample_host::companion::Op op, int32_t a) {
    sample_host::companion::Message m;
    m.op = uint32_t(op);
    m.session = 0; // filled below from what the host's last message was is not known here: use a likely one
    m.a = a;
    for (uint32_t session = 1; session <= 2; ++session) {
        m.session = session;
        send(sample_host::companion::helper_socket_fd, &m, sizeof(m), MSG_NOSIGNAL | MSG_DONTWAIT);
    }
}

void* create(const sample_companion_host_t* host) { return new (std::nothrow) Fixture {host}; }
void destroy(void* s) { delete static_cast<Fixture*>(s); }
bool draw(void* s, const sample_screen_frame_t* f) {
    auto& x = *static_cast<Fixture*>(s);
    for (uint32_t y = 0; y < f->height; ++y)
        for (uint32_t c = 0; c < f->width; ++c) f->pixels[y * f->stride + c] = y < 20 ? 0x3060a0 : 0x101010;
    if (++x.draws < 2) return true;
    if (is("crash")) { volatile int* nowhere = nullptr; *nowhere = 1; }
    if (is("exit")) _exit(0);
    if (is("hang")) for (;;) pause();
    if (is("flood")) for (int n = 0; n < 5000; ++n) raw(sample_host::companion::Op::Redraw, 0);
    if (is("garbage")) send(sample_host::companion::helper_socket_fd, "xy", 2, MSG_NOSIGNAL);
    if (is("badedit")) raw(sample_host::companion::Op::Edit, 9999);
    if (is("edit")) x.host->set(x.host->host, 1, 0.25f);
    return true;
}
bool input(void*, const sample_screen_input_t*) { return true; }
void controls(void*, uint32_t handles[3]) { handles[0] = 13; handles[1] = 14; handles[2] = SAMPLE_SCREEN_NO_CONTROL; }
const sample_companion_t table {SAMPLE_COMPANION_ABI, sizeof(sample_companion_t), create, destroy, draw, input, controls, nullptr};
} // namespace

extern "C" __attribute__((visibility("default"))) const sample_companion_t* sample_companion_entry(uint32_t) {
    return is("abi") ? nullptr : &table;
}
