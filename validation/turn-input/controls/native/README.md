# OpenJKDF2 #551 — suspending player turns

**When a script locks the player’s controls, the patched game stops repeating the last mouse turn. A script can still rotate the player, even at exactly the last mouse rate.** Testing covered 12 Windows x64 single-player sessions in Jedi Knight and Mysteries of the Sith. Each session injected 104 single-count horizontal mouse movements, then suspended control for seven updates per movement.

[Candidate](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/commit/9d1942cd9e76807c9a7a2b3b3ea466484a587d4d) **9d1942cd9e76807c9a7a2b3b3ea466484a587d4d** is based on **bcda65a3651f053585eca45e479a1114ac81097b** on the standalone pull request. The build and test jobs ran in the fork. Each test is an instrumented direct child of its corresponding source revision.

## What moved

Each row covers 104 pulses. “No step” counts pulses that arrived between physics ticks. “While locked” counts lock periods with unwanted rotation. “After release” counts periods with a delayed turn when control returned. Requested script turns are intentional and excluded from both error columns.

| Game | Case | Build | No step | While locked | After release |
|---|---|---|---:|---:|---:|
| JK | Suspend | Before | 71 | 104 | 71 |
| JK | Suspend | Patched | 71 | 0 | 0 |
| MOTS | Suspend | Before | 71 | 104 | 71 |
| MOTS | Suspend | Patched | 71 | 0 | 0 |
| JK | Script | Before | 71 | 0 | 71 |
| JK | Script | Patched | 71 | 0 | 0 |
| MOTS | Script | Before | 71 | 0 | 71 |
| MOTS | Script | Patched | 71 | 0 | 0 |
| JK | Change owner | Before | 71 | 0 | 71 |
| JK | Change owner | Patched | 71 | 0 | 0 |
| MOTS | Change owner | Before | 71 | 0 | 71 |
| MOTS | Change owner | Patched | 71 | 0 | 0 |

* **Suspend** sets SITH_AF_CONTROLSDISABLED for seven updates immediately after each movement. The player should stay facing the direction reached on the input frame, then remain still until the next input.
* **Change owner** also increments the current actor’s signature and zeros its yaw rate at the start of each lock. This simulates reuse of an actor slot and isolates pending mouse input. It does not test a full character swap.
* **Script** calls the engine’s SetThingRotVel through its COG stack after player movement. Of the 104 calls per session, 52 set the same rate as the mouse and 52 set 23°/s. In both games and both revisions all 728 locked frames per session matched the requested rate and expected rotation within 0.0001°. This report checks the nine following updates for delayed input as well.

## How the check handles the engine’s angle table

The generic replay_checks.py script expects the ideal mathematical angle and fails the script-angle assertion on **both revisions**. Standalone #551 uses the same stdMath_SinCos lookup on each side. For example, a −60°/s yaw rate at 150 Hz moves the measured heading by about +0.378° rather than the ideal +0.400°. This also happens before control is suspended. We checked the actual requested yaw rate independently, then compared heading changes to the engine’s table interpolation. The largest error over 2,912 scripted locked frames was 0.0000153°. angle-reference.json records the exact source blob IDs and sampled table entries. The raw CSVs can include repeated camera callbacks for one game frame. The verifier requires all repeated rows to agree before counting a frame once.

## Reproduce the checks

Use **python recheck.py** with Python 3.9+ in the extracted directory to verify the SHA-256 manifest and recompute the table from the 12 CSVs. Each trace has 1,950 game frames. In JK1 01narshadda.jkl and JKM s1l1_rebelbase.jkl, the test sets a 2 ms control interval with 150 Hz physics. Frames 85 through 1836 at intervals of 17 receive +1 through Window_HandleMouseMove. This is a simulated 500 Hz clock. Rendering speed, physical device latency, multiplayer, full scripted cutscenes and between-tick visual smoothing are outside this check.

* [Plain Windows build](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48976276919/job/150638370906) succeeded. Executable SHA-256 **584c7a1d3468c4665569dbb17d139382be2d8e26b7440bc67496db1147ee3386**. The original workflow failed because two discarded test builds borrowed Window.c from a separate input change and referenced an unavailable type.
* [Corrected Windows workflow](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48976585505) built [before](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48976585505/job/150639337777) and [patched](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48976585505/job/150639338034) tests with the branch’s native Window.c, full-count input and no stress-reset hook. Both artifact digests, embedded revisions and the executable in every game directory matched. The test captures use these binaries.
* The candidate’s **check_mots_turn.py** passed with clang version 20.1.8 using the candidate overlay and local engine headers. Five intentionally broken test variants each failed as expected. They kept suspended input, kept the previous turn rate, ignored a script write, ignored the actor signature, or treated writes on another actor as local. See revisions.json, plain.json, ci.json and summary.json for hashes, job links and per-session metrics.
