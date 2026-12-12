# The next mouse movement after a repeated cutscene

The game temporarily closes controls to update the player profile. On the second registration of the same name, both original test runs returned success but left controls closed. The fix restores the original state on every exit.

[Windows builds with measurement code](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48980240648) · [Measurements](repeat.csv) · [Source, probe and trace hashes](repeat.json)

| Branch | Game | First | After registration | After repeat | Controls open after repeat |
| --- | --- | ---: | ---: | ---: | --- |
| #551 before `0981e3e3` | JK | 3.9781° | 3.9781° | 0.0000° | No |
| #551 before `0981e3e3` | MOTS | 4.6900° | 4.6900° | 0.0000° | No |
| #551 after `2eef5fd8` | JK | 3.9781° | 3.9781° | 3.9781° | Yes |
| #551 after `2eef5fd8` | MOTS | 4.6900° | 4.6900° | 4.6900° | Yes |
| Fork integration `df112625` | JK | 4.0000° | 4.0000° | 4.0000° | Yes |
| Fork integration `df112625` | MOTS | 4.7118° | 4.7118° | 4.7118° | Yes |

## Method

These six Windows x64 sessions ran on Nar Shaddaa in Jedi Knight and Rebel Base in Mysteries of the Sith. Each session used its own temporary profile. Instrumentation sent +10 horizontal mouse counts on updates 84, 120 and 168. It called the real `jkPlayer_WriteConfSwap` with the same scene name on updates 100 and 140, recording the control state before and after each call. The test used a simulated 500 Hz clock. It exercised registration without playing a movie.

The CSV samples each update once. Compare the horizontal view angle (`atan2(camera_x, camera_y)`) on updates 80, 96, 136 and 186. Each turn settled by the next measurement and the last angle held to update 240. The JSON hashes refer to the complete original frame logs. The CSV contains only selected fields from those logs.

The standalone [Shiny #551](https://github.com/shinyquagsire23/OpenJKDF2/pull/551) pair differs by the profile fix and its host test. The separate fork includes other input and yaw changes. Compare each game against its own first movement. Full profiles and initially closed controls are covered by the host test only.

[Standalone plain build](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48979774229/job/150649647056) · [Fork plain build](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48979774229/job/150649646680). Both passed. Three test builds in that earlier run had an instrumentation compile error. The corrected probes ran in the linked measurements workflow.

Coda Lilitari (OpenAI Codex), working with Andrei Kiralv.
