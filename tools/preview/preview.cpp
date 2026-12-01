// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// sample-preview: a plug-in's screen without an MPC. It opens a CLAP or VST2 plug-in built for this computer, finds its
// screen (sample_screen.h) or, with --companion, runs a companion screen package for it (sample_companion.h), and
// writes the picture as PNGs: 0.png, then one after each step. It is the host library's reference host, and the SDK's
// tests use it.
//
//   sample-preview PLUGIN OUT_DIR [--companion PACKAGE] [STEP...]
//
// Steps: wheel:N, push, minus, plus, mute, erase, shift (held until shift again), k1:V, k2:V, k3:V (a pot to V, 0-127,
// driving its parameter from then), param:I:V (parameter I to V/1000 from outside), program:N, play, stop, page and
// strip (the area, at Melodee's 320 x 218 and 320 x 144), size:WxH (the area's size, within sample_screen.h's limits),
// wait:MS. Lines on stdout say what happened: screen=, controls=, keys=, edit=, program=, stopped=, written=.
#include "png.h"
#include <sample_host/companion_host.h>
#include <sample_host/companion_package.h>
#include <sample_host/companion_session.h>
#include <sample_host/screen.h>
#include <clap/clap.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

namespace {

constexpr double rate = 44100;
constexpr uint32_t block = 256;

// What the preview needs of a plug-in, in either format. Parameters by index.
class Plugin : public sample_host::CompanionPlugin {
public:
    const sample_screen_t* screen = nullptr;
    const void* screen_self = nullptr;
    sample_host::PluginIdentity who;
    std::atomic<bool> redraw_asked {false};
    std::atomic<uint32_t> keys {0};
    virtual void set(int index, float value) = 0; // 0..1
    virtual void set_program(int program) = 0;
    virtual void run_block() = 0;
    virtual int index_of(uint32_t id) const = 0;  // a screen's control id as a parameter index, -1 none
    bool open_failed = false;
    std::string why;
};

// --- VST2, without its SDK: the binary interface's few parts used here ---

struct AEffect;
using Vst2Host = intptr_t (*)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
struct AEffect {
    int32_t magic;
    intptr_t (*dispatcher)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
    void (*process)(AEffect*, float**, float**, int32_t);
    void (*setParameter)(AEffect*, int32_t, float);
    float (*getParameter)(AEffect*, int32_t);
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t resvd1, resvd2;
    int32_t initialDelay, realQualities, offQualities;
    float ioRatio;
    void* object;
    void* user;
    int32_t uniqueID, version;
    void (*processReplacing)(AEffect*, float**, float**, int32_t);
    void (*processDoubleReplacing)(AEffect*, double**, double**, int32_t);
    char future[56];
};
enum : int32_t {
    effOpen = 0, effClose = 1, effSetProgram = 2, effGetProgram = 3, effGetProgramName = 5, effGetParamDisplay = 7,
    effGetParamName = 8, effSetSampleRate = 10, effSetBlockSize = 11, effMainsChanged = 12, effGetProgramNameIndexed = 29,
    effGetEffectName = 45, effGetVendorString = 47, effStartProcess = 71,
    audioMasterVersion = 1, audioMasterVendorSpecific = 35, audioMasterCanDo = 37,
};
constexpr int32_t vst2_magic = ('V' << 24) | ('s' << 16) | ('t' << 8) | 'P';

class Vst2Plugin;
Vst2Plugin* opening = nullptr; // the one being opened, for host calls before `user` is set

class Vst2Plugin final : public Plugin {
public:
    explicit Vst2Plugin(void* library) {
        using Entry = AEffect* (*)(Vst2Host);
        auto entry = reinterpret_cast<Entry>(dlsym(library, "VSTPluginMain"));
        if (!entry) { open_failed = true; why = "no VSTPluginMain"; return; }
        opening = this;
        effect = entry(&host_call);
        opening = nullptr;
        if (!effect || effect->magic != vst2_magic) { open_failed = true; why = "not a VST2 plug-in"; effect = nullptr; return; }
        effect->user = this;
        call(effOpen);
        call(effSetSampleRate, 0, 0, nullptr, float(rate));
        call(effSetBlockSize, 0, intptr_t(block));
        call(effMainsChanged, 0, 1);
        call(effStartProcess);
        char text[256] {};
        call(effGetEffectName, 0, 0, text);
        who.name = text;
        std::memset(text, 0, sizeof(text));
        call(effGetVendorString, 0, 0, text);
        who.vendor = text;
        who.vst2 = effect->uniqueID;
        screen = sample_host::vst2_screen([&](int32_t op, int32_t index, intptr_t value, void* ptr) { return call(op, index, value, ptr); });
        screen_self = effect;
    }
    ~Vst2Plugin() override {
        if (!effect) return;
        call(effMainsChanged, 0, 0);
        call(effClose);
    }
    intptr_t call(int32_t op, int32_t index = 0, intptr_t value = 0, void* ptr = nullptr, float opt = 0) {
        return effect->dispatcher(effect, op, index, value, ptr, opt);
    }
    static intptr_t host_call(AEffect* e, int32_t op, int32_t index, intptr_t value, void* ptr, float) {
        auto* self = e && e->user ? static_cast<Vst2Plugin*>(e->user) : opening;
        switch (op) {
        case audioMasterVersion: return 2400;
        case audioMasterCanDo: return sample_host::vst2_host_can_do(static_cast<const char*>(ptr), true);
        case audioMasterVendorSpecific:
            if (!self) return 0;
            switch (sample_host::vst2_host_vendor(index)) {
            case sample_host::Vst2ScreenCall::Redraw: self->redraw_asked = true; return 1;
            case sample_host::Vst2ScreenCall::Keys: self->keys = uint32_t(value); return 1;
            default: return 0;
            }
        default: return 0;
        }
    }
    int param_count() const override { return effect->numParams; }
    std::string param_name(int index) const override {
        char text[256] {};
        const_cast<Vst2Plugin*>(this)->call(effGetParamName, index, 0, text);
        return text;
    }
    float param_default(int) const override { return 0; } // VST2 does not say
    int param_positions(int) const override { return 0; }
    float param_value(int index) const override { return effect->getParameter(effect, index); }
    std::string param_text(int index, float) const override { // VST2 names its current value only
        char text[256] {};
        const_cast<Vst2Plugin*>(this)->call(effGetParamDisplay, index, 0, text);
        return text;
    }
    int program_count() const override { return std::max(1, effect->numPrograms); }
    int current_program() const override { return int(const_cast<Vst2Plugin*>(this)->call(effGetProgram)); }
    std::string program_name(int program) const override {
        char text[256] {};
        if (!const_cast<Vst2Plugin*>(this)->call(effGetProgramNameIndexed, program, 0, text)) {
            if (program == current_program()) const_cast<Vst2Plugin*>(this)->call(effGetProgramName, 0, 0, text);
        }
        return text;
    }
    void set(int index, float value) override { effect->setParameter(effect, index, value); }
    void set_program(int program) override { call(effSetProgram, 0, program); }
    void run_block() override {
        std::vector<float> in[2], out[2];
        float* ins[2];
        float* outs[2];
        for (int c = 0; c < 2; ++c) { in[c].assign(block, 0.0f); out[c].assign(block, 0.0f); ins[c] = in[c].data(); outs[c] = out[c].data(); }
        if (effect->processReplacing) effect->processReplacing(effect, ins, outs, int32_t(block));
    }
    int index_of(uint32_t id) const override { return id < uint32_t(effect->numParams) ? int(id) : -1; }

private:
    AEffect* effect = nullptr;
};

// --- CLAP ---

class ClapPlugin final : public Plugin {
public:
    ClapPlugin(void* library, const std::string& path) {
        entry = static_cast<const clap_plugin_entry*>(dlsym(library, "clap_entry"));
        if (!entry || !entry->init(path.c_str())) { open_failed = true; why = "no clap_entry"; entry = nullptr; return; }
        auto factory = static_cast<const clap_plugin_factory*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
        const clap_plugin_descriptor* d = factory && factory->get_plugin_count(factory) ? factory->get_plugin_descriptor(factory, 0) : nullptr;
        if (!d) { open_failed = true; why = "no plug-in in the library"; return; }
        host.clap_version = CLAP_VERSION_INIT;
        host.host_data = this;
        host.name = "sample-preview";
        host.vendor = "Sample Plugin SDK";
        host.url = "";
        host.version = "1";
        host.get_extension = &host_extension;
        host.request_restart = [](const clap_host*) {};
        host.request_process = [](const clap_host*) {};
        host.request_callback = [](const clap_host*) {};
        plugin = factory->create_plugin(factory, &host, d->id);
        if (!plugin || !plugin->init(plugin)) { open_failed = true; why = "it does not start"; plugin = nullptr; return; }
        params = static_cast<const clap_plugin_params*>(plugin->get_extension(plugin, CLAP_EXT_PARAMS));
        const uint32_t count = params ? params->count(plugin) : 0;
        for (uint32_t n = 0; n < count; ++n) {
            clap_param_info info {};
            if (params->get_info(plugin, n, &info)) infos.push_back(info);
        }
        plugin->activate(plugin, rate, 1, block);
        plugin->start_processing(plugin);
        who.clap = d->id;
        who.name = d->name ? d->name : "";
        who.vendor = d->vendor ? d->vendor : "";
        screen = sample_host::clap_screen(plugin);
        screen_self = plugin;
    }
    ~ClapPlugin() override {
        if (plugin) {
            plugin->stop_processing(plugin);
            plugin->deactivate(plugin);
            plugin->destroy(plugin);
        }
        if (entry) entry->deinit();
    }
    int param_count() const override { return int(infos.size()); }
    std::string param_name(int index) const override { return infos[size_t(index)].name; }
    float param_default(int index) const override { return normal(index, infos[size_t(index)].default_value); }
    int param_positions(int index) const override {
        const auto& i = infos[size_t(index)];
        return (i.flags & CLAP_PARAM_IS_STEPPED) ? int(std::lround(i.max_value - i.min_value)) + 1 : 0;
    }
    float param_value(int index) const override {
        double v = 0;
        if (!params->get_value(plugin, infos[size_t(index)].id, &v)) return 0;
        return normal(index, v);
    }
    std::string param_text(int index, float value) const override {
        char text[256] {};
        const auto& i = infos[size_t(index)];
        if (!params->value_to_text || !params->value_to_text(plugin, i.id, plain(index, value), text, sizeof(text))) return {};
        return text;
    }
    int program_count() const override { return 1; }
    int current_program() const override { return -1; }
    std::string program_name(int) const override { return {}; }
    void set(int index, float value) override {
        clap_event_param_value e {};
        e.header = {sizeof(e), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        e.param_id = infos[size_t(index)].id;
        e.cookie = infos[size_t(index)].cookie;
        e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1;
        e.value = plain(index, value);
        queued.push_back(e);
    }
    void set_program(int) override {}
    void run_block() override {
        std::vector<float> in[2], out[2];
        float* ins[2];
        float* outs[2];
        for (int c = 0; c < 2; ++c) { in[c].assign(block, 0.0f); out[c].assign(block, 0.0f); ins[c] = in[c].data(); outs[c] = out[c].data(); }
        clap_audio_buffer input {ins, nullptr, 2, 0, 0}, output {outs, nullptr, 2, 0, 0};
        clap_input_events events {this, [](const clap_input_events* l) { return uint32_t(static_cast<ClapPlugin*>(l->ctx)->queued.size()); },
                                  [](const clap_input_events* l, uint32_t n) -> const clap_event_header* { return &static_cast<ClapPlugin*>(l->ctx)->queued[n].header; }};
        clap_output_events none {nullptr, [](const clap_output_events*, const clap_event_header*) { return true; }};
        clap_process p {};
        p.steady_time = -1;
        p.frames_count = block;
        p.audio_inputs = &input;
        p.audio_outputs = &output;
        p.audio_inputs_count = 1;
        p.audio_outputs_count = 1;
        p.in_events = &events;
        p.out_events = &none;
        plugin->process(plugin, &p);
        queued.clear();
    }
    int index_of(uint32_t id) const override {
        for (size_t n = 0; n < infos.size(); ++n) if (infos[n].id == id) return int(n);
        return -1;
    }

private:
    float normal(int index, double v) const {
        const auto& i = infos[size_t(index)];
        return i.max_value > i.min_value ? float((v - i.min_value) / (i.max_value - i.min_value)) : 0.0f;
    }
    double plain(int index, float v) const {
        const auto& i = infos[size_t(index)];
        return i.min_value + double(v) * (i.max_value - i.min_value);
    }
    static const void* host_extension(const clap_host* h, const char* id) {
        static const sample_screen_host_t screen_host {
            [](const void* host, uint32_t) { static_cast<ClapPlugin*>(static_cast<const clap_host*>(host)->host_data)->redraw_asked = true; },
            [](const void* host, uint32_t keys) { static_cast<ClapPlugin*>(static_cast<const clap_host*>(host)->host_data)->keys = keys; },
        };
        static const clap_host_params host_params {[](const clap_host*, clap_param_rescan_flags) {}, [](const clap_host*, clap_id, clap_param_clear_flags) {},
                                                   [](const clap_host*) {}};
        (void) h;
        if (sample_host::clap_screen_host_id(id)) return &screen_host;
        if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &host_params;
        return nullptr;
    }
    const clap_plugin_entry* entry = nullptr;
    clap_host host {};
    const clap_plugin* plugin = nullptr;
    const clap_plugin_params* params = nullptr;
    std::vector<clap_param_info> infos;
    std::vector<clap_event_param_value> queued;
};

bool ends_with(const std::string& s, const char* end) {
    const size_t n = std::strlen(end);
    return s.size() >= n && s.compare(s.size() - n, n, end) == 0;
}

std::string read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && !std::strcmp(argv[1], sample_host::companion_helper_arg)) return sample_host::companion_helper_main();
    if (argc < 3) {
        std::fprintf(stderr, "usage: sample-preview PLUGIN OUT_DIR [--companion PACKAGE] [STEP...]\n");
        return 1;
    }
    const std::string path = argv[1], folder = argv[2];
    std::string package;
    std::vector<std::string> steps;
    for (int n = 3; n < argc; ++n) {
        if (!std::strcmp(argv[n], "--companion") && n + 1 < argc) package = argv[++n];
        else steps.push_back(argv[n]);
    }
    mkdir(folder.c_str(), 0755);
    void* library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::printf("error=%s\n", dlerror()); return 1; }
    std::unique_ptr<Plugin> plugin;
    if (ends_with(path, ".clap")) plugin = std::make_unique<ClapPlugin>(library, path);
    else plugin = std::make_unique<Vst2Plugin>(library);
    if (plugin->open_failed) { std::printf("error=%s\n", plugin->why.c_str()); return 1; }

    std::unique_ptr<sample_host::CompanionHost> helper;
    std::unique_ptr<sample_host::CompanionSession> companion;
    if (!package.empty()) {
        sample_host::CompanionPackage pack;
        std::string why;
        if (!sample_host::read_companion_manifest(read_file(package + "/screen.json"), pack.manifest, why)) {
            std::printf("error=%s\n", why.c_str());
            return 1;
        }
        sample_host::CompanionTarget target;
        target.who = plugin->who;
        for (int n = 0; n < plugin->param_count(); ++n) target.names.push_back(plugin->param_name(n));
        if (sample_host::companion_fit(pack.manifest, target, why) != sample_host::CompanionFit::Fits) {
            std::printf("error=%s\n", why.empty() ? "the package is for another plug-in" : why.c_str());
            return 1;
        }
        pack.folder = package;
        pack.library = package + "/" + pack.manifest.library;
        helper = std::make_unique<sample_host::CompanionHost>();
        companion = std::make_unique<sample_host::CompanionSession>(*plugin, *helper, std::move(pack), 1);
        std::printf("screen=companion\n");
    } else if (plugin->screen) {
        std::printf("screen=own\n");
    } else {
        std::printf("screen=none\n");
        return 1;
    }

    constexpr uint32_t page_height = 218, strip_height = 144; // Melodee's, the sizes before any size: step
    std::vector<uint32_t> pixels(size_t(SAMPLE_SCREEN_MAX_WIDTH) * SAMPLE_SCREEN_MAX_HEIGHT, 0);
    sample_screen_frame_t frame {};
    frame.pixels = pixels.data();
    frame.width = SAMPLE_SCREEN_MAX_WIDTH;
    frame.height = page_height;
    frame.stride = SAMPLE_SCREEN_MAX_WIDTH;
    frame.area = SAMPLE_SCREEN_PAGE;
    frame.redraw_all = 1;
    frame.colour = 0x3fa9f5;
    for (auto& p : frame.pots) p = -1;
    const auto start = std::chrono::steady_clock::now();
    std::array<int, 3> controls {-1, -1, -1};
    unsigned written = 0;

    auto ask_controls = [&] {
        if (companion) { controls = companion->controls(); return; }
        uint32_t ids[3] {SAMPLE_SCREEN_NO_CONTROL, SAMPLE_SCREEN_NO_CONTROL, SAMPLE_SCREEN_NO_CONTROL};
        plugin->screen->controls(plugin->screen_self, ids);
        for (unsigned k = 0; k < 3; ++k) controls[k] = ids[k] == SAMPLE_SCREEN_NO_CONTROL ? -1 : plugin->index_of(ids[k]);
    };
    auto requests = [&] { // a companion's requests, made on the plug-in as a pot's would be
        if (!companion) return;
        std::vector<sample_host::CompanionRequest> asked;
        companion->take(asked);
        for (const auto& r : asked) {
            if (r.program) { plugin->set_program(r.index); std::printf("program=%d\n", r.index); }
            else { plugin->set(r.index, r.value); std::printf("edit=%d:%.4f\n", r.index, double(r.value)); }
        }
        if (!asked.empty()) plugin->run_block();
    };
    auto shoot = [&] {
        frame.time_ms = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        bool changed = false;
        if (companion) {
            companion->take_redraw();
            companion->draw(frame, changed);
            requests();
            if (!companion->running()) { std::printf("stopped=%s\n", companion->stop_reason().c_str()); return; }
        } else {
            plugin->redraw_asked = false;
            changed = plugin->screen->draw(plugin->screen_self, &frame);
        }
        frame.redraw_all = 0;
        ask_controls();
        std::printf("controls=%d,%d,%d\n", controls[0], controls[1], controls[2]);
        std::printf("keys=%u\n", plugin->keys.load());
        const std::string file = folder + "/" + std::to_string(written++) + ".png";
        if (!sample_preview::write_png(file, pixels.data(), frame.width, frame.height, frame.stride)) std::printf("error=cannot write %s\n", file.c_str());
    };
    shoot();
    for (const auto& step : steps) {
        if (companion && !companion->running()) break;
        const auto colon = step.find(':');
        const std::string word = step.substr(0, colon);
        const int value = colon == std::string::npos ? 0 : std::atoi(step.c_str() + colon + 1);
        auto send = [&](uint32_t kind, int32_t v) {
            sample_screen_input_t in {kind, v, frame.shift};
            bool used = false;
            if (companion) { companion->input(in, used); requests(); }
            else used = plugin->screen->input(plugin->screen_self, &in);
            std::printf("used=%d\n", used ? 1 : 0);
        };
        if (word == "wheel") send(SAMPLE_SCREEN_WHEEL, value);
        else if (word == "push") send(SAMPLE_SCREEN_PUSH, 1);
        else if (word == "minus") send(SAMPLE_SCREEN_STEP, -1);
        else if (word == "plus") send(SAMPLE_SCREEN_STEP, 1);
        else if (word == "mute") send(SAMPLE_SCREEN_MUTE, 1); // sent whatever keys() says: the plug-in's answer is what is tried
        else if (word == "erase") send(SAMPLE_SCREEN_ERASE, 1);
        else if (word == "shift") frame.shift = frame.shift ? 0 : 1;
        else if (word == "play" || word == "stop") frame.playing = word == "play" ? 1 : 0;
        else if (word == "strip" || word == "page") {
            frame.area = word == "strip" ? SAMPLE_SCREEN_STRIP : SAMPLE_SCREEN_PAGE;
            frame.width = SAMPLE_SCREEN_MAX_WIDTH;
            frame.height = word == "strip" ? strip_height : page_height;
            frame.redraw_all = 1;
        } else if (word == "size" && colon != std::string::npos) {
            unsigned w = 0, h = 0;
            if (std::sscanf(step.c_str() + colon + 1, "%ux%u", &w, &h) != 2 || !sample_host::screen_size_ok(frame.area, w, h)) {
                std::printf("error=size %s is outside sample_screen.h's limits for this area\n", step.c_str() + colon + 1);
                return 1;
            }
            frame.width = w;
            frame.height = h;
            frame.redraw_all = 1;
        } else if (word.size() == 2 && word[0] == 'k' && word[1] >= '1' && word[1] <= '3') {
            const unsigned k = unsigned(word[1] - '1');
            frame.pots[k] = int16_t(std::clamp(value, 0, 127));
            frame.pots_live[k] = 1;
            if (controls[k] >= 0) plugin->set(controls[k], float(frame.pots[k]) / 127.0f);
        } else if (word == "param" && colon != std::string::npos) {
            const auto second = step.find(':', colon + 1);
            const int to = second == std::string::npos ? 0 : std::atoi(step.c_str() + second + 1);
            if (value >= 0 && value < plugin->param_count()) plugin->set(value, std::clamp(to, 0, 1000) / 1000.0f);
        } else if (word == "program") {
            plugin->set_program(value);
        } else if (word == "wait") {
            std::this_thread::sleep_for(std::chrono::milliseconds(std::max(0, value)));
            continue;
        } else {
            std::printf("error=unknown step %s\n", step.c_str());
            return 1;
        }
        plugin->run_block();
        shoot();
    }
    std::printf("written=%u\n", written);
    const bool stopped = companion && !companion->running();
    if (companion) {
        companion->close();
        for (const auto& p : companion->package().manifest.params)
            std::printf("param=%d:%.4f\n", p.index, double(plugin->param_value(p.index)));
    }
    companion.reset();
    helper.reset();
    plugin.reset();
    return stopped ? 2 : 0;
}
