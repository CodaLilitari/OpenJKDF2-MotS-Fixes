# Two-window 55/45 experiment

Lilitari proposed this as a falsifiable experiment. The local candidate used signed yaw and elapsed time from two consecutive completed windows. Enter at or above 55 degrees per second, keep the same direction while above 45, and stand on a zero-yaw window. Fresh acquisition waits for two completed windows. The production PR continues to use its original threshold.

The traces capture the production update function on a private experimental build of the unit, with the playback callee stubbed to count actual invocations. The 144 and 200 fps traces use 150 Hz fixed physics, 125 Hz mouse reporting, 8% frame jitter and a steady nominal 50 degrees per second. Pose 1 is stand and pose 32 is right shuffle. The playback_start column records an invocation. Rendered motion and hardware feel require an in-game test.

At 144 fps, the float branch issued 26 turn and 26 stand playback starts in 4.5 seconds from stand. At 200 fps it issued 16 turn and 15 stand starts. The traces record actual threshold crossings in the sampled input. A separate float start from rest at a nominal 60 degrees per second first qualified after 159.378 ms because the preceding two-window measurements were only 54 degrees per second. This does not contradict a bound conditioned on the delivered rate clearing the entry threshold.
