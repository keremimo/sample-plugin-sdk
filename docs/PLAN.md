<!-- SPDX-License-Identifier: MIT -->
# Plan

Goal: one MIT SDK for plug-ins on the MPC Sample under a mod OS, with everything
inMusic's open-source MPC plug-in SDK
([inmusic-software/mpc-plugin-builder-sdk](https://github.com/inmusic-software/mpc-plugin-builder-sdk),
MIT, 1.1) has, plus what the stock MPC Sample cannot do. Any mod OS can take
the host side; any plug-in maker the plug-in side.

inMusic's SDK makes VST2 plug-ins for MPC OS 3 (instruments and effects, a
touch UI from JSON skins) and, on the stock MPC Sample 1.4, effects only: Knob
FX with 6 parameters, no screen. This SDK builds on it. inMusic's SDK is taken
as it is (a submodule, never edited); a plug-in made with it runs on stock as
before, and gets the rest under a mod OS.

## What a plug-in gets

| | Stock MPC Sample 1.4 | Mod OS with this SDK |
|---|---|---|
| Effects | Knob FX, 6 parameters | yes, all parameters |
| Instruments | no | yes |
| The plug-in's own screen | no | `sample_screen.h`, CLAP and VST2 |
| A screen for a released plug-in | no | companion screens, `sample_companion.h` |
| Pages of parameters on K1-K3 | no | page files, `plugin.json` knobs, inMusic Q-Links |
| Presets | no | programs, `.xpl` |
| 32-bit ARM VST2 | no | through the host's bridge |
| CLAP | no | yes |

## Parity with inMusic's SDK

Plug-in side (makers):

| inMusic | Here |
|---|---|
| `framework/mpc_plugin.h`, `mpc_vst2_abi.h`, `mpc_resources.h`, `dsp/` | used as they are; `framework/sample_plugin.h` adds the screen to an `mpc::Plugin` (wraps the VST2 dispatcher, no edit of their files) |
| templates (effect, instrument), `new_plugin.py` | the same plus a screen template; instruments marked for the MPC Sample |
| examples: SimpleSynth, DrumSynth, StereoDelay | run as they are under a mod OS; one of them with a screen; Screen Example (raw C, CLAP and VST2); a companion example |
| `build.py`, Docker, `exports.map` | used as they are; exports list gains nothing (the screen goes through the dispatcher) |
| `host-sim` | `tools/preview`: loads CLAP or VST2, runs input steps, writes the screen as PNG; companions too |
| `validate.py` | plus checks: the screen answers, draws in time, names its K1-K3 |
| `package.py` | plus screen and page files in the folder |
| `gen_ui.py`, ui-kit, `ui.json` | used as they are for MPC OS 3; page files for the MPC Sample's 320 x 240 screen |
| `mpc_remote.py` (MPC OS 3 over SSH) | deploy to a mod OS (its web upload or SSH), per host |
| docs, schemas, agent skills, CI | the same for this SDK's parts |

Host side (mod OS developers):

| Feature | Host library | Melodee today |
|---|---|---|
| Plug-in screens: CLAP and VST2 handshake | `sample_host/screen.h` | yes (old IDs) |
| Companion screens: helper process, protocol, limits | `companion_host`, `companion_session` | yes |
| screen.json read and match | `companion_package.h` | yes |
| Page files and skins: read and match | `page_file.h` | yes |
| `plugin.json` (all keys, Knob FX `knobs`/`shiftKnobs`) | to add | name, kind, files only |
| inMusic skins: Q-Links.json pages | to add (reader) | partly |
| inMusic skins: TUI.json drawn on 320 x 240 | open question | tab names only |
| `.xpl` presets (decimal and hex uid, `state`/`state64`) | to add (reader) | yes, decimal uid read as 0 |
| VST2 host contract (load order, nudge, canDo, sysex) | reference in docs/hosting.md | partly |
| armv7 VST2 bridge | not in the SDK yet (has a second author's lines) | yes |

## Names

The format IDs are neutral: `sample.screen/1`, `sample.screen-host/1`, VST2
`sampleScreen` / `'SPSC'`, keys `sampleScreenKeys` / `'SPSK'`,
`sample_companion_entry`, page files `"sample-pages": 1`. Melodee keeps
answering its older `melodee.*` IDs, `melodee_companion_entry` and
`"melodee-pages"` so released plug-ins and screens keep working. The tables
and structs are the same layout under both names.

## Phases

1. This repository: the ABI headers, the host library moved out of Melodee
   (screens, companions, screen.json, page files), Screen Example, the
   preview tool, tests on Linux and macOS, docs. Melodee builds on it.
2. Plug-in side on inMusic's framework: inMusic's SDK as a submodule,
   `framework/sample_plugin.h`, drawing helpers, templates, an inMusic
   example with a screen, a companion example, validate/package additions.
3. Host side readers: `plugin.json` with Knob FX, Q-Links.json, `.xpl`;
   docs/hosting.md with the VST2 host contract as inMusic states it.
4. Open: a reusable VST2/CLAP host core and the armv7 bridge (the bridge has
   hdslave's lines, PR 46: his consent or a rewrite of them first); drawing
   inMusic TUI.json skins on the MPC Sample's screen; VST3 and LV2 screens.
