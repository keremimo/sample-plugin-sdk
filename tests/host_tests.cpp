// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The host library's pure parts: screen.json, page files and skins, the screen helpers. Prints "host ok".
#include <sample_host/companion_package.h>
#include <sample_host/page_file.h>
#include <sample_host/screen.h>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

using namespace sample_host;

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

// Companion screens' screen.json: read, checked against a plug-in by its ID and every parameter's name at its index,
// refused with a reason, and none picked when two fit.
void companion_packages() {
    const char* json = R"({"name": "Panel", "sdk": 1, "plugin": {"vst2": "Pft5"},
        "params": [{"index": 0, "name": "PM Filt Env"}, {"index": 2, "name": " A Frequency ", "steps": 60}]})";
    CompanionManifest m;
    std::string why;
    CHECK(read_companion_manifest(json, m, why));
    CHECK(m.library == "screen-aarch64.so" && m.params.size() == 2 && m.params[1].name == "A Frequency" && m.params[1].steps == 60);
    CompanionTarget t;
    t.who.vst2 = int32_t(0x50667435); // 'Pft5'
    t.names = {"PM Filt Env", "PM Osc B", "A Frequency"};
    CHECK(companion_fit(m, t, why) == CompanionFit::Fits);
    t.names[2] = "A Freq";
    CHECK(companion_fit(m, t, why) == CompanionFit::Wrong && why.find("parameter 2 is \"A Freq\"") != std::string::npos);
    t.names.resize(1);
    CHECK(companion_fit(m, t, why) == CompanionFit::Wrong && why.find("no parameter 2") != std::string::npos);
    t.who.vst2 = 1;
    CHECK(companion_fit(m, t, why) == CompanionFit::Other);
    CHECK(read_companion_manifest(R"({"name": "x", "sdk": 1, "library": "custom.so", "plugin": {"name": "P"}, "params": [{"index": 0, "name": "A"}]})", m, why)
          && m.library == "custom.so");
    CHECK(!read_companion_manifest(R"({"name": "x", "sdk": 2, "plugin": {"name": "P"}, "params": [{"index": 0, "name": "A"}]})", m, why)
          && why.find("SDK 2") != std::string::npos);
    CHECK(!read_companion_manifest(R"({"name": "x", "sdk": 1, "library": "../x.so", "plugin": {"name": "P"}, "params": [{"index": 0, "name": "A"}]})", m, why));
    CHECK(!read_companion_manifest(R"({"name": "x", "sdk": 1, "plugin": {"name": "P"}, "params": []})", m, why));
    CHECK(!read_companion_manifest(R"({"name": "x", "sdk": 1, "plugin": {"name": "P"}, "params": [{"name": "A"}]})", m, why));
    CHECK(!read_companion_manifest(R"({"sdk": 1, "plugin": {"name": "P"}, "params": [{"index": 0, "name": "A"}]})", m, why));
    CHECK(!read_companion_manifest("{not json", m, why));
    std::string many = R"({"name": "x", "sdk": 1, "plugin": {"name": "P"}, "params": [)";
    for (unsigned n = 0; n <= companion_params_most; ++n) many += (n ? "," : "") + std::string(R"({"index": 0, "name": "A"})");
    CHECK(!read_companion_manifest(many + "]}", m, why) && why.find("more than") != std::string::npos);
    CHECK(pick_companion({CompanionFit::Other, CompanionFit::Fits, CompanionFit::Wrong}).package == 1);
    auto two = pick_companion({CompanionFit::Fits, CompanionFit::Fits});
    CHECK(two.package == -1 && two.ambiguous);
    CHECK(pick_companion({CompanionFit::Wrong}).package == -1 && !pick_companion({}).ambiguous);
}

