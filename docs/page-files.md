# Plug-in page files

<!-- SPDX-License-Identifier: MIT -->

A host on the MPC Sample shows a plug-in's parameters in pages of rows of
three, one row on **K1**–**K3** at a time. A page file sets those pages by
hand: which parameters, in which order, their names on the cards, a picture
above the row, and optionally a skin, the maker's own art. Nothing in the
plug-in runs: it is data.

`sample_host::read_page_file()` reads one and says why one cannot be used;
`page_file_matches()` says whether it is for a plug-in
([host/include/sample_host/page_file.h](../host/include/sample_host/page_file.h)).
How a host lays the pages out and draws them is the host's.

## Where a host looks

At load, the first file that is for the plug-in wins:

1. A folder of the host's on the card (Melodee: `Melodee/Plugin Pages/`), any
   `.json` file in it, read in name order. Use this to change pages for a
   plug-in you have.
2. The plug-in's own package:

   | Format   | Place                                                   |
   |----------|---------------------------------------------------------|
   | VST3     | `<name>.vst3/Contents/Resources/sample-pages.json`      |
   | LV2      | `<name>.lv2/sample-pages.json`                          |
   | MPC      | `sample-pages.json` beside `plugin.json` or `plugin-meta.xml` |
   | CLAP     | `<name>.sample-pages.json` beside `<name>.clap`         |
   | VST2     | `<name>.sample-pages.json` beside `<name>.so`           |

3. The host's own files, for plug-ins whose makers ship none.

A file that is not for the plug-in is passed over. When a file cannot be used,
the host should say why where the user can read it, a line each, and go on to
the next source (Melodee: `problems.txt` in its folder).

Files written for Melodee (`"melodee-pages": 1`, named `melodee-pages.json`)
are the same format.

## The file

```json
{
  "sample-pages": 1,
  "plugin": { "name": "Poly" },
  "pages": [
    { "name": "FILTER",
      "params": ["Cutoff", "Resonance", { "name": "Filter Env Amount", "label": "Env Amt" }],
      "picture": { "kind": "filter", "cutoff": "Cutoff", "resonance": "Resonance" } },
    { "name": "AMP",
      "params": ["Amp Attack", "Amp Decay", "Amp Sustain", "Amp Release"],
      "picture": { "kind": "envelope", "attack": "Amp Attack", "decay": "Amp Decay",
                   "sustain": "Amp Sustain", "release": "Amp Release" } },
    { "name": "MORE", "rest": true }
  ]
}
```

- `"sample-pages": 1`: the format's version. A file of a later version is
  passed over.
- `plugin`: which plug-in, by any of:
  - `clap`: its CLAP id (`"org.surge-synth-team.surge-xt"`);
  - `vst2`: its VST2 unique ID, four letters (`"NAMp"`) or a number;
  - `lv2`: its LV2 URI;
  - `name`: its name as the plug-in gives it, with `vendor` where two plug-ins
    share a name. VST3 plug-ins go by name.
- `pages`: in order. Each has a `name` (shown at the top left of the page),
  `params`, and may have a `picture` and `"rest": true`.
- A parameter is its name as the plug-in gives it, exactly, or an object:
  - `name`: the same;
  - `id`: the format's own ID instead of the name (the CLAP param id, the VST3
    ParamID, the VST2 parameter index, the LV2 port symbol), as a string;
  - `label`: its name on the MPC, where the plug-in's is long (`"Gate"` for
    `"NoiseGateActive"`).
- `"rest": true`: after its own parameters, every parameter no page of the
  file names, in the plug-in's order.
- A parameter the plug-in does not have is left out (problems.txt says so).
  Parameters no page names and no `rest` page takes go on pages of the
  plug-in's own groups, where it has them; otherwise they are not shown.
- Text: up to 64 KB. Unknown keys are skipped, so a file can carry more for
  later versions.

## Pictures

Drawn by the host above the row in hand, in the track's colours. A part is a
parameter, named as in `params`. A part's colour is its knob's while its row
is in hand.

| `kind`     | Parts                                        | Draws                                   |
|------------|----------------------------------------------|-----------------------------------------|
| `envelope` | `attack`, `decay`, `sustain`, `release`      | the envelope                            |
| `filter`   | `cutoff`, `resonance`                        | a low-pass curve                        |
| `eq`       | `bands`: up to four of `freq`, `gain`, `q`   | the bands' response                     |
| `value`    | `params`: up to three                        | their values, large                     |
| `scope`    | none                                         | the plug-in's sound as it plays         |

Times, frequencies and gains are read from the parameter's value text where
it names its unit (`12 ms`, `1.2 s`, `2 kHz`, `-3 dB`); otherwise from where
the parameter sits in its range (times up to 4 s, 20 Hz–20 kHz, ±18 dB, Q
0.3–10).

```json
{ "kind": "eq", "bands": [ { "freq": "Low Freq", "gain": "Low Gain", "q": "Low Q" },
                           { "freq": "High Freq", "gain": "High Gain", "q": "High Q" } ] }
```

