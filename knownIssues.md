# Known issues

## Not tested on the MPC

- Tested on the desktop only (host simulator and `tests/run.sh`). Not yet installed on the MPC.
- Not measured: the CPU load on the MPC. A bench of the engine on the MPC One G2 (one A76 core) is in the port study.
- Not measured: the time to insert the plugin (202 parameters, From and To with 235 and 219 choices).
- Not measured: if the MPC shows the panel with its visibility rule (RangedEnabling on Pick).
- Not measured: if a tap on a From or To control sets Pick to the exact step (65 steps, one button group).
- Not measured: the order of the host calls when a project loads (program number and saved state). For 1 s after
  the saved state loads, a selection of the saved program number changes nothing, so the cords of the project stay.

## Programs

- If you select the program that is already selected, Master, Oversample and the volumes go back to their defaults.
- In the first second after a project loads, a selection of the same program number changes nothing.

## Sound

- At 2x the sound is about 1.5 samples late; at 1x it is 3 samples late. The plugin tells the MPC 3 samples (as
  nabra does).
- Host simulator: the random parameter sweep reports values below 1e-30 in the output. The main pass has none.
