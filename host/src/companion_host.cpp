// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "sample_host/companion_host.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <new>
#include <poll.h>
#include <sched.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char** environ;

namespace sample_host {
using companion::Block;
using companion::Message;
using companion::Op;

namespace {
std::string error_text(const char* what) { return std::string(what) + ": " + std::strerror(errno); }

// A killed helper that had not gone yet (waitpid would have waited): reaped later.
std::vector<pid_t> unreaped;
void reap() {
    unreaped.erase(std::remove_if(unreaped.begin(), unreaped.end(), [](pid_t p) {
        int status = 0;
        pid_t r = waitpid(p, &status, WNOHANG);
        return r == p || (r < 0 && errno == ECHILD);
    }), unreaped.end());
}
#ifdef __linux__
constexpr int send_flags = MSG_NOSIGNAL;
constexpr int trunc_flag = MSG_TRUNC;
#else
constexpr int send_flags = 0; // SO_NOSIGPIPE on the socket instead
constexpr int trunc_flag = 0;
#endif

[[maybe_unused]] void no_sigpipe(int fd) {
#ifdef SO_NOSIGPIPE
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
    (void) fd;
#endif
}

// A socket pair keeping each message whole: SOCK_SEQPACKET on Linux, datagrams where there is none (macOS).
int message_pair(int pair[2]) {
#ifdef __linux__
    return socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair);
#else
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) != 0) return -1;
    for (int k = 0; k < 2; ++k) { fcntl(pair[k], F_SETFD, FD_CLOEXEC); no_sigpipe(pair[k]); }
    return 0;
#endif
}

// An anonymous shared memory file: a memfd on Linux, else a POSIX shared memory object unlinked at once.
int shared_file() {
#if defined(__linux__) && defined(SYS_memfd_create)
    return int(syscall(SYS_memfd_create, "sample-companion", 1u /* MFD_CLOEXEC */));
#else
    static unsigned count = 0;
    char name[64];
    std::snprintf(name, sizeof(name), "/sample-companion-%d-%u", int(getpid()), ++count);
    const int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd >= 0) { shm_unlink(name); fcntl(fd, F_SETFD, FD_CLOEXEC); }
    return fd;
#endif
}
} // namespace

std::string self_path() {
#ifdef __APPLE__
    char path[4096];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) == 0) return path;
    return {};
#else
    return "/proc/self/exe";
#endif
}

CompanionHost::CompanionHost(std::string binary, std::vector<std::string> arguments)
    : program(std::move(binary)), args(std::move(arguments)) {}

CompanionHost::~CompanionHost() { stop(); }

bool CompanionHost::start(std::string& why) {
    if (running()) return true;
    reap();
    int pair[2] {-1, -1};
    if (message_pair(pair) != 0) { why = error_text("socket"); return false; }
    const int fd = shared_file();
    if (fd < 0 || ftruncate(fd, sizeof(Block)) != 0) {
        why = error_text("shared memory");
        if (fd >= 0) close(fd);
        close(pair[0]); close(pair[1]);
        return false;
    }
    void* mapped = mmap(nullptr, sizeof(Block), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mapped == MAP_FAILED) {
        why = error_text("mmap");
        close(fd); close(pair[0]); close(pair[1]);
        return false;
    }
    shared = new (mapped) Block();
    // The child's two, above anything the file actions write, so neither dup2 overwrites the other.
    const int child_socket = fcntl(pair[1], F_DUPFD_CLOEXEC, 64), child_block = fcntl(fd, F_DUPFD_CLOEXEC, 64);
    close(pair[1]);
    close(fd);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, child_socket, companion::helper_socket_fd);
    posix_spawn_file_actions_adddup2(&actions, child_block, companion::helper_block_fd);
    // Normal scheduling and signals, whatever the thread that starts it has. posix_spawn, not fork(): no copy of the
    // host's page tables (a real-time host may hold its memory locked).
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    short flags = POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK;
#ifdef POSIX_SPAWN_SETSCHEDULER
    sched_param normal {};
    posix_spawnattr_setschedpolicy(&attributes, SCHED_OTHER);
    posix_spawnattr_setschedparam(&attributes, &normal);
    flags |= POSIX_SPAWN_SETSCHEDULER;
