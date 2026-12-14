# MIDI FX

<!-- SPDX-License-Identifier: MIT -->

A MIDI FX is a plug-in that gets a track's notes before the track's sound
does, and sends on the notes to play. It can change notes, add notes, or play
notes of its own with none coming in (a sequencer, a generator). It uses the
standard calls of its format: there is nothing of this SDK in it but its
[screen](screens.md), and that is optional.

- CLAP and 64-bit VST2, built for aarch64 Linux.
- It plays its own track only. MIDI channels do not choose a track.
- Three examples, each one source for both formats:
  [examples/midi-fx](../examples/midi-fx/).

## The rules

1. **Say that it is one.** CLAP: the `note-effect` feature, and a note output
   port. VST2: answer 1 to `effCanDo("sendVstMidiEvent")`, and do not set the
   synth flag.
2. **Send notes to the host**, each at its frame in the block and in time
   order.
3. **End every note you start**, also when the transport stops or jumps, after
   a reset, and on All Notes Off and All Sound Off.
4. **Pass on what you do not use.** A note that came in is heard only if the
   plug-in sends it.
5. **Audio ports are not needed.** The audio input is silence and the output is
   ignored. A VST2 plug-in still has `processReplacing`.

A host offers a MIDI FX among its MIDI FX by rule 1. One that does not say so
may still be picked by hand, from the list of all plug-ins.

### A plug-in that also has a sound

Put two descriptors in the CLAP bundle, each with its own id: an instrument and
a note effect. The host then lists each where it belongs, and no output switch
is needed.

```cpp
const char* const synth_features[] {CLAP_PLUGIN_FEATURE_INSTRUMENT, nullptr};
const char* const notes_features[] {CLAP_PLUGIN_FEATURE_NOTE_EFFECT, nullptr};
// get_plugin_count() returns 2; create_plugin() makes the one whose id it is given
```

A VST2 library holds one plug-in: build a second library, with its own unique
ID and without the synth flag.

## Notes out

**CLAP.** Push events to `out_events` in `process()`. Raw MIDI notes
(`CLAP_EVENT_MIDI`) count too.

```cpp
clap_event_note note {};
note.header = {sizeof(note), frame, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0};
note.note_id = -1; note.port_index = 0; note.channel = 0; note.key = 60;
note.velocity = 0.8;
process->out_events->try_push(process->out_events, &note.header);
```

Let the note input port take both `CLAP_NOTE_DIALECT_CLAP` and
`CLAP_NOTE_DIALECT_MIDI`. With CLAP notes alone the plug-in gets no controllers,
no key pressure, and no All Sound Off (120) or All Notes Off (123) as messages.

The host sends those two as CLAP notes first: 120 as a choke, 123 as an end, for
each key that went into the plug-in. Take a choke as an end. The messages
themselves follow only if the port takes the MIDI dialect. Without it, nothing
tells the plug-in to end notes of its own that no key started.

**VST2.** Call the host with `audioMasterProcessEvents` (8) and a list of MIDI
events, from `processReplacing`.

```cpp
Vst2Midi on {}; // this and Vst2Events are in examples/midi-fx/formats.cpp
on.type = 1; on.size = sizeof(on); on.at = frame;
on.bytes[0] = 0x90; on.bytes[1] = 60; on.bytes[2] = 100;
Vst2Events<1> list {};
list.count = 1; list.events[0] = &on;
host(effect, 8, 0, 0, &list, 0); // the callback VSTPluginMain was given
```

Keep the events that came with `effProcessEvents` until `processReplacing`:
only there are the block's length and the transport known. Send the whole block's
events as one list in time order, from the thread that called
`processReplacing`. What another thread sends is not played.

## What the host does with them

