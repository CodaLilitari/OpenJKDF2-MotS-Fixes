# JKWeb controls in Mysteries of the Sith

A game script can refuse a turn, or briefly take over the player. Rejected input should stay rejected. Disabling controls should retire old input without stopping rotation set by the script itself.

## What to watch

- **web-callback** compares 651bccd8 with e03f77c4 in JSPI. The script refused the first nonzero turn of each trial. Before, six queued turns fired a second callback without new input and moved the view 28.14° in total. After, no refused turn moved the view.
- **web-disable** compares 8db97d97 with e03f77c4 in Asyncify. Each build got twelve identical rightward movements. Six landed between physics steps before the fix and 7 after it. Before, queued movement replayed when controls returned and a completed turn kept spinning during the interruption. After, only the 5 completed turns counted, 23.45° in total.
- The videos show stills in trial order. They use the game canvas at the beginning and after every trial. The displayed values are cumulative changes in camera yaw. The timing of this presentation is illustrative.

## How to read the tests

Headless Chrome 158.0.8127.108 loaded each WebAssembly build on localhost using the same original MotS K1 geometry, single-player mode and a private test script. The game clock ran at 0.092× for the scripted turn tests to produce frames with no physics step. The trials used automated key events and pointer-locked mouse motion. A read-only probe sampled camera direction, angular velocity, queued turn and physics step duration from the running game. These tests do not measure real monitor latency or network play.

- **callback** sends a 10-count mouse movement and presses Right Arrow. The script refuses the first nonzero turn and permits a follow-up within 24 game milliseconds. The key lifts as soon as the script refuses the turn. Both updated browser engines held all 24 refusals at zero, including 16 between steps.
- **disable** pairs a 10-count mouse movement with Activate. The script sets the control-disabled flag and schedules its removal with a 0.018-second timer. The callback runs on a game tick, so actual timing varies. Across both updated browser engines, all 15 queued movements stayed dropped and all 9 completed turns moved just once.
- **samerate** performs the same interruption and explicitly writes back the current rotation rate. All 12 nonzero assignments kept their rate until controls returned. The remaining 10 trials assigned zero.
- **rate** assigns 60°/s during the interruption, independent of input. All 22 assignments kept that rate. A positive engine yaw rate moves the measured camera heading in the negative direction.
- **browser-checks.json** records zoom and centering checks in both engines. It also includes the JSPI Slide test and twenty 2× zoom turns on ground and in the air. The preview check compares the predicted orientation with the next physics update on trials that had a preview.

**script-trials.csv** contains 92 trials on e03f77c4 and 24 control interruptions on 8db97d97. An action with step_seconds equal to zero ran between physics steps. **callback-before.csv** contains the twelve JSPI trials shown on the left of the refusal comparison. Trials are zero-based in the CSV files. Build and asset hashes identify the inputs. The level script was edited only for these tests. The original game data and the modified archive are excluded.
