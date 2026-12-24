# Campaign pilot: the single-player campaign, played by two

The campaign pilot answers one question: can two people play the single-player
campaigns of Jedi Knight and Mysteries of the Sith together, from the first level
to the credits, with nothing but the controls every player has?

It starts two copies of the engine on one machine as an ordinary Experimental
Co-op game over the loopback network. Each copy has its own player. Each player
is moved by a pilot inside the engine, which presses keys and moves the mouse.
Nobody is put anywhere, no objective is ticked off, no level is ended by a
command. If the two get stuck, the run fails, and that is a bug in the co-op
mode or a gap in the pilot's skill. Finding out which is what it is for.

It exists only in Linux builds with `OPENJKDF2_AGENT_HOOKS`. Other builds do
not contain a line of it.

## Where it stands

December 23, 2026. Easy difficulty, the clock at three times its speed. Each of
these is one connection of two players, without a break
([results](../tools/campaign-pilot/results)):

- **Jedi Knight, light side:** Level 1 to the credits, 21 levels in two hours of
  game time.
- **Jedi Knight, dark side:** Level 15, the vote and the dark path to the credits, in
  half an hour.
- **Mysteries of the Sith:** all 14 levels to the credits, in two hours.

They have done each of these twice. The second time was with the co-op fixes of the
pull requests [#26](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/pull/26) and
[#29](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/pull/29), which this branch has:
those are the results named `with-26-and-29`. The fork's main of December 23 was merged in
after that. With it they have played the first three levels of Mysteries of the Sith and
the first four of Jedi Knight.

Not tried yet: Medium and Hard, more than two players, and a line that loses packets.
[The handoff note](../tools/campaign-pilot/HANDOFF.md) says how to go on.

## What it may and may not do

Everything a pilot does goes through the same three functions the agent hooks
use for a person at the keyboard: a key, a mouse button, a mouse movement.
Every one of these events is written to `host.keys` or `client.keys`.

There are two exceptions. Both change what a player carries, never where he is
or what he has achieved, and both are written to the log:

- **Ammunition.** When a player runs low he gets more (inventory places 11, 12
  and 15), and he always has the rail detonator and the concussion rifle (7
  and 9). Some enemies and some walls yield to nothing else.
- **The lightsaber**, only if a run begins at a level after the fourth, where
  the campaign would have handed it over already. Never in the fight with
  Sariss, which the story wants without it.

For work on one stretch of a level a run can begin anywhere (`--start`). Such a
run says `TEST START … This is not a playthrough.` in its log, and `check`
refuses it.

Easy difficulty, one connection of two players, the light side or the dark one
(`--side dark`). No search for secrets. Jedi Knight is played without Force
powers. Mysteries of the Sith can't be: there the pilots jump and pull with the
Force, and spend the stars they win on the screen between two levels.

## Running it

You need a Linux machine with two processor cores, Python 3, the `faketime`
package and an installation of the game (from Steam, GOG or the CDs). A graphics
card isn't needed.

Build the engine with the agent hooks (see [AGENT_WORKSPACE.md](AGENT_WORKSPACE.md)):

```sh
cmake -S . -B build -G Ninja -DOPENJKDF2_AGENT_HOOKS=ON
ninja -C build openjkdf2
```

Then map the levels and play:

```sh
export JKDF2_GAME="$HOME/.steam/steam/steamapps/common/Star Wars Jedi Knight"
tool=tools/campaign-pilot/campaign_pilot.py

python3 $tool prepare 01narshadda      # map a level (two minutes; the largest take half an hour)
python3 $tool play 01narshadda         # one level, both players
python3 $tool prepare                  # map the rest
python3 $tool campaign                 # level 1 to the credits on one connection
python3 $tool check RUN                # what that run proves
```

For Mysteries of the Sith, add `--game` with the folder of that installation. Its
levels are called `s1l1_rebelbase` to `s5l4_lowersith`.

`play` and `campaign` run the game's clock at three times its speed, which
takes one processor core per engine. On a slower machine use `--speed 1`. On a
faster one 7 works too. `--lag 80` holds every packet back by 80 milliseconds, as
a line between two homes would.

After Level 15 the party votes on its path. Both pilots choose the light side,
or both the dark one with `--side dark`. With `--split-vote` the client votes
against the host, whose vote then decides. Four levels exist once for each
side. To see only the dark path, begin where it does:
`play 15maw --levels 9 --side dark`.

A run leaves `host.log`, `client.log`, the two key journals, the plans it used
and `result.json` (engine hash, commit, levels, deaths, allowance). `campaign`
also keeps pictures of what each player sees at the start and the end of every
level and at the credits.

Maps, unpacked scripts and runs stay in the work folder
(`~/.cache/openjkdf2-campaign-pilot`, or `--work`). They are made from the
game's files and don't belong in the repository. All maps of both games take
some 1.5 GB.

## How it works

**The survey** (`stdAgentSurvey.c`) maps a level before anybody plays it. It
loads the level and lets the engine's own physics carry a body around: which
floor can be walked on, which edges can be jumped from and where the body comes
down, which slopes it slides off, where it can climb, swim, crawl and squeeze
through, what can be reached from the deck of a lift at each stop. The result
is a graph of places 0.05 units apart, with the moves between them.

**Rules** come from the level's scripts: which switch calls which lift, which
door needs a key or opens from one side only, which floors kill.

**The plan** is a short text file per level that says what to do, not how:
through this room, press that switch, wait for the other, both onto the lift.

**The pilot** (`stdAgentPilot.c`) follows the plan. Every frame it looks at the
running game, finds a way on the map, steers, jumps, opens doors, calls lifts,
fights what shoots at it, picks up health. When something fails it tries
another way, and when it is dead it respawns like anyone else and goes back to
the step that makes sense from there. When neither of the two gets any further
for some minutes, they go over the last steps once more. The two pilots tell
each other how far they are through a small shared file. That stands in for two
people talking.

The pilots do not draw the picture, which would take too long without a
graphics card. Every fourth frame the world is walked through as the player
sees it all the same, because some scripts wait to be seen.

## Plans

One step per line, `#` starts a comment. Numbers are those of the level file:
sectors, surfaces, things. `h:` and `c:` give a step to the host or the client,
and the other waits until it is done. With `h+:` and `c+:` the other goes on
meanwhile.

| Step | What happens |
| --- | --- |
| `sector N` | go there, by any way the map knows |
| `go X Y Z` | go to a point; with a small `r` he stands there to the inch |
| `use S`, `usething T` | press the switch, a surface or a thing; a thing's name for one that a script makes only later |
| `item T` | pick it up; a name instead of a number means the nearest such thing |
| `kill T` | fight until it is dead; `press A B`: two switches that end its invincibility, one for each player |
| `break S`, `break thing T` | shoot or cut a grate or a pane; `saber`: only the blade does it |
| `board M F`, `ride M F` | onto mover M at its stop F, and along to stop F |
| `sync` | wait for the other to get this far |
| `until C`, `wait S` | wait for a condition, or for seconds; with `limit S back N` he gives up after a while and goes N steps back |
| `need C back N` | without this nobody gets past: N steps back. Whoever comes back to life looks at the `need` just before his step first |
| `skip C past N` | the way round, for whoever needs it |
| `dash X Y Z`, `leap X Y Z` | straight on over a floor that moves; off an edge at a measured pace |
| `jumpto X Y Z` | a running jump placed by hand; with `hop D` he jumps this far before the point |
| `vault X Y Z` | a Force jump up to a ledge; `soft S` holds the key only this long, `knock` presses Use on the way past |
| `float X Y Z` | through a room without gravity, or one whose script has taken his weight |
| `power P`, `power P thing T`, `power P at X Y Z` | use a Force power, on a thing or toward a point |
| `wear N`, `hands` | use an item from the inventory; put the weapon away |
| `behind C` | when C holds, the way has shut behind the first one through: the other rejoins him |
| `done` | what comes before may undo itself again, and nobody goes back for it |
| `mount`, `stay`, `dismount`, `cross` | onto crates and other things that pass by, and off again |
| `hold`, `face`, `shoot X Y Z` | stand there, look there, shoot there |
| `respawn` | rejoin the other player when there is no way back |
| `rush` / `calm` | run past enemies / fight them |
| `nofire` / `fire` | nothing that goes off by accident |
| `avoid N`, `lock T`, `unlock T`, `manual T` | keep out of a sector; a door that stays shut, or not any more; a lift only the plan may use |
| `post T`, `stair T`, `bar X Y Z r R` | a statue to walk round; steps that move, to walk up and not to ride; no jump or fall of the map's from around here, since the plan has a better one. Two numbers mean all things from one to the other |
| `clear` | forget `avoid` and `lock` |
| `end` | nothing left to do; he stays where he came to the end, and if the level has not ended after a minute he goes over the last places once more |

Conditions: `mover T F` (it stands at stop F), `moved T F` (it does not),
`turned T`, `shut T`, `cel S F` (the switch shows picture F), `open S`,
`dead T`, `gone T`, `inv I N`, `goal N`, `insec N`, `matein N`, `above Z`,
`below Z`, `near X Y R`, `matenear X Y R`, `wind N LO HI`, `gust N MIN`,
`rising T LO HI`, `sinking T LO HI` (it passes between these heights),
`upright T DEG`, `tilt T A B`.

After a step: `until C`, `limit S`, `tries N`, `once`, `r R` (how close),
`at X Y` (where on the deck), `into YAW` (off the deck that way the moment there
is an opening), `on T` (standing on it), `low` (ducked), `land` (he is there when
he stands there), `drift` (over the edge at a walk), `bob` (up and down on the
water), `hop D`, `back N`.

## Notes for the survey

`maps/LEVEL.after` tells the survey what a puzzle changes later on:

| Line | Meaning |
| --- | --- |
| `pass S` | this grate or pane will be broken |
| `wet N`, `dry N` | this sector will be flooded, or drained |
| `calm N`, `still N` | a draught that is switched off, or one that comes in gusts |
| `gone T` | a thing that disappears |
| `try A B` | look harder for a way between these two sectors |
| `perch N` | ledges along the walls of this sector that are narrower than a player |

`maps/LEVEL.doors.add` has rules the scripts do not spell out.

## Working on a level

`tools/campaign-pilot/workbench` has the scripts that made the plans: what a
level's scripts tie together, which rooms the map reaches from where, where a way
breaks, a drawing of a floor, what can be seen from a place. Its
[README](../tools/campaign-pilot/workbench/README.md) says in which order they
help.

A stretch of a level is quicker to work on than the whole:

```sh
python3 $tool play 02narshadda --start "17 4.36 -3.64 0.33" --start2 "17 4.46 -4.22 0.33" --until 19 --trace 2
```

`--start` puts the host at a step and a point, `--start2` the client. More words
set the scene: `u4929` presses a switch first, `w9` gives things nine seconds to
move, `i47=1` gives one of inventory bin 47, `h50` leaves him 50 health, `l1` loses
the level, and what follows is for the next one. With `--solo` the host plays
alone. All of that is a test, says so in the log, and counts for nothing.

`workbench/farm.py` plays levels again and again from their own start, several
pairs side by side, and keeps the logs of every failure. A change to the pilot or
the engine wants all 35 levels once more, since what helps on one has a way of
hurting on another.

## Reading a log

Each line starts with the level's clock. Steps, deaths, respawns, doors that
will not open and ways that cannot be found are always there. `--trace 1` adds
shots, routes and wounds, `2` every jump, `3` and `4` the body's motion.

`DISAGREE` lines are worth a look in any run: a creature that is dead in one
game and alive in the other, or stands somewhere else, for more than three
seconds.

## What it has found

These stopped two players for good, or at least now and then. All of it is fixed
in the engine that this branch has.

About the level itself:

- A player who finished loading after the other had parts of the level as they
  were while he was loading: enemies alive that were dead and could not be
  hurt, lifts elsewhere.
- He could not walk through doors that had been opened before he came. A script
  had shut the room behind them at the start, and nobody told him it was open.
- A lift with doors at both ends opened the wrong one, because every player's
  copy of the lift reported its arrival to the host's script.
- A lift left its stop before anybody could get off. The other player's game had
  reported that something held it up on the way, and the report came late.
- A secret lift in Mysteries of the Sith takes one, shuts, and stays at the bottom.
  Now it comes back for the other.

About coming back to life:

- The party's checkpoint could be a place that kills: a moving lift, a
  conveyor belt, a pit with a script that hurts, a swamp that pulls people under.
  Everybody then respawned there, over and over.
- Joining, respawning and being placed took away the flag that keeps a player
  upright. He leaned with the start position, by 45 degrees on the falling
  ship, slid off slopes and pushed half his strength into the floor.
- The host crashed when somebody respawned after one of two bosses was dead,
  because the boss's script dressed a thing that was gone.

About Mysteries of the Sith:

- The guest began a level without the powers, weapons and mana that the hero has.
- What a script does to "the player" hit the host, whoever had set it off: the
  weight that one loses in the escort ship's shafts, the fan in the shipyards.
- When a scene ended with the host's death (the rancor eats him), the guest stood
  still for the rest of the level.
- A Force power used seven minutes into a level did not work for the first seven
  minutes of the next.

About a long evening:

- Without the movie files, a level's own scripts could not be opened any more after
  some 15 movies.
- About one start in 500 ended with a crash at the first lit wall that the edge of
  the screen cut through.

Some places let a party through only once, because a script written for one
player changes them for good:

- **Jedi Knight, Level 8, the hatch over the roof lift.** It shuts as soon as
  somebody has climbed through, and whoever is still on the lift is crushed.
- **Level 8, the wind tunnel.** The wind stops as soon as somebody has been
  carried across.
- **Level 9, the last door.** It shuts behind the first who goes through, and
  the ship at the end of the pipes casts off. If he misses the gangway, the
  level cannot be finished.
- **Mysteries of the Sith, the escort ship.** The first lift comes up once, and its
  door is open for a second and a half. Later there are two lifts side by side, each
  for one player: the first to step in sends both up for good. At the end there is
  about a minute to get into the last crate. Whoever is too late loses the mission
  for both, and the level begins again.

At all but the last door of Level 9 the other one can still follow with **Warp** in the
pause menu or by respawning, but only while the first is alive on the far side. If
he dies and respawns beside the one who was left behind, nobody gets across any more
without Force Jump, and the host has to load a save or host the level again.

The pilots let one go first on Level 8, and the other rejoins him at once. On
Level 9 they go through the last door side by side.

## Where its word ends

Two pilots on one machine have no lag worth mentioning unless `--lag` asks for
it, and never lose a packet. They do not dawdle, wander off, or try the odd
thing a person tries. A run shows that the campaign can be finished in co-op. It
does not show that every way of playing it works, and it says nothing about play
over a line that drops packets.