void page_files() {
    const char* nam = R"({"sample-pages": 1, "plugin": {"name": "NeuralAmpModeler"},
        "pages": [
          {"name": "AMP", "params": ["Model", "Cab", "Output"]},
          {"name": "INPUT", "params": ["Input", {"name": "NoiseGateActive", "label": "Gate"}, {"id": "7"}],
           "picture": {"kind": "value", "params": ["Input", "Output", "Bass", "Middle"]}},
          {"name": "EQ", "params": ["Bass"], "picture": {"kind": "eq", "bands": [{"freq": "Low Freq", "gain": "Bass", "q": "Gone"}]}},
          {"name": "MORE", "rest": true}]})";
    PageFile file;
    std::string why;
    CHECK(read_page_file(nam, file, why));
    CHECK(file.name == "NeuralAmpModeler" && file.pages.size() == 4 && file.pages[3].rest && !file.pages[0].rest);
    CHECK(file.pages.size() == 4 && file.pages[1].params.size() == 3 && file.pages[1].params[1].label == "Gate" && file.pages[1].params[2].id == "7");
    CHECK(file.pages.size() == 4 && file.pages[1].picture == PagePicture::Value && file.pages[1].parts.size() == 3); // values: three at most
    CHECK(file.pages.size() == 4 && file.pages[2].picture == PagePicture::Eq && file.pages[2].parts.size() == 3);

    PluginIdentity who; who.name = "NeuralAmpModeler"; who.vendor = "Steven Atkinson";
    CHECK(page_file_matches(file, who));
    who.name = "Other";
    CHECK(!page_file_matches(file, who));
    PageFile by_id; by_id.clap = "org.surge-synth-team.surge-xt"; by_id.vst2 = "NAMp";
    PluginIdentity surge; surge.clap = "org.surge-synth-team.surge-xt";
    PluginIdentity coded; coded.vst2 = int32_t('N' << 24 | 'A' << 16 | 'M' << 8 | 'p');
    CHECK(page_file_matches(by_id, surge) && page_file_matches(by_id, coded) && vst2_code(coded.vst2) == "NAMp" && vst2_code(5) == "5");
    PageFile vendored; vendored.name = "Reverb"; vendored.vendor = "Acme";
    PluginIdentity reverb; reverb.name = "Reverb"; reverb.vendor = "Other";
    CHECK(!page_file_matches(vendored, reverb));

    // Files that cannot be used.
    PageFile bad;
    CHECK(!read_page_file("{\"pages\": [", bad, why) && why == "not JSON this host can read");
    CHECK(!read_page_file(R"({"plugin": {"name": "X"}, "pages": [{"name": "A"}]})", bad, why) && why == "no \"sample-pages\": 1");
    CHECK(!read_page_file(R"({"sample-pages": 2, "plugin": {"name": "X"}, "pages": [{}]})", bad, why) && why == "version 2 is newer than this host");
    CHECK(!read_page_file(R"({"sample-pages": 1, "pages": [{}]})", bad, why) && why == "names no plug-in");
    CHECK(!read_page_file(R"({"sample-pages": 1, "plugin": {"lv2": "urn:x"}, "pages": []})", bad, why) && why == "has no pages");
    CHECK(read_page_file(R"({"sample-pages": 1, "plugin": {"vst2": 1234}, "pages": [{"name": "A", "picture": {"kind": "spiral"}}], "skin": {}})", bad, why)
          && bad.vst2 == "1234" && bad.pages[0].picture == PagePicture::None); // unknown keys and kinds: skipped

    // A skin: the font, pages by name, each control's kind, box and part; a nested label is a control of its own;
    // a kind it does not know (a later version's) is skipped; the strip for an effect.
    const char* skinned = R"({"sample-pages": 1, "plugin": {"name": "Poly"}, "pages": [{"name": "FILTER", "params": ["Cutoff"]}],
      "skin": {"font": "fonts/panel.ttf",
        "pages": {"FILTER": {"background": "art/filter.png", "controls": [
          {"param": "Cutoff", "kind": "knob", "strip": "art/knob.png", "frames": 128, "x": 136, "y": 22, "size": 28,
           "label": {"text": "CUTOFF", "x": 150, "y": 76, "colour": "#ECE3CF", "size": 9, "align": "left"}},
          {"param": {"id": "17"}, "kind": "switch", "image": "art/slide3.png", "frames": 3, "x": 148, "y": 101},
          {"param": "Amp Attack", "kind": "slider", "image": "art/track.png", "cap": "art/cap.png", "x": 170, "y": 20, "w": 16, "h": 84},
          {"param": "Cutoff", "kind": "value", "x": 120, "y": 60, "w": 60, "size": 13, "colour": "FFB347", "align": "right"},
          {"kind": "curve", "of": "filter", "x": 8, "y": 22, "w": 104, "h": 108, "colour": "FFB347"},
          {"kind": "canvas", "x": 0, "y": 0, "w": 10, "h": 10},
          {"kind": "scope", "x": 124, "y": 21, "w": 186, "h": 16}]}},
        "strip": {"background": "art/strip.png", "controls": [{"kind": "meter", "of": "out", "image": "art/vu.png", "frames": 32, "x": 4, "y": 4}]}}})";
    PageFile skin_file;
    CHECK(read_page_file(skinned, skin_file, why));
    const auto& sk = skin_file.skin;
    CHECK(sk.present && sk.font == "fonts/panel.ttf" && sk.pages.size() == 1 && sk.pages[0].first == "FILTER" && sk.has_strip);
    const auto& ctl = sk.pages.empty() ? SkinPageSpec {} : sk.pages[0].second;
    CHECK(ctl.background == "art/filter.png" && ctl.controls.size() == 7); // knob, its label, switch, slider, value, curve, scope
    if (ctl.controls.size() == 7) {
        const auto& knob = ctl.controls[0];
        CHECK(knob.kind == SkinKind::Knob && knob.param.name == "Cutoff" && knob.image == "art/knob.png" && knob.frames == 128
              && knob.x == 136 && knob.y == 22 && knob.w == 28 && knob.h == 28);
        const auto& label = ctl.controls[1];
        CHECK(label.kind == SkinKind::Label && label.text == "CUTOFF" && label.coloured && label.colour == 0xECE3CF && label.text_size == 11
              && label.align == -1 && label.x == 150); // 9 px is drawn at 11
        CHECK(ctl.controls[2].kind == SkinKind::Switch && ctl.controls[2].param.id == "17" && ctl.controls[2].frames == 3);
        CHECK(ctl.controls[3].kind == SkinKind::Slider && ctl.controls[3].cap == "art/cap.png" && ctl.controls[3].h == 84 && !ctl.controls[3].horizontal);
        CHECK(ctl.controls[4].kind == SkinKind::Value && ctl.controls[4].text_size == 13 && ctl.controls[4].w == 60 && ctl.controls[4].align == 1);
        CHECK(ctl.controls[5].kind == SkinKind::Curve && ctl.controls[5].of == "filter" && ctl.controls[5].colour == 0xFFB347);
        CHECK(ctl.controls[6].kind == SkinKind::Scope && !ctl.controls[6].coloured);
    }
    CHECK(sk.strip.background == "art/strip.png" && sk.strip.controls.size() == 1 && sk.strip.controls[0].kind == SkinKind::Meter
          && sk.strip.controls[0].of == "out" && sk.strip.controls[0].frames == 32);
    CHECK(!file.skin.present); // NAM's file above has none
    // A skin page drawn for another area: shown only on an area of its size.
    CHECK(skin_page_fits(ctl, false, 320, 218) && !skin_page_fits(ctl, false, 320, 240) && skin_page_fits(sk.strip, true, 320, 144));
    PageFile sized;
    CHECK(read_page_file(R"({"sample-pages": 1, "plugin": {"name": "X"}, "pages": [{"name": "A"}],
        "skin": {"pages": {"A": {"size": [320, 240], "background": "a.png"}}, "strip": {"size": [300, 96]}}})", sized, why));
    CHECK(sized.skin.pages.size() == 1 && skin_page_fits(sized.skin.pages[0].second, false, 320, 240)
          && !skin_page_fits(sized.skin.pages[0].second, false, 320, 218) && skin_page_fits(sized.skin.strip, true, 300, 96));

    // Files written for Melodee read the same.
    CHECK(read_page_file(R"({"melodee-pages": 1, "plugin": {"name": "X"}, "pages": [{"name": "A"}]})", bad, why) && bad.name == "X");
}

