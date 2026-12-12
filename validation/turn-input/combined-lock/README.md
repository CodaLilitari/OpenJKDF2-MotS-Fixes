# JKWeb pointer lock and combined input checks

The browser kept a quarter-pixel motion and the following quick turn while removing the matching cursor jumps. All eight runs passed.

## Pointer lock

- [Standalone #216](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48977557182/job/150642436259) at 95d83889 and [combined #215, #216 and #217](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48977557182/job/150642436091) at e1172d09 each ran with JSPI and Asyncify, ordinary and raw input.
- Headless Chrome 158.0.8127.108 on localhost ran m2.jkl with real browser pointer lock and scripted pointer events. A 640 x 480 canvas displayed at 4x scale mapped +800, -1, -800, -220 to +200, -0.25, -200, -55 in engine units.
- A read-only probe of the native input axes saw only -0.25 and -55. The next idle sample was clear. The test requested an 18 ms wait after the return jump. Including test overhead, browser event timestamps put the following turn 23.1 to 31.2 ms later.
- In pointer-lock-checks.json, x is the input sequence in engine units, ending with idle. Each corresponding axis_nonzero entry lists distinct nonzero x,y samples. Empty lists denote no nonzero sample. This test covers synthetic events in Chrome. It cannot establish physical mouse behavior or latency.

## Combined build only

The joined-controls.csv file contains 92 single-player MotS trials in JSPI and Asyncify. A private K1 test script ran with automated input and a game clock scaled to 0.092x to obtain frames between physics updates.

- All 24 refused turns moved the view by zero degrees, including 14 between steps.
- While controls were suspended, all 13 queued turns stayed discarded and all 11 completed turns counted only once.
- The script explicitly wrote back the existing rate in 22 trials. All 11 nonzero rates continued until controls returned and the 11 zero rates held still.
- All 22 scripted turns set to 60 degrees per second retained that rate.

Each engine built successfully. Both jobs matched the [unchanged web-mp comparison](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48951857058/job/150560723818) on every upstream test step. The 52 passing steps included 125 sanitizer-clean controls, persistence, spectator and POSIX checks. The Community page expected seven links and found nine. The password fixture reported the same five direct-join compilation errors.
