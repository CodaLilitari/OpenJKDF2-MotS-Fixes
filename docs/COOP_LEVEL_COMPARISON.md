# Comparing a co-op level in two games

In campaign co-op the host's game owns the level, and a guest's game has a copy
of it. `src/Tests/run_coop_world_e2e_test.py` plays with two copies of the real
game and checks that the copy is right: every thing, wall and room, and all that
moves or changes by itself. This page says how to run it, what it has shown, and
what's still open.

## Run it

It needs Linux, a Ninja build of the engine and your own retail files, which it
only reads. It makes one working copy of them per game and deletes it afterwards.
`--stage FOLDER` keeps that copy for the next run.

```sh
python3 src/Tests/run_coop_world_e2e_test.py --build-dir ../build \
  --jk1-root /games/jk --mots-root /games/mots --game jk --tests late --levels 1-3
```

| Test | What happens |
| --- | --- |
| `late` | The host has been everywhere in a level when the guest comes, and things come and go meanwhile |
| `together` | Both are there from the start, and the guest goes everywhere |
| `saved` | The host goes on from a saved game, single player's or co-op's, and the guest comes |
| `gear` | What the guest carries, whose difficulty counts, and the secrets found |
| `alone` | The guest goes ahead alone, and the enemies there go for them as they do in single player |
| `bodies` | Enemies die in a blast that throws them about in the host's game alone, and lie at one place in both |
| `journey` | Both go on from level to level as the campaign does |
| `leaving` | The guest or the host leaves: in a level, and just as it ends |
| `ending` | The campaign's last level ends, and the same two play a new one |

`--jobs 2` runs two pairs of games at once. Each pair takes up to 1 GB of memory.
`--build-only FOLDER` only builds the driver, for another computer to run with
`--driver`.

Both games run without a window over direct IP on one computer. The driver
(`coop_world_e2e.c`) moves the player, uses and crosses what a script waits for,
and lists the level. The runner looks at both games several times and only counts
what differs each time. Every game's own shots, sparks and splinters are left out,
and so is how long a body lies there. Enemies who walk, or whom nobody has seen yet,
may be up to 0.6 units apart, everything else 0.15.

A new object first seen by one peer on the last read gets one follow-up read.
A persistent one-sided object still fails. On a local, unsynchronized camera
switch, the displayed cel can be on for one player and off for the other.
This exception requires both games to identify the surface as a `viewswitch`.
Its material, light and sector must still agree.

The parts that need no game files are in the host regressions `coop-core`,
`coop-world`, `mots-play` and `gns-connections`.

## Results on 2026-12-23

Two pairs of games at once in a Linux virtual machine with 4 GB of memory:

| Test | Jedi Knight's 25 levels | Mysteries of the Sith's 14 |
| --- | --- | --- |
| `late` | All pass | All pass |
| `together` | All pass | All pass |
| `bodies` | All pass | All pass |
| `journey` | All, on both ways through the campaign | All |
| `alone` | All pass | All pass |
| `gear` | 1 to 6 | 1 to 5 |
| `saved` | 1, 2, 3, 5 and 8 | 1 and 2 |
| `leaving`, `ending` | Pass | Pass |

Nearly all of it ran on the code as it stands here. `alone` and `gear` ran on most
levels before the last change, which is only about bodies and dropped things. A
guest was in the level 0.9 to 5.2 seconds after joining, usually after 3.5. Both
games were on one computer, so that says nothing about a slow connection.

Without the change that each is there for, `alone` and `bodies` fail on every level
that they were tried on: none of the enemies went for the guest, and bodies lay up
to nine units apart.

## Where the level is kept in step

The [protocol](JKZONE_COOP_PROTOCOL.md#54-how-a-guest-gets-the-level) has the
messages.

| What | Where |
| --- | --- |
| Sending the level to a guest, the second look, whom the host tells what | `src/Dss/sithMulti.c`, `src/Win95/stdComm.c` |
| Putting the level back after the guest's own start scripts | `jkCoop_KeepLevel` and `jkCoop_SettleLevel` in `src/Gameplay/jkCoop.c` |
| Lifts, doors and what scripts make or destroy | `src/Cog/sithCogFunctionThing.c`, `src/Dss/sithDSSThing.c` |
| Moving walls, lights and pictures | `src/World/sithSurface.c`, `sithDSS_AnimStatus` in `src/Dss/sithDSS.c` |
| Enemies, bodies and dropped items | `src/AI/sithAI.c`, `jkCoop_ThingSeen` and `jkCoop_SyncFallingThings` in `src/Gameplay/jkCoop.c` |

## Mixed-client follow-up

The [v2 integration](JKZONE_CAMPAIGN_V2.md) replaces the v1 compatibility
assumption below. On a private local relay, a browser and a native game
joined each stock campaign with either side hosting, recovered after a
direct-link interruption, and reached the next mission together. Separate
relay-only checks covered a browser joining a restored desktop save.
These checks used scripted level ends and game-state instrumentation.
They do not establish public-site deployment or a full mixed playthrough.

## Still open in the 2026-12-23 report

- Nobody has played these changes with a screen yet. The test itself calls the code
  that wakes an enemy a guest sees. JKWeb has the same change, and two browsers showed
  the renderer's own call waking them there. In this build that is only read.
- JK Zone's lobby, two computers over the Internet, Windows and macOS.
- The co-op protocol is still version 1. A build without these changes can join
  one that has them, and lifts can then be somewhere else for one of the two.
  Version 2 would turn such builds away, and JKWeb would need it at the same time.
- JKWeb's campaign branch has the fixes that began here as well by now, and two browsers
  agree on its levels. Nobody has played a desktop game together with a browser on them.
  One it didn't need: its host already tells a joiner what everybody hears from the
  welcome on. The commit message of that fix is wrong about this.
