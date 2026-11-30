# Companion screens

<!-- SPDX-License-Identifier: MIT -->

A companion screen draws a plug-in's page on the MPC Sample's screen without
changing the plug-in. It is installed apart from the plug-in, by anyone, for
a plug-in as it is released.

A plug-in can also draw its own screen ([Plug-in screens](screens.md)).
That needs its maker to build it in. A companion does not.

- The interface is one header, plain C:
  [include/sample_companion.h](../include/sample_companion.h). It uses the
  frame and inputs of [sample_screen.h](../include/sample_screen.h).
- The screen is a library for the MPC Sample (aarch64 Linux). It works for a
  plug-in in any format the host takes companions for: it sees parameters by
  index and name only.
- A host runs it with the host library ([hosting](hosting.md)):
  `sample_host::CompanionSession` over a `CompanionHost`.

## The folder

```
<folder>/
    screen.json
    screen-aarch64.so
    assets/          (its own files, if any)
    LICENSE
```

The host says where these folders go (Melodee: `Melodee/Plugin Screens/` on
the card). The plug-in stays where it is. Removing the screen's folder leaves
the plug-in and every project that uses it as they were; the host shows its
own pages for it again the next time the plug-in opens.

## screen.json

```json
{
  "name": "Profit-5 Panel",
  "author": "Kerem Kilic (Ellic Studio)",
  "version": "0.1.0",
  "sdk": 1,
  "library": "screen-aarch64.so",
  "plugin": {"vst2": "Pft5", "name": "Profit-5", "vendor": "sd88me"},
  "params": [
    {"index": 0, "name": "PM Filt Env"},
    {"index": 2, "name": "A Frequency", "steps": 60}
  ]
}
```

| Field | Meaning |
|-------|---------|
| `name` | The screen's name, as notices say it |
| `author`, `version` | For the person installing it |
| `sdk` | The interface version it was built for. A later one than the host has is refused |
| `library` | The library in the folder; `screen-aarch64.so` when left out |
| `plugin` | Which plug-in: `vst2` (its unique ID, four letters or a number), `clap`, `lv2`, or `name` and `vendor`, as a page file names one |
| `params` | The parameters the screen uses: the plug-in's `index` for each and the plug-in's `name` there. Their order makes the screen's handles: the first is handle 0 |
| `steps` | Positions − 1, for a parameter whose plug-in does not say (VST2 never does). 1 is a switch |

At most 512 parameters. `sample_host::read_companion_manifest()` reads it and
says why one cannot be used.

## When a host uses it

When a plug-in opens, the host reads each folder's screen.json. A screen fits
when it names the plug-in and every parameter it lists is at its index with
that exact name (`sample_host::companion_fit()`). A VST2 plug-in's indices can
move between versions; the names catch that.

A host shows, in this order:

1. the plug-in's own screen, when it draws one;
2. the one companion screen that fits (`pick_companion()`: two that fit the
   same plug-in, and neither is used);
3. its own pages, or a page file's.

A screen that does not fit, cannot be read, or stopped should be said where
the user can read it, one line each (Melodee: `problems.txt` in the folder):

```
Profit-5 Panel: not for this Profit-5: parameter 13 is "Cutoff", not "Cutoff Frequency"
```

## How it runs

- The host runs the screen in a process of its own (`CompanionHost`), at
  normal priority, with its memory limited on Linux. One screen is open at a
  time: the one in view. A screen shown again starts afresh.
- The screen reads copies of the parameters and programs, which the host
  reads from the plug-in on its screen thread (`CompanionPlugin`). It never
  calls the plug-in.
- What the screen asks for waits in `CompanionSession::take()`; the host
  makes it the way a pot turn on the plug-in does. K1-K3 on the screen's
  three are the host's pots, with pickup. A program it picks is picked as the
  host's preset list picks one.
- A value the screen asked for reads back at once, before the host has made
  it, so two encoder detents in a row add up.
- The screen is stopped, and the host's pages come back, when it crashes,
  exits, takes longer than half a second to draw, sends more than 192
  messages for one draw, sends a message the host cannot read, or asks for a
  handle or program the plug-in does not have. `running()` turns false and
  `stop_reason()` says why.
- The plug-in's sound and saved state are the plug-in's. A project never
  needs a companion screen to open.

## The calls

See the header for each call. In short:

| The screen exports | |
|--------------------|-|
| `sample_companion_entry(host_abi)` | its table, or NULL when it cannot run on that host |
| `create(host)`, `destroy(screen)` | one screen per plug-in instance |
| `draw(screen, frame)` | as sample_screen.h's draw |
| `input(screen, input)` | wheel, Push, Minus / Plus |
| `controls(screen, handles)` | the handles K1-K3 turn now |

| The host gives | |
|----------------|-|
| `param(host, handle, out)` | value, default, steps, name, text |
| `set(host, handle, value)` | ask for a value, 0..1 |
| `program(host, out)`, `select_program(host, n)` | the programs, and pick one |
| `redraw(host)` | draw again soon |
| `extension(host, id)` | later additions; none yet |

## Without an MPC

`sample-preview` runs a package on a plug-in built for the computer it runs
on, as a host does, and writes the screen as PNGs:

```sh
build/sample-preview PLUGIN.so out --companion FOLDER wheel:1 push plus
```

It prints each edit and program the screen asked for (`edit=INDEX:VALUE`,
`program=N`), `stopped=` with the reason when the screen was stopped, and
each listed parameter's value at the end. tests/run.sh runs it against a
fixture that misbehaves on purpose.

## In Melodee

Melodee reads packages from `Melodee/Plugin Screens/` and takes companions
for VST2 plug-ins (64-bit, and 32-bit ARM through its bridge; the screen is
always 64-bit). It also loads libraries that export
`melodee_companion_entry`, its first name for the same table.
