# nabraMPC

nabraMPC is an instrument for Akai MPC standalone hardware (MPC OS 3.10.1 or later). It runs the engine of
[nabra](https://github.com/femifleming/nabra) by femifleming, a model of the Nabra modular tapestry: 56 boards and
cords between their jacks. The MPC version has the whole engine, 32 cords and the 20 volumes. It has no picture of
the tapestry.

> This software was developed with the assistance of a LLM.
>
> **This plugin is in a VERY EARLY DEVELOPMENT STAGE.** It is not yet tested on the MPC. A plugin bug can freeze
> the MPC: save your work often.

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
- **1-4** to **29-32** (function key 3): the 32 cords, one cord in each column: From (an output or Off), To (an
  input or Off) and Cord (Wire, 1k, 10k, 100k, Cap, Diode). A cord plays when From and To are not Off.

### Board → Jack panel

- Tap a From or To control to open the panel. The Boards list is on the left, the Jacks list of the picked board on
  the right. The To panel shows only the boards that have inputs.
- Tap a jack to set it and close the panel. Tap Off to set Off. X closes the panel without a change.
- Drag a list to scroll it. Q-Link 1 scrolls the Boards list, Q-Link 2 the Jacks list.
- The Q-Link of a From or To control steps through all jacks.

## Programs

Kee Sings, Slopes Sines, Dust Melody, Trang FM, Duo Dust, Tick Clock, Pinged Filter, Empty: the recipes of nabra.
A program sets the 32 cords. Master, Oversample and the volumes do not change.

## MIDI and clock

- Notes, pitch bend, mod wheel (CC1), expression (CC11), CC74 and aftertouch go to the MIDI boards (Kee, Duo,
  Wheel). Tick follows the tempo and the play state of the MPC.
- The plugin tells the MPC a latency of 3 samples, as nabra does (see knownIssues.md).

## Build and test

From `sdk/`: `python3 tools/build.py plugins-gpl/nabraMPC --target arm64` and `--target native`, then `plugins-gpl/nabraMPC/tests/run.sh`. After a
parameter or layout change, run `skin/make_skin.py` first.

## Licence

AGPL-3.0-or-later (see LICENSE), as nabra. Parts:

- `nabra/`: nabra by femifleming (AGPL-3.0), a submodule (fork github.com/biomassa/nabra).
- `src/halfband.h`: the 2x down-sampler, ported from the design code of JUCE (AGPL-3.0), the filter that nabra uses.
- `third_party/finger_list.h`, `third_party/skin_ui.py`: blackdingus skin parts (MIT, `third_party/LICENSE`).
