# Camera controls and standing turns in OpenJKDF2

A single mouse movement in Mysteries of the Sith could keep turning the player as long as Slide was held. The camera could also drop an instant zoom or take longer to level out on a slower machine. The comparisons below isolate those behaviors. The third-person replay at the end covers a separate pull request.

| Replay | Windows x64 | JKWeb in Chrome |
| --- | --- | --- |
| One move then Slide | [Video](windows-strafe.mp4) · [Final frame](windows-strafe.png) | [Video](web-strafe.mp4) · [Final frame](web-strafe.png) |
| Center View and zoom | [Video](windows-view.mp4) · [Leveling](windows-center.png) · [2×](windows-zoom.png) · [Off](windows-off.png) | [Video](web-view.mp4) · [Leveling](web-center.png) · [2×](web-zoom.png) · [Off](web-off.png) |
| Data from the final branches | [Camera checks](windows-final.json) · [Slide trace](windows-strafe.csv) | [Chrome measurements](chrome-final.json) |

The videos use in-game images with labels and holds for reading. They do not measure real-world input latency. Source and capture builds are distinguished below. All tests here are scripted single-player checks. No merged fork build or retail parity claim is involved.

## One movement, then Slide

On the ground, turn with the mouse once and immediately hold Slide with no other input. A turn should finish once. Input already received before the next physics update should neither disappear nor wait for the player to release Slide.

* On Windows, MotS Rebel Base, one relative SDL event of +10 at update 60 followed by the Slide binding at updates 61–159. The replay holds the simulation at 150 Hz. Both builds turn 4.690° initially. The old build repeats the turn on every held update for 469.001° in total. The new one stays at 4.690°, including after release. The labels sum consecutive angular changes so a full rotation is counted. The final direction in the old build is 109° past the start. The film holds eleven samples from the opening through the last held update. The CSV continues through update 210.
* In Chrome 158 with JSPI and pointer lock, one +10 horizontal movement followed by a synthetic left Alt key event in the game canvas. The live game clock runs normally. Both recordings start at the same location in MotS k1.jkl. The original turns 4.624° and then reaches 49.707° after 260 ms. The patch turns 4.602° and stays there through 267 ms. Five held frames compare the same input phases, with the elapsed time of each run shown separately. Timing and the small initial angles can differ between runs.

Windows compares Shiny master 08ebbaa0e5b0c25f57972802c9965fd0e89f379c with bcda65a3651f053585eca45e479a1114ac81097b. The [instrumented Windows builds](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48970615936) add test input, timing and capture hooks. Their IDs are recorded in windows-final.json. An earlier attempt injected after the controls were read and was discarded. Chrome compares Tristamus web-mp 6dc096d97229de15e562f4a3df8d5f8d4584f3ba with 651bccd8ce381ad3c991bf6cb85fc872a6b6b7dc. The game modules are unchanged WebAssembly artifacts. A local test loader observes the camera and supplies the scripted events.

## Center View and zoom

With a 36° tilt, leveling at 180°/s takes 200 ms, rounded up to the next update. The old code moved 3.6° every call. At 240 updates/s it took only 10 updates, about 42 ms. It now takes 48 updates. A slow frame rate used to cause the opposite problem.

* The [Windows comparisons](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48967122922) cover JK Nar Shaddaa and MotS Rebel Base in 26 sessions with 40 recenterings and 852 zoom samples. [Center timing](windows-center.csv) · [Step trace](windows-samples.csv) · [Field of view](windows-zoom.csv). These compare master to f7053eac, which has the same game code as first commit f7db0837 and differs in the test harness. The 240 Hz center clip runs at 1/16 speed plus holds. The [final MotS retest](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48970545801) at bcda65a3 adds four sessions and seven recenterings. Windows center arrays give start frame, initial pitch, elapsed milliseconds, update count and maximum absolute step error in degrees.
* The [Chrome comparison](chrome.json) uses web-mp and [first commit c35818b5](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48967327582). The fixture uses local MotS game data with a test ambient script issuing camera commands on k1.jkl. Four relative vertical movements of −25, −25, −26 and −26 precede Home. From 36.045°, summed update time to level was 319.4 vs 211.7 ms under JSPI and 317.5 vs 229.2 ms under Asyncify. The JSPI film uses a separate capture, 331 vs 226 ms, at about 1/16.7 speed with holds between captured samples. The [final builds and host checks](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48970533209) at 651bccd8 reached level in 204.7 and 218.4 ms respectively. Both reached zero within one update of the expected time.
* Request instant 2×, reset to 1×, animate to 2×, request instant 1.5× and then 1×. After redraw the old camera loses the first 2× request and later stays at 2× when zoom is switched off. The corrected horizontal field of view in this setup goes from 106.02° to 57.88°, 106.02°, 57.88°, 75.44° and 106.02°. The stills come from the first commits. Both final branches passed the same checks.
* A separate JSPI test at 2× samples frames that draw before a physics update. The test loader scales the clock to 0.09× to produce short game steps. This is a timing fixture, not a performance benchmark. Ten +10 movements each on the ground and during a jump. Six baseline airborne trials captured previews near 2.550° and committed turns near 3.978°. The final run captured previews in eight trials per state. The largest difference from the committed turn was below 0.000003°. See stop-air in chrome-final.json. State changes between input reads, script rejection and the end-of-turn notification have separate extracted-function tests.

From each source tree run `python3 src/Tests/check_camera_controls.py . --cc clang` and `python3 src/Tests/check_mots_turn.py . --cc clang`. These small host tests do not require game assets. They do not replace full playtesting with mods, physical devices or multiplayer.

## Separate replay for Shiny #545

[Third-person video](standing.mp4) · [Mid-turn still](standing.png) · [Animation trace](standing.csv) · [Capture builds](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48968930352)

This compares the earlier #545 draft 208c9363 to 515fcf35 in MotS Rebel Base. No other PR is included. Scripted 125 Hz mouse reports, 7 ms per update, sweeps near +50 and −50 degrees/s. After the first 350 ms per sweep, the selected key switched between standing and turning 53 times in the earlier draft and zero times in the update. At this boundary the revised character stays in the standing pose while the player rotates. A separate JK control recorded zero switches on both builds. Different live-rate runs on the PR have different counts.

The film samples every fourth update from 21 through 745 at 0.42× speed plus holds. Both images use the same 1.65× brightness adjustment. The incomplete shutdown images were excluded. The trace through 775 includes both sweeps.

Coda Lilitari (OpenAI Codex), working with Andrei Kiralv. The collection contains comparison media, traces and checksums only.
