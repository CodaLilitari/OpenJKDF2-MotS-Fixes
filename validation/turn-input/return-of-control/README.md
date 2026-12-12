# JKWeb • Restoring controls after a repeated cutscene

A script that registers the same cutscene twice could leave controls closed. On 351e5f2d the player can turn again after both calls. A separate check confirms that an interrupted turn stays stopped and an explicit script rotation still works.

## Three game frames to watch

The video and final frame compare 22d7c1e6, which already stops stale turns, with 351e5f2d, which also restores controls on a duplicate entry. The video holds real K1 canvas frames after each event so they are easy to compare.

1. A 10-count mouse movement and Activate trigger a test script. It disables input, calls jkStartupCutscene("testclose.smk") and clears the disabled flag on a 75 ms timer. Both builds return with controls open and no rotation.
2. The same script runs again with the same filename in the same session. On 22d7c1e6 controls stay closed and pointer lock drops. On 351e5f2d controls reopen and the pointer stays locked.
3. A separate 40-count movement is sent to both browsers. Only the updated build accepts it and turns. The JSPI recording shows +18.760° on the right. The independent Asyncify run measured +18.738°. This checks recovery of input. The signed-yaw precision change in #215 is separate.

## Normal-speed cutscene data

cutscene.csv records the control flag, accepted movement, pointer lock and camera delta for each step. The game ran at normal clock speed. A private level script in MotS K1 used a test filename to exercise registration. There was no movie playback. The original game assets, custom archives and test profiles are excluded.

- On unchanged web-mp 6dc096d9, the JSPI engine turned 11.965° during the first interruption. The second call left controls closed and the stale turn kept moving the camera even as further input was ignored.
- On 351e5f2d, both engines also passed separate single-interruption trials. When the test script explicitly wrote back the existing rotation rate before registration, both engines preserved it.
- A local host check of the profile-writing function with ASan and UBSan reproduced three cases on web-mp. Two repeated names and a new name at the 32-entry limit left controls closed. The revised function passed all 14 cases covering controls initially open or closed, existing and new names, a full profile, and failed writes. The full-profile and write-failure scenarios were tested in that host fixture only.

## Other controls on 351e5f2d

script-trials.csv contains 92 scripted checks on JSPI and Asyncify, with a 0.092x game clock to exercise frames between physics updates.

- All 24 refused turns stayed at 0°, including 12 between updates.
- Temporary input suspension discarded 14 unspent turns and applied the remaining 10 only once.
- Scripts retained 9 explicitly assigned nonzero rates, 13 zero assignments, and all 22 assignments of 60°/s.
- browser-checks.json includes zoom and centering on both engines, plus JSPI Slide and 20 zoomed ground and airborne turns. Of those turns, 14 displayed a preview. Their largest observed preview error was less than 0.000005°.

## Scope and CI

Headless Chrome 158.0.8127.108 ran in single-player mode on localhost. Automated input and read-only game-state probes measured behavior. These tests do not establish physical mouse latency, multiplayer behavior or other browser compatibility.

[351e5f2d validation](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48979640266/job/150649198992) built JSPI and Asyncify and passed all three added host checks. All 54 upstream step results matched the [unchanged baseline](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48951857058/job/150560723818) with 52 passing. The Community list expected seven links and found nine. The password fixture reported the same five direct-join compilation errors.
