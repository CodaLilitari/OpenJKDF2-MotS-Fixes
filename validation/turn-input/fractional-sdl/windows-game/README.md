# Native Windows single-player replay

Eight independent game launches loaded the original Jedi Knight Nar Shaddaa level (`JK1.GOB`, `01narshadda.jkl`), using the normal first-person camera and input profile. Each run logs 290 rendered camera samples. The validation-only build feeds scripted relative events to the production SDL motion handler, before gameplay reads the mouse; it records player and camera forward vectors after the ordinary camera update. No timed averaging or mouse smoothing was enabled. These events were generated within the game process.

Every fourth frame, the fixture delivered one positive input in frames 40–119 and one negative input in frames 160–239. Each sweep supplied 20 reports. The X binding used the test profile’s 0.4 sensitivity. The whole-count control supplies 20 counts each way. The fractional test supplies five counts each way, split into quarter-count reports. The camera was sampled during the pause at frame 150. Frame times come from the real game loop, so physics-step grouping can differ between launches.

| First sweep, camera turn at rest | Original draft | Fraction-preserving draft |
| --- | ---: | ---: |
| Fixed, quarter-count reports | 0.0000° | 1.6485° |
| Variable, quarter-count reports | 0.0000° | 1.5606° |
| Fixed, whole-count reports | 7.6701° | 7.6701° |
| Variable, whole-count reports | 7.5601° | 7.5601° |

Player and camera yaw agreed at that sample. The camera held one orientation throughout frames 125–152 in every run. Reversing all reports returned net input to zero. Final orientations remained up to 0.44° from their starting angle; whole-count controls already show this small residual on both revisions. The `ticks` column counts only **fixed** physics steps. Variable mode exercises the engine’s ordinary per-frame update.

The per-build folders contain the raw frame CSVs, measured rates and source/binary identifiers. The public instrumentation commits for [baseline](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/commit/5b395ba8b6dc5caa091c038b7f4df010d374ddb1) and [candidate](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/commit/47dc09de35b8451280ce4c3c4d921de004403bfc) are independent children of the measured source revisions. The submitted PR does not include this instrumentation. Physical mouse feel and scan-out latency require a separate playtest.