#endif
    sigset_t all, none;
    sigfillset(&all);
    sigdelset(&all, SIGKILL);
    sigdelset(&all, SIGSTOP);
    sigemptyset(&none);
    posix_spawnattr_setsigdefault(&attributes, &all);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setflags(&attributes, flags);
    std::vector<const char*> argv {program.c_str()};
    for (const auto& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    pid_t child = -1;
    const int spawned = posix_spawn(&child, program.c_str(), &actions, &attributes, const_cast<char* const*>(argv.data()), environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    if (child_socket >= 0) close(child_socket);
    if (child_block >= 0) close(child_block);
    if (spawned != 0 || child_socket < 0 || child_block < 0) {
        why = "the screen's process did not start: " + std::string(std::strerror(spawned ? spawned : EBADF));
        if (spawned == 0) { kill(child, SIGKILL); unreaped.push_back(child); }
        close(pair[0]);
        munmap(shared, sizeof(Block));
        shared = nullptr;
        return false;
    }
    pid = child;
    socket = pair[0];
    session_open = 0;
    params_open = 0;
    got.clear();
    return true;
}

void CompanionHost::stop() {
    if (socket >= 0) { close(socket); socket = -1; }
    if (pid > 0) {
        kill(pid, SIGKILL);
        bool gone = false;
        for (int i = 0; i < 20 && !gone; ++i) { // it dies at once unless the kernel holds it (a card read)
            int status = 0;
            pid_t r = waitpid(pid, &status, WNOHANG);
            gone = r == pid || (r < 0 && errno == ECHILD);
            if (!gone) usleep(5000);
        }
        if (!gone) unreaped.push_back(pid);
        pid = -1;
    }
    if (shared) { munmap(shared, sizeof(Block)); shared = nullptr; }
    session_open = 0;
    params_open = 0;
    got.clear();
}

bool CompanionHost::open(uint32_t session, const std::string& library, uint32_t params, std::string& why) {
    if (running() && session_open == session && session) return true;
    if (library.size() >= sizeof(Message::text)) { why = "the library's path is too long"; return false; }
    if (!start(why)) return false;
    shared->param_count = std::min<uint32_t>(params, companion::max_params);
    Message m;
    m.op = uint32_t(Op::Open);
    m.session = session;
    m.a = int32_t(params);
    companion::put_text(m.text, sizeof(m.text), library.c_str());
    Message answer;
    if (!ask(m, Op::Opened, answer, std::chrono::milliseconds(3000), why)) return false; // a library's load: longer
    if (answer.a != 1) {
        answer.text[sizeof(answer.text) - 1] = 0;
        why = answer.text[0] ? answer.text : "the screen could not be made";
        session_open = 0;
        return false;
    }
    session_open = session;
    params_open = shared->param_count;
    return true;
}

void CompanionHost::close_session(uint32_t session) {
    if (!running() || session_open != session || !session) return;
    Message m;
    m.op = uint32_t(Op::Close);
    m.session = session;
    if (send(socket, &m, sizeof(m), send_flags | MSG_DONTWAIT) != ssize_t(sizeof(m))) { stop(); return; }
    session_open = 0;
}

bool CompanionHost::receive(Message& m, int wait_ms, bool& none, std::string& why) {
    none = false;
    pollfd p {socket, POLLIN, 0};
    const int r = poll(&p, 1, std::max(wait_ms, 0));
    if (r < 0 && errno == EINTR) { none = true; return true; }
    if (r < 0) { why = error_text("poll"); return false; }
    if (r == 0) { none = true; return true; }
    if (!(p.revents & POLLIN)) { why = "the screen's process stopped"; return false; }
    const ssize_t n = recv(socket, &m, sizeof(m), MSG_DONTWAIT | trunc_flag);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) { none = true; return true; }
    if (n == 0) { why = "the screen's process stopped"; return false; }
    if (n != ssize_t(sizeof(m))) { why = n < 0 ? error_text("recv") : "the screen sent a message the host cannot read"; return false; }
    return true;
}

