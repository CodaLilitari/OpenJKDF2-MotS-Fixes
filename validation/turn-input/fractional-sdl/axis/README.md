# Fractional SDL mouse reports in OpenJKDF2

Run the same focused regression on the two engine source revisions using Python 3 and Clang.

```sh
python run_mouse_input.py /path/to/OpenJKDF2 --cc clang --sanitize
python run_mouse_input.py /path/to/OpenJKDF2 --cc clang --sanitize --mapped
```

The runner compiles the selected revision's actual SDL mouse-motion handler, mouse control reader, raw-axis and gameplay binding routines, physics yaw accumulator, and relevant input reset statements. The C driver supplies motion events and invokes these functions. OS window, clock, button, and message hooks are stubbed. A failed invariant prints its expected and observed axis pair and causes a nonzero exit.

The input cases cover X and Y, single reports and reversal, accumulation across reads, inversion/sensitivity, wheel, controller deadzone and ordinary integer motion, reading at rest, full axis-array clear width, control activation, mouse toggle, and focus/menu/console transitions. A three-second turn, reverse, and stop sweep supplies 125 or 1000 reports per second across 60, 144, 200, 600, and 1000 render frames per second with fixed 150 Hz and variable physics. Each sweep integrates the angular velocity returned by the engine for the simulated steps. The mapped configuration checks the integer sample ABI and whole-count behavior in isolation.

The Windows Clang 20 sanitized run is recorded in `before.txt` and `after.txt`: the original PR head passed 36 of 70 assertions; the updated standalone SDL input path passed all 70. Its mapped configuration also passed all 6 selected assertions (`mapped.txt`). This measures motion conservation with synthetic SDL events. Human mouse feel, OS event delivery, visible camera motion and input-to-display latency require separate measurements.
