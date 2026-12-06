# Hosting: adding the SDK to a mod OS

<!-- SPDX-License-Identifier: MIT -->

For developers of an app or OS that runs on the MPC Sample and hosts plug-ins.
The host library is MIT: copy it, link it, change it.

## What to take

| Part | Files | Needs |
|------|-------|-------|
| Formats | `include/sample_screen.h`, `include/sample_companion.h` | C99 or C++ |
| Screen calls, panel helpers | `host/include/sample_host/screen.h` | C++17, header only |
| Page files, screen.json | `host/include/sample_host/page_file.h`, `companion_package.h`, `json.h` | C++17, header only |
| Companion screens | `companion_host.h`, `companion_session.h`, `companion_protocol.h`, `host/src/*.cpp` | C++17, POSIX (Linux; macOS for tests) |

`make` builds `build/libsample_host.a` for the computer it runs on; for the
MPC Sample build the two sources with the host's own aarch64 compiler, or
build with `make CXX=aarch64-linux-gnu-g++ build/libsample_host.a`.

The library does not load plug-ins: the host keeps its own CLAP and VST2
code, and calls the library at the points below.

## Plug-in screens

### CLAP

1. In the host's `clap_host.get_extension(host, id)`: when
   `sample_host::clap_screen_host_id(id)`, return a `sample_screen_host_t`
   whose `redraw` marks the plug-in for a draw (and for a block, with
   `SAMPLE_SCREEN_RUN`) and whose `keys` keeps the bits. Both may be called
   from any thread: use atomics. With pad lights, answer
   `sample_host::clap_screen_host_2_id(id)` too, with a
   `sample_screen_host_2_t` whose `pads` copies the 16 colours (NULL: the
   host's lights again); the same table may answer both IDs.
2. After `plugin->init()`: `sample_host::clap_screen(plugin)` gives the
   plug-in's table, or null.

### VST2

1. In the host's audioMaster callback:
   - `audioMasterCanDo` (37): return `sample_host::vst2_host_can_do(text, keys, pads)`
     when it is not 0, else the host's own answer. Pass `keys` true when the
     host hands **MUTE** and **ERASE** to a page, `pads` true when it takes
     pad lights.
   - `audioMasterVendorSpecific` (35): `sample_host::vst2_host_vendor(index)`
     says whether it is a redraw (value: flags), keys (value: bits) or pads
     (`ptr`: 16 colours, or null).
2. After `effOpen`: `sample_host::vst2_screen(dispatch)`, where
   `dispatch(opcode, index, value, ptr)` calls the plug-in's dispatcher. It
   asks `effCanDo("sampleScreen")` first and makes the vendor call only on a
   yes.

### The screen thread

- Call `draw()`, `input()` and `controls()` from one thread of the host's,
  never the audio thread, and never while another non-audio call into the
  plug-in runs. A try-lock on the lock that guards those calls, and a retry a
  tick later, keeps the screen thread from waiting.
- Give each area the size your layout leaves for it, within sample_screen.h's
  limits (`sample_host::screen_size_ok()`), and say it in every frame's
  `width` and `height`. Keep one pixel buffer per area for each plug-in: the
  plug-in draws only what changed. Set `redraw_all` when the buffer does not
  hold its last picture (first draw, another plug-in drew there, the area or
  its size changed).
- Draw when the plug-in asked (`redraw`), after an input, and when something
  in the frame changed (`playing`, `shift`, pots, `bank`).
- With pad lights: show the plug-in's colours on the pads while its track is
  in view and no job of the host's own lights them, a held or sounding pad
  flaring over them as usual; send `bank` in each frame.
- After each draw and input, ask `controls()` and bind **K1**–**K3** to the
  three parameters as the host binds any parameter. Fill `pots` and
  `pots_live` from the host's pickup state (`sample_host::frame_pots()`).
- Draw nothing of the host's over the page except **B1**–**B3**, menus,
  notices and questions.
- To the panel: `sample_host::changed_rect()` against the last picture sent,
  then `sample_host::to_rgb565()` of that rectangle.

### Inputs

Send the encoder (`SAMPLE_SCREEN_WHEEL`), its push (`SAMPLE_SCREEN_PUSH`,
on release, when it was not held), **−** / **+** (`SAMPLE_SCREEN_STEP`), and,
while `keys` has their bits, **MUTE** and **ERASE** taps. Keep the encoder
held and **SHIFT** + push for the host.

## Companion screens

1. Find packages: each folder in the host's screens folder with a
   `screen.json`. `read_companion_manifest()` reads it; keep `why` for the
   user.
2. When a plug-in opens without its own screen: fill a `CompanionTarget`
   (the plug-in's identity and every parameter's name by index), call
   `companion_fit()` for each package, and `pick_companion()` on the results.
3. One `CompanionHost` for the whole host. Its helper is a binary that calls
   `companion_helper_main()`:
   - the host's own binary: `CompanionHost()` starts it again with
     `--sample-companion-helper`; the host's `main()` must check for that
     argument first and return `companion_helper_main()`;
   - or `tools/companion-helper`: `CompanionHost(path, {})`.
4. For the plug-in: a `CompanionPlugin` over the host's plug-in object (names,
   defaults, positions, values, value texts, programs; called on the screen
   thread), and a `CompanionSession` with it. Call `draw()`, `input()`,
   `controls()` and `take_redraw()` as for a plug-in's own screen.
5. `take()` gives the screen's requests: make each on the plug-in as a pot
   turn or a preset pick would, on the plug-in's own thread.
6. When `running()` turns false, show the host's own pages and tell the user
   `stop_reason()`. Do not start that screen again until the host restarts.

The helper runs at normal priority (nice 10), with signals reset, no files
but its two, its data limited to 128 MB more than at start (Linux), and dies
with the host (Linux). The host gives a draw 500 ms.

## Page files

`read_page_file()` and `page_file_matches()` against a `PluginIdentity`
(CLAP id, VST2 unique ID, LV2 URI, name and vendor). Laying the pages out on
the host's screen, finding parameters by name or ID, and drawing skins are
the host's (Melodee's code for those is AGPL; this format is not).

## Plug-ins made with inMusic's SDK

inMusic's MPC plug-in SDK ([mpc-plugin-builder-sdk](https://github.com/inmusic-software/mpc-plugin-builder-sdk))
makes VST2 plug-ins in folders named `<Manufacturer> - VST - <Name>/` with a
`plugin.json`. The stock MPC Sample loads its effects only, as Knob FX. A mod
OS can load all of them, instruments included:

- `plugin.json`: `file64` (aarch64) or `file32` (armv7, needs a bridge),
  `isInstrument` or `kind`, `numInputs` / `numOutputs`, `uid`, and `knobs` /
  `shiftKnobs` (the six parameters stock shows on **K1**–**K3** and
  **SHIFT** + **K1**–**K3**, with labels: a good first page).
- The plug-in finds its data from its own library's path (`dladdr`), not the
  working directory.
- Its host contract, as inMusic states it (docs/host-contract.md there): a
  fixed 44.1 kHz; blocks up to the announced size; in-place processing (the
  same buffers in and out); `processEvents` before every block of an
  instrument, even empty; program 0 selected after load; state as a bank
  chunk. A host that runs these plug-ins should keep to it.
- Presets: `.xpl` files, uid in decimal or hex.