// A request of the screen's own: kept for the screen's reader, unless it is not one (out of place, or too many).
bool CompanionHost::accept(const Message& m, std::string& why) {
    if (m.op != uint32_t(Op::Edit) && m.op != uint32_t(Op::Program) && m.op != uint32_t(Op::Redraw)) {
        why = "the screen sent a message out of place";
        return false;
    }
    if (m.op == uint32_t(Op::Edit) && !std::isfinite(m.value)) { why = "the screen asked for a value that is not a number"; return false; }
    if (m.session != session_open) return true; // an earlier screen's, late: dropped
    if (got.size() >= 4 * size_t(flood)) { why = "the screen sent too many requests"; return false; }
    got.push_back(m);
    return true;
}

bool CompanionHost::ask(const Message& request, Op answer, Message& out, std::chrono::milliseconds limit, std::string& why) {
    if (!running()) { why = "the screen's process is not running"; return false; }
    if (send(socket, &request, sizeof(request), send_flags) != ssize_t(sizeof(request))) {
        why = "the screen's process stopped";
        stop();
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + limit;
    unsigned count = 0;
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (left < 0) { why = "the screen did not answer in time"; stop(); return false; }
        Message m;
        bool none = false;
        if (!receive(m, int(std::min<long long>(left, 1000)), none, why)) { stop(); return false; }
        if (none) continue;
        if (++count > flood) { why = "the screen sent too many requests"; stop(); return false; }
        if (m.op == uint32_t(answer)) {
            if (m.session != request.session) { why = "the screen answered for another screen"; stop(); return false; }
            out = m;
            return true;
        }
        if (!accept(m, why)) { stop(); return false; }
    }
}

bool CompanionHost::pump(std::string& why) {
    if (!running()) return true;
    for (unsigned count = 0;; ++count) {
        if (count > flood) { why = "the screen sent too many requests"; stop(); return false; }
        Message m;
        bool none = false;
        if (!receive(m, 0, none, why)) { stop(); return false; }
        if (none) return true;
        if (!accept(m, why)) { stop(); return false; }
    }
}

// --- The helper's side ---

