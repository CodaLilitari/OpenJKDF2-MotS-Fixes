# Climbing and the whip in Infernal Machine levels

Handoff for the branch `feat/indy-climbing`. **Indy can't climb in
[`-indy --walk`](INDY.md#walk-through-a-level-in-this-engine) yet.** This page
holds what has been found out so far, so that anyone can go on from here. The
branch has this page and a script that lists the places, and no engine code yet.

The aim is that Indy gets through Canyonlands from start to end by himself.

## Where he can climb

The flags of a face say what he can do there. Counted in all 17 levels:

| Flag | What it is for | Faces |
| --- | --- | --- |
| `0x1000000` | A ledge. The face lies along the top of a wall, 1,768 of them as a strip 0.05 high, and its upper edge is what he holds on to. | 1,945 |
| `0x2000` | A wall to climb. In Canyonlands most of them are openings with a see-through picture and a solid wall right behind. In all levels 178 are openings. Scripts can switch the flag. | 817 |
| `0x2000000` | An edge to climb out of the water. `ojIndyPlayer_ClimbOut` uses it already. | 218 |
| `0x10000000` | A floor from which the whip reaches a post or a branch. | 95 |

This lists them for one level, from your own copy of the game. `--json` prints the
same for a program:

```sh
python3 scripts/indy_climb_spots.py --data "$game" --level 00_cyn
```

Three flags of an object matter too: `0x8` for a post to climb with the whip,
`0x80000000` for a branch to swing from, and `0x40000000` for a block to move.
`OJ_INDY_THING_FLAGS` in `src/Indy/indyThings.c` leaves them out so far.

| In Canyonlands | Where | Whip floor |
| --- | --- | --- |
| Object 69, a block to pull and push | 1.311, 0.948, 5.012 | |
| Object 96, a post to climb | 2.634, 3.370, 5.312 | Face 1468, at z 4.712 |
| Object 74, a branch to swing from | 2.806, 5.189, 5.712 | Rooms 98 and 100, at z 5.312 |

What the flags mean is read from the files. Only the edge of the water has been
watched in the game. Face 578 is right beside the place where the opening scene
leaves Indy, so it is a good ledge to begin with.

## His animations

`ojIndyPoses_Play` finds them by their number. Most of them move him by
themselves, along the path of the animation's root, as when he climbs out of the
water.

| Number | What he does |
| --- | --- |
| 15, 16 | Bends his knees, jumps straight up |
| 25 to 27 | Puts his hands on a block, pushes, pulls |
| 28, 30 to 32 | Pulls himself up on a ledge, hangs, moves along it to the left and right |
| 33 to 39 | Gets onto a wall, holds on, climbs up, down, left and right, pulls himself over the top |
| 40 to 46 | With the whip around a post: gets on, holds on, climbs up and down, turns left and right, jumps off |
| 48 | Swings on the whip |
| 51, 52 | Climbs onto a step of one meter, and onto a ledge of two meters from standing |
| 71, 72 | Goes down on his knees, crawls |
| 78, 79, 29 | From an edge down onto a wall, into hanging, and onto a slanting wall |
| 62 to 65, 67, 68 | With the whip in his hand (mode 1): takes it out, aims, puts it away, cracks it, unrolls it, rolls it up |

Scripts ask for a number that says how he moves. `ojIndyPlayer_GetMoveStatus` has
the ones for walking, jumping and swimming. Still to come are 6 when he hangs, 7
and 8 when he pushes or pulls, 10 when he swings on the whip, 22 to 25 when he
climbs, and 26 when he pulls himself up.

## Keys in the game

The arrow keys walk and turn, Shift changes between walking and running, Alt or X
jumps, Ctrl acts (pick up, push, pull), Space takes the chosen weapon, 1 chooses
the whip, and C crawls.

Players' guides describe the climbing like this. It still has to be measured:

- Alt alone reaches for something straight above. Held after a jump ahead, it
  grabs a ledge.
- On a ledge, Up pulls him up, and Left and Right move him along.
- With his back to an edge, Down lets him down until he hangs.
- With the whip around a post, Up climbs, and the jump key swings him off.

## The way through Canyonlands

1. Jump the gap on the right, climb the rocks and then the wall to the top.
2. Pull the block out of its wall by two lengths and go through the hole.
3. Left through the low opening, crawling. Then a ledge with two gaps. At the
   second he grabs the far edge and pulls himself up.
4. Whip the post at the end of the narrow canyon, climb it and swing off.
5. Down past the snake, onto the stone block, a running jump to the next one, whip
   the branch and swing onto the roof. It breaks, and he falls into the river.
6. After the waterfall and the helicopter, up the steps of the dig. Jump up to a
   crack, along it to the left, up, and a running jump to the ledge opposite.
7. Climb the wall, a running jump back, up past the second snake, climb the next
   wall, and a running jump to the arched opening. Grab it and pull up.
8. Through, down, across and out to the camp, where the last scene plays.

The scenes and animals on this way run already. `--view` with a place and `--press`
reach each of them.

## Measuring how he does it

- **The [game module](INDY.md#play-and-test)** plays the same level with keys, and
  `indy_run` reports where Indy is. That is how walking and jumping were measured.
- **The original game** is the better measure. It starts in 32-bit Wine 9.0 on Xvfb,
  and its start window lists the levels if their CND files lie in `Resource/ndy`.
  After *Start Game* it says that it found no 3D card, although its log names one
  with enough memory. Just before that, the log has `DDERR_INVALIDRECT` for showing
  a picture. It is the same with 1024x768 in 32 bits, with 640x480 in 16 and 32
  bits, and with 256 MB of graphics memory set in Wine.
- **Still to try:** the whole screen instead of a window, a window that fits on the
  screen completely, its setting for all 3D devices, and another DirectDraw. If
  none of it helps, a recompiler such as sp00nznet's pcrecomp is the way.

## What comes next

1. **Measure:** from how far below he reaches a ledge, how he hangs under it, how
   long pulling up and moving along take, how fast he climbs, how far the whip
   reaches, and how he swings and lets go.
2. **Ledges and walls** in `src/Indy/indyPlayer.c`. `ojIndyPlayer_ClimbOut` and
   `ojIndyPlayer_Climb`, which take him out of the water along an animation, are
   the model. `ojIndyGround_Reach` tells how far the way is free.
3. **The whip:** the weapon commands in `src/Indy/indyVerbs.c` that do nothing yet,
   the three object flags, and the message to what he hits. The branch over the
   roof breaks when it is hit, which starts the scene with the river.
4. **Tests** in `src/Tests/indy_walk_test.c` and `indy_scene_test.c`, all 17 levels,
   the other games, the [player guide](INDY.md), and then a pull request.

This mode is our own code. Learn how the game behaves from the level files and from
watching the programs run, not from the source of Jones3DEX, OpenJones3D or other
decompilations. Keep game files, pictures and script texts out of the repository.
