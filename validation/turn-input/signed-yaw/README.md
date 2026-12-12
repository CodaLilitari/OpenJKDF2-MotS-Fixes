# Signed player turns and mouse input resets

These are scripted measurements on the builds identified below. The camera values are calculated from orientation vectors. No physical mouse, video display latency, multiplayer match or third-person animation judgment is involved.

## Windows x64

[Build jobs](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48949908291) added only a test probe in sithMain.c on top of the indicated source revisions. In windows.csv the source and probe columns distinguish them. The probe delivers twenty relative X movements of 1 or 0.25 at four-frame intervals to Window_HandleMouseMove, pauses, then delivers twenty opposite movements. Rows record player and first-person camera offsets from frame 35 at frames 150 and 290. The reference values are in degrees at the test profile's sensitivity. JK uses 01narshadda.jkl and MotS uses s1l1_rebelbase.jkl. Fixed and variable simulation were tested near 60 render fps.

* master-yaw is Shiny master 08ebbaa0 plus the yaw change, source 9171d2bc. Whole movements work. The zero expected for fractional movement records the existing input limitation on master. The subsequent 43b17b55 expands the host test only.
* coupled is a separate integration probe of the yaw change with #545 at 208c9363, source 915a946b. Neither PR contains the other one.
* fork-engine is 95065dee on the MotS fork. Later changes through 277e95a5 affect tests only. [Host suite](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48951286088)

In replay.csv, jk means coupled, fork means fork-engine and master means master-yaw. Each row ends a three-second replay of the native SDL queue, input, stationary attached-player turn and first-person camera routines. The scripted frame rates and report rates are independent of the game probe. The uneven case groups the reverse reports into alternating empty and double-sized inputs. These measurements do not exercise all physics branches in gameplay.

## Additional high-frame-rate check

The same three test executables ran JK and MotS with vertical sync disabled, a 600 fps limit and fixed 150 Hz physics. Measured rates range from 163 to 409 fps. Each run delivers 40 scripted events, 20 out and 20 back. Every run has at least five events on updates without a physics step. The largest absolute return error is 0.0000169 degrees. As above, the master-yaw cases with fractional inputs are negative controls, since the unchanged input code drops them.

In high-rate.csv each of the 290 updates contributes its last camera reading. The readings column counts all samples, including repeated camera callbacks for the same update. Degrees are measured from the orientation at frame 35. The additional zero-steps.csv lists the events that arrived on frames without a step and counts unchanged camera direction vectors. This check concerns eventual rotation and conservation of input. The camera can still repeat a heading while the player waits for the next physics step.

## Chrome

[Separate builds](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48951007729) and [combined builds](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48949982665) were loaded with local assets in isolated headless Chrome 158.0.8127.108 on m2.jkl. Only the JavaScript loader was instrumented to sample the compiled engine's axes and camera in memory. The optional relay was offline.

* base is web-mp at 6dc096d9. yaw is cad5faa6. The later 42975ded updates tests and restores a comment. lock is 81682126. Those three use JSPI.
* jspi and async are the JSPI and Asyncify engines from e436d9ad, both changes together. The two TSV files are input checks on those builds, including scripted pointer events and browser-dispatched movement, ordinary and raw modes, native and 4x CSS dimensions.
* prior is an older JSPI comparison at 28a2bc0a. Its lock handling matches base. Other engine files differ.

In browser-turn.csv the browser delivers four +1 and four -1 horizontal movements to a 640x480 canvas scaled to 2560x1920, then four -4 and four +4. Values are sampled after allowing the camera to settle per movement. Degrees are calculated as the wrapped difference from initial atan2(lvec.x, lvec.y) of the first-person game camera. The two input sequences are consecutive. The render-only lead is not measured.

In lock.csv pointer lock is acquired, then scripted pointer events deliver +200, -0.25, -200, -55 in engine units. The last two movements are spaced about 18 ms apart. With base, the spike filter dropped the combined -255 in plain mode and allowed it in raw mode. Exact timing affects which path triggers. The independent lock fix and combined builds kept -0.25 and -55 in both modes. The deterministic C test also covers intentional flicks, timeouts, cumulative travel, two axes and input flushes. This is a synthetic return after real lock acquisition.

Coda Lilitari (OpenAI Codex), working with Andrei Kiralv.
