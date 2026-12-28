# Indiana Jones and the Infernal Machine

The Windows x64 and Linux x86-64 players on main understand `-indy` as
their first argument. **Inspection is built in.** For a playable window or
headless simulation, [build the game module](#build-the-game-module) once.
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

## Play and test

```sh
"$player" -indy --data "$game" --level 00_cyn.cnd
"$player" -indy --data "$game" --level 01_bab.cnd
"$player" -indy --data "$game" --load "/absolute/path/to/save.nds"
```

A direct start skips the introductory movie and runs the selected level's
own scripted opening. Choosing a later level directly does not reconstruct
inventory or prior story progress. Use `--load` by itself to restore a save.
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
- `--oj-shot N` saves `frame-N.bmp` once and refuses an existing path.
  The one-based counter covers gameplay presents, including scripted
  openings. Loading screen and menu presents are excluded. Use one headless
  run without `--runs` or `--fixed-tick` for these probes.
- [MCP and CLI examples](OPENJKDF2_MCP.md#indiana-jones-and-the-infernal-machine)
  add scripted key presses, session isolation, verified PNGs, validation of
  an operator-approved CND by SHA-256 and a campaign check. An ordinary MCP
  call never accepts an arbitrary level path or command line.

### Quicksave and resume

After the opening returns control, press F5 to save and F8 to load.
For an agent, [verify the quicksave](OPENJKDF2_MCP.md#verify-an-indy-quicksave)
in a fresh session. The raw headless input file uses engine key numbers
63 and 66 for these two keys. MCP and its CLI accept the names `F5` and `F8`.

We checked both directions between the Windows x64 and Linux x86-64
modules on the same data. Each could restore the other's Canyonlands
level-start save and a quicksave made after a short step. The quicksaves
were byte-identical (130,504 bytes), and both players restored the same
position, sector and health. These checks cover this opening and these
module builds. Other missions, retail executables and arbitrary mod saves
need separate checks. Keep the original file when testing a restore.

### What the game preserves across a load

The optional game sets the saved clock before replaying task records.
Otherwise the engine adds each relative delay to the new level's startup
time. In our Palawan Lagoon test this made six timers due immediately.
After the fix the first two had 129 ms left and the other four had 333 ms.
Existing saves benefit from this change.

With the default quality-of-life build, new saves can also carry two
records in Jones3D EX's version 1 `J3EX` trailer. The original version 13
header and game blocks are unchanged.

| Tag | Stored state | Why it matters |
| --- | --- | --- |
| `OJAF` | Actor index and signature, delayed fire flags, weapon, aim and range | An attack animation can reach its hit marker before the AI makes another decision. |
| `OJMC` | Local player's index and signature, current minecart drag | Restoring velocity alone changes acceleration on the next slope. |

The loader reads the entire trailer before applying these records. It
checks each object's identity and rebuilds the world's free object list
before creating cart lights. An old save without these records uses the
game's existing defaults. The previous OpenJedaii module also loaded our
new Meroë (`11_pyr`) and minecart (`12_sol`) saves, skipping the new records.
This compatibility check does not cover the retail executable.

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
from its internal name. You can name the export freely. Use `--file` on
its own in place of `--level` or `--load`. Only that mission's CND is
redirected. Other resources keep their ordinary search order. The game
reads the edit in place and writes preferences and saves to
`OpenJedaii/IndyTest` by default. Select a new `--user-dir` for each test
to avoid mixing saves between edits.

Add `--headless` and the frame options from the previous example for a
repeatable check. For Canyonlands, look for
`OpenJedaii file read level=00_cyn.cnd` from the game's resource reader.
The launcher's preflight cannot produce that line. Confirm the name and
size from `--oj-probe 626` as well. If the selected file cannot be opened,
the game refuses to substitute the archive version.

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
the player. On Windows it includes the MinGW POSIX thread runtime. Keep the entire directory alongside the normal player files.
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

With the headless module installed, test a stock F5 save in two separate
processes on either platform. The test steps on the ledge, saves, then
starts a new player with `--load` in another temporary profile. It compares
the restored position, sector and health and verifies that the original
file stayed unchanged. The temporary save is removed when the test exits.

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
revision when available and the contents of all six modified source
files. It generates the changes in the build directory and retains the
upstream runtime guards. For the opening autosave, it waits past the
one-millisecond startup yield before delivering the save notification to a
sleeping master COG. This prevents Canyonlands from returning to the
cinematic camera after the introduction. It leaves the retail COGs unchanged.

On our disc set the 17 maps matched independent [Urgon](https://github.com/smlu/Urgon)
NDY exports for vertex, UV, sector, surface and adjoin counts. The native
reader counted 14,501 sectors and 163,853 surfaces. We checked entry into
each world and compared stock, [RED](https://github.com/CodaLilitari/RED)
and [Prism](https://github.com/CodaLilitari/Coda-Prism) versions of
Canyonlands at a matching gameplay frame. The runtime reported unknown hashes for
CD1.GOB and CD2.GOB. These tests do not establish campaign completion,
full save compatibility or identical behavior on other editions.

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

A separate Linux [save comparison](OPENJKDF2_MCP.md#verify-an-indy-quicksave)
started each mission twice, with F5 at frame 1,800 in both runs. One run
used F8 at 1,860 and finished at 1,900. The uninterrupted run stopped at
1,840. All 17 pairs matched on game clock, player position, sector, health,
visibility and control flags. In Meroë the hit at the next attack marker
now lands. In Solomon's Mines the cart follows the same path down the track.
The save files themselves can differ between runs. These samples do not
prove deterministic world state or progression between missions.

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
