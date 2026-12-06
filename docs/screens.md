# Plug-in screens

<!-- SPDX-License-Identifier: MIT -->

A plug-in can draw its own page on the MPC Sample's screen, with its own
code: its own look, pictures that move with the sound, its own use of the
encoder. It is an extension the plug-in offers, not a special build: the same
plug-in file works in every other host, which never asks for it. A host that
takes screens needs no change for a new plug-in.

- CLAP and VST2 plug-ins, built for the MPC Sample (aarch64 Linux) as any
  plug-in that runs there must be. 32-bit ARM VST2 plug-ins work too in a
  host that runs them in a bridge.
- The format is one header, plain C: [include/sample_screen.h](../include/sample_screen.h).
  Copy it into the plug-in.
- An example, one source for both formats: [examples/screen-example](../examples/screen-example/).
- A plug-in that writes no code can still set its pages and its look with a
  [page file](page-files.md). A screen for a released plug-in, made by anyone:
  [companion screens](companions.md).

## Where it shows

| Area | Where | Size the host may give | Melodee's |
|------|-------|------------------------|-----------|
| The page | everything under the soft keys **B1**–**B3** | 240–320 × 160–240 | 320 × 218 |
| The strip | an effect in a track, bus or master chain, under the chain's slots | 240–320 × 96–240 | 320 × 144 |

Each host has its own top row and chain, so the host says the area's size in
every frame (`width`, `height`). Lay out from those two and nothing else: put
what matters most where it still fits at the smallest size, and use the room
a larger area gives. The limits are `SAMPLE_SCREEN_MIN_WIDTH`,
`SAMPLE_SCREEN_MAX_WIDTH`, `SAMPLE_SCREEN_MIN_PAGE_HEIGHT`,
`SAMPLE_SCREEN_MIN_STRIP_HEIGHT` and `SAMPLE_SCREEN_MAX_HEIGHT`. A size can
change between draws (another page, another host setting); the frame then has
`redraw_all` set.

