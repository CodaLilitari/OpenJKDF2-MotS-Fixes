# JKWeb • MotS controls on 22d7c1e6

A script taking over the player can close controls before physics uses the turn. The old build kept applying that rate, turning the camera during the interruption. The updated build drops the unfinished turn and preserves rotation set by the script.

## Cutscene registration at normal game speed

`web-cutscene.png` shows two live game frames from a matched 10-count horizontal movement with Activate in K1. A temporary level script disabled controls, called jkStartupCutscene("testclose.smk"), then cleared the disabled flag on a 75 ms timer. This tests the cutscene registration call using a test filename. No movie playback was required. Each trial started a fresh engine using a local browser filesystem.

- In the first comparison, e03f77c4 kept turning 11.965° on both JSPI and Asyncify. The same input produced no rotation on 22d7c1e6. The turn had not reached physics when the script took over.
- In the separate JSPI screenshot run, e03f77c4 turned 16.184° and 22d7c1e6 held at 0°. Frame timing affects the stale angular rate and how long it persists.
- Two additional trials explicitly assigned the same rotation speed with SetThingRotVel before the cutscene call. Both engines retained that speed through re-enable.
- cutscene.csv records all eight runs, including frame-dependent turn duration, rate before and after the verb, and actual interval until control returned. Each trial requested 4.712° before interruption. The numeric rate changes with how many physics steps are due that frame.

## Other controls

In script-trials.csv the clock ran at 0.092x to exercise frames between physics updates. The 92 primary trials and 12 additional JSPI refusals all passed. The first JSPI refusal run had no between-step cases, so the second gives coverage on both engines.

- All 36 rejected turns ended at 0°, including 14 between physics updates.
- Disabling controls without closing them discarded eight queued turns and counted 16 completed turns once.
- Explicit same-rate assignments preserved nine nonzero speeds and 13 zero speeds. All 22 assignments of 60°/s held that rate.
- browser-checks.json records the tested archive and engine hashes, centering and zoom on both engines, plus JSPI Slide and 20 zoomed turns. Across the eleven ground or airborne turns with a visible preview, the largest deviation between a preview and the next simulation result was under 0.000003°.

## Scope

Headless Chrome 158.0.8127.108 ran the single-player K1 fixture on localhost with automated input. The read-only observer measured camera heading, pending turn and angular velocity. No game archives or test profiles are included. These checks do not measure physical mouse latency or multiplayer behavior.

[22d7c1e6 validation](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48978743209/job/150646226644) built both engines and passed both additional host checks. All 54 upstream outcomes matched [web-mp](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48951857058/job/150560723818) with 52 passes. The Community list expected seven links and found nine. The password fixture reported the same five direct-join compilation errors.
