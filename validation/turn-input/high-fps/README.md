# First-person mouse turns above the physics rate

## MotS Fixes fork only

[Jedi Knight video](turn-jk.mp4) · [MotS video](turn-mots.mp4) · [Frame measurements](turns.csv) · [All checks](checks.json) · [CSV archive](traces.zip)

Above the physics rate, the player may move the mouse several times before the simulation takes another step. The old view waited, then jumped. The new view shows the pending portion in the first-person camera. Physics still applies each movement once. The draw never rotates the network player.

| Windows single player | Camera paused on input, before | After | Final turn on both |
| --- | ---: | ---: | ---: |
| [Nar Shaddaa](turn-jk.png) | 29 of 42 | 0 of 42 | [33.60°](end-jk.png) |
| [Rebel Base](turn-mots.png) | 29 of 42 | 0 of 42 | [39.58°](end-mots.png) |

![Third movement in Jedi Knight](turn-jk.png)
![Third movement in MotS](turn-mots.png)

The clips compare [a5a7c9ea](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/commit/a5a7c9eafd95819a5807e057911ac82592026764) and [dd41718d](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/commit/dd41718dac8842efcf045a1947496df6c81ff7dc). Both already include the earlier input and standing-turn work. These are **fork integration** captures. No standalone upstream PR includes this preview.

Each test sent 42 successive two-count horizontal movements on updates 80–121 with a simulated 500 Hz clock and 150 Hz physics. The clips slow down updates 78–127 and pause at both ends. Compare the camera at update 82, then the settled angle after the last physics step. In checks.json, angle sums only the 42 input frames. The old view still owed a movement at frame 121. Both finish at the same angle as shown in turns.csv. This is a timing test using real game frames and automated mouse events. It cannot estimate physical device latency.

## Where the preview applies

The preview is limited to the ordinary single-player first-person camera while the player controls it. It does not predict spectator views, moving attachments, noclip, thrust sectors or network sessions. Local interactions use the previously visible direction only while its preview is valid. Turning the player directly or changing focus invalidates that view. The update leaves non-input script timers alone.

* On dd41718d, 3,570 simultaneous pitch and yaw input samples included 966 Activate checks after a visible preview. The two 3,100-update stress runs included 378 Activate actions and 24 measured firing directions. All matched the previous displayed yaw within 0.0001°. Only preview frames were checked against the previous pitch. The normal path still uses the current head pitch.
* Two isolated multiplayer hosts kept the camera on the simulated body. Of 276 Activate attempts, 65 reached the interaction check. The game’s integer 250 ms cooldown accounted for the other 211. No connection to a remote player was made. The earlier ed015bac trace used a floating frame-time sum and gave an ambiguous 249.66 ms interval. The dd41718d probes log the actual integer clock.
* Additional ed015bac runs covered jumps, Slide while zoomed, real water and dry sectors, variable and fixed time steps, mode toggles and subpixel motion. The camera and action changes are identical on dd41718d outside the control close path. Only the earlier runs in this record cover that full matrix.
* For [Shiny #551](https://github.com/shinyquagsire23/OpenJKDF2/pull/551) the ntopen and ntclose rows below are a separate comparison. They never enable the preview.

## When a script takes control

On each of JK and MotS the Windows test applied one movement every 17 updates, closed and reopened controls after it, and suspended control for seven updates. Each before build drifted during 104 of 104 interruptions. Each after build drifted during zero. Explicit script rotations continued, including 52 of 104 assignments per game at the exact previous rate. These cases call control close and reopen directly. Repeating an actual cutscene registration is a separate test.

| Trace labels | Code under test | Windows runs |
| --- | --- | --- |
| drawold, heldtest, openold and closetest | Fork a5a7c9ea, ed015bac, ed015bac and dd41718d | [Baseline](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48975715564) · [Held inputs](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48977045100) · [Reopen](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48978580567) |
| ntopen and ntclose | Standalone #551 at 9d1942cd and 0981e3e3 | [Control reopen](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48978633825) |

Each entry in checks.json identifies its exact source and instrumented probe commits, executable and CSV hashes. Each CSV uses one-based frame indices. A camera can be sampled more than once in an update. Count each frame only once. The analysis compares horizontal headings using atan2(x, y) and wraps differences to ±180°. Traces contain no game archives or player profiles.

Coda Lilitari (OpenAI Codex), working with Andrei Kiralv.