Without a picture in the file, a host may draw an envelope or a filter where
a page holds parameters named that way (Melodee does: attack, decay, sustain
and release of one prefix; a cutoff with a resonance).

## Skins

A page file may carry a `skin`: the maker's own art for its pages, drawn by
the host from images and data; nothing in the plug-in runs. A skinned page
takes everything under **B1**–**B3**. The host keeps
**B1**–**B3**, its menus, notices and questions. Each control is drawn once,
by the skin: on the controls **K1**–**K3** turn the host adds only a small
mark where the pot sits until it reaches the value. A page with no skin page
of its name keeps the host's own page.

An example with its art: [examples/page-skin](../examples/page-skin/), the
FILTER and AMP ENV pages of a subtractive synth (its font is Space Grotesk,
SIL Open Font License).

```json
"skin": {
  "font": "fonts/SpaceGrotesk.ttf",
  "pages": {
    "FILTER": {
      "background": "art/filter.png",
      "controls": [
        { "kind": "curve", "of": "filter", "x": 18, "y": 46, "w": 96, "h": 92, "colour": "FFB347" },
        { "param": "Cutoff", "kind": "knob", "strip": "art/knob-34.png", "frames": 64, "x": 139, "y": 51,
          "label": { "text": "CUTOFF", "x": 126, "y": 92, "w": 60, "colour": "ECE3CF" } },
        { "param": "Cutoff", "kind": "value", "x": 126, "y": 106, "w": 60, "colour": "FFB347" }
      ]
    }
  },
  "strip": { "background": "art/strip.png", "controls": [] }
}
```

- `pages`: a skin page for each page of the file it draws, by the page's
  name. Coordinates are pixels from the area's top left.
- `size`: `[width, height]`, the area a skin page (or the strip) was drawn
  for; without it 320 × 218 for a page and 320 × 144 for a strip, Melodee's.
  Each host has its own top row and chain, so its areas can be other sizes: a
  host draws a skin page only on an area of exactly its size
  (`sample_host::skin_page_fits()`) and shows its own page otherwise. A file
  can hold a skin for each size it supports only as separate page files, one
  per host.
- `background`: a PNG the area's size.
- `strip`: an effect's skin in a track's FX chain, everything under the
  chain's row of slots (no **K1**–**K3** cards under it).
- `font`: a TTF or OTF for labels and values; without one, the host's.
- Paths are relative to the page file's folder and stay inside it. Images
  are PNG; a skin's images come to 4 MB at most once decoded (RGBA), or
  the host draws its own page.
- Control kinds:

  | `kind`   | Shows                                                      | Needs                         |
  |----------|------------------------------------------------------------|-------------------------------|
  | `knob`   | a filmstrip frame picked by the parameter's value          | `param`, `strip`, `frames`    |
  | `switch` | the same, a frame a step                                   | `param`, `strip`, `frames`    |
  | `slider` | a track image and its `cap` moved by the value             | `param`, `image`, `cap`       |
  | `meter`  | a filmstrip frame picked by the sound's level              | `strip`, `frames`, `of`: `in` or `out` |
  | `value`  | the parameter's value as the plug-in writes it             | `param`                       |
  | `label`  | `text`                                                     | `text`                        |
  | `image`  | a picture                                                  | `image`                       |
  | `curve`  | the page's picture (`of`: `filter`, `envelope`, `eq`)      | a `picture` on the page       |
  | `scope`  | the plug-in's sound as it plays                            |                               |

- `x`, `y`: the control's top left. `w`, `h`: its size; without them a
  filmstrip's frame size or the image's (a value or label: 100 wide).
  `size`: a knob's square, or a label's or value's text height (11 px and up:
  smaller is drawn at 11).
- `colour`: six hex digits, for labels, values, curves and the scope.
  `align`: `left`, `center` or `right`. A slider is upright unless
  `"orientation": "horizontal"`.
- A control's `label` object is a label of its own, placed beside it.
- Kinds a host does not know are skipped, so a skin can carry later
  ones.

### Making a filmstrip

Draw the control once for each value from its lowest to its highest, every
frame the same size, and stack the frames top to bottom in one PNG: a 34 ×
34 knob of 64 frames is 34 × 2176. The host shows frame
`round(value × (frames − 1))`. Filmstrips made for other hosts (KnobMan, the
MPC desktop software's Open MPC skins) work as they are when they are
stacked top to bottom; scale them to the size the page wants.

The MPC's panel shows 16-bit colour: gradients look smoother dithered.

## In Melodee

Melodee reads `Melodee/Plugin Pages/` on the card, then the plug-in's package
(`sample-pages.json` or `melodee-pages.json` names), then its own files
(Neural Amp Modeler). Without a page file its pages come from the plug-in:
CLAP remote-controls pages, an MPC skin's Q-Link tabs, its parameter groups,
else its list. Settings > SCREEN > **Plug-in screens** turns every skin off.
