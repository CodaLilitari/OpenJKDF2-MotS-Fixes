# Linux agent workspace

For **Indiana Jones**, use [the Indy profile](INDY.md) and
[Indy MCP tools](OPENJKDF2_MCP.md#indiana-jones-and-the-infernal-machine).
That profile has its own game loop, script input, clock and frame counters.
The live controller below covers JK, MotS and DroidWorks.

This branch adds an **opt-in local controller for live single-player sessions**.
It supports ordinary keys and mouse movement, menu input, read-only game state,
current-view screenshots, and orderly shutdown. A Python tool stages disposable
sessions and can run them on a private Xvfb display with software OpenGL.

The game continues to use its normal clock, physics, collisions, COGs, input
bindings and save/load code. No command teleports a player, changes health,
sets velocity, advances the simulation by a synthetic timestep, or runs console
code. Input commands enter the normal input handling path. This is a test and
play interface; it does not establish deterministic replay or retail parity.

## Build

Use the fork's usual native Linux prerequisites and pinned submodules. Add the
feature flag to a separate build directory:

```sh
git submodule update --init --recursive
cmake -S . -B build_agent_linux \
  -DPLAT_LINUX_64=ON -DCMAKE_BUILD_TYPE=Release \
  -DOPENJKDF2_AGENT_HOOKS=ON
cmake --build build_agent_linux --target PROTOBUF --parallel 4
cmake --build build_agent_linux --target openjkdf2 --parallel 4
python3 -B scripts/agent_workspace.py doctor \
  --binary build_agent_linux/openjkdf2
```

The `PROTOBUF` preparation follows the existing native build workflow when
GameNetworkingSockets is built from the bundled sources. If CMake found an
installed GameNetworkingSockets package and did not create that target, build
`openjkdf2` directly. The source directory still uses the legacy `SDL2` name;
this fork's native build uses its pinned SDL3/SDL3_mixer dependencies.

`OPENJKDF2_AGENT_HOOKS` defaults **OFF**. Enabling it requires the native Linux
SDL/OpenGL backend. Even an enabled binary activates the adapter only with
`-agent`, a private command directory and an isolated working-directory marker.
`-agent` on a build without the feature fails explicitly.

The Python tool needs Python 3.11 or newer and only standard-library modules.
For a display-less workspace, install Xvfb and Mesa's software GL driver using
the operating system's package manager. The tool does not install dependencies
or download game data.

## DroidWorks

Build the Linux engine with agent hooks. Use a new session path outside
your game and a flat directory containing your own `dwCD.GOB`, `dwHD.GOB`,
`dwMin.GOB` and `dwStream.GOB` files. This example stages the four archives,
creates a fresh test droid, drives it on Incline and checks displacement.

```sh
python3 -B scripts/agent_scenario.py \
  --scenario examples/agent/droidworks-smoke.json \
  --binary /absolute/build/openjkdf2 --data-root /absolute/droidworks \
  --session /absolute/sessions/incline-01 --backend sdl-offscreen \
  --software --width 640 --height 480 --seconds 30
```

Missions draw in software. Set `OPENJKDF2_RENDERER=opengl` in the environment
of the command to test one in [OpenGL](MODERN_GRAPHICS.md#droidworks).

For manual control, use `prepare --game droidworks`, then `run` with
`--map Incline.jkl`. Omit `--episode` and `--episode-file`. The resulting
engine arguments are `-agent -droidworks -map Incline.jkl -windowGUI`.
Use a mission name from the game's own list. The controller checks that the
active player and world match the request. `--startup` can stage a trusted
loose JKL, MAT or CMP at preparation time. See the [MCP check](OPENJKDF2_MCP.md#droidworks)
for override names and a gravity comparison. You can also start the player
build with `-droidworks` in a directory containing the four archives.
Keep any game data, captures and edited levels private.

## Prepare a session

Supply a local installed game tree containing `resource/` and `episode/`:

```sh
python3 -B scripts/agent_workspace.py prepare \
  --data-root /path/to/your/JK \
  --session /tmp/openjk-session-001
```

The destination must be new and outside the source installation. Asset trees
are copied, so writes inside the session cannot change the originals. Existing
profiles and settings are not imported. The manifest records each copied
file's size and SHA-256. The normal engine install marker is created locally
when absent; an existing marker must match the selected game.

Use `--game mots` for MotS data. The tool validates that the expected resource
and main episode containers exist; it does not certify their contents. Asset
symlinks are rejected, so use a real asset directory rather than a previously
symlinked test stage.

For a startup mod and additional level container:

```sh
python3 -B scripts/agent_workspace.py prepare \
  --data-root /path/to/your/JK \
  --startup /path/to/mod-directory \
  --episode-file /path/to/custom-episode.gob \
  --session /tmp/openjk-mod-001
```

The startup mod is copied into the session's `startup/` and launched through
the existing `-path startup` behavior. Additional episodes are copied into
`episode/`. Conflicting destinations are rejected rather than overwritten.

## Launch and control

Launch a bounded session in one terminal:

```sh
python3 -B scripts/agent_workspace.py run \
  --binary build_agent_linux/openjkdf2 \
  --session /tmp/openjk-session-001 \
  --episode jk1 --map 01narshadda.jkl \
  --xvfb --software --seconds 180
```

The launcher prints a JSON `ready` event once the command endpoint answers.
This acknowledges the controller, not necessarily completion of a level load;
query `state` and check `levelActive` and `player` before gameplay assertions.
The stock first level initially shows its objective screen. Capture the view
and press Enter to dismiss that screen through the ordinary menu, then wait
for `levelActive: true` and a non-null player.
If no `DISPLAY` exists, the launcher creates its own Xvfb display automatically.
Use `--backend sdl-offscreen` to render directly through SDL3's `offscreen` EGL
driver without spawning Xvfb (`OPENJKDF2_AGENT_BACKEND=sdl-offscreen`,
`OPENJKDF2_AGENT_WIDTH`/`OPENJKDF2_AGENT_HEIGHT` set from `--width`/`--height`,
and `DISPLAY`/`WAYLAND_DISPLAY` cleared from the child environment). Valid
`--backend` / `OPENJKDF2_AGENT_BACKEND` values on Linux are `native`, `xvfb`,
and `sdl-offscreen`; `ping` reports the active `"backend"`, and `state` includes
an observed `"graphics"` object (`schemaVersion`, `requestedBackend`,
`sdlVideoDriver`, `sdlVersion`, `glVendor`, `glRenderer`, `glVersion`, or `null`
when unavailable).
`--software` requests Mesa software rendering (and selects `llvmpipe` with
shader cache disabled under `sdl-offscreen`). Audio defaults to dummy/null
backends; use `--audio` when an actual audio device is wanted. Omitting
`--xvfb` and `--backend` uses an existing display when available, allowing a
person to watch and play.

Pass `--cog-prefixes` (sets `OPENJKDF2_AGENT_COG_PREFIXES`) to choose which
level COG scripts appear in `state.cogs`, or `--puppet-trace` (sets
`OPENJKDF2_PUPPET_TRACE=1`) to also write per-update `PUPTRACE` lines to
`engine.stdout.log`.

In another terminal, or another tool call:

```sh
python3 -B scripts/agent_workspace.py command --session /tmp/openjk-session-001 state
python3 -B scripts/agent_workspace.py tap --session /tmp/openjk-session-001 Enter
python3 -B scripts/agent_workspace.py tap --session /tmp/openjk-session-001 --seconds 0.4 Up
python3 -B scripts/agent_workspace.py command --session /tmp/openjk-session-001 mouse 35 -10
python3 -B scripts/agent_workspace.py command --session /tmp/openjk-session-001 capture
python3 -B scripts/agent_workspace.py tap --session /tmp/openjk-session-001 Escape
python3 -B scripts/agent_workspace.py command --session /tmp/openjk-session-001 release
python3 -B scripts/agent_workspace.py command --session /tmp/openjk-session-001 quit
```

Named keys include letters, Digit0–Digit9, arrows, Escape, Enter, Tab, Space,
PageUp/PageDown, modifiers and F1–F12. The `key` wire command uses numeric SDL
scancodes, not Windows virtual-key codes or JK DirectInput codes. Bare numbers
passed to `tap` are also scancodes; use `Digit4` for the number-row 4 key. The engine's
normal profile bindings determine what those keys do. F9 is the stock JK
quicksave binding; ordinary menu navigation performs load operations.

`mouse DX DY` supplies relative motion and moves a virtual pointer for menus.
`state` supplies pointer coordinates plus window and drawable dimensions to
relate menu clicks to screenshots. `button N DOWN` uses SDL button numbers:
1 left, 2 middle, 3 right, 4 and 5 side buttons. `text YOUR TEXT` types up to
127 printable ASCII characters into the ordinary text-input path.

Held keys/buttons automatically release after **2000 ms without another input
command**. State queries and screenshots do not refresh that lease. Use `tap`
for short presses, periodic input commands for an intentional longer hold, and
`release` to clear all injected input. Real physical input is still available.

## Read state and inspect the real view

`state` returns the current GUI/menu/level flags, monotonic and game time,
held inputs, window sizes, and a player snapshot when the current world is
valid. The snapshot includes position, velocity, health, sector, thing ID,
head orientation (`headPYR`, the look pitch), the body's orientation
(`orientationPYR`: pitch, yaw and roll in degrees as a JKL Thing writes them,
so yaw 0 looks along +y and a positive yaw turns left), the selected weapon bin
(`weapon`) and the amount in every registered inventory bin (`inventory`, an
object keyed by bin number as in `misc/items.dat`: in Jedi Knight `"7"` is the
rail detonator, `"15"` rail charges, `"60"` shields). `weapon` and `inventory`
are `null` when the player has no player record. During loads or states without
a valid player, `player` is `null`. Test the availability flags rather than
assuming every query is in play.

In a loaded single-player level, `paths` lists up to 32 active PATH movers in
thing-slot order. Each entry includes `idx`, `signature`, `position`, the forward
vector `lvec`, `trackFlags`, `curframe`, and `progress`. The `cogs` array lists up
to 32 level COG instances whose script basename matches the configured prefix
filter, including scripts in subdirectories, in instance order. When
`OPENJKDF2_AGENT_COG_PREFIXES` is unset or empty, the default filter matches
`gb_` (preserving existing RED workspace behavior). Otherwise it accepts 1..16
comma-separated ASCII tokens (each 1..32 characters of `[A-Za-z0-9_.-]`, or `*`
to match all level COGs), matched case-insensitively against the script
basename after the last `/` or `\`; malformed values fail `-agent` startup.
Each entry gives its `index`, `script`, and up to 64 named int/flex `symbols`.
Names longer than 63 bytes are omitted and non-finite numbers are JSON null.
Both arrays are empty outside a loaded single-player level.

When `player` is non-null, `player.puppetTracks` lists every active puppet
animation track (`track->status != 0`, up to `RDPUPPET_MAX_TRACKS`) in slot
order (or `[]` when `renderData.puppet` is `NULL` or in multiplayer). Each
entry includes `slot`, `key` (keyframe name, `"kf<id>"`, or `null`), `keyId`
(unsigned ID or `null`), `status`, `weight` (`playSpeed`, or `null` if
non-finite), `frame` (`field_120`, or `null` if non-finite), `lowPriority`, and
`highPriority`.

Every field is read from the running game; nothing in the reply changes it.
`orientationPYR` lets a script turn to a bearing without walking to measure
one, which also works in water and against a wall. The inventory makes a pickup
assertable: compare a bin before and after walking over an item.

The player snapshot also carries the light of the sector it stands in
(`sectorLight`: `ambient`, `extraLight` and `tint`). A Thing's model is lit by
its sector's ambient light, so a level whose rooms bake to different ambients
lights the same model differently from room to room; this shows the value the
game is using.

`render` reports what the renderer drew in the last presented world frame:
`visibleSectors` and `alphaAdjoins` (translucent portal faces), their peaks
since the level last loaded (a reload or a restored save starts them over), how
many frames went over the retail limits
(`framesOverRetailSectors`, `framesOverRetailAlpha`) and how many reached this
build's own caps (`framesAtEngineLimit`), with both sets of limits. Retail
JK 1.01 draws at most 128 sectors and 32 translucent portal faces a frame and
leaves the rest of the frame black; this engine's caps can be far higher, so a
level can look complete here and black in retail. Assert
`"render.framesOverRetailSectors": 0` after walking a route to check it in the
same run. Frames are counted only while a world is active and no menu is open;
`render` is `null` before the first such frame.

`capture` writes `agent/frame-ID.ppm` only after a rendered frame is read and
the file is complete. Its response names the relative file, dimensions, frame
counter and monotonic timestamp. Files are new and never silently overwritten.
The image is a standard top-down RGB PPM and may be opened directly or converted
with a local image utility. The pixels represent the displayed game/menu view;
the hook does not replace the camera, move the player or hide the HUD.
During a menu transition or level load, a completed frame can still be a blank
or intermediate view. Wait for the intended state and inspect a later capture
before making assertions about the destination screen.

The existing `-capture`/`sed-engine-capture-v1` posed inspection workflow is
separate and unchanged. It cannot be combined with `-agent`.

## Scripted tests

For a reusable JSON recipe with assertions, named checkpoints, failure evidence,
and an HTML/PNG report, see [MOD_SCENARIOS.md](MOD_SCENARIOS.md). The included
stock JK recipe exercises the first level through ordinary controls. Adapt its
launch target and assertions for a candidate mod.

The same client is importable without packaging or an additional dependency:

```python
import sys
sys.path.insert(0, "scripts")
from agent_workspace import Client

client = Client("/tmp/openjk-session-001", timeout=10)
before = client.request("state")["result"]
assert before["levelActive"] and before["player"] is not None
client.tap("Up", seconds=0.4)
after = client.request("state")["result"]
image = client.request("capture")["result"]
client.request("release")
print(before["player"]["position"], after["player"]["position"], image)
```

Movement is affected by real walls, enemies, physics and bindings; a successful
input receipt is not proof that a desired gameplay outcome happened. Write
scenario assertions against the resulting state and pixels. Wall-clock waits
are ordinary real-time play, not frame-exact simulation stepping.

## Receipts and failure behavior

The private `agent/` directory contains `command.txt`, `response.json`, command
sequence metadata, and `commands.jsonl`. Commands are serialized using a local
file lock; requests carry increasing IDs, and the client accepts only a reply
matching the current ID and command. A timeout preserves an unconsumed request
instead of replacing it. Engine rejection is a nonzero CLI result. Each request
and receipt is retained in the command log.
An engine-side lock also prevents two running engines from consuming the same
session's mailbox.

The session also contains `session.json`, `run.json`, `engine.stdout.log`,
`engine.stderr.log`, `debug.log` when produced by the engine, and `xvfb.log` when
the launcher owns a display. Profiles, save files and XDG paths stay local to
the session. Run receipts record the executable hash, exact launch arguments,
completion reason and exit status. A session is launched only once; prepare a
new one for another independent run.

At the run limit the launcher requests release and quit, then terminates only
its own process group if the engine does not finish. Display cleanup runs on
success, error and interruption. No TCP control listener is created.

The single-player launcher rejects dedicated, multiplayer, legacy headless,
posed-capture and render-probe flags. It refuses command control if the game
later enters multiplayer. Use SDL offscreen or private Xvfb to run without a
visible window. [Paired JK and MotS sessions](OPENJKDF2_MCP.md#local-co-op-and-multiplayer-pairs)
use a separate explicit network mode.

## Tests and scope

```sh
python3 -B src/Tests/test_agent_workspace.py
python3 -B src/Tests/run_agent_tests.py
python3 -B src/Tests/run_host_regressions.py run --output /tmp/openjk-host-new
```

The host tests use synthetic fixtures and require no licensed data. Runtime
acceptance needs the user's game installation. See
[AGENT_WORKSPACE_VALIDATION.md](AGENT_WORKSPACE_VALIDATION.md) for the exact
checks actually run on this branch and their limits.