// The screen helpers: finding a screen, the host's answers, changed rectangles and RGB565.
bool fake_draw(const void*, const sample_screen_frame_t*) { return true; }
bool fake_input(const void*, const sample_screen_input_t*) { return true; }
void fake_controls(const void*, uint32_t ids[3]) { ids[0] = ids[1] = ids[2] = SAMPLE_SCREEN_NO_CONTROL; }
const sample_screen_t fake {fake_draw, fake_input, fake_controls};
struct FakeClap {
    const void* (*get_extension)(const FakeClap*, const char*);
};

void screen_helpers() {
    FakeClap with {[](const FakeClap*, const char* id) -> const void* { return std::string(id) == SAMPLE_SCREEN_CLAP ? &fake : nullptr; }};
    FakeClap without {[](const FakeClap*, const char*) -> const void* { return nullptr; }};
    CHECK(clap_screen(&with) == &fake && clap_screen(&without) == nullptr);
    CHECK(clap_screen_host_id("sample.screen-host/1") && !clap_screen_host_id("melodee.screen-host/1"));
    // VST2: the vendor call only after canDo said yes.
    int vendor_calls = 0;
    auto says_yes = [&](int32_t op, int32_t, intptr_t, void*) -> intptr_t { if (op == 50) { ++vendor_calls; return intptr_t(&fake); } return op == 51 ? 1 : 0; };
    auto says_no = [&](int32_t op, int32_t, intptr_t, void*) -> intptr_t { if (op == 50) { ++vendor_calls; return intptr_t(0x1234); } return 0; };
    CHECK(vst2_screen(says_yes) == &fake && vendor_calls == 1);
    CHECK(vst2_screen(says_no) == nullptr && vendor_calls == 1);
    CHECK(vst2_host_can_do("sampleScreen", false) == 1 && vst2_host_can_do("sampleScreenKeys", false) == 0 && vst2_host_can_do("sampleScreenKeys", true) == 1);
    CHECK(vst2_host_can_do("sendVstEvents", true) == 0 && vst2_host_can_do(nullptr, true) == 0);
    CHECK(vst2_host_vendor(0x53505343) == Vst2ScreenCall::Redraw && vst2_host_vendor(0x5350534B) == Vst2ScreenCall::Keys && vst2_host_vendor(1) == Vst2ScreenCall::None);
    CHECK(vst2_host_vendor(0x53505350) == Vst2ScreenCall::Pads);
    CHECK(vst2_host_can_do("sampleScreenPads", true) == 0 && vst2_host_can_do("sampleScreenPads", true, true) == 1);
    CHECK(clap_screen_host_2_id("sample.screen-host/2") && !clap_screen_host_2_id("sample.screen-host/1") && !clap_screen_host_id("sample.screen-host/2"));
    static_assert(offsetof(sample_screen_host_2_t, redraw) == offsetof(sample_screen_host_t, redraw)
                  && offsetof(sample_screen_host_2_t, keys) == offsetof(sample_screen_host_t, keys), "version 2 starts as version 1");
    static_assert(offsetof(sample_screen_frame_t, bank) + 1 == offsetof(sample_screen_frame_t, pots), "bank sits where reserved was");
    std::vector<uint32_t> a(320 * 218, 0x102030), b = a;
    CHECK(changed_rect(a.data(), b.data(), 320, 218, 320).empty());
    b[10 * 320 + 5] = 0xff000000u | 0x102030; // the top byte is not a change
    CHECK(changed_rect(b.data(), a.data(), 320, 218, 320).empty());
    b[10 * 320 + 5] = 0xffffff;
    b[40 * 320 + 300] = 0;
    auto r = changed_rect(b.data(), a.data(), 320, 218, 320);
    CHECK(r.x == 5 && r.y == 10 && r.w == 296 && r.h == 31);
    CHECK(rgb565(0xffffff) == 0xffff && rgb565(0) == 0 && rgb565(0xff0000) == 0xf800 && rgb565(0x00ff00) == 0x07e0 && rgb565(0x0000ff) == 0x001f);
    std::vector<uint16_t> panel(320 * 240, 0);
    to_rgb565(b.data(), 320, r, panel.data(), 320);
    CHECK(panel[10 * 320 + 5] == 0xffff && panel[40 * 320 + 300] == 0 && panel[11 * 320 + 6] == rgb565(0x102030) && panel[0] == 0);
}
} // namespace

int main() {
    companion_packages();
    page_files();
    screen_helpers();
    if (failures) { std::printf("%d failed\n", failures); return 1; }
    std::printf("host ok\n");
    return 0;
}
