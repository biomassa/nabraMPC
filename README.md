# nabraMPC

nabraMPC is an instrument for Akai MPC standalone hardware (MPC OS 3.10.1 or later). It runs the engine of
[nabra](https://github.com/femifleming/nabra) by femifleming, a model of the Nabra, the tapestry synthesizer by Peter
Blasser: 56 boards and cords between their jacks. The MPC version has the whole engine, 32 cords and the 20 volumes. The CORDS page shows the
56 boards as a grid.

> This software was developed with the assistance of a LLM.
>
> **This plugin is in a VERY EARLY DEVELOPMENT STAGE.** A plugin bug can freeze the MPC: save your work often.

## Requirements

- An Akai MPC with a 64-bit CPU and MPC OS 3.10.1 or later (built for the MPC One G2). The plugin has no 32-bit
  binary, so 32-bit MPCs do not show it.
- Preferences → Enhancements (Beta) → Enable Enhancements and External Plugin Support set to on.

## Install

1. Copy the folder `blackdingus - VST - nabraMPC` into the folder `VST2 Plugins` on the internal storage of the MPC
   (`/storage/VST2 Plugins`). The SD card cannot load plugins.
2. Restart the MPC app.
3. Put nabraMPC on a plugin track.

## Pages

- **MAIN** (function key 1): Master (0 to 150 %, default 80 %) and Oversample (2x, 1x; default 2x) in column 1.
- **VOL 1**, **VOL 2** (function key 2): the volume of each sound board into the mix (0 to 100 %, default 70 %).
  VOL 1: Trang1-4, Noise1-4, Sine1-8. VOL 2: Wave1-4.
- **CORDS** (function key 3): make and change the cords.
- **PATCH** (function key 4): all cords in one list.

### CORDS

- The grid shows the 56 boards. Amber is the From board of the selected cord, cyan is its To board. The other boards
  show their part in the patch: green boards are only sources of cords, magenta boards are only destinations, violet
  boards are both. A dot in the top right corner marks a board that goes to the output mix.
- FROM and TO select the end of the cord that you change. The strip to their right shows the jacks of that board.
  The jack of the selected cord is amber on FROM and cyan on TO. The other jacks that have a cord are green on FROM
  and magenta on TO.
- To change an end: tap a board, then tap a jack. The tapped board has an outline until you tap a jack. The end does
  not change: tap TO to change the To end.
- While TO is active, the boards that have no inputs are dark.
- Wire, 1k, 10k, 100k, Cap and Diode set the cord type.
- ADD adds an empty cord at the end of the list and selects it. DELETE removes the selected cord. The cords below it
  move up.
- The list shows 5 cords: number, From (green), cord type, To (magenta). Tap a row to select the cord. Drag the list
  to scroll it.
- Q-Links: 13 From Board, 14 From Jack, 15 To Board, 16 To Jack, 9 Cord, 10 scrolls the list. A Board Q-Link keeps
  the jack number. Its first step is Off.

### PATCH

- The header shows the number of cords. The list shows 9 cords.
- Tap a row to select the cord. CORDS then shows that cord.
- Drag the list or turn Q-Link 10 to scroll it. CORDS and PATCH share the same scroll position.

## Programs

Kee Sings, Slopes Sines, Dust Melody, Trang FM, Duo Dust, Tick Clock, Pinged Filter, Empty: the recipes of nabra.
A program sets the cords and the number of cords. Master, Oversample and the volumes do not change.

## MIDI and clock

- Notes, pitch bend, mod wheel (CC1), expression (CC11), CC74 and aftertouch go to the MIDI boards (Kee, Duo,
  Wheel). Tick follows the tempo and the play state of the MPC.

## Parameters and automation

These parameters can be automated (22): Master, Oversample, Trang1-4 Vol, Noise1-4 Vol, Sine1-8 Vol, Wave1-4 Vol.
All other parameters are saved with the project, but are not in the MPC's automation list.

## Build and test

From `sdk/`: `python3 tools/build.py plugins-gpl/nabraMPC --target arm64` and `--target native`, then `plugins-gpl/nabraMPC/tests/run.sh`. After a
parameter or layout change, run `skin/make_skin.py` first.

## Credits

- The Nabra instrument, its design, its modules and their layout, the patch recipes (the programs) and the quoted
  text in the plugin are by **Peter Blasser**, from his thesis *Stores at the Mall* (MA thesis in Music, Wesleyan
  University, 2015). The thesis is "In Copyright – Non-Commercial Use Permitted". nabraMPC uses this material with
  credit, for non-commercial use only.
- Read the thesis at
  [Wesleyan Digital Collections](https://digitalcollections.wesleyan.edu/documents/detail/stores-at-the-mall/213035).
- nabra, the software model of the Nabra, is by [femifleming](https://github.com/femifleming).

## Licence

AGPL-3.0-or-later (see LICENSE), as nabra. Parts:

- `nabra/`: nabra by femifleming (AGPL-3.0), a submodule (fork github.com/biomassa/nabra).
- `src/halfband.h`: the 2x down-sampler, ported from the design code of JUCE (Copyright (c) Raw Material Software
  Limited, AGPL-3.0), the filter that nabra uses.
- `third_party/finger_list.h`, `third_party/skin_ui.py`: blackdingus skin parts (MIT, `third_party/LICENSE`).
- `third_party/fonts/DejaVuSans.ttf`: DejaVu Sans 2.37, the font of the text in the skin pictures (Bitstream Vera
  licence; the DejaVu changes are in the public domain; `third_party/fonts/LICENSE`).
