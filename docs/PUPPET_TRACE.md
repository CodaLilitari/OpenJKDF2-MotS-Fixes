# Puppet trace

On desktop builds with quality-of-life improvements, set `OPENJKDF2_PUPPET_TRACE=1` before starting the game to print the local player's animation tracks to standard output, one line per puppet update:

```
PUPTRACE 29861 | 0 rlwkd2a.key st=5b w=0.973 f=52.00 p=2/4 | 1 rlwkstn2.key st=7 w=0.067 f=0.20 p=2/4 | 2 kystand1.key st=3 w=1.000 f=3.40 p=0/0
```

The first number is the game time in milliseconds. Each active track follows: its slot (0 to 3), its KEY, its status bits, its weight (`playSpeed`, which fades rise and fall through), its frame, and its low and high priorities. A KEY's high priority applies to the joints its `TYPE` covers, the low priority to the rest. Builds without `SITH_DEBUG_STRUCT_NAMES` print `kf` and the KEY's index instead of its name. Without the variable, nothing is printed and nothing changes.

The trace shows which KEYs the engine blends, and with what weights, frame by frame. The engine blends tracks in Euler angles. For each track it takes each joint's angles minus the model's rest angles, normalized to -180..180 degrees, and weights and sums them. Two poses that look alike can still be written with their angles on opposite sides of 180 degrees, or in the other of the two Euler forms of the same rotation. A fade between them then turns the joint the long way round. Checking the trace against the COG's `PlayKey` and `StopKey` calls finds the fade in question.