namespace {
Block* helper_block = nullptr;
uint32_t helper_session = 0;
bool in_call = false;     // a host function asks for something only inside the screen's calls
unsigned sent_in_call = 0; // and only so many times in one call (the host stops a screen past its own limit)
// A value the screen asked for, given back as the parameter's value until the host's copy moves from where it was
// (the host made the change, or something else did) or a while has passed: so two wheel detents in a row add up.
struct Asked { float value = 0, was = 0; std::chrono::steady_clock::time_point at {}; bool on = false; };
Asked asked[companion::max_params];
constexpr auto asked_for = std::chrono::milliseconds(500);

void tell(Message& m) {
    m.session = helper_session;
    if (++sent_in_call > CompanionHost::flood / 2) return;
    send(companion::helper_socket_fd, &m, sizeof(m), send_flags | MSG_DONTWAIT);
}
bool host_param(const void*, uint32_t handle, sample_companion_param_t* out) {
    if (!helper_block || !out || handle >= helper_block->param_count || handle >= companion::max_params) return false;
    *out = helper_block->params[handle];
    out->name[sizeof(out->name) - 1] = 0;
    out->text[sizeof(out->text) - 1] = 0;
    auto& a = asked[handle];
    if (a.on && (out->value != a.was || std::chrono::steady_clock::now() - a.at > asked_for)) a.on = false;
    if (a.on) out->value = a.value;
    return true;
}
void host_set(const void*, uint32_t handle, float value) {
    if (!in_call || !helper_block || handle >= helper_block->param_count || !std::isfinite(value)) return;
    Message m;
    m.op = uint32_t(Op::Edit);
    m.a = int32_t(handle);
    m.value = std::clamp(value, 0.0f, 1.0f);
    auto& a = asked[handle];
    if (!a.on) a.was = helper_block->params[handle].value;
    a = {m.value, a.was, std::chrono::steady_clock::now(), true};
    tell(m);
}
void host_program(const void*, sample_companion_program_t* out) {
    if (!out || !helper_block) return;
    *out = helper_block->program;
    out->name[sizeof(out->name) - 1] = 0;
}
void host_select_program(const void*, int32_t program) {
    if (!in_call) return;
    Message m;
    m.op = uint32_t(Op::Program);
    m.a = program;
    tell(m);
}
void host_redraw(const void*) {
    Message m;
    m.op = uint32_t(Op::Redraw);
    tell(m);
}
const void* host_extension(const void*, const char*) { return nullptr; }

void close_other_files() {
#if defined(__linux__) && defined(SYS_close_range)
    if (syscall(SYS_close_range, 5u, ~0u, 0u) == 0) return;
#endif
#ifdef __linux__
    const char* folder = "/proc/self/fd";
#else
    const char* folder = "/dev/fd";
#endif
    if (DIR* d = opendir(folder)) {
        std::vector<int> open;
        while (dirent* e = readdir(d)) {
            int fd = std::atoi(e->d_name);
            if (fd > companion::helper_block_fd && fd != dirfd(d)) open.push_back(fd);
        }
        closedir(d);
        for (int fd : open) close(fd);
    }
}
// What it holds now, plus `room` for a screen's own memory.
void limit_memory(size_t room) {
#ifdef __linux__
    size_t data_kb = 0;
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        while (std::fgets(line, sizeof(line), f))
            if (!std::strncmp(line, "VmData:", 7)) data_kb = size_t(std::strtoull(line + 7, nullptr, 10));
        std::fclose(f);
    }
    rlimit data {};
    data.rlim_cur = data.rlim_max = rlim_t(data_kb * 1024 + room);
    setrlimit(RLIMIT_DATA, &data);
#else
    (void) room; // macOS: no data limit that works
#endif
    rlimit core {0, 0};
    setrlimit(RLIMIT_CORE, &core);
}
sample_companion_entry_t find_entry(void* library, const char* const* other_entries) {
    if (auto entry = reinterpret_cast<sample_companion_entry_t>(dlsym(library, SAMPLE_COMPANION_ENTRY))) return entry;
    for (auto name = other_entries; name && *name; ++name)
        if (auto entry = reinterpret_cast<sample_companion_entry_t>(dlsym(library, *name))) return entry;
    return nullptr;
}
} // namespace