The host keeps **B1**–**B3**, its menus, notices and questions, drawn over the
page. It draws nothing over the plug-in's own controls. Which of the host's
pages shows the plug-in's page is the host's choice (Melodee's: see
[In Melodee](#in-melodee)).

## The calls

The plug-in offers a table of three calls, `sample_screen_t`:

- `draw(plugin, frame)`: draw into `frame->pixels`; return true if anything
  new was drawn, false if nothing changed.
- `input(plugin, input)`: an input on its page; return true if it used it.
- `controls(plugin, ids)`: the three parameters **K1**–**K3** turn, in the
  format's own IDs (a CLAP param id, a VST2 parameter index);
  `SAMPLE_SCREEN_NO_CONTROL` for a pot that turns nothing. Asked after every
  input and draw, so the three may change with what the page shows.

The host offers two calls back, `sample_screen_host_t`:

- `redraw(host, flags)`, from any thread: the picture changed (a value, a
  meter, an animation's next frame), so the host calls `draw()` soon. With
  `SAMPLE_SCREEN_RUN` it also runs the plug-in's next block though it is
  silent, for an input its audio side must hear (a host may skip silent
  plug-ins).
- `keys(host, keys)`: the printed buttons the plug-in's page takes from now
  on, `SAMPLE_SCREEN_KEY_MUTE` and `SAMPLE_SCREEN_KEY_ERASE`, or 0 for none.
  Call it when that changes, from any thread. NULL in a host that does not
  hand them over. See [Printed buttons](#printed-buttons).

Since 0.2.0 a host may offer version 2 of its table, `sample_screen_host_2_t`:
the same two calls in the same places, then

- `pads(host, colours)`: the 16 pads' colours, pad 1 (bottom left) first,
  0x00RRGGBB each, 0 for a dark pad; NULL gives the pads back to the host's own
  lights. The host copies them before it returns. Call it when they change,
  from any thread. See [Pad lights](#pad-lights).

### The frame

| Field | What |
|-------|------|
| `pixels`, `stride` | 32-bit pixels, 0x00RRGGBB, row after row; they hold the plug-in's last picture |
| `width`, `height` | the area's size, the host's, within the limits above |
| `area` | `SAMPLE_SCREEN_PAGE` or `SAMPLE_SCREEN_STRIP` |
| `redraw_all` | 1: the pixels are not its last picture; draw every one |
| `colour` | the track's colour |
| `time_ms` | the host's clock, for animation |
| `playing`, `shift` | the host plays; **SHIFT** is held |
| `pots[3]`, `pots_live[3]` | where **K1**–**K3** sit (0-127, -1 not known yet), and whether each drives its value yet |
| `bank` | the pad bank in view, 1 = A, 2 = B and so on; 0 when the host does not say (hosts before 0.2.0, a track without banks) |

### Inputs

| `kind` | When | `value` |
|--------|------|---------|
| `SAMPLE_SCREEN_WHEEL` | the encoder turned | detents, clockwise positive |
| `SAMPLE_SCREEN_PUSH` | the encoder pushed and let go | 1 |
| `SAMPLE_SCREEN_STEP` | **−** or **+** | -1 or 1 |
| `SAMPLE_SCREEN_MUTE` | **MUTE** tapped, while its page takes it | 1 |
| `SAMPLE_SCREEN_ERASE` | **ERASE** tapped, while its page takes it | 1 |

`shift` says whether **SHIFT** is held. The encoder held, and **SHIFT** +
push, stay the host's.

### Printed buttons

On a plug-in's page **MUTE** and **ERASE** do the host's jobs. A page with a
list of its own, where something can be switched off or removed (an effect
chain, a step list), can take their taps instead: tell the host with `keys()`
while such a thing is selected, and 0 when it is not.

- **MUTE** tapped (pressed and let go with no pad between) comes as
  `SAMPLE_SCREEN_MUTE`. Held, with pads, it still mutes tracks.
- **ERASE** tapped on its own comes as `SAMPLE_SCREEN_ERASE`; the host lights
  **ERASE** while the page takes it. **SHIFT** + **ERASE** stays the host's.
- Only on the plug-in's page. On an effect's strip the chain's own **MUTE**
  and **ERASE** act on the slot.

## Pad lights

An instrument can light the 16 pads while its track is the one in view, for
example to show which pads hold a sample and which one sounds or waits. Call
`pads()` with 16 colours, and again whenever one changes.

- The colours are for the bank in view. A plug-in with more than 16 pads reads
  `bank` in each frame and sends that bank's 16 again when it changes. The
  host draws a frame when the bank changes.
- The host's own jobs keep their lights: mute mode, pad effects, a pad picker
  and the like. A pad held or sounding still flares over the plug-in's colour.
- `pads(host, NULL)` gives the pads back to the host's lights.
- The colour is what the pad's LEDs show: 0xFF0000 is full red, 0x200000 a
  dim one.

## K1-K3 and pickup

The host binds **K1**–**K3** to the three parameters `controls()` names, as
it binds any plug-in parameter (takeover, reset to default, fine steps).

Each control is drawn once, by the plug-in. The host draws no ring or card
over it, so the plug-in shows the pickup itself: while `pots_live[k]` is 0
the pot has not reached the value, and `pots[k]` says where it sits (the
example draws a small mark there).

## Each format

**CLAP.** The plug-in's `get_extension(SAMPLE_SCREEN_CLAP)` (`"sample.screen/1"`)
returns its table, `plugin` being its `clap_plugin_t*`. The host's
`get_extension(SAMPLE_SCREEN_CLAP_HOST)` (`"sample.screen-host/1"`) returns
`sample_screen_host_t`, `host` being the `clap_host_t*`; null in a host
without screens. `get_extension(SAMPLE_SCREEN_CLAP_HOST_2)`
(`"sample.screen-host/2"`) returns `sample_screen_host_2_t` in a host with pad
lights, null in one without.

**VST2.** The host first asks `effCanDo("sampleScreen")`; a plug-in with a
screen answers 1. Only then does it call `effVendorSpecific` (50) with index
`SAMPLE_SCREEN_VST2` (`'SPSC'`), and the plug-in returns its table as an
`intptr_t`, `plugin` being its `AEffect*`. The plug-in finds a host with
screens by `audioMasterCanDo("sampleScreen")` returning 1, and asks for a
draw with `audioMasterVendorSpecific` (35), index `SAMPLE_SCREEN_VST2`, value
the flags. Once `audioMasterCanDo("sampleScreenKeys")` returned 1, it tells
its keys with `audioMasterVendorSpecific`, index `SAMPLE_SCREEN_VST2_KEYS`
(`'SPSK'`), value the keys. Once `audioMasterCanDo("sampleScreenPads")`
returned 1, it sets the pads' colours with `audioMasterVendorSpecific`, index
`SAMPLE_SCREEN_VST2_PADS` (`'SPSP'`), `ptr` the 16 colours or NULL.

A host without screens, the stock MPC app among them, does not answer 1 to
either `audioMasterCanDo` question and never makes the vendor call: the
plug-in runs there as an ordinary plug-in.

## Threads

`draw()`, `input()` and `controls()` come from a thread of the host's own:
never the audio thread, and never while another of the plug-in's non-audio
calls runs (CLAP's main-thread calls; VST2's dispatcher calls other than
processing). Each should take under 2 ms. `redraw()`, `keys()` and `pads()`
may be called from any thread, the audio thread too.

## Drawing well

- Return false from `draw()` when nothing it shows changed: the screen then
  does no work at all.
- Draw only what changed, unless `redraw_all` says otherwise; the pixels keep
  the last picture.
- The panel gets only the rectangles that changed. A needle or a light costs
  little; a picture that changes all over runs at about 18 frames a second.
- The panel shows 16-bit colour (RGB565): gradients look smoother dithered.
- Text 11 pixels tall or more stays readable at arm's length.
- Ask for draws as the sound moves (a meter) at most every 30 ms or so, and
  stop asking when nothing moves.

## Without an MPC

`sample-preview` (tools/preview) opens a plug-in built for the computer it
runs on, Linux or macOS, and writes the screen as PNGs into a folder: `0.png`,
then one after each step.

```sh
make
build/sample-preview build/screen-example.clap out wheel:10 plus push k1:64 strip
```

Steps: `wheel:N`, `push`, `minus`, `plus`, `mute`, `erase`, `shift` (held
until `shift` again), `k1:V`, `k2:V`, `k3:V` (a pot to V, 0-127, driving its
parameter from then), `param:I:V` (parameter I to V/1000), `program:N`,
`play`, `stop`, `page` and `strip` (the area, at Melodee's sizes),
`size:WxH` (the area's size; one outside the limits is refused), `wait:MS`. A
CLAP library's first plug-in (name it `.clap`), or a VST2 library. Try a
plug-in at the smallest sizes too:

```sh
build/sample-preview build/screen-example.clap out size:320x160 strip size:320x96
```

## The example

[examples/screen-example](../examples/screen-example/): Screen Example, a
drive effect (Drive, Tone, Mix). It draws its name, the clip's curve, the
levels in and out and its three knobs, on its page and its strip, laid out
from the frame's size (the knobs on the bottom row, the curve and levels in
what is left, left out when too little is); **−** /
**+** pick a knob, the wheel turns it, push sets it back to its default. One
C++ file, one library with both entry points: name it `.clap` or `.so`.

```sh
cd examples/screen-example
make                # screen-example.clap and .so for the machine it runs on
make armv7          # screen-example-armv7.so, 32-bit ARM VST2
```

## In Melodee

Melodee shows a plug-in's page on Stage, **B1** **PANEL** (before PRESETS and
EDIT) on a PLUGIN track, and on an effect's full page (Push on the effect in
its chain); the strip under a chain's slots. Stage's **EDIT** stays Melodee's
pages of the parameters. Settings > SCREEN > **Plug-in screens** off gives
Melodee's own pages for every plug-in.

Melodee also answers the IDs of its first version of this format
(`melodee.screen/1`, `melodee.screen-host/1` and `/2`, `melodeeScreen`,
`'MLSC'`, `melodeeScreenKeys`, `'MLSK'`), with the same tables, so plug-ins
built against Melodee's earlier header keep working. Its 32-bit bridge does
not pass `keys` on yet.
