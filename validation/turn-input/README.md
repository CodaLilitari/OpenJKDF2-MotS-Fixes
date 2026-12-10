# Shiny OpenJKDF2 PR 545 mouse-turn regression

Game revision ea72634b64148c8687d9d651cc5987e7228ce1a4.

Use an existing checkout of the engine at that revision. With Python 3 and Clang on PATH run these commands from the unpacked archive.

    python turn_input_check.py /path/to/OpenJKDF2 --csv float.csv
    python turn_input_check.py /path/to/OpenJKDF2 --fixed-point --csv q16.csv

The repeatable checks exercise the production mouse-axis banking and puppet classification routines. The harness supplies input events and game timing, and stubs drawing and sound. Each non-zero test exit reports one or more wrong settled poses. These are expected on this revision. The CSVs retain the results from this Windows run. Each input turns right, reverses, and stops.

The experiment directory records a rejected candidate. Delays in its approach CSVs are seconds after rate changes from a preconditioned stand or turn. A value of -1 means the expected transition did not occur during the observation. The candidate patch is excluded from the PR. The ZIP contains synthetic test data and source only.

A separate real-mouse check should use the Windows game in third person while standing still. Compare a slow sweep and a moderate sweep, reverse direction, then stop. Note mouse polling rate, actual game FPS, physics mode, and whether Kyle visibly snaps to stand or keeps shuffling after you stop.
