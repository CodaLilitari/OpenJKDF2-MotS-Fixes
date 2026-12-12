# Third-person turn playback in JK and MotS

[OpenJKDF2 #545](https://github.com/shinyquagsire23/OpenJKDF2/pull/545) at 515fcf35. The comparison is with the previous draft at 208c9363. Neither build includes #550, the experimental first-person view changes or the fork's main branch.

![Turn playback at 143 fps](tracks.png)

## Reading the measurements

The Windows x64 game ran on Nar Shaddaa and Rebel Base in third person with fixed physics. A test hook supplied 125 Hz relative motion through the SDL event handler. The player was stationary. Target speeds in the files describe the commanded input. The recorded player angle can differ because of rotation quantization, frame timing and MotS FOV scaling.

* [Per-update track data at the 144 cap](windows-tracks.csv) uses the last camera sample for each input update. Multiple draws can share the same update. Frame 21 starts the timed sequence. Angles wrap at 180 degrees.
* [All measured runs](summary.csv) includes the higher caps. The nominal 200 cap yielded about 166 FPS here. The 600 cap yielded about 493 FPS in JK and 459 FPS in MotS with nine screenshots per game. The chart uses only the runs without screenshots at about 143 FPS.
* For each sweep discard the first 350 ms, then count changes of the selected animation between consecutive updates. Exclude transitions across sweep boundaries. Check that the selected key matches the live track, the status is nonzero, and playback advances on the faster turns. The chart uses the two 2.2-second sweeps at +50 and -50 degrees per second.
* On the old draft, JK changed pose 27 and 26 times in those sweeps and MotS changed 11 and 12 times. In the revised build both held the standing track. The following 100 degree/s sweeps selected kyturnr.key and kyturnl.key. The 60 degree/s sweep held kyturnr.key, where the older JK run switched 14 times. At 40 degrees/s the player stood still. The animation ID and asset name are logged separately because the internal sign convention can be confusing.

[JK third-person frame](jk-turn.png) · [MotS third-person frame](mots-turn.png)

## Build and replay

| Source | Test-only commit | Windows build |
| --- | --- | --- |
| 208c936382238b45aaf6473920eb18f8cc48a9b8 | [02d19ab7](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/commit/02d19ab777c56af4d24dd8aa3d59c565d5c8bd19) | [Before](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48958992458) |
| 515fcf35f81a8f7733e90377911394fcd420f7cf | [bcd87222](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/commit/bcd87222246c57318f6d45935ecf019538ab0638) | [After](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48960678142) |

The hooks change sithMain.c and Window.c only. Set JK_TEST_YAW to fixed-third in a test build. The game cycles the camera, runs the sequence, writes turn-trace.csv and exits. Use fixed-thirdshot with an evidence directory for the high-cap screenshot run. Use an isolated player profile, VSync off and 800 × 600. These probes belong outside the PR.

Run the host regression from the PR checkout with Python 3 and Clang available.

    python src/Tests/standing_turn_check.py
    python src/Tests/standing_turn_check.py --fixed-point

The host test extracts the engine's turn banking and pose selection and stubs the mouse source and animation playback. It covers fixed and variable stepping, six frame rates, two mouse polling rates, four phases, jitter and a keyboard control. Each run checks 1,944 cases and a turn carried into the threshold. All passed on Windows and Ubuntu with Clang in float and Q16.16 modes. The ordinary cases allow 400 ms to settle and 150 ms to stop. At 49 and 51 degrees/s the limit is 2 seconds. The previous 900 ms target fails for some 51 degree/s cases. The threshold favors a stable pose and does not delay camera input. Scripted runs do not evaluate physical mouse feel, remote players or full fixed-point game builds.
