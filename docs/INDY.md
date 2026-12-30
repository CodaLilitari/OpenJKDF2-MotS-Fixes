# Indiana Jones and the Infernal Machine

The Windows x64 and Linux x86-64 players on main understand `-indy` as
their first argument. **Inspection is built in, and so is
[walking through a level](#walk-through-a-level-in-this-engine).** For the whole
game or headless simulation, [build the game module](#build-the-game-module) once.
The other games keep their existing startup paths, profiles and save formats.

Use an installed, licensed copy of the game on a local disk. For play,
supply the directory containing `Jones3D.GOB`, `CD1.GOB` and `CD2.GOB`.
The examples below use a Linux build. On Windows use `openjkdf2-64.exe`
and absolute Windows paths. To capture output from the Windows GUI
executable, pipe it to `Out-String` or redirect stdout and wait for exit.

## Inspect a level without starting the game

```sh
player=/home/me/build/openjkdf2
game="/games/Infernal Machine/Resource"
"$player" -indy --data "$game" --list
"$player" -indy --data "$game" --inspect --level 00_cyn.cnd --surface 626 --route 72 70
"$player" -indy --data "$game" --inspect --shared --material 7
"$player" -indy --inspect --file /work/edited/00_cyn.cnd --surface 626 --data "$game"
```

The reader returns a single JSON document. It does not open a window, run
COGs, initialize the JK engine or write a player profile.

- `--list` reports campaign order and all archive copies. It places
  `16_jep.cnd` before `08_teo.cnd`. The reader selects the first matching
  copy in Jones3D, CD1, CD2 order. A partial set can be inspected.
- `--inspect` defaults to Canyonlands. Select a campaign filename,
  `--shared` for `jones3dstatic.cnd`, or `--file` for one loose CND. For a
  loose level, add `--data` to resolve shared material references.
- `--surface` reports a face's sector, normal, vertices, adjoin, neighbor
  and material. `--material` selects a local slot independently. If
  omitted, inspection follows the face and resolves static references
  with bit `0x8000` set. `material.offset` is relative to `material.world`,
  which may be the static CND. Add its archive offset to locate the first
  texel in the GOB. The reference count belongs to the selected world.
- `--route FROM TO` follows directed, movement-enabled adjoins. For example,
  unmodified Canyonlands gives `[72,71,70]` in two hops. A missing path
  gives `reachable: false` and `moveAdjoinHops: -1`. Paths longer than
  256 sectors include a truncation flag. This checks connectivity before
  physics or scripts act. A connected path can still be blocked in play.

## Walk through a level in this engine

`--walk` opens a level in the engine that runs Jedi Knight, without the game
module. Indy stands where the level starts, among its objects, and runs, jumps
and swims. It is the first part of playing Infernal Machine here directly.

**Canyonlands is alive.** Its scripts run: the opening scene and the ones on the
way play with their voices and music, the water moves, snakes and vultures do
what they do, and Indy picks up treasure. In the other levels scripts don't run
yet, so doors stay shut and nobody attacks.
[What is there and what is missing](#what-this-mode-shows).

```sh
"$player" -indy --walk --data "$game"
"$player" -indy --walk --data "$game" --level 05_lag.cnd
"$player" -indy --walk --data "$game" --file "$edit" --view -0.9,1.3,4.3,0,-45
```

| Key | What it does |
| --- | --- |
| W, A, S and D, or Up and Down | Run. Indy turns to where he goes, and the camera stays behind the view |
| Shift | Walk |
| E or Enter | Pick up what lies in front of him |
| Space | Jump. At the surface of the water he dives, or pulls himself out if there is an edge in front of him. Under water he comes up. In a scene, skip it |
| Ctrl or C | Dive and go down in the water |
| Mouse, Left and Right, Page Up and Page Down | Look around. Under water he swims where he looks |
| F | Fly. Press it again to put him down where the camera is |
| Esc | Quit |

### Fly through a level in this engine

`--fly` opens a level in the same way, but without steering Indy. Its scripts run
as well, and the opening scene has passed by.

```sh
"$player" -indy --fly --data "$game"
"$player" -indy --fly --data "$game" --level 05_lag.cnd --view 7.2,-7.8,1.2,-5,44
"$player" -indy --fly --data "$game" --file "$edit" --view -0.9,1.3,4.3,-12,-45 --shot cliff.png
```

| Key | What it does |
| --- | --- |
| W and S, or Up and Down | Fly forward and back, in the direction of the view |
| A and D | Fly left and right |
| Space, and Ctrl or C | Rise and sink |
| Shift | Four times as fast |
| Mouse, Left and Right, Page Up and Page Down | Look around |
| F | Walk as Indy from here |
| Esc | Quit |

The camera starts in the largest dry room that has more walls than sky. It
slides along walls.

### Options and pictures

- `--view X,Y,Z,PITCH,YAW` says where the camera starts, and with `--walk` where
  Indy stands. It counts in level units and degrees. Yaw 0 looks along +Y and
  grows to the left. A place in the air is fine, he falls down from there.
- `--shot NEW.png` saves one picture of the window and quits. An existing file
  is refused.
- `--press KEY[+KEY]:FRAMES[,...]` holds keys before that picture, for so many
  steps of 34 ms. The keys are `forward`, `back`, `left`, `right`, `turnleft`,
  `turnright`, `lookup`, `lookdown`, `up`, `down`, `shift`, `fly` and `use`.
  `wait` holds none. The same keys give the same picture every time. `up` and
  `down` are Space and Ctrl, and `use` is E.
- `--scene` shows the opening scene in a picture with `--walk`. Otherwise it has
  passed by before the first key, and Indy stands where it leaves him. It doesn't
  go with `--view`.
- With a picture the program prints one line of JSON: where the camera and Indy
  are, which rooms they are in, whether he stands on a floor, how much treasure
  he has, whether the level's scripts run, and whether a scene is on.
- The program returns 0 if the level opened and the picture was saved, and
  otherwise 2.
- The settings are in SDL's `OpenJedaii/IndyEngine` folder, or in the one given
  with `--user-dir`. There `openjkdf2_cvars.json` holds the height of the view
  in degrees (`r_fov`, 59 as in the game, which is about 74 across at 4:3) and
  the smooth textures (`r_enableTextureFilter`, on).
- [Picture options](MODERN_GRAPHICS.md) such as `--gfx-preset=ultra` apply their
  image effects. The light stays the level's own, because the presets' lighting
  doesn't know these levels' fog and sky yet.

```sh
# Run for two seconds, jump and land. Then look at the picture and the numbers.
"$player" -indy --walk --data "$game" --level 01_bab.cnd --shot jump.png \
  --press forward:58,forward+up:1,forward:25
# The title of Canyonlands, and gold coins at the end of the level.
"$player" -indy --walk --data "$game" --shot title.png --scene --press wait:100
"$player" -indy --walk --data "$game" --shot coins.png \
  --view -2.78,3.061,3.051,0,-90 --press use:2,wait:60
```

### What this mode shows

- Rooms, openings, textures, colored light, see-through water, both kinds of sky
  and fog, from the level file.
- Its objects at their places: models with their light, people and animals in
  their resting poses, and sprites such as flames and the glow around them.
- Indy, dressed as in this level, with whip and revolver on his belt. He starts
  where the player gets to move him in the game, or a few steps before that. In
  Teotihuacan that is inside the pyramid, where the opening scene takes him.
- His steps, jumps and strokes can be heard.
- In Canyonlands, everything that its 33 scripts do as far as he gets there:
  scenes with their cameras, titles, voices, moving mouths and music, the
  helicopter, the river that carries him over the waterfall, spray and rings on
  the water, ten pieces of treasure and a potsherd, two rattlesnakes, two
  vultures and the noises of the canyon. After its last scene the program ends,
  because it doesn't go on to the next level yet.

Climbing, crawling, hanging on ledges, the whip, weapons, the inventory, the mine
cart and floating in the Aetherium are still missing. So he can't get from one
end of Canyonlands to the other by himself, and `--view` puts him down further
on. Nothing hurts him, and he can't run out of air. In the other 16 levels doors,
lifts and whatever else a script moves stay as they are stored, water, foam and
flames stand still, people and animals only breathe, and the boards that a scene
fades the picture with are hidden. Of the one material with 17 pictures
(`gen_a_water_rapids.mat` in the Palawan Temple) the last is left out.

[How it compares with the game module](#what-the-levels-look-like).

## Play and test

```sh
"$player" -indy --data "$game" --level 00_cyn.cnd
"$player" -indy --data "$game" --level 01_bab.cnd
"$player" -indy --data "$game" --load "/absolute/path/to/save.nds"
```

A direct start skips the introductory movie and runs the selected level's
own scripted opening. Choosing a later level directly does not reconstruct
inventory or prior story progress. Restore a stock save with `--load`.
For an edited level, [supply the matching file](#playtest-a-red-or-prism-edit)
as well. The launcher rejects an explicit `--level` together with `--load`.
Default saves and preferences use SDL's `OpenJedaii/Indy` profile. To keep
a test separate, supply `--user-dir` and an explicit writable directory.
Use a fresh working directory to keep any loose files out of the search path.

For a bounded test without a visible window, run in a private directory.
The optional screenshot requires an SDL GPU backend. Omit `--render gpu`
and `--oj-shot 935` for state-only checks.

```sh
work=$(mktemp -d)
cd "$work"
mkdir user
"$player" -indy --headless --data "$game" --user-dir "$work/user" \
  --level 00_cyn.cnd --frames 935 --step 33 --state state.txt \
  --oj-view 935 --oj-probe 626 --render gpu --oj-shot 935
```

- `--oj-view N` reports camera and player sectors, camera pose, control
  lock, invisibility and the separate disabled-thing bit at gameplay frame N.
- `--oj-probe I` reports the actual surface material, dimensions and cel at
  the requested shot or at the first frame when no shot is requested. A
  surface visited by the renderer can still be clipped or obscured.
  To see Canyonlands surface 626, [turn the camera with Look](OPENJKDF2_MCP.md#check-the-ledge-behind-the-starting-camera).
- `--oj-cog-links` records indexed references and registration for every
  mission instance at world open. Combine it with `--oj-cog I` for a
  handler trace from one instance in the same run.
- `--oj-cog I` follows one zero-based COG **instance** in the opening world.
  Use it with `--level` or `--file` on a fresh headless start. The switch
  can accompany the view, surface and capture probes.
- `--oj-shot N` saves `frame-N.bmp` once and refuses an existing path.
  The one-based counter covers gameplay presents, including scripted
  openings. Loading screen and menu presents are excluded. Use one headless
  run without `--runs` or `--fixed-tick` for these probes.
- [MCP and CLI examples](OPENJKDF2_MCP.md#indiana-jones-and-the-infernal-machine)
  add scripted key presses, session isolation, verified PNGs, validation of
  an operator-approved CND by SHA-256 and a campaign check. An ordinary MCP
  call never accepts an arbitrary level path or command line.

### Watch a placed COG

To inspect the second surface parameter on Canyonlands slot 15, use a
fresh profile. The input file presses Up for 20 frames after the opening.

```sh
mkdir cog-user
printf 'frame 900: key Up down\nframe 920: key Up up\n' > step.txt
"$player" -indy --headless --data "$game" --user-dir "$PWD/cog-user" \
  --level 00_cyn.cnd --frames 935 --step 33 --input step.txt \
  --oj-cog 15 --state cog-state.txt 2> cog-log.txt
grep '^OpenJedaii \(cog\|handler\)' cog-log.txt
```

Replace `--level 00_cyn.cnd` with `--file "$edit"` to test an export.
Use a new working directory for the comparison. The game reports the
indexed references after parsing and linking the instance, before sending
its loading message. A `cog-ref` line gives the parameter number, value,
link ID, decimal mask and whether the link table grew. `cog` gives the
world slot count, script filename as hex bytes, total parameters and
reported references. Static COGs use a separate table.

A `handler` line records actual entry at a code address with game time,
message ID, sender, source and link ID. Only the first 32 are printed.
The final `handlers` line counts all entries up to world close or the end
of the run. A sleeping handler resuming execution adds no entry. The
watch ends before shutdown messages and never follows a reused slot
into another world. Starting with `--load` is unsupported for this probe.

Use the [MCP comparison](OPENJKDF2_MCP.md#trace-a-placed-cog) to check the
same edit with and without movement and repeat the step in a fresh process.

### Check a trigger without an MCP client

From the repository root on Windows or Linux, the Python 3.11+ player
test can write the opening link table into a new file. To compare an edit
with RED, point `--test-file` at a trusted Canyonlands export. Omit it for
the installed map. The path after `--cog-links` must be unused.

```sh
python3 -B tools/openjkdf2-mcp/tests/live_indy_player.py \
  --player "$player" --data "$game" --gameplay --test-file "$edit" \
  --cog-index 15 --cog-links game-links.json
```

`--cog-index` runs the same short walk twice and checks the trace and
handler entries against each other. For the specific edit that links
parameter 1 to surface 668, add `--expect-entered 668`. That check
requires one player entry on the linked surface after Up and none at
rest. It will fail on the original level. [Compare the JSON file with
RED](OPENJKDF2_MCP.md#compare-a-whole-level-with-red) to check references
outside the selected slot as well.

### Quicksave and resume

After the opening returns control, press F5 to save and F8 to load.
For an agent, [verify the quicksave](OPENJKDF2_MCP.md#verify-an-indy-quicksave)
in a fresh session. The raw headless input file uses engine key numbers
63 and 66 for these two keys. MCP and its CLI accept the names `F5` and `F8`.
Pass [`quickSave.resume`](OPENJKDF2_MCP.md#continue-an-indy-run) back to
`indy_run` to continue that save in another process. Each branch keeps
its own profile.

We made the following six saves on both Windows x64 and Linux x86-64
using the same game data and inputs. Each pair was byte-identical. We
loaded every file on the other system. The game clock, player position,
sector, health, camera position and direction matched the in-game F8
sample. The edited run used the exact same CND on both systems.

| Mission | F5 frame | Frames from load | File size (bytes) |
| --- | ---: | ---: | ---: |
| Canyonlands, after a step | 955 | 24 | 130,812 |
| Canyonlands, RED edit of surface 626 | 955 | 24 | 130,812 |
| Palawan Lagoon | 1,800 | 40 | 243,436 |
| Meroë Pyramids, delayed attack | 1,800 | 40 | 448,074 |
| Meroë Pyramids, shot in flight | 1,832 | 200 | 448,349 |
| Solomon's Mines, moving cart | 1,800 | 40 | 675,567 |

In both Canyonlands tests, pressing Down for three frames after either
load moved the player from `(-0.744993, 1.400580, 4.200974)` to
`(-0.761031, 1.384518, 4.200974)`. The material on surface 626 remained
58 on the stock map and 111 in the edit.

Both systems also returned to the player camera after loading the
other system's Canyonlands level-start save. Both read older saves.
We opened the five new stock saves with the earlier OpenJedaii module
at `b89ca56`. That module skips unknown records, so later events can
differ. These results cover the tested builds, inputs and data. Retail
executables and arbitrary mod saves need separate tests. Keep your
original saves.

### What the game preserves across a load

The first draw of a direct `--load` shows the saved state. A normal F8
restores after an update and draws that state on the same frame. The
measured clock used to advance one extra millisecond on direct load
because the first update enforces a minimum step, even when no time has
elapsed. That was enough to move a minecart. The fixed-tick path already
starts with zero ticks.

The optional game sets the saved clock before replaying task records.
Otherwise the engine adds each relative delay to the new level's startup
time. In our Palawan Lagoon test this made six timers due immediately.
After the fix the first two had 129 ms left and the other four had 333 ms.
Existing saves benefit from this change.

The default build can store these optional records in the version 1
`J3EX` trailer. The original version 13 header and game blocks are unchanged.

| Tag | Stored state | What it preserves |
| --- | --- | --- |
| `OJAF` | Actor ID and signature, fire flags, weapon, aim and range | An attack that has started its animation can still reach the hit marker. |
| `OJWP` | Projectile and shooter IDs and signatures | A shot still inside the actor that fired it can leave without hitting its owner. |
| `OJAI` | Simulation frame, gameplay random state, sight and idle timers, hearing interval and queued sounds | Reloading keeps an actor's prior sight of a target and the sounds waiting for its next hearing check. |
| `OJKF` | Changed keyframe rates, with local or static index, asset name and original rate | A later animation uses the speed set by the script. The active track keeps its own playback speed. |
| `OJSL` | Free thing indices in allocation order and remaining times for short-lived effects | Newly spawned shots retain the index used for the AI hearing schedule. |
| `OJMC` | Player ID and signature, current minecart drag | The cart keeps its acceleration on the next slope. |
| `OJCM` | Player ID and signature, free camera yaw and pitch, previous eye, position and focus, interpolation states and timing | Camera-relative input keeps its direction. On a moving cart the camera continues to follow the saved position. |
| `OJLV` | Stock selection or exact CND digest | Keeps the same mission name from masking a different edit. |

The final block is `OJLV`. Its 64-byte payload contains either 64 zero
bytes for the ordinary resource path or the lowercase hexadecimal SHA-256
of the selected `--file` export. The native player checks this fixed-size
record before loading a world. It also checks before queueing F8. If a
different CND is selected, the load stops before the game applies saved
surface and object indices. The digest follows the selected mission. Other
missions still use their ordinary resources.

This check catches mistakes with intact saves. It does not authenticate
files, verify the installed GOBs or cover other loose assets. Old saves
and saves without a recognizable final block have no such guarantee.
Keep track of the original export, including for backups.

In the modern control scheme Indy can face the camera. Turning around does
not turn the view. On an early build a fresh process inferred the camera
direction from the player and pressing Down took him back the other way.
The game now restores the saved orbit when the player and control mode
match. The external camera takes its outstanding step on the first draw
without advancing the simulation. Opening the display preserves the
restored focus for that draw. Ordinary canvas changes still reset it.
Scripted cameras and distant camera positions keep the game's placement
rules.

During loading, replaying world records can produce new sound events.
The game discards these before restoring the real queue. It resets the AI
allocation order only when the old level has released all control blocks.
Otherwise destroying things in ascending order can leave a reversed free
list, changing which actor receives the next random choice. The game and HUD
use a local implementation of the original 15-bit sequence on Windows and
Linux. The change is confined to the optional game.

The simulation and camera records take effect after the full trailer
passes validation. With a truncated block, invalid hearing interval,
out-of-range yaw or non-finite pitch, both players reported the damaged trailer and
loaded the base save without those records. An agent run rejects that
fallback. It checks both ends of a projectile link and only reconnects
a weapon to a directly identified actor or player. Each sound retains its
place in the queue. A stale source, invalid sector or reused thing slot is
skipped. The loader rebuilds the free object list before creating cart lights.

An older save cannot supply state that was never written. Missing records
leave the corresponding game defaults in place. Only the default build
writes the extra state. The actor snapshot holds up to 257 entries and the
sound queue holds up to 32. A save has at most one `OJCM` record.
`OJAF`, `OJWP` and `OJMC` share a limit of 513 entries,
with the cart and pending attacks taking priority. This is a single-player
compatibility extension. Save a copy before testing across versions.

### Playtest a RED or Prism edit

Use a **trusted** rebuilt campaign CND. Compile an edited NDY first. The game
still needs the three licensed GOBs. Keep the edit outside the install tree
and start in a clean working directory.

```sh
edit="/work/exports/cliff test.cnd"
"$player" -indy --data "$game" --inspect --file "$edit" --surface 626
"$player" -indy --data "$game" --file "$edit"
```

The player inspects the file before launch and chooses a campaign mission
from its internal name. You can name the export freely. To continue an
edited level, keep the exact export and pass both files on the command
line. Use a save made with that export.

```sh
"$player" -indy --data "$game" --file "$edit" --load "/path/to/QUICKSAVE.nds"
```

The module checks the mission name. New saves from the default build
also identify the export. Renaming it is fine. Rebuilding it can change
the digest, even if the filename is identical. Older saves lack this
check. The [agent interface](OPENJKDF2_MCP.md#continue-an-indy-run)
checks the original edit digest against the session receipt as well.

The override applies to the selected mission's CND. Other resources keep
their ordinary search order. The game
reads the edit in place and writes preferences and saves to
`OpenJedaii/IndyTest` by default. Select a new `--user-dir` for each test
to avoid mixing saves between edits.

Add `--headless` and the frame options from the previous example for a
repeatable check. For Canyonlands, look for
`OpenJedaii file read level=00_cyn.cnd` from the game's resource reader.
The launcher's preflight cannot produce that line. Confirm the name and
size from `--oj-probe 626` as well. If the selected file cannot be opened,
the game refuses to substitute the archive version.

We tested three Canyonlands saves against all three level selections
on each platform. Each system used saves from the other one.

| Level used for F5 | Stock | RED export | Prism export |
| --- | --- | --- | --- |
| Stock | Slot 58, 128 × 128 | Refused | Refused |
| RED export | Refused | Slot 111, 256 × 256 | Refused |
| Prism export | Refused | Refused | Slot 111, 128 × 128 |

The RED and Prism files have the same internal name and use the same
material slot on the slope. Before the source check, the RED save could
open the Prism map and display the wrong texture. With the check, all
six mismatches on each system stopped before entering a world. For the
three matches we also pressed Insert at frame 35 after a direct load
and checked the rendered slope at frame 90. Both systems reported
camera 1 in sector 75 and the player in sector 72.

## Build the game module

First follow the [desktop prerequisites](DESKTOP_SOURCE_RELEASE.md) for
your target using a current OpenJedaii checkout with its submodules.
Install Ninja, CMake 3.20 or later, Clang for Linux and the relevant SDL
development dependencies. For the Windows cross-build use the x86-64
MinGW-w64 POSIX compiler from the Windows guide. Keep each build directory
outside the source trees. Build dependencies may require network access.
OpenJedaii does not download a game implementation on default builds.

From the OpenJedaii source root, prepare the audited source revision in
a separate directory. Keep its source files unchanged.

```sh
src=$PWD
jones="$HOME/src/Jones3DEX-openjedaii"
rev=989d5546cf05f5151c3e00855424035fc039ca18
git clone --no-checkout https://github.com/seelenkuchen/Jones3DEX.git "$jones"
git -C "$jones" -c core.autocrlf=false checkout --detach "$rev"
git -C "$jones" rev-parse HEAD
```

Use the existing desktop build directory for the same checkout and target.
For Linux, configure with the same compiler and build type as the player.

```sh
out="$HOME/build/openjedaii-linux"
CC=clang CXX=clang++ cmake -S "$src" -B "$out" -DPLAT_LINUX_64=ON \
  -DCMAKE_BUILD_TYPE=Release -DOPENJEDAII_INDY_SOURCE="$jones"
cmake --build "$out" --target openjedaii-indy --parallel 2
"$out/openjkdf2" -indy --headless --version
```

For Windows x64 from Linux, configure the Windows build directory instead.

```sh
out="$HOME/build/openjedaii-win64"
cmake -S "$src" -B "$out" --toolchain "$src/cmake_modules/toolchain_mingw.cmake" \
  -DPLAT_MINGW_X86_64=ON -DCMAKE_BUILD_TYPE=Release \
  -DOPENJKDF2_AGENT_HOOKS=OFF -DOPENJEDAII_INDY_SOURCE="$jones"
cmake --build "$out" --target PROTOBUF --parallel 2
cmake --build "$out" --target PROTOC --parallel 2
cmake --build "$out" --target openjedaii-indy --parallel 2
```

The target builds the ordinary player and invokes a second CMake build
under `OPENJEDAII_INDY_BUILD` (default `<build>/indy-build`). It installs
both executables, UI data and license files together in `indy/` next to
the player. On Windows it includes the MinGW POSIX thread runtime. Keep the
entire directory alongside the normal player files.
`-indy --version` and `-indy --headless --version` report the underlying
game version. No retail GOB, script, movie or music is included.

## Check a local build

The CLI test works on both platforms with Python 3.11 or newer. It reads
all worlds and the shared bank, then starts Canyonlands in a temporary
profile. It restores the same new autosave by absolute path and by filename
and checks that both return to the player camera with matching trace hashes.
Omit `--gameplay` to check only the built-in reader. Omit both `--data`
and `--gameplay` to read a synthetic triangle without game files. Add
`--test-file "$edit"` to the full test to check a rebuilt Canyonlands CND,
its live surface binding and its unchanged digest. Run from the source or
developer kit root.

```sh
python3 -B tools/openjkdf2-mcp/tests/live_indy_player.py \
  --player "$player" --data "$game" --gameplay
```

With the headless module installed, compare a stock Canyonlands quicksave
in five temporary profiles. The first steps on the ledge and saves.
The second starts from that file with `--load`. The third repeats the
step and F5, then presses F8. The test checks the saved position, sector,
health and file digest. It compares the clock and camera 24 frames after
each load. Two further runs press Down 35 frames after each restore and
compare the resulting player and camera at frame 42. Add
`--gameplay --test-file "$edit"` to repeat on a compatible Canyonlands
export. The test verifies the final `OJLV` block and tries the wrong
save in both directions. Both attempts must fail before the game reads
a world. The test removes its temporary files on exit.

```sh
python3 -B tools/openjkdf2-mcp/tests/live_indy_player.py \
  --player "$player" --data "$game" --quicksave
```

## Implementation and evidence

`src/Indy` is an independent, read-only C implementation. It understands
the v20 archive directory with 136-byte records and the v3 CND's 1,568-byte
header, sound bank, 136-byte material descriptors and shared pixel block.
It follows packed texture masks and cel/mip layout, 12-byte adjoins,
56-byte faces, 24-byte corners and 244-byte sectors. It checks references,
table bounds, counts and directed portal ownership before answering a query.
It does not deserialize the complete post-geometry world or validate scripts.
A passing inspection does not make an untrusted mod safe to execute.

The optional game is a separate executable because Indy's world, scripting,
camera, save and rendering interfaces differ from JK's. The player only
starts the designated sibling executable. The integration checks the Git
revision when available and the contents of each modified source file
(fifteen with default settings). It writes into the build directory and
retains the upstream runtime guards. For the opening autosave, it waits past the
one-millisecond startup yield before delivering the save notification to a
sleeping master COG. This prevents Canyonlands from returning to the
cinematic camera after the introduction. It leaves the retail COGs unchanged.

A sound channel attached to a moving object gets its environment flags
from the object's sector. The mixer now initializes those flags on every
update. Unused bits previously varied in the two minecart sound records
written to the Solomon's Mines quicksave.

The default build also accepts whitespace, commas or both between the
three components of a quoted COG vector. On this disc set we found 1,916
such expressions in 1,132 scripts after excluding comments and strings.
Nineteen used commas with numbers. One, in `TEM_DynaLight.cog`, used
three names. The old scanner expected three numbers separated by spaces.
When conversion failed, uninitialized components reached the game and
varied between saves on `07_tem.cnd`.

The compiler preserves the four-word instruction and existing jump and
save offsets. A numeric component keeps its float bits. A named component
refers to an integer or flex in the running COG instance, so two copies of
a script can have different values. Invalid vectors produce a diagnostic
and a zero vector. This applies to quoted vectors in code. Level arguments
still use the game's own vector reader. Six Temple lights now receive the
configured RGB values, and repeated saves on this map matched byte for
byte. This interpretation follows the shipped scripts. It has not been
compared to the original game's rendering.

On our disc set the 17 maps matched independent [Urgon](https://github.com/smlu/Urgon)
NDY exports for vertex, UV, sector, surface and adjoin counts. The native
reader counted 14,501 sectors and 163,853 surfaces. We checked entry into
each world and compared stock, [RED](https://github.com/CodaLilitari/RED)
and [Prism](https://github.com/CodaLilitari/Coda-Prism) versions of
Canyonlands at a matching gameplay frame. The runtime reported unknown hashes for
CD1.GOB and CD2.GOB. These tests do not establish campaign completion,
full save compatibility or identical behavior on other editions.

### What the levels look like

`src/Indy/indyWorld.c` turns the reader's tables into a world of this engine.
It is our own code. What the numbers in a level mean for the picture was
measured on pictures that the game module saved, from known camera positions.

| In the level | On the screen |
| --- | --- |
| Texture coordinates | Count whole pictures, not texels as in Jedi Knight. |
| Light of a face | The light of the corner, the face's extra light and the room's extra light add up, for red, green and blue, and stop at 1. A face with light mode 2 leaves out its corners. One with mode 0 is as bright as its picture. |
| Fog | Grows evenly with the depth of the view from the header's start to its end, both divided by 32. In Canyonlands it is complete at 10.9 units. The sky has none. |
| Ceiling sky (face flag `0x400`) | Jedi Knight's formula, 16 texels to a unit at the header's height. |
| Horizon sky (face flag `0x200`) | Jedi Knight's formula with 768 texels to a full turn. The header doesn't store that number. Its offsets count whole pictures. |
| Player's camera | 74 degrees across at 4:3. |
| Texels | `rgb565` is solid. In `rgba5551` the lowest bit says whether a texel is there. `rgba4444` has 16 steps from clear to solid, also for water. |

After the Canyonlands opening, away from Indy and his display, 85 % of the
pixels are within 8 of 255 in every channel and 96 % within 16. The average
difference is 3. That was with exactly 74 degrees across (`r_fov` 74 and
`r_fovIsVertical` off). The default comes out a third of a degree wider and
moves the edges by up to two pixels.

While Indy swims in Palawan Lagoon, sand and water have the same colors within
3, apart from the water's own movement. In the openings of Palawan Lagoon and
Shambhala Sanctuary, buildings, cliffs, water and sky lie in the same places.
The module's picture is up to 23 brighter there, near bright sky and snow. It
adds a depth blur and a glow that this mode doesn't have.

**Objects.** `src/Indy/indyObjects.c` reads the part of the file after the
geometry and `src/Indy/indyThings.c` hands it to the engine. Models, sprites and
lists of animations are text files as in Jedi Knight, and the engine's own
loaders read them.

| In the file | On the screen |
| --- | --- |
| Light of an object | The room's light and extra light, the object's own light, and the room's lamp. The lamp counts by how much a corner faces it, times one less the square of its distance divided by the lamp's reach. |
| Column 11 of a sprite | How solid its picture is. A few sprites say 0 and are solid. |
| Particles | Small pictures that turn to the camera, where Jedi Knight draws dots of one color. In the file the eleven counts after a list of objects name them before the hints, and their table comes after the one of the hints. |
| Turn of a template | Comes on top of how the object that makes one is turned. A ring on the water lies flat that way. |
| Type 2 of a sprite | It lies as its object does instead of turning to the camera. The object looks straight out of the picture, whose top points to the object's right. Foam lies on the water that way. |
| Sprites, particles, whatever fades, and see-through surfaces | Drawn together from back to front, by their nearest point. Foam covers the water behind it and shines through the water in front of it. |
| Animations of a walk | 167 pictures to a unit of the way, 96 when he runs and 180 when he swims. |

The Shambhala start and the Volcano start look the same as in the module, except
for its shadows and depth blur, and so does the foam below the first waterfall of
the Olmec Valley. In Babylon the module draws Indy about 30 % darker, with a sun
that is not in the level's data. This mode leaves that out.

**Indy.** `src/Indy/indyWalk.c` holds the rules that the engine doesn't have.
They were measured on the module, step by step from saved games, and
`src/Tests/indy_walk_test.c` checks them against those numbers.

| What he does | How |
| --- | --- |
| Run and walk | 0.39 and 0.13 units per second, the same in every direction. With two keys he goes two steps to the side for one ahead or back. In a new direction he goes on as fast as he was |
| Run into a wall | The wall takes the part of his speed that goes into it. Along it he gets faster all the same |
| Steep floors | Those of 36 degrees can be walked on and those of 41 can't. He stops at their foot. Where he lands on one he slides down with 0.449 units per second, and jumps off with 0.57 |
| Jump | 0.72 up, and 0.75 forward if he runs. In the module he bends his knees first and takes off half a second after the key. Here he does so at once |
| Swim | 0.14 at the surface, 0.051 below it. 0.28 under water |
| Camera | 0.2 behind and 0.065 above him, 0.165 when he swims at the surface. It closes in by three times the distance per second |
| Camera too close to him | He fades from 0.113 on and is gone at 0.0975 |

After 90 steps under water he is 0.008 units short of where the module has him.
Running, he is in the same place and in the same step of his walk. Along a wall in
Babylon he is within 0.005 of it after 30 and 40 steps.

**Sounds.** They stand in the level's file behind the header, packed in blocks of
up to 2,048 samples: one byte each, moved up by one of the block's two numbers of
bits in turns, or the byte `0x80` and then the sample itself.
`src/Indy/indySounds.c` unpacks the 4,177 sounds of the retail levels and the 175
that they share to their last byte. The engine asks for one when it is played for the first time.

**Scripts.** They are COGs, and the engine's own compiler and interpreter run
them. `src/Indy/indyScripts.c` loads one for every placed COG and for every
template that names one, and gives each its values from the level's list. In
Canyonlands it links the same 91 objects, 40 surfaces and 17 rooms to them as the
module. `src/Indy/indyVerbs.c` adds 85 commands and takes the place of 23 that mean
something else in Jedi Knight or take other values. For weapons, the whip and the
inventory they do nothing yet. A level's scripts run only if the engine knows
every command in them and in the shared world's, because they count on each other.
Otherwise the log says which ones are missing.

| In a script | What it does here |
| --- | --- |
| Camera 0, 1 and 2 | Looks along with an object, stays behind Indy, or looks from one object to another one. Each has a field of view of its own |
| Field of view | At 4:3 it is `2 * atan(0.75 * tan(fov / 2))` across. 90 stands for the player's camera |
| A last value of 1 | The script waits for the end: of an animation, a voice, a way or a fade |
| `Sleep` | Ends with a step of the engine, and in the module with a drawn frame. So the opening takes 24.5 seconds here and 25 there |
| `callback` | Tells a script that an animation has reached a mark from 16 on. The marks below that are Jedi Knight's |

A scene that is skipped runs to its end in steps of 34 ms, without pictures and
sounds, so everybody is where the script leaves him. `src/Indy/indyScene.c` has the
cameras, voices and everything that a script waits for, `indyMotion.c` what fades,
glides or turns, and `indyMeshes.c` hats, holsters and faces.

**People and animals.** Their `.ai` files are Jedi Knight's, and say in remarks
what every number is for. Where that differs, `src/Indy/indyMinds.c` has the
instinct: following, retreating and talking. A vulture is never still. It goes
where it looks and turns on its way. That it glides on in circles between two
goals is our own idea and not measured on the game. Poses come from the `.pup`
files with the numbers that the scripts use (`src/Indy/indyPoses.c`).

The engine clips a face in arrays that had room for 32 corners. Five of the
17 retail levels have faces with more than that, up to 42, so there is room
for 64 now. Jedi Knight's faces have up to 24. A model may have up to 1,024
corners, texture corners and faces in one part, for Infernal Machine only. The
largest have 524, 705 and 843, and Jedi Knight's loader stops at 512, 768 and 512.

### What this engine still has to learn

- **The other levels' scripts.** They need between 10 (Jeep Trek) and 45
  commands (Nub's Tomb) that aren't there, 85 different ones in all. The log
  names them. Many are for the paths of enemies, for turning an object's head and
  for vectors, and eight have the name of one that Mysteries of the Sith has. Of
  Jedi Knight's commands, nobody has checked yet whether those that Canyonlands
  doesn't use mean the same here.
- **Until then** `ojIndyThings_IsBoard`, `ojIndyPlayer_LetGo` and
  `ojIndyGame_FollowOpening` do what a script would have done in those levels.
  They hide the boards of the scenes, free Indy at the start of Nub's Tomb and
  take him into the pyramid of Teotihuacan. They can go when the scripts run.
- **Indy.** Climbing, crawling, hanging on ledges, the whip, his weapons, the
  mine cart and floating in the Aetherium. His lists have the animations for all
  of it, and `ojIndyPoses_Play` finds them by what he holds and whether he swims.
  [What is known about climbing and the whip](INDY_CLIMBING.md).
  He can't be hurt yet: floors that kill him and bites have no effect.
- **From one level to the next.** `ojIndyGame_EndLevel` ends the program.
- **Enemies.** Eight instincts have no counterpart here: `AlternateFire`,
  `FearGunshot`, `Hop`, `HoverDrift`, `HumanCombatMove`, `RandomMove`,
  `SnakeFollow` and `WallCrawl`. The numbers of `Flee` stand for other things
  than in Jedi Knight.
- **Explosions** have no sprites of their own yet, and an object that a script lets
  shine doesn't light its surroundings.

### Placed COGs at world opening

We compared RED's NDY bindings to the native module's opening logs on Windows and
Linux for all 17 missions. The [offline comparison](OPENJKDF2_MCP.md#compare-a-whole-level-with-red)
matched all 1,710 placed COGs and 13,905 indexed references, including 637 nulls. The
module added 547 other slots at runtime. Across the placed scripts, 10,111 links
registered and 10,110 qualified as event candidates. One registered Thing link had
a mask of zero.

In 13 missions, 65 placements needed [read-only interpretation by position](https://github.com/CodaLilitari/RED/blob/red/main/docs/indy.md#read-an-indy-placement-by-position).
Of their 1,173 public arguments, 1,095 reference Things (782), surfaces (145), sectors
(93) or COGs (75). The other 78 occupy slots too. Ten placements repeat at least
one public name. All 18 second occurrences in this set resolved to index `0` and
registered. Preserve both occurrences. A null index (`-1`) on the first occurrence
does not make the second null.

The comparison measures parameter order and initial links. To check message
delivery separately, we [watched one slot per run](#watch-a-placed-cog) on the
installed missions for three 33 ms steps with no inputs. For each of the 65 slots,
two Linux runs and one Windows run agreed on the state trace, link table and handler
sequence. In each pass, 56 slots ran a handler. There were 55 `startup` entries and
eight more entries in the following slots.

| Level and COG slot | Handler entries after the level loaded |
| --- | --- |
| `07_tem.cnd` · 80 | `TEM_IntroCut.cog` entered `user0` at 35 ms after `startup`. |
| `12_sol.cnd` · 110 | `SOL_Hints.cog` has no `startup` declaration. Two `boarded` entries at 69 ms had senders 1051 and 799, matching `minePlayer` at parameter 1 and `mineCar` at parameter 0. |
| `17_pru.cnd` · 108 | `PRU_jagAttack.cog` entered `sighted` for Things 530 and 524 at 1 ms, then 531, 533 and 532 at 35 ms. They match waypoint parameters 10, 9, 14, 17 and 16 in that order. |

The remaining nine placements listen only for `touched` and `damaged`. They
need player input. The opening trace alone identifies the sender and source
of each message but cannot establish what a handler changed.

### Cut the nine vine and web barriers

With the headless game module and installed data, run the
[barrier test](../tools/openjkdf2-mcp/tests/live_indy_barriers.py) from the
repository root. Add `--case 06_vol-22` to test just the Volcano block.
Use the launcher and data paths from
[Inspect a level without starting the game](#inspect-a-level-without-starting-the-game).

```sh
python3 -B tools/openjkdf2-mcp/tests/live_indy_barriers.py \
  --player "$player" --data "$game"
```

Each case starts with two runs in separate temporary profiles at a 33 ms step.
Developer commands supply equipment and position Indy on the approach side.
Volcano also enables invulnerability in both runs because guards can kill
him during the two block pulls. Developer mode ends before the approach.
Movement triggers `touched` on the first surface. Only the second run
presses attack to swing the machete. Both press F5 before attempting to
cross, then follow the same route. The test checks Volcano's block position
as well as the player's sector. In Olmec Valley slot 13 the approach
includes a running jump to reach the sloping barrier.

A load can restore the right texture and still change the puzzle. The test
therefore checks each face independently, then repeats the remaining inputs
in two ways. A fresh process loads the original F5 file. A second playthrough
makes a byte-identical save, waits 24 frames, presses F8 and continues. The
fresh Volcano process also restores the test's invulnerability setting.
Both continuations must reach the expected sector alive and agree on every
reported state line except the launcher's frame number. The test compares
the game clock and all reported things. It keeps the uninterrupted run
separate because unrelated actors can move differently after a load.

| Level | COG slot | Surface and back | No swing → swing, final sector |
| --- | ---: | --- | --- |
| `05_lag` | 30 | 4890 ↔ 4905 | 467 → 468 |
| `05_lag` | 32 | 5179 ↔ 5200 | 495 → 497 |
| `06_vol` | 22 | 5508 ↔ 5358 | 539 → 526 |
| `09_olv` | 7 | 2233 ↔ 2241 | 240 → 241 |
| `09_olv` | 8 | 5573 ↔ 5469 | 592 → 588 |
| `09_olv` | 9 | 10097 ↔ 6340 | 1007 → 659 |
| `09_olv` | 10 | 6370 ↔ 6397 | 660 → 662 |
| `09_olv` | 13 | 8361 ↔ 6283 | 855 → 653 |
| `09_olv` | 42 | 991 ↔ 5020 | 102 → 548 |

On the tested disc set all nine runs with a swing delivered `damaged` and
crossed. Every control stayed on the approach side. Reloading each save
twice, once per face, gave cel `-1` (default) on both intact faces and cel
`1` on both cut faces. Each run logged one lip-sync request for the contact
line. That checks the request only. Headless playback cannot verify the
audible result.

The JSON records messages, sector outcomes, both restored cels and SHA-256
digests. The `continuation` object separates `direct` and `inGame`.
`traceSha256` covers the original state file, while `worldSha256` replaces
only the launcher frame number line before hashing. The game clock stays
in the comparison. This checks the reported world state, which omits
some internal animation and AI fields.

On Windows x64 and Linux x86-64 the nine placements passed both ways
after loading. That gives 36 continuations per platform. The 18 direct
loads and 18 F8 runs agreed in pairs on each platform. Each uninterrupted
run kept its earlier message sequence, final state trace and saved cels.
Windows and Linux also agreed on both continuations of every route.
Sixteen of the 18 saves matched byte for byte. Each Volcano file differed
by four bytes in three guards' head yaw. The new records matched. Both
platforms continued both of the other system's Volcano saves with the
same results as local saves. Use local game and save paths.

These are targeted interactions in OpenJedaii. The reverse approach, the
original retail executable and a continuous campaign remain untested here.

The machete COG starts its own swing, then passes `-1` to `FireProjectile`
to skip a second puppet mode. The
[integration](../tools/indy/Integrate.cmake) checks that sentinel explicitly
in `sithWeapon.c` because an unsigned enum can otherwise turn it into a
large positive mode. The test also fails if the player logs `submode -1`.

### Why the Volcano block could stick after loading

The stock vine had already opened. After a reload a guard stepped into
the pull path. Two independent timing changes affected the guards.

- A COG changes the shared firing animation from 30 to 50 fps. A save
  already carried the speed of the current track. A fresh process used
  30 fps for the next shot. Restoring the shared rate allowed the first pull.
- The base loader rebuilt the free thing indices in numerical order and
  omitted three sparks and two leaves. A later projectile received a
  different index. The game emits a weapon sound when the low three bits
  of the frame plus the projectile index are zero. That changed when the
  guards heard it and which random choices followed. Restoring allocation
  order and effect lifetimes allowed the second pull and the crossing.

The loader accepts an index order only if it is a permutation of the live
free slots. It recreates no effects. The omitted slots remain available
under pressure and otherwise return to the top of the stack on the
original expiry schedule. The adapter tracks up to 512 such slots for up
to 60 seconds each. It can store up to 256 changed keyframes, checking
each name, index and original rate before applying the set. An empty rate
set restores defaults on a same-level load. If a set exceeds these limits,
the game omits that optional record. Older saves without the records
cannot recover the missing timing. Keep the originals.

In the Linux test, pressing F5 again six frames after loading carried the
remaining lifetimes into another save. Both routes still matched their
single-load results. The earlier player (`bf05dde`) could open the new
files, and this player could open the earlier files. In either mixed
case the old block obstruction returned. To repeat the corrected route,
use the updated module to start the level, cut the vines and save before
moving the block.

### Opening diagnostics on the tested disc set

For a three-frame start on every map, seven COG warnings came from three
scripts. Use them as a comparison point for an edit. Keep the warnings in
the log, since different releases or a changed COG can behave differently.

| World | Script | What to inspect |
| --- | --- | --- |
| `03_shs.cnd` | `shs_TreasureGate.cog` | One AI-mode warning. The startup loop runs three times for two linked guards (things 452 and 453). The third access reaches the following integer, initially zero, and resolves to the player. |
| `08_teo.cnd` | `TEO_Volod_Scene.cog` | Two actor arguments, `spetzreal4` and `spetzreal7`, are -1. Each causes a thing lookup and a flag warning. |
| `17_pru.cnd` | `gen_Conveyor.cog` | The last two slots both specify surface 2561. It exists but has material -1. SlideWall needs a material to scroll. |

We ran each of the 17 openings twice for 1,800 frames at a 33 ms step.
One run had no input. The other held Up on frames 1,765–1,784. All 34
runs reached camera 1 with the player visible, enabled and in control.
Every mission ended with a different player position after Up. Four
missions also ended in a different player sector. The camera and player
occupied different sectors in eight runs. Each pass produced the same
16 script warnings across five maps.

- `05_lag.cnd` added one `lag_intro.cog` warning. `AIWaitForStop` found
  that the actor had already stopped.
- `11_pyr.cnd` added eight `jeep_cutscene_pyr.cog` warnings. The script
  used an invalid thing (496) for gas-can mesh and user-data operations.
  The game printed two messages on the same line.

We compared [three ways to reach the same moment](OPENJKDF2_MCP.md#verify-an-indy-quicksave)
on Linux. Two runs pressed F5 at frame 1,800. One pressed F8 at 1,860.
The uninterrupted run stopped 60 frames earlier. A third process opened
the first save directly. At both 40 and 312 frames after loading, all
17 missions matched on clock, player position, sector, health, visibility,
control flags, camera index, camera sector, eye and look direction. Each
pair of independent F5 files matched byte for byte.

We repeated the 40-frame test on Windows. All 17 saves matched the Linux
files byte for byte, totaling 5,694,735 bytes on each system. We loaded
each Windows file on Linux and each Linux file on Windows, starting a new
process per load. The same player and camera fields matched in all 34
transfers.

In Solomon's Mines the player was still on the moving cart. In Meroë the
unguarded player had died at the later sample.

An instrumented Linux build also tested six Meroë save points, using F5
at 1,799, 1,800, 1,801, 1,804, 1,831 or 1,832 and F8 60 frames later.
Across 2,021 paired samples at the same game time, player health, position,
velocity and gameplay random state matched. The third hit landed at
63,173 ms. A [repeatable check](OPENJKDF2_MCP.md#verify-an-indy-quicksave)
at 1,832 covers a pending sound, an attack and a shot already in flight.
These checks cover sampled state. They cannot establish deterministic
world state or progression between missions.

Use `indy_inspect` to check a face before changing its material. In a live
run, compare the player's `thingDisabled`, `controlsDisabled` and camera
after a cutscene. An invisible or disabled player during a cutscene can
be intentional. A three-frame check cannot tell you whether control returns.

### Source and licenses

- [Jones3DEX v0.10.0](https://github.com/seelenkuchen/Jones3DEX/tree/989d5546cf05f5151c3e00855424035fc039ca18)
  builds on [OpenJones3D](https://github.com/smlu/OpenJones3D).
  The game and the integration in `tools/indy` use the
  [GNU AGPL v3](https://github.com/seelenkuchen/Jones3DEX/blob/989d5546cf05f5151c3e00855424035fc039ca18/LICENSE).
  [Babylon](https://github.com/seelenkuchen/Jones3DEX/blob/989d5546cf05f5151c3e00855424035fc039ca18/Babylon/LICENSE)
  has its own MPL 2.0 license. Preserve all notices and provide the
  corresponding sources and build scripts when distributing this module.
- The [OpenJedaii player](../LICENSE.md) builds and inspects levels without
  linking the Jones game. RED, Prism and Urgon served as independent format
  and readback references. They are optional for play.
