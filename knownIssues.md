# Known issues

## Not measured on the MPC

- Version 0.4.1 is installed on the MPC One G2 (MPC OS 3.11.0.12) and runs there. The tests are on the desktop (host simulator and `tests/run.sh`).
- Not measured: the CPU load on the MPC. A bench of the engine on the MPC One G2 (one A76 core) is in the port study.
- Not measured: the time to insert the plugin (377 parameters).
- Not measured: the order of the host calls when a project loads (program number and saved state). For 1 s after
  the saved state loads, a selection of the saved program number changes nothing, so the cords of the project stay.
- Not known: what the MPC does with automation recorded before 0.4.0 on a parameter that can no longer be
  automated. Not tested on the MPC.

## Programs

- If you select the program that is already selected, Master, Oversample and the volumes go back to their defaults.
- In the first second after a project loads, a selection of the same program number changes nothing.

## Cords

- If automation writes a cord after the last cord in the list, that cord plays, but CORDS and PATCH do not show it.

## Sound

- At 2x the sound is about 1.5 samples late (the down-sampler). The plugin tells the MPC no latency, so the MPC does
  not compensate for it.
- Host simulator: the random parameter sweep reports values below 1e-30 in the output. The main pass has none.