| | |
|---|---|
| Events | Notes and key pressure are played. Controllers, bend and program changes sent by the plug-in are ignored; those of the track reach the instrument without it. |
| How many | 512 events a block. Over that, ends are kept first and starts are left out. |
| Frames | A frame outside the block is moved to its nearest end. |
| A key | It has one note. A second start on it ends the first. |
| Ends | CLAP: matched by key, note id and channel; -1 is any. VST2: by key alone. |
| No notes out | The track is silent. That is right for a filter or a gate, and wrong for a plug-in that forgets rule 4. |
| Sample rate | The device's, with no converter. Read it in `activate()` or `effSetSampleRate`; do not assume 44.1 kHz. |
| Blocks | Any length up to the announced one. It is run in every block, with or without notes in. |
| Stop | The host ends what sounds. A plug-in that ignores the transport may start new notes after it, and they are played. |
| Muted track | The host ends what sounds, and nothing the plug-in starts is heard. |
| Bypass | It is not run, and the host ends its notes. When it is back, All Sound Off and All Notes Off come first; for how a CLAP plug-in gets them, see [Notes out](#notes-out). |
| Plug-in stopped or removed | The host ends its notes. |

## Notes of its own

A plug-in may start a note at any time: with no note in, and with the transport
stopped. Pulse follows the transport; a drone or a free-running sequencer need
not.

To follow it, read the place and the tempo in every block:

- CLAP: `process->transport`, and `CLAP_EVENT_TRANSPORT` in `in_events` for a
  change inside the block.
- VST2: `audioMasterGetTime` (7) in `processReplacing`.

Count the steps you have played, and start again from the place when it is not
where the last block ended. Working out each block's steps from the place alone
plays a step twice, or leaves one out, when a step falls between two blocks.

**The end of a loop.** The place comes once a block. When a loop ends inside a
block, the plug-in hears of it one block later, and has already played the step
on the loop's end. By its own count that is the step after the loop, but it is
the loop's top. This is heard where a step's number matters: in a one-bar song
loop, a ring of 5 steps would play its first step on the first pass only.

Read the loop's range to number that step as the top:

- CLAP: `loop_start_beats` and `loop_end_beats`, with
  `CLAP_TRANSPORT_IS_LOOP_ACTIVE`.
- VST2: `cycleStartPos` and `cycleEndPos`, with the flags
  `kVstTransportCycleActive` (`1 << 2`) and `kVstCyclePosValid` (`1 << 12`).

`Steps::number()` in the examples does it. Melodee sends the range while its
song plays in a loop that will come round. A clip that loops has none: its
place runs on. A host that sends no range leaves the step numbered as the one
after the loop.

**Swing.** In Melodee the place moves with the swing, so steps counted from it
swing with the clip. The tempo is the plain one, and inside a block the plug-in
counts on at that. Its steps are then at most half a block from the clip's, at
75 % swing: 64 frames of 128.

**After a bypass** the place is further on than where the plug-in stopped.
Leave out the steps in between: played now, they are late. The examples do so
when the place is ahead by more than twice the last block's length. A smaller
difference can be a tempo change, or swing: the place may then move faster than
the tempo. A step in it is played at once, also after a bypass that short.

A host can send a MIDI track early, for a device that is heard late. Past what
its audio latency covers, notes of the plug-in's own go out less early than the
clip's, and do not line up with them exactly. An answer in the same block to a
note that came in keeps its place by it.

## On a kit

A track that plays a drum kit has its pads on notes 36 to 127: 16 pads a bank,
six banks.

| Notes | Pads |
|---|---|
| 36 to 51 | A01 to A16 |
| 52 to 67 | B01 to B16 |
| 68 to 83 | C01 to C16 |
| 84 to 99 | D01 to D16 |
| 100 to 115 | E01 to E16 |
| 116 to 127 | F01 to F12 |

- **The plug-in gets the pad, the velocity and the time.** A hit can also have
  a pitch or a slice of the pad's sample. The plug-in does not see those.
- **A note sent on** with the same key, on the frame it came in, keeps its
  pitch and slice. With a latency the plug-in reports, that frame is later by
  the latency.
- **A note the plug-in makes** plays the pad as it is set.
- **A changed key** is another pad, not another pitch.
- **A note's end** does what the pad's play mode says: a one-shot plays on,
  another pad is released. Send it in both cases.

Name a value that picks a pad by its pad, as Drum Euclid does: `A01`, not `C2`.

## Two things that do not work

- **A MIDI port of your own.** Notes a plug-in sends through a port it opens
  itself (ALSA, for example) do not reach the slot, so the track does not play
  them. Send them to the host as above.
- **A late answer to MIDI input.** The host does not send a note that came by
  MIDI back out. It sees which notes answer it only while that note is held, or
  until the next note comes in. An answer some blocks later may go out to the
  device that sent the note. Answer in the same block.

## Its screen

A MIDI FX draws its strip and its page through
[sample_screen.h](screens.md), as any plug-in does. The frame says nothing
about notes: the plug-in has them from its own processing. Keep what the screen
shows in atomics, and ask for a draw when it changes.

## The examples

[examples/midi-fx](../examples/midi-fx/):

- **Octaver** changes notes: each one goes on with a second one an octave up or
  down. **Octave**, **Level**.
- **Pulse** plays its own note on each 1/8 while the transport plays. **Note**,
  **Gate**.
- **Drum Euclid** plays a kit: three lanes of 1 to 16 steps, each with its hits
  as even as they can be. **Steps**, **Hits**, **Turn**, **Pad**,
  **Velocity**, **Chance**. K1 to K3 turn the first three of a lane, with SHIFT
  the other three. The wheel and Minus / Plus pick the lane.

| File | |
|------|-|
| `octaver.cpp`, `pulse.cpp`, `drum_euclid.cpp` | each example: its notes and its picture |
| `notes.cpp` | what the plug-in has sounding, so that each note is ended; the transport as steps |
| `formats.cpp` | CLAP and VST2 |
| `screen.cpp` | the screen: title, picture, knobs |
| `midi_fx.h` | what they share |

```sh
cd examples/midi-fx
make                # all three, .clap and .so, for the machine it runs on
```

`make test` runs all three through their two formats, in blocks of 1 to 128
frames, and Drum Euclid in blocks of up to 4096:
[tests/midi_fx_tests.cpp](../tests/midi_fx_tests.cpp). `Steps` has a test of
its own, with swing: [tests/steps_tests.cpp](../tests/steps_tests.cpp).
