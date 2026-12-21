# Changelog

This file records all notable changes to nabraMPC.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.4.1]

### Fixed

- The skin: the colour-only Image entries have the picture name `Invalid` (was an empty name). The MPC Plugin SDK
  says that a picture with an empty name can crash the MPC. On the MPC One G2 the two names draw the same rectangle.

## [0.4.0]

### Changed

- Fewer parameters can be automated: 22 (was 377). Only the controls that change the sound or the playback are in the
  MPC's automation list. The screen parameters (markers, touch areas, buttons, lists and texts) are no longer in the
  list. All parameters are still saved with the project.
  The list is in the README (Parameters and automation).

## [0.3.1]

### Changed

- The plugin tells the MPC no latency. At 1x the output has no added delay of 3 samples.

## [0.3.0]

### Added

- CORDS: the board tiles show the part of each board in the patch: source only (green), destination only (magenta),
  or both (violet).
- CORDS: the jacks that have a cord are green on FROM and magenta on TO.

### Changed

- CORDS: a tap on a From jack does not change the end to TO. Only FROM and TO change the end.
- CORDS: the jack of the selected cord is cyan on TO.
- CORDS and PATCH: the From names are green and the To names are magenta.

## [0.2.0]

### Added

- CORDS page: a grid of the 56 boards, FROM and TO, the jacks of a board, the cord types, ADD and DELETE, and a
  list of 5 cords.
- PATCH page: all cords in one list of 9 rows.
- Q-Links on CORDS: From Board, From Jack, To Board, To Jack, Cord, list scroll.
- The number of cords is saved with the project and in the programs.

### Changed

- The cords are a list without gaps. A project from 0.1.0 with gaps between its cords loads with the gaps removed.
  The sound does not change.

### Removed

- The pages 1-4 to 29-32 and the Board → Jack panel.

## [0.1.0]

### Added

- Instrument for the MPC with the whole nabra engine (64-bit MPCs only).
- MAIN: Master, Oversample (2x, 1x).
- VOL 1, VOL 2: the 20 volumes.
- 32 cords on the sub-pages 1-4 to 29-32: From, To, Cord.
- Board → Jack panel: tap a From or To control, then a board and a jack.
- 8 programs (the nabra recipes and Empty). A program sets the cords only.
