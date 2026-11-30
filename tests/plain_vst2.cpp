// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Plain Test: a VST2 effect with no screen, for tests/run.sh to put a companion screen on. Sixteen parameters named
// "Param 1" to "Param 16" (values shown as percent), two programs ("Init", "Bright"), silence out. With
// PLAIN_ANSWERS_ALL set it answers every vendor call with junk, as some plug-ins do: a host must not take that as a
// screen, since it never said it has one.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
struct Effect;
using Host = intptr_t (*)(Effect*, int32_t, int32_t, intptr_t, void*, float);
struct Effect {
    int32_t magic;
    intptr_t (*dispatcher)(Effect*, int32_t, int32_t, intptr_t, void*, float);
    void (*process)(Effect*, float**, float**, int32_t);
    void (*setParameter)(Effect*, int32_t, float);
    float (*getParameter)(Effect*, int32_t);
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t resvd1, resvd2;
    int32_t initialDelay, realQualities, offQualities;
    float ioRatio;
    void* object;
    void* user;
    int32_t uniqueID, version;
    void (*processReplacing)(Effect*, float**, float**, int32_t);
    void (*processDoubleReplacing)(Effect*, double**, double**, int32_t);
    char future[56];
};
constexpr int params = 16;
struct Plain {
    Effect effect {};
    float values[params] {};
    int program = 0;
};
Plain& of(Effect* e) { return *static_cast<Plain*>(e->object); }

void copy(void* ptr, const char* s, size_t size = 24) {
    std::strncpy(static_cast<char*>(ptr), s, size - 1);
    static_cast<char*>(ptr)[size - 1] = 0;
}
intptr_t dispatch(Effect* e, int32_t op, int32_t index, intptr_t value, void* ptr, float) {
    auto& p = of(e);
    switch (op) {
    case 1: delete &p; return 0;                                                  // effClose
    case 2: if (value >= 0 && value < 2) p.program = int(value); return 0;        // effSetProgram
    case 3: return p.program;                                                     // effGetProgram
    case 5: copy(ptr, p.program ? "Bright" : "Init"); return 0;                   // effGetProgramName
    case 7: { char t[24]; std::snprintf(t, sizeof(t), "%d%%", int(p.values[index] * 100 + 0.5f)); copy(ptr, t, 8); return 0; } // effGetParamDisplay
    case 8: { char t[24]; std::snprintf(t, sizeof(t), "Param %d", index + 1); copy(ptr, t, 24); return 0; }                     // effGetParamName
    case 29: if (index < 0 || index > 1) return 0; copy(ptr, index ? "Bright" : "Init"); return 1; // effGetProgramNameIndexed
    case 45: copy(ptr, "Plain Test", 32); return 1;                              // effGetEffectName
    case 47: copy(ptr, "Sample Plugin SDK", 64); return 1;                       // effGetVendorString
    case 50: return std::getenv("PLAIN_ANSWERS_ALL") ? intptr_t(0x1234) : 0;      // effVendorSpecific
    case 51: return 0;                                                            // effCanDo: no screen
    default: return 0;
    }
}
void set(Effect* e, int32_t i, float v) { if (i >= 0 && i < params) of(e).values[i] = v; }
float get(Effect* e, int32_t i) { return i >= 0 && i < params ? of(e).values[i] : 0.0f; }
void process(Effect*, float**, float** out, int32_t frames) {
    for (int c = 0; c < 2; ++c) std::memset(out[c], 0, sizeof(float) * size_t(frames));
}
} // namespace

extern "C" __attribute__((visibility("default"))) Effect* VSTPluginMain(Host) {
    auto* p = new Plain;
    auto& e = p->effect;
    e.magic = ('V' << 24) | ('s' << 16) | ('t' << 8) | 'P';
    e.dispatcher = dispatch;
    e.setParameter = set;
    e.getParameter = get;
    e.processReplacing = process;
    e.numPrograms = 2;
    e.numParams = params;
    e.numInputs = 2;
    e.numOutputs = 2;
    e.flags = 1 << 4; // effFlagsCanReplacing
    e.object = p;
    e.uniqueID = ('S' << 24) | ('P' << 16) | ('p' << 8) | 't';
    e.version = 1;
    for (int i = 0; i < params; ++i) p->values[i] = 0.5f;
    return &e;
}
