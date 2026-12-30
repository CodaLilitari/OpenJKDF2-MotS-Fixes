# Remote crouch movement in OpenJKDF2

These silent clips show the other player's view of the same sequence in two separate matches. Both players use stock Kyle. Each recording runs for 6.5 seconds at normal speed, sampled at 20 fps. The two sides are aligned to the input schedule.

- **Jedi Knight** · [GIF](jk-gns.gif) · [MP4](jk-gns.mp4)
- **Mysteries of the Sith** · [GIF](mots-gns.gif) · [MP4](mots-gns.mp4)

| Game | Observer | Mover | Longest pause | Backward animation selected | Mode changes |
| --- | --- | --- | ---: | ---: | ---: |
| JK | Base | Base | 774 ms | 27 / 109 | 15 |
| JK | Fixed | Fixed | 0 ms | 118 / 118 | 0 |
| MotS | Base | Base | 708 ms | 33 / 115 | 17 |
| MotS | Fixed | Fixed | 0 ms | 108 / 108 | 0 |

### Setup

Base is [shinyquagsire23/OpenJKDF2 at c2bacb4f](https://github.com/shinyquagsire23/OpenJKDF2/commit/c2bacb4fd4ec8df390c3080ba879764a53c0d403). Fixed applies [0e2e44d8](https://github.com/CodaLilitari/OpenJedaii/commit/0e2e44d808e87277298b3ff584a3a29cb8c6d618). The only gameplay change is in `sithPhysics.c`.

I ran two Win64 builds under Wine on an isolated loopback network with GameNetworkingSockets and the in-game update interval set to 180 ms. This setting makes the stops conspicuous. It is not a latency injection. The test levels place the two spawn points close together, with the observer looking across the mover's path. The player resources and animations are stock. I added local logging for the measurements and recordings and checked the same sequence in both games with uninstrumented fixed builds.

The host moves in the clips. Start crouching at 0.14 s, hold forward from 0.51 to 1.70 s, hold backward from 2.51 to 4.92 s, and release crouch at 5.73 s. Keep the other player still.

### Measuring the backward segment

[Measurements](measurements.csv) includes the four recorded cases and four mixed-version JK runs. In the latter, updating only the observer eliminated all measured pauses whether the observer hosted or joined. Updating only the mover left a 725 ms pause on the host and a 954 ms pause on the guest.

- [Received positions](received.csv) records the backward crouch reports on the observer. In this orientation X velocity is positive during backward travel. I used the final group above 0.02 world units per second with less than 500 ms between reports. Elapsed time starts at the first such report in each run.
- [Observer updates](poses.csv) contains the remote player's horizontal position and selected track on each puppet update from the first through last report, inclusive. Mode 22 selects `kycrchbk.key`. The denominator in the table counts puppet updates, independent of the video frame rate.
- To measure pauses, start a timer at the first pose and reset it at every pose whose horizontal distance from its predecessor exceeds 0.000001 world units. Take the maximum elapsed game time since a reset. A zero means no measurable pause in this window.
- The drag counter records calls that reduced horizontal speed above 0.00001 to exactly zero. Counts, timing and corrections can vary between runs. These are individual local matches, not a claim about all network conditions.