int companion_helper_main(const char* const* other_entries) {
#ifdef __linux__
    prctl(PR_SET_PDEATHSIG, SIGKILL); // gone with the host
#endif
    if (getppid() == 1) return 1;
#ifdef __linux__
    prctl(PR_SET_NAME, "sample-screen", 0, 0, 0);
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
#endif
    close_other_files();
#ifdef __linux__
    sched_param normal {};
    sched_setscheduler(0, SCHED_OTHER, &normal);
#endif
    setpriority(PRIO_PROCESS, 0, 10);
    std::signal(SIGPIPE, SIG_IGN);
    void* mapped = mmap(nullptr, sizeof(Block), PROT_READ | PROT_WRITE, MAP_SHARED, companion::helper_block_fd, 0);
    close(companion::helper_block_fd);
    if (mapped == MAP_FAILED) return 2;
    helper_block = static_cast<Block*>(mapped);
    if (helper_block->magic != companion::magic || helper_block->version != companion::layout_version || helper_block->size != sizeof(Block))
        return 3;
    limit_memory(size_t(128) << 20);
    const int socket = companion::helper_socket_fd;
    void* library = nullptr;
    std::string loaded;
    const sample_companion_t* api = nullptr;
    void* screen = nullptr;
    sample_companion_host_t host {};
    host.abi = SAMPLE_COMPANION_ABI;
    host.size = sizeof(host);
    host.host = nullptr;
    host.param = host_param;
    host.set = host_set;
    host.program = host_program;
    host.select_program = host_select_program;
    host.redraw = host_redraw;
    host.extension = host_extension;
    auto destroy = [&] {
        if (screen && api && api->destroy) { in_call = true; api->destroy(screen); in_call = false; }
        screen = nullptr;
    };
    for (;;) {
        Message m;
        const ssize_t n = recv(socket, &m, sizeof(m), 0);
        if (n < 0 && errno == EINTR) continue;
        if (n != ssize_t(sizeof(m))) break; // the host gone, or not a host
        Message reply;
        reply.session = m.session;
        switch (Op(m.op)) {
        case Op::Open: {
            destroy();
            for (auto& a : asked) a.on = false;
            m.text[sizeof(m.text) - 1] = 0;
            reply.op = uint32_t(Op::Opened);
            std::string why;
            if (loaded != m.text) {
                if (library) { dlclose(library); library = nullptr; }
                api = nullptr;
                loaded.clear();
                library = dlopen(m.text, RTLD_NOW | RTLD_LOCAL);
                if (!library) {
                    const char* e = dlerror();
                    why = e ? e : "it does not load";
                } else if (auto entry = find_entry(library, other_entries); !entry) {
                    why = "it exports no " SAMPLE_COMPANION_ENTRY;
                } else if (!(api = entry(SAMPLE_COMPANION_ABI))) {
                    why = "it does not run on this host";
                } else if (api->abi < 1 || api->size < offsetof(sample_companion_t, extension) || !api->create || !api->destroy
                           || !api->draw || !api->input || !api->controls) {
                    why = "its table is incomplete";
                }
                if (!why.empty()) {
                    api = nullptr;
                    if (library) dlclose(library);
                    library = nullptr;
                } else {
                    loaded = m.text;
                }
            }
            helper_session = m.session;
            host.param_count = std::min<uint32_t>(helper_block->param_count, companion::max_params);
            if (why.empty()) {
                in_call = true;
                sent_in_call = 0;
                screen = api->create(&host);
                in_call = false;
                if (!screen) why = "the screen could not be made";
            }
            reply.a = why.empty() ? 1 : 0;
            companion::put_text(reply.text, sizeof(reply.text), why.c_str());
            break;
        }
        case Op::Draw: {
            reply.op = uint32_t(Op::Drawn);
            if (!screen || m.session != helper_session) break;
            sample_screen_frame_t f {};
            f.pixels = helper_block->pixels;
            // The host's size, kept inside the block's picture (rows of companion::width).
            f.width = std::clamp<uint32_t>(m.columns, 1, companion::width);
            f.height = std::clamp<uint32_t>(m.rows, 1, companion::height);
            f.stride = companion::width;
            f.area = m.area;
            f.redraw_all = m.redraw_all;
            f.colour = m.colour;
            f.time_ms = m.time_ms;
            f.playing = m.playing;
            f.shift = m.shift;
            for (unsigned k = 0; k < 3; ++k) { f.pots[k] = m.pots[k]; f.pots_live[k] = m.pots_live[k]; }
            in_call = true;
            sent_in_call = 0;
            reply.a = api->draw(screen, &f) ? 1 : 0;
            api->controls(screen, reply.handles);
            in_call = false;
            break;
        }
        case Op::Input: {
            reply.op = uint32_t(Op::Used);
            if (!screen || m.session != helper_session) break;
            sample_screen_input_t in {uint32_t(m.a), m.b, uint32_t(m.c ? 1 : 0)};
            in_call = true;
            sent_in_call = 0;
            reply.a = api->input(screen, &in) ? 1 : 0;
            api->controls(screen, reply.handles);
            in_call = false;
            break;
        }
        case Op::Close:
            if (m.session == helper_session) destroy();
            continue;
        default:
            return 4;
        }
        if (send(socket, &reply, sizeof(reply), send_flags) != ssize_t(sizeof(reply))) break;
    }
    destroy();
    return 0;
}

} // namespace sample_host
