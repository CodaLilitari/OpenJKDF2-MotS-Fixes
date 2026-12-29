# OpenJedaii Local MCP Server (`openjkdf2-mcp`)

`tools/openjkdf2-mcp/server.py` is a **Python 3.11+ standard-library-only** (zero external `pip` dependencies) local stdio [Model Context Protocol (MCP)](https://modelcontextprotocol.io/) server for `OpenJedaii`.

Version 1.10.0 exposes 18 tools. For [DroidWorks](#droidworks), use the native mission runner. For [Indy](#indiana-jones-and-the-infernal-machine), use the OpenJedaii player and optional headless game module. For a local two-player test, start with [Local co-op and multiplayer pairs](#local-co-op-and-multiplayer-pairs).

- **`-capture` (`sed-engine-capture-v1` + `sdl-offscreen` EGL)**: posed multi-shot camera inspection in JK1 and MotS (single-player and `-mp` character model checks).
- **`-renderprobe`**: post-composite backbuffer PNG captures with bloom/SSAO toggles, `.png.txt` metadata sidecars, and `RENDERPROBE_JKGM_UPLOAD` JSON receipts.
- **`-agent` (`openjkdf2-agent-v1`)**: supervised live single-player gameplay sessions with ordinary keyboard/mouse/text/RP input, read-only telemetry (`player.puppetTracks`, `cogs`, `paths`, `render`, `roleplay`, `graphics`), live frame capture, and orderly shutdown.
- **Paired `-agent` sessions** let you inspect and control both players through local GNS or explicitly test campaign co-op on the public JK Zone relay.
- **`OPENJKDF2_PUPPET_TRACE=1`**: structured `PUPTRACE` track blend parsing alongside diagnostic log scanning (`scripts/agent_report.py` matchers).
- **`scripts/agent_scenario.py` + `scripts/agent_report.py`**: bounded JSON mod smoke tests with pass/fail receipts and portable HTML/PNG reports.

---

## DroidWorks

Use an agent-enabled Linux build from the same revision as the kit. Set
`droidworks_root` to a private directory containing your own `dwCD.GOB`,
`dwHD.GOB`, `dwMin.GOB` and `dwStream.GOB` side by side. Case may vary.
JK files, a CD marker and a player save are unnecessary. `engine_doctor` checks
the four archive headers and directory sizes. It cannot establish that every
resource loads.

Send the following arguments to `session_start` for a single-player mission.

```json
{"game":"droidworks","map":"Incline.jkl","backend":"sdl-offscreen","width":640,"height":480}
```

1. Check `levelReady`, `state.world` and `state.droidworks.mission`. The engine
   resolves the mission in its own list. An unknown mission fails startup.
2. Use `session_state` for `droidworks.gravity`, `player.battery`,
   `player.batteryMax`, position and sector. Send a short Up tap with
   `session_input`. Compare two `session_capture` results with `include_state`
   and `include_image` enabled. Use the returned `session_id` on each call.
3. End with `session_stop` and check `cleanExit`. The session starts with
   a new wheeled test droid. It cannot read or update your campaign profile.

For edits, pass `startup` as an absolute directory containing only trusted
loose overrides. Put an exported [RED](https://github.com/CodaLilitari/RED/blob/red/main/docs/droidworks.md)
level at `Incline.jkl` or `mission/Incline.jkl` and keep the original mission
name. Place [Prism](https://github.com/CodaLilitari/Coda-Prism) MAT and CMP
files at the top level under their game filenames. The staged asset hashes
record what was copied. Verify the intended change in the running game.

From the repository or extracted kit, run the first command to test the
unmodified Incline mission. Use the second to check a RED export with
gravity set to 5.25. Both tests check motion, captured PNGs and clean exit.

```sh
python3 -B tools/openjkdf2-mcp/tests/live_droidworks.py --config /absolute/config.json
python3 -B tools/openjkdf2-mcp/tests/live_droidworks.py --config /absolute/config.json \
  --startup /absolute/overrides --gravity 5.25
```

`run_scenario` accepts the [Incline example](../examples/agent/droidworks-smoke.json).
The [CLI guide](AGENT_WORKSPACE.md#droidworks) covers running it directly.
DroidWorks missions draw in software or [OpenGL](MODERN_GRAPHICS.md#droidworks). In one retail
data set all 15 missions reached an active player, returned distinct frames
and exited cleanly. This tests startup. Goals, rank and reward were checked by
hand on Incline. The other missions' goals and complete playthroughs remain
unverified. A session holds the four archives only, so the missions'
[music](../README.md) is silent there. The shared `static.jkl`
is a resource bank. JK episodes, text and RP commands, network pairs, posed
shots and render probes are outside this mode.

## Indiana Jones and the Infernal Machine

Use `indy_inspect` for the installed campaign, a particular level or the
shared material bank. Use `indy_run` to run the game for a fixed number of
frames in a fresh session. Both tools work over MCP stdio or as one-shot CLI
commands. They take the same JSON arguments in either mode.

### Connect the player

Build the [OpenJedaii player and optional Indy game module](INDY.md).
Point `binary` and `indy_binary` at **the same current Linux player**.
Supply absolute paths in a private JSON file. For example, a minimal setup is

```json
{
  "binary": "/home/me/build/openjkdf2",
  "indy_binary": "/home/me/build/openjkdf2",
  "indy_root": "/games/Infernal Machine/Resource",
  "sessions_dir": "/home/me/openjedaii-sessions"
}
```

Use the directory holding `Jones3D.GOB`, `CD1.GOB` and `CD2.GOB`, or its
parent if it is named `Resource`. Keep session and game directories separate.
Use regular files and directories without symlinks. The server runs on
Linux or WSL. Use the Windows [player CLI](INDY.md) for native Windows use.
Indy has its own headless game loop and does not need JK's `-agent` hooks.

```sh
server=tools/openjkdf2-mcp/server.py
config=/absolute/path/to/config.json
python3 -B "$server" --config "$config" --call engine_doctor
python3 -B "$server" --config "$config" --call indy_inspect --args '{"list_levels":true}'
python3 -B "$server" --config "$config" --call indy_inspect \
  --args '{"level":"00_cyn.cnd","surface":626,"route":[72,70]}'
python3 -B "$server" --config "$config" --call indy_inspect --args '{"shared":true,"material":7}'
python3 -B "$server" --config "$config" --call indy_run --args '{"level":"01_bab.cnd","frames":3}'
```

`engine_doctor.gameRoots.indy` reports paths, archive headers and module
availability. It does not start Indy. If the module is missing, the game
check fails but `nativeInspection` can still be true. Check that the player
understands `-indy --help` before using a new config. Older players may
interpret an unknown argument as a normal launch. A distinct `indy_binary`
path selects the legacy standalone Jones3D EX headless runner. That mode
retains the Canyonlands opening and input test only.

### Inspect an Indy world

Use `list_levels: true` alone to see campaign names in game order, duplicate
copies and their GOB offsets. Otherwise choose `level` (default `00_cyn.cnd`)
or `shared: true` (optionally with a `material` slot). A level accepts

- `surface` for the containing sector, adjoining sector, material and normal.
- `material` for an explicit local slot. Omit it to follow the selected
  surface, including a reference into `jones3dstatic.cnd`.
- `route: [from, to]` for the shortest chain of movement-enabled adjoins.
  The chain is directional. It does not model collision, locked doors,
  triggers or jumping. Long paths return up to 256 sectors and a truncation flag.
- `level_sha256` for the operator-selected test file, as described below.

### Reproduce the Canyonlands check

```sh
python3 -B "$server" --config "$config" --call indy_run \
  --args '{"surface":626,"keys":[{"frame":900,"key":"Up","duration":20}]}'
python3 -B "$server" --config "$config" --call indy_run \
  --args '{"surface":626,"capture_frame":935,"timeout_seconds":300}'
python3 -B tools/openjkdf2-mcp/tests/live_indy.py --config "$config" --render
python3 -B tools/openjkdf2-mcp/tests/live_indy.py --config "$config" --campaign
```

`--call` prints JSON and exits. Omit it to serve MCP. The live check compares
a stationary run with two movement runs, including the exact state hashes.
`--render` also verifies the stationary PNG through the MCP image block.
`--campaign` instead starts each of 17 worlds for three frames, compares
the live world to the CND, and checks the initial player sector. Add
`--campaign-frames 1800` to sample the camera, input flags and scripts
later in each opening. Each map starts independently with no saved progress.

Use `--campaign --campaign-input` for a longer check. It runs paired
sessions per map, 1,800 frames each by default. One session holds Up for 20
frames starting 35 frames before the end. Both key events must arrive and
the final positions must differ. A wall, cutscene or special movement mode
can block a step. Inspect the two camera and player states in that case.

| `indy_run` argument | Default | Limits |
| --- | --- | --- |
| `level` | `00_cyn.cnd` | One campaign filename from `indy_inspect` |
| `frames` | 935 | 1–18,000 gameplay frames |
| `step_ms` | 33 | 1–100 ms per processing step |
| `timeout_seconds` | 90 | 1–300 wall-clock seconds per child process |
| `surface` | omitted | Probe one material binding on the capture frame or the first gameplay frame |
| `cog_links` | `false` | [Save all opening links](#compare-a-whole-level-with-red) in this session. Integrated fresh starts only |
| `cog_index` | omitted | [Watch one opening COG](#trace-a-placed-cog) by zero-based slot. Integrated fresh starts only |
| `capture_frame` | omitted | 1 through `frames`. Needs the GPU backend, including a compatible software Vulkan driver |
| `level_sha256` | omitted | 64 lowercase hex digits for a [rebuilt level](#test-a-rebuilt-canyonlands-level) |
| `keys` | `[]` | Up to 64 ordered presses, each with `frame`, `key` and `duration` in frames |

Input starts at frame zero. Allowed keys are `Up`, `Down`, `Left`, `Right`,
`Space`, `Ctrl`, `Alt`, `Shift`, `Enter`, `Mouse1`, `Mouse2` and `Insert`.
The integrated runner also accepts [F5 and F8](#verify-an-indy-quicksave).
Use the key names even when the engine log shows a number. Leave a gap
before repeating the same key and release it before the run ends. The server
checks every down and up event, the data directory, world, frame count and
state trace. Check the actual position or view for the effect of a press.

`state` records the final player position, sector, health and thing counts.
`view` samples the camera at `capture_frame` or the last frame. Use
`view.sector` for the camera and `view.playerSector` for the player at that
instant. They can be on opposite sides of a portal. An unplaced object can
report -1. The server checks sector bounds and compares the player sample
with `state.playerSector` only when both describe the final frame.

A true `surfaceVisited` means the renderer visited the face. It can still be
occluded or clipped. A PNG is saved under `sessionDir` and attached to the
stdio result when requested. Keep `result.json`, `state.txt`, `runtime.log`
and optional `input.txt` private if they contain local paths.

Compare `cogWarningsByScript` with the [disc diagnostics](INDY.md#opening-diagnostics-on-the-tested-disc-set).
The summary lists up to 32 script names. `otherCogWarnings` counts the rest.
`view.thingDisabled` tracks the player's disabled bit independently of the
invisibility and controls flags.

On our disc set, stock Canyonlands returned to the player camera with
controls enabled. At frame 935 the stationary player and camera were both
in sector 72. After Up on frames 900–919 the player was in sector 2 and the
camera was in sector 70. The two movement traces matched. The structural
route from 72 to 2 is 72 → 71 → 70 → 2. It describes connectivity, without
recording the player's path. Both CD archives produced unknown-release hash
warnings. The integrated module fixed the ten opening COG warnings seen
with the earlier standalone setup.

### Trace a placed COG

Use the game module with [`--oj-cog` support](INDY.md#watch-a-placed-cog)
and MCP 1.10 or later. Start from the installed mission or a verified
[rebuilt level](#test-a-rebuilt-canyonlands-level). Omit `resume`. A slot
identifies an instance in that world. Several slots can run the same script.

```sh
python3 -B "$server" --config "$config" --call indy_run \
  --args '{"level":"00_cyn.cnd","frames":3,"cog_index":15}'
python3 -B tools/openjkdf2-mcp/tests/live_indy.py --config "$config" --cog-index 15
```

Read `openingCog` in the result. Compare `script` and `slot` with the
placement in [RED](https://github.com/CodaLilitari/RED/blob/red/main/docs/indy.md).
`worldSlots` includes instances the engine added. `parameterCount` includes
all non-local parameters. `references` reports only thing, surface,
sector and COG parameters, keeping their original zero-based positions.

- `registered` means the engine inserted the link. `eventCandidate`
  also requires a nonzero mask. Other conditions can still block delivery.
- `messages.items` lists the first 32 handler entries in execution order.
  Check `messages.total` and `messages.truncated` before using an absence
  as evidence. `timeMs` is the game clock. `address` is the handler's
  code offset. `senderType` and `sourceType` are engine reference kinds.
  The trace records entry, so check state or a camera frame for consequences.

For a controlled test on our Canyonlands export, we changed slot 15 of
`CYN_sparkles.cog`, parameter 1, from -1 to surface 668. To test a
corresponding edit, set `level` to the rebuilt CND. Use an absolute path.

```sh
digest=$(sha256sum < "$level" | cut -c1-64)
OPENJKDF2_MCP_INDY_TEST_LEVEL="$level" python3 -B \
  tools/openjkdf2-mcp/tests/live_indy.py --config "$config" \
  --level-sha256 "$digest" --cog-index 15 --expect-entered 668
```

The test compares an idle run with two runs holding Up on frames 900–919.
The two movement traces and handler records must repeat. On the tested
export, both reached `entered` (message 6) once at 30,907 game milliseconds.
The sender was surface 668, the source was player thing 0 and the link ID
was 0. No matching entry occurred at rest. Binding surface 626 instead
registered a link but produced no player entry for that surface. Leaving
the parameter at -1 produced no link. The assertion requires a complete
trace and applies only to this Canyonlands movement test. For other levels,
use `indy_run` with a suitable input sequence and compare the records.

### Compare a whole level with RED

One fresh start records the mission's link table in a private file. This
also covers scripts whose declarations RED could not type. No extra code
runs in those scripts. Add `cog_index` to trace a selected instance too.

```sh
python3 -B "$server" --config "$config" --call indy_run \
  --args '{"level":"01_bab.cnd","frames":3,"cog_links":true}'
```

Use `sessionDir/cog-links.json` and `cogLinks.sha256` from that run.
For an edit, include the [export digest](#test-a-rebuilt-canyonlands-level).
The [native test on Windows and Linux](INDY.md#check-a-trigger-without-an-mcp-client)
writes the same format. The game stops the report at 1,024 instances
or 8,192 indexed references and signals an error if either limit is
exceeded. Use `cog_index` alone for a larger world.

Collect all [RED cog-links pages](https://github.com/CodaLilitari/RED/blob/red/main/docs/indy.md#audit-placed-scripts)
from the corresponding NDY. Save a complete page or a JSON array of pages
in order, starting at offset zero and ending at `nextOffset: null`. Keep
the level, archives and their order unchanged between pages. To compare
locally, set `links` to the game report path and `link_hash` to its
recorded digest. Each file can be up to 16 MiB.

```sh
python3 -B tools/openjkdf2-mcp/compare_indy_links.py \
  --game "$links" --sha256 "$link_hash" --red red-pages.json
```

| Exit | Status | Meaning |
| --- | --- | --- |
| 0 | `match` | Every placed script was typed and its indexed references agreed. |
| 1 | `mismatch` | Inspect `differences` for the first 32 differing slots or parameters. |
| 2 | `invalid` | Check the digest, page order, formats and unresolved target indices. |
| 3 | `partial` | Comparable fields agreed. See `untyped` for up to 32 skipped instances and the first declaration issue when available. |

Join on the zero-based placement and parameter indices. Names can repeat within a
single script. The comparison checks script names, public argument counts for typed
placements, target kinds and indices, link IDs, masks, registration and event candidacy.
For a resolved Thing, surface or sector with a nonnegative link ID, the comparison
expects registration. A zero mask still allows registration and filters out all events.
`matchedRegistrations` and `matchedEventCandidates` count these independently among the
matching references. A discrepancy in either field appears in `differences`.

A [read-only Indy layout](https://github.com/CodaLilitari/RED/blob/red/main/docs/indy.md#read-an-indy-placement-by-position)
can match even with a declaration warning. `positionalOnlyInstances` and
`positionalOnlyReferences` count the compared subset. Inspect `positionalOnly` for
up to 32 slots with script names, reference counts and first diagnostics. RED keeps
`schemaComplete: false` for these placements. Use the parameter number to inspect a
target and resolve the script diagnostics before any named edit. Older RED pages
without these fields still work. Placements skipped by that build remain `untyped`.

`extraWorldSlots` counts additional instances in the game. A match cannot establish
that the two files came from the same export, verify script source bytes or prove
delivery of a message. Keep the build record that ties the NDY to the compiled CND
and [trace a handler](#trace-a-placed-cog) when behavior matters.

On the [tested disc set](INDY.md#placed-cogs-at-world-opening), all 1,710 placements
across 17 missions matched. The 65 read-only placements contributed 1,095 of the
13,905 indexed references. The game registered 889 links from those 65 placements.

### Verify an Indy quicksave

Use the integrated player with a fresh Enhanced profile. The Up test above
can carry Indy over the edge if the run continues. This example uses two
short steps on solid ground. Pass this JSON to `indy_run` or save it as
`steps.json` and use the CLI commands below.

```json
{
  "frames": 1040, "step_ms": 33, "surface": 626,
  "keys": [
    {"frame": 900, "key": "Down", "duration": 3},
    {"frame": 955, "key": "F5", "duration": 2},
    {"frame": 970, "key": "Down", "duration": 6},
    {"frame": 1010, "key": "F8", "duration": 2}
  ]
}
```

```sh
python3 -B "$server" --config "$config" --call indy_run --args "$(cat steps.json)"
python3 -B tools/openjkdf2-mcp/tests/live_indy.py --config "$config" --quicksave
```

The first command expects eight confirmed input events and a `quickSave`
receipt with `restored: true`. The second compares three fresh runs. It
checks that the second step moves Indy, that F8 returns him to the saved
position, sector and health, and that the game clock rolls back. The three
save files must match. Add `--level-sha256` and the configured digest to the
second command to repeat this on a compatible Canyonlands edit.

Add `--compare-load` to check the same save in a new game process. The
test also presses Down 35 frames after both loads and compares the two
camera views and player states at frame 42. Indy can turn independently
of the free camera. The same position with a different camera angle can
make the next input move him in the opposite direction.

For a visual check after the restore, add a two-frame `Insert` at frame
1,045, set both `frames` and `capture_frame` to 1,100 and use
`timeout_seconds: 300`. Compare the stock and edited runs. The default
probe without a capture samples frame 1, before F8. Our RED export still
showed slot 111 on surface 626 after reloading. We checked the PNG against
the stock view on both platforms with the same final player and camera.

To sample the whole campaign, run
`python3 -B tools/openjkdf2-mcp/tests/live_indy.py --config "$config" --campaign --quicksave`.
This starts each map from scratch and presses F5 and F8 on frames 1,800
and 1,860. A custom `--campaign-frames N` shifts the presses to N−100
and N−40 by default. Use `--mission N` to test one entry in the campaign
list (1–17). Run the movement comparison separately with
`--campaign --campaign-input`.

Add `--compare-resume` to compare a restored player with a separate run
that pressed only F5 and stopped 60 frames earlier. The reference must
use the same level, executable, module, step size and save time.
Each `uninterrupted` entry records that session. The test also checks
that both F5 files match byte for byte (`sameSaveBytes`). This caught
inconsistent light colors even when the player was standing still.
Add `--compare-load` to compare F8 to a new process that loads the exact
F5 file. Each `restart` includes the save read and world probe. Either
comparison fails if the clock, position, sector, health, visibility or
control flags differ. It also fails for any `cameraDifferences` in camera
index, sector, eye or forward vector at the precision the game reports.

To exercise a save with a shot already in flight in Meroë Pyramids, use
the twelfth mission on the tested disc set. The CND name is `11_pyr.cnd`.
This presses F5 on frame 1,832 and F8 on 1,892. All three runs sample 200
frames after the save point in game time.

```sh
python3 -B tools/openjkdf2-mcp/tests/live_indy.py --config "$config" \
  --campaign --mission 12 --quicksave --compare-resume --compare-load \
  --campaign-frames 2092 --resume-frames 200
```

Without a campaign length, `--resume-frames R` keeps F5 and F8 at
1,800 and 1,860. With `--campaign-frames N`, F8 moves to N−R and
F5 to N−R−60. Leave at least three frames for the F8 press and release.
A comparison checks the sample time. It cannot establish whole-world
equivalence. Very long unattended runs can end before the requested
frame. The tool still returns an error. When the engine confirms an
early finish and the final state agrees, the error includes the stop
frame, requested frame, health and player sector.

A current module loading a new save can report
`quickSave.restoredSimulation`. It includes the saved simulation `frame`,
applied `actors` records, queued `sounds`, `delayedAttacks`,
`projectileOwners` and a `minecart` flag. These are counts at restore time.
An older game, an older save or an F5-only run can omit the field.

Use one F5 after control returns, then optionally one F8 after F5 is released.
The server isolates the working directory and its parent to prevent legacy
save migration. It checks the game's last successful save, the version 13
header, mission and thumbnail bounds, then records the relative file path,
size, SHA-256 and game time. The key frames describe the inputs. A completed
restore also requires one successful engine restore and a second load of the
same mission. The server reads the queued delays from the save in order
(`savedTaskDelaysMs`). If there are saved tasks and F8 was requested, it
checks the engine's first restored delay (`nextTaskDelayMs`) against the
first saved delay. A null observation means no timer was reported. Rebuild
the optional module if it predates this check. Damaged optional save data
and a blocked F5 during a cinematic both fail the check, even if the engine
acknowledged the key events.

With the current default build, `quickSave.levelSource` and
`loadedSave.levelSource` identify the source recorded in the save.
`{"kind":"stock"}` means no `--file` override. A rebuilt mission returns
`{"kind":"file","sha256":"…"}` with the full CND digest. The tool checks
it against the requested edit. This is separate from the SHA-256 of the
save itself. Older modules can omit the source record.

Keep `sessionDir/user/SaveGames/QUICKSAVE.nds` private. This check expects
the file and folder names used by our English data. Use the [native player's
`--load` option](INDY.md#play-and-test) for a trusted external save.

### Continue an Indy run

Use the integrated player and keep the original session directory. Copy the
`quickSave.resume` object from a successful `indy_run` into `resume` on
another call. Repeat the mission and, for a RED or Prism edit, the original
`level_sha256`. Here is a complete CLI example using the [steps.json input
above](#verify-an-indy-quicksave) in a fresh private directory.

```sh
python3 -B "$server" --config "$config" --call indy_run \
  --args "$(cat steps.json)" > step-result.json
python3 - <<'PY_RESUME' > continue.json
import json
from pathlib import Path
result = json.loads(Path("step-result.json").read_text())
args = {"level": result["level"], "resume": result["quickSave"]["resume"],
        "step_ms": result["stepMs"], "frames": 42, "surface": 626,
        "keys": [{"frame": 35, "key": "Down", "duration": 3}]}
if "testLevel" in result:
    args["level_sha256"] = result["testLevel"]["sha256"]
print(json.dumps(args))
PY_RESUME
python3 -B "$server" --config "$config" --call indy_run --args "$(cat continue.json)"
```

The session name and file SHA-256 identify a save in this server's
`sessions_dir`. The tool checks the successful receipt, both executable
hashes, archive sizes, level, edit digest and save header. It hashes the
actual save and stages a private copy for the new process. The game must
open the staged file and report a successful restore. The server removes
the copy and leaves the original available for another branch. Archive
sizes cannot detect same-size changes to the game data. Keep using the
same installation.

`loadedSave` describes this initial restore. The input frame numbers start
over at one. The game clock continues from the save. A new F5 writes a
separate `quickSave` and produces its own resume object. An F8 in that
call reloads the new F5. Each restore has its own timer and simulation
observations. Arbitrary save paths and saves from a different module build
are outside this interface. A resume object stops working when its source
session is removed.

### Check the ledge behind the starting camera

A material can be bound and visited while the face is out of view.
In Canyonlands all seven vertices of surface 626 are behind the camera
at frame 935 with no input. For an edit on that slope, try the following
`indy_run` arguments with the integrated module and the default Enhanced
controls. Repeat with the edit's `level_sha256` added to the same arguments.

```json
{
  "frames": 965, "capture_frame": 965, "surface": 626, "timeout_seconds": 300,
  "keys": [
    {"frame": 900, "key": "Down", "duration": 3},
    {"frame": 914, "key": "Insert", "duration": 2}
  ]
}
```

Down turns the player. Insert activates Look and puts the camera behind
the player. Confirm four input events and compare the camera position and
forward vector in addition to the state hash. In our test, omitting Look
produced the same final state hash but left the camera facing away.

On Windows the turned view put the camera in sector 75 and the player in
72. Changing that face from slot 58 to 111 in RED changed 98,132 of 307,200
pixels. The unturned views were identical. These counts describe the
tested scene and renderer. Use matching settings for both captures.

### Test a rebuilt Canyonlands level

Start with a trusted copy of Canyonlands. Edit the NDY in
[RED](https://github.com/CodaLilitari/RED/blob/red/main/docs/indy.md#visibility-and-layout).
Keep the original visibility data for a surface edit. Review `missionPlacement`
if you move a start. A `missionNoPortalRoute` warning can mean an opening
cutscene can no longer reach the player. Compile with
[Urgon cndtool](https://github.com/smlu/Urgon/releases/tag/v0.11.0) in a
separate working directory. You can also use [Prism](https://github.com/CodaLilitari/Coda-Prism)
to replace an embedded material on a copy. Keep that CND outside both the
game and session trees. Supply a regular file up to 128 MiB with a matching
version 3 size, name and header. Use trusted mods only.

The operator chooses a file with `--indy-test-level`, `indy_test_level` in
the private config or `OPENJKDF2_MCP_INDY_TEST_LEVEL`, in that order.
Tools accept its digest only. Omitting `level_sha256` selects installed data.
For other missions pass `level` matching the CND's internal campaign filename.

```sh
level=/absolute/path/to/rebuilt/00_cyn.cnd
digest=$(sha256sum < "$level" | cut -c1-64)
python3 -B "$server" --config "$config" --indy-test-level "$level" \
  --call indy_inspect --args "{\"level_sha256\":\"$digest\",\"surface\":626}"
python3 -B "$server" --config "$config" --indy-test-level "$level" \
  --call indy_run --args "{\"level_sha256\":\"$digest\",\"surface\":626,\"capture_frame\":935,\"timeout_seconds\":300}"
OPENJKDF2_MCP_INDY_TEST_LEVEL="$level" python3 -B \
  tools/openjkdf2-mcp/tests/live_indy.py --config "$config" --level-sha256 "$digest"
```

For stdio, check `gameRoots.indy.testLevel` in `engine_doctor`. Each tool
stages a verified copy for one session, watches for a read with Linux
inotify and removes the copy on exit. The integrated runtime uses
[`--file`](INDY.md#playtest-a-red-or-prism-edit) outside the resource
search path. Only the legacy runtime uses `ndy/`. No extra scripts are
staged. A successful result includes `testLevel.sha256` and
`testLevel.readObserved`. For integrated play, also require
`testLevel.gameRead`. This confirms the game itself read the file after
the launcher's inspection. Compare the observed `world.surface` with the
inspection report and check matching camera frames before claiming a visual
change. On our Canyonlands test, RED changed surface 626 from slot 58 to 111.
The live binding then matched a Prism replacement of slot 111, including
the change from 256×256 to 128×128.

For a RED or Prism edit, [turn the camera](#check-the-ledge-behind-the-starting-camera)
to see the slope and [repeat after F8](#verify-an-indy-quicksave) to
test a reload. The frame 935 example above verifies the binding while
the slope is behind the camera. For a save check without rendering, add
`--quicksave --compare-load` to the last command. Keep the edit staged for the entire
run so that the game can reopen the same world.

---

## Prerequisites & Build

For JK, MotS and DroidWorks, build a separate Linux x64 executable with `-DOPENJKDF2_AGENT_HOOKS=ON`. Player builds leave the hooks off. Keep the build tree outside the checkout.

```sh
git submodule update --init --recursive
build_dir="$HOME/.cache/openjkdf2-mcp/build-linux"
cmake -S . -B "$build_dir" -G Ninja \
  -DPLAT_LINUX_64=ON \
  -DCMAKE_BUILD_TYPE=Release \
  -DOPENJKDF2_AGENT_HOOKS=ON
cmake --build "$build_dir" --target PROTOBUF --parallel 4
cmake --build "$build_dir" --target openjkdf2 --parallel 4
```

Runtime notes:
- **Python 3.11+** only — no virtual environment or `pip install` needed.
- **`sdl-offscreen` (default)** uses SDL3's `offscreen` video driver + Mesa EGL (`llvmpipe` when `software: true`) with **zero Xvfb processes** for both `capture_view` and live `-agent` sessions.
- **Xvfb** provides a private display for `render_probe` by default, including on desktop hosts. Single-player sessions, scenarios and posed captures can request it with `backend: "xvfb"`.
- Supply your own local JK1 (`resource/res2.gob`, `episode/jk1.gob`, sound GOB) and/or MotS (`resource/jkmres.goo`, `episode/jkm.goo`, sound GOO) data roots. Source game directories are **never modified**.

---

## Configuration (`mcp_config.json`)

The server accepts configuration via CLI flags, `--config <json>`, or environment variables (precedence: CLI > `--config` > env):

| CLI flag | JSON config key | Environment variable | Default |
| --- | --- | --- | --- |
| `--binary` | `binary` | `OPENJKDF2_MCP_BINARY` | Required for engine launches |
| `--jk-root` | `jk_root` | `OPENJKDF2_MCP_JK_ROOT` | Required for this game |
| `--mots-root` | `mots_root` | `OPENJKDF2_MCP_MOTS_ROOT` | Required for this game |
| `--droidworks-root` | `droidworks_root` | `OPENJKDF2_MCP_DROIDWORKS_ROOT` | For native DroidWorks missions |
| `--indy-binary` | `indy_binary` | `OPENJKDF2_MCP_INDY_BINARY` | Same as `binary` for integrated Indy, set explicitly |
| `--indy-root` | `indy_root` | `OPENJKDF2_MCP_INDY_ROOT` | For the three Indy game archives |
| `--indy-test-level` | `indy_test_level` | `OPENJKDF2_MCP_INDY_TEST_LEVEL` | Optional compiled test CND |
| `--sessions-dir` | `sessions_dir` | `OPENJKDF2_MCP_SESSIONS_DIR` | `/tmp/openjkdf2-mcp-sessions-<uid>` (`0700`) |
| `--allow-native` | `allow_native` | — | `false` |

Select a trusted engine executable and the installation for each game you plan to use before starting the server. The server can still list tools and report missing setup with `engine_doctor`. To switch builds or installations, change the server configuration and restart it. The selected paths and their parent directories must be free of symlinks.

By default, tools use SDL offscreen rendering or private Xvfb. Requesting `backend: "native"` or `render_probe` with `xvfb: false` can open a window on your desktop. These requests require the server operator to start with `--allow-native` or set the JSON boolean `"allow_native": true`. Enabling this permission leaves the offscreen defaults in place. Tool arguments cannot grant permission.

### Example Antigravity / MCP client config

```json
{
  "mcpServers": {
    "openjkdf2": {
      "command": "python3",
      "args": [
        "-B",
        "/absolute/path/to/OpenJedaii/tools/openjkdf2-mcp/server.py"
      ],
      "env": {
        "OPENJKDF2_MCP_BINARY": "/absolute/path/to/build_agent_linux/openjkdf2",
        "OPENJKDF2_MCP_JK_ROOT": "/absolute/path/to/Jedi Knight",
        "OPENJKDF2_MCP_MOTS_ROOT": "/absolute/path/to/Mysteries of the Sith"
      }
    }
  }
}
```

Alternatively, pass `--config /absolute/path/to/config.json` (see `tools/openjkdf2-mcp/example_config.json`).

Protocol support:
- JSON-RPC 2.0 over stdio, supporting both newline-delimited JSON (NDJSON, default) and `Content-Length:` framed streams transparently.
- Negotiates MCP protocol versions `2025-03-26` and `2024-11-05`.
- Dedicated protocol stdout: file descriptor 1 is duplicated exclusively for JSON-RPC frames and `sys.stdout` is redirected to `stderr`, preventing stray library output from ever corrupting the wire.

---

## Tool reference

For the two Indy tools see [`indy_inspect`](#inspect-an-indy-world) and
[`indy_run`](#reproduce-the-canyonlands-check). A requested Indy capture
includes a PNG automatically.

Where available, optional `binary`, `data_root`, `jk_root`, `mots_root` and `droidworks_root` arguments serve as path checks. Omit them or supply the exact configured absolute path. A mismatch or an argument for an unconfigured path fails before launching the engine. Visual tools (`capture_view`, `render_probe`, `session_capture`) return PNG file paths and metadata in JSON, and additionally attach MCP `image/png` base64 content blocks when `include_image: true` is passed.

### 1. `engine_doctor`
Checks the configured `binary` (executable check, SHA-256, safe `-agent` probe distinguishing `OPENJKDF2_AGENT_HOOKS=ON` vs `OFF`), `Xvfb` availability, EGL/GL/Mesa software DRI readiness, Python version, JK1/MotS container validation, and currently active managed sessions.

- **Optional params**: `binary`, `jk_root`, `mots_root`, `droidworks_root`.

### 2. `capture_view`
Captures 1–16 posed camera views via `-capture` (`sed-engine-capture-v1`) in an isolated temp staging directory (never copying `player/` or `controls/`). Converts each lossless P6 `.ppm` to `.png` using pure-stdlib zlib and parses `<shot>.ppm.json` sidecars (including `graphics` driver/GL receipts and world/model state).

- **Required params**: `game` (`"jk"` | `"mots"`), `episode`, `map`, plus either `shots` (array of 1–16 `{name?, width?, height?, sector, frame?, timeout_ms?, pos:[x,y,z], pyr:[p,y,r], fov?}`) or top-level single-shot fields (`sector`, `pos`, `pyr`, ...).
- **Optional params**: `binary`, `data_root`, `startup`, `episode_files`, `backend` (`"sdl-offscreen"` default | `"xvfb"` | `"native"`), `software` (default `true`), `multiplayer` (default `false`; passes `-mp`), `character` (MPC basename, MP only), `no_hud` (default `true`), `include_image` (default `false`), `keep_session` (default `false`), `output_dir`.
- **Cleanup**: Removes the heavy staged game copy unless `keep_session: true`, preserving PNGs and sidecars in `output_dir` (or `<sessions_dir>/artifacts/<run_id>/`).

### 3. `render_probe`
Runs `-renderprobe` to capture 3 post-composite backbuffer PNGs (including HUD and post-processing) and parses `RENDERPROBE_CAPTURE`, `RENDERPROBE_COMPLETE`/`RENDERPROBE_FAILED`, `RENDERPROBE_JKGM_UPLOAD` JSON lines, and all 3 `.png.txt` sidecars.

- Supply `game`, `episode` and `map` for JK and MotS. For `droidworks`, supply `game` and `map`.
- **Optional params**: `bloom` (`false`), `ssao` (`false`), `width` (`1280`, 640–4096), `height` (`720`, 480–2160), `frames` (`300`, 3–18000), `delay_ms` (`3000`, 0–60000), `binary`, `data_root`, `startup`, `episode_files`, `xvfb` (defaults `true` regardless of `DISPLAY`), `software` (`true`), `timeout_seconds` (`150`), `output_dir`, `include_image` (`false`), `keep_session` (`false`).

### 4. `session_start`
Stages a fresh isolated `-agent` session via `agent_workspace.prepare_session`, starts a supervised single-player engine process (zero Xvfb on `backend: "sdl-offscreen"`), waits for agent `ping`, and returns `session_id`, `session_dir`, `pid`, `ping`, and initial `state`.

- Supply `game`, `episode` and `map` for JK and MotS. For `droidworks`, supply `game` and `map`.
- **Optional params**: `binary`, `data_root`, `startup`, `episode_files`, `backend` (`"sdl-offscreen"` | `"xvfb"` | `"native"`), `software` (`true`), `audio` (`false`), `width` (`1024`), `height` (`768`), `cog_prefixes` (list of 1–16 tokens such as `["*"]` or `["gb_", "01_"]`, sets `OPENJKDF2_AGENT_COG_PREFIXES`), `puppet_trace` (`false`, sets `OPENJKDF2_PUPPET_TRACE=1`), `max_seconds` (`300`, max `3600` enforced by watchdog reaper), `startup_timeout` (`60`), `wait_for_level` (`false`), `dismiss_briefing` (`false`, taps `Escape` on cutscene/video states `guiState ∈ {1,4,8,10,12,15}` and `Enter` on briefing menus until `levelActive: true`, `menuActive: false`, `player != null`).

### 5. `session_state`
Queries read-only live telemetry from `session_id`: `monotonicMs`, `renderedFrame`, `guiState`, `menuActive`, `levelActive`, `worldLoaded`, `gameTimeMs`, `paused`, `windowSize`, `drawableSize`, `pointer`, `heldKeys`, `heldButtons`, `world`, `paths`, `cogs` (filtered by `cog_prefixes`, default `gb_`), `render`, `graphics` (`requestedBackend`, `sdlVideoDriver`, `sdlVersion`, `glVendor`, `glRenderer`, `glVersion`), `roleplay`, and `player` (including `position`, `velocity`, `health`, `headPYR`, `orientationPYR`, `sectorLight`, `weapon`, `inventory`, `povModel`, `saberOn`, `saberLength`, and `puppetTracks`).

- **Required params**: `session_id`. Optional: `timeout` (`10`).

### 6. `session_input`
Executes one ordinary input action or a bounded `sequence` (1–32 steps) on `session_id`:
- `tap`: `{op: "tap", key, seconds?}` (named key like `Up`, `W`, `Enter`, `Escape`, `Digit4`, `F9` or SDL scancode 1–255; `seconds <= 1.5`)
- `key`: `{op: "key", key, down}`
- `mouse`: `{op: "mouse", dx, dy}` (`-2048..2048`)
- `button`: `{op: "button", button, down}` (`1..5`)
- `text`: `{op: "text", text}` (`1..127` printable ASCII)
- `release`: `{op: "release"}`
- `rp_cmd`: `{op: "rp_cmd", command}` (`1..127` printable ASCII)
- `sleep`: `{op: "sleep", seconds}` (`<= 10s` per step, `<= 30s` combined sequence sleep/tap budget)

- **Required params**: `session_id`, plus `sequence` OR single-step `action`/`op` fields.
- **Optional params**: `return_state` (`true`), `timeout` (`10`).

### 7. `session_capture`
Requests a live composed frame (`agent/frame-N.ppm`) from `session_id`, converts it to `agent/frame-N.png`, verifies dimensions, and returns paths, hashes, frame counter, optional fresh `state` (`include_state: true`), and optional inline base64 PNG (`include_image: true`).

- **Required params**: `session_id`. Optional: `include_image` (`false`), `include_state` (`false`), `timeout` (`15`).

### 8. `session_logs`
Reads bounded tails and diagnostic matches (reusing `agent_report.MATCHERS`: model, archive, material, keyframe, COG parser, audio, diagnostic text) from `engine.stdout.log`, `engine.stderr.log`, `debug.log`, and `xvfb.log`, and parses `OPENJKDF2_PUPPET_TRACE=1` `PUPTRACE` lines from `engine.stdout.log` into structured `{gameTimeMs, tracks:[{slot, key, status, statusHex, weight, frame, lowPriority, highPriority}]}` records. Works on both running and recently stopped sessions (unless cleaned up).

- **Required params**: `session_id`. Optional: `tail_lines` (`80`), `max_matches` (`64`), `max_puptrace` (`256`), `sources`.

### 9. `session_stop`
For a paired session, this stops both players and removes both directories. Use [`network_stop`](#15-network_stop) to stop by pair ID. The following options apply to standalone sessions.

Sends `release` and `quit`, waits up to `grace_seconds` for clean exit (force-killing the process group only on timeout), stops any owned Xvfb, updates `run.json`, optionally builds a portable HTML/PNG report via `scripts/agent_report.py` (`build_report: true`), and optionally deletes the session directory (`cleanup: true`, mutually exclusive with `build_report: true`).

- **Required params**: `session_id`. Optional: `build_report` (`false`), `cleanup` (`false`), `grace_seconds` (`15`).

### 10. `run_scenario`
Validates and runs a bounded JSON mod smoke scenario (`scenario` inline object or `scenario_path`) in an isolated subprocess via `scripts/agent_scenario.py`, supporting `backend: "sdl-offscreen" | "xvfb" | "native"`, `cog_prefixes`, `puppet_trace`, and HTML/PNG report generation (`build_report: true` default).

- **Required params**: exactly one of `scenario` or `scenario_path`.
- **Optional params**: `game` override, `binary`, `data_root`, `startup`, `episode_files`, `backend` (`"sdl-offscreen"`), `software` (`true`), `audio` (`false`), `width` (`1024`), `height` (`768`), `cog_prefixes`, `puppet_trace` (`false`), `timeout_seconds` (`180`), `build_report` (`true`).

## Local co-op and multiplayer pairs

These six tools launch a host and a client on one Linux machine. Each uses the configured engine, its own staged game data and its own SDL offscreen display. A pair needs two free slots out of the server’s eight engine sessions. By default, the server chooses a local GNS port automatically. The GameNetworkingSockets (GNS) connection stays on loopback. The tools take no address, port or display arguments, even if you enabled native display access for other tools.

Use a build with both `OPENJKDF2_AGENT_HOOKS` and `PLATFORM_GNS`. The full Linux SDL configuration enables GNS. Supply your own licensed installation of the selected game, including the multiplayer episode for `multiplayer`. Allow enough disk space for two staged copies. The server provides no retail game data.

### 11. `network_start`

To try the first MotS campaign level, call `network_start` with this argument object.

```json
{"game": "mots", "mode": "coop"}
```

Both `game` and `mode` are required. Omit both `episode` and `map` to use the stock defaults below, or specify them together to select an installed level. Use an episode basename and a `.jkl` filename, each up to 31 characters. Neither field accepts a directory path.

| `game` | `mode` | `episode` | `map` |
| --- | --- | --- | --- |
| `jk` | `coop` | `JK1` | `01narshadda.jkl` |
| `mots` | `coop` | `JKM` | `s1l1_rebelbase.jkl` |
| `jk` | `multiplayer` | `JK1MP` | `m2.jkl` |
| `mots` | `multiplayer` | `JKM_MP` | `mdm02_freezer.jkl` |

| Optional setting | Default | Limit or effect |
| --- | --- | --- |
| `width`, `height` | 640 × 480 | 640–4096 by 480–2160 pixels per engine |
| `software` | `true` | Requests software rendering for both engines |
| `transport` | `gns` | Local GNS or opt-in `jkzone` |
| `allow_live_relay` | `false` | Set to true only for an authorized `jkzone` run |
| `max_seconds` | 300 for GNS, 60 for JK Zone | GNS allows 10–3600 seconds after synchronization. The JK Zone budget is 10–120 seconds including startup. |
| `startup` | omitted | Absolute path to a nonempty mod directory copied to both sessions and mounted with `-path startup` |
| `episode_files` | omitted | Up to 32 absolute GOB or GOO paths copied into each episode directory |
| `puppet_trace` | `false` | Record animation track diagnostics on both players |
| `cog_prefixes` | omitted | Same COG script prefixes as `session_start`, applied on both players |
| `startup_timeout` | 60 | 5–120 seconds per startup wait. Allow additional time in your MCP client for both launches and synchronization. |

Shared mods, added episodes, COG filters and puppet tracing are available on local GNS only. For a mod test, use a dedicated folder containing only the intended mod assets. Each session makes a private copy of the game data and the mod. Provide the episode name and map as well when selecting an added level.

```json
{"game":"jk","mode":"multiplayer","startup":"/home/player/mods/practice","puppet_trace":true,"cog_prefixes":["weap_"]}
```

Before launching the client, the server compares its engine, game, install marker and staged file names, sizes and hashes with the host. A mismatch stops the pair. On success, `network_start.stagedAssets` includes a combined SHA-256, file counts and hashes for up to 64 added or mod archives. `archiveCount` and `archivesTruncated` indicate whether more were staged than shown. The full file lists are in each session's `session.json` until cleanup. Matching files establish what was staged. Use the active tracks, COG state or another observation specific to the mod to establish what actually played.

Keep the returned `pair_id` for the other five tools. Both `network_start` and `network_state` return `ok`, `ready`, `pair_id`, and a `host` and `client` object, each containing `session_id` and `state`. Check `ready` before sending input. With local GNS you can also use either member's `session_id` with `session_state`, `session_input`, `session_capture` or `session_logs`.

#### Live JK Zone relay

This action advertises a visible two-seat test room on jediknight.zone. Use a matching agent build with `PLATFORM_JKZONE` and choose one of the stock opening missions. Each start needs explicit opt-in.

```json
{"game":"mots","mode":"coop","transport":"jkzone","allow_live_relay":true}
```

The host waits for password support and uses a disposable password. The client searches the regular multiplayer list for the server-assigned room ID, generated name and expected locked campaign. Both processes use the public relay with direct WebRTC disabled. They run on the same computer. An external machine is unnecessary for this relay test.

`network_start` and `network_state` report `transport`, `roomName` and `roomId`. Only one live pair can run at a time. Once both peers agree on the room and their rosters, use `network_input` with mouse motion or release. Individual `session_input` is unavailable for this pair. Live engine logs are suppressed to keep the room password private. Use `network_stop` as soon as the test ends.

### 12. `network_state`

Pass `{"pair_id": "<pair_id>"}` with the ID from startup. The pair’s `startMap` stays fixed. Its `map` follows the world both seats report and becomes `null` while either world is absent or they disagree. Compare `host.state.network` and `client.state.network` to see what each process currently knows. A `ready` pair has two active players in the same world with both menus closed and synchronization complete. Both sides must agree on the mapping from player indices to thing IDs and on the co-op settings. Each side must identify its own player correctly, with distinct local indices. Positions and scores can take time to reach the other process.

| Field in `state.network` | Meaning |
| --- | --- |
| `role`, `localPlayerIndex` | `host` or `client` and that process's local roster index, which can be `null` before assignment |
| `connectedCount`, `roster` | Number of connected players and their slot records |
| `synchronizing` | The engine is still synchronizing when this is `true`. Wait before sending input. |
| `coop`, `coopRules`, `coopDifficulty` | Co-op flag, rules bitmask and difficulty (0 easy, 1 medium, 2 hard). Rules and difficulty are `null` in ordinary multiplayer. |

Each roster entry includes `index`, `name`, `score`, `thingId`, `position`, `orientationPYR` (body pitch, yaw and roll in degrees), `health` and `alive`. Match players by `index`. A missing actor during loading yields `null` for its world-dependent fields. The `network` object appears only while the engine is in multiplayer. It omits transport addresses and peer identifiers.

### 13. `network_input`

Provide `pair_id` and a sequence for `host`, `client` or both. Follow the step format and limits in [`session_input`](#6-session_input). Paired players cannot use `rp_cmd`. The server validates both sequences before sending either, then runs them concurrently. Each sequence allows 1–32 steps.

```json
{
  "pair_id": "<pair_id>",
  "host": [{"op": "tap", "key": "Up", "seconds": 0.25}],
  "client": [{"op": "mouse", "dx": 40, "dy": 0}]
}
```

An input receipt confirms that the tool sent the commands. To check their effect, read `network_state` before and after, then compare the same player's position or orientation in both rosters. Bindings, menus, collisions and synchronization can affect what happens.

### 14. `network_capture`

Call with `{"pair_id": "<pair_id>"}` to request both views concurrently. The response includes two inline PNGs by default, host first and client second. Set `include_image` to `false` to omit the inline images. The two frames can represent different simulation times. Collect any images or logs you need before stopping the pair.

### 15. `network_stop`

Pass `{"pair_id": "<pair_id>"}` to stop both engines and remove both staged directories. Calling `session_stop` with either member's `session_id` also ends the entire pair. Paired sessions do not support `build_report`. Check each member’s `cleanExit` and `cleanedUp` fields in the stop result. Stop the pair when finished, including after a failed check. The session watchdog also ends the pair when its play budget expires or a member exits.

### 16. `network_graphics_run`

Sample a running pair without sending input. Start with `network_start`, wait for `ready`, then pass the returned ID.

```json
{"pair_id":"<pair_id>","count":3,"interval_ms":250,"include_image":true}
```

The default is three samples. Choose 2 to 8 samples and a minimum interval of 50 to 1,500 ms between sample starts. The default interval is 250 ms. Images are off by default. If enabled, each sample returns the host PNG followed by the client PNG. The combined base64 payload limit is 12 MiB. Reduce the count or resolution if the response would exceed it.

Each element of `samples` records the actual server start offset in milliseconds and contains `host` and `client` receipts. Each includes the session, player slot, thing ID, backend, SDL video driver, GL renderer, dimensions, PNG SHA-256, frame number and engine timestamp. `levels.meanLuma8` measures the average of 0.2126 R + 0.7152 G + 0.0722 B over the entire displayed RGB8 frame, including HUD and flashes. `levels.allBlack` is true only if every channel is zero. Compare equivalent scenes and cameras when evaluating lighting. These measurements are also available from `session_capture` with `include_state` enabled.

Each engine has its own clock. Concurrent requests can capture different simulation times. `renderedFrame` identifies the image. Health, sector and game time come from the subsequent state query, identified by `stateFrame`. Sampling includes readback and compression time, so use a separate profiler for FPS. The tool rejects an unready pair, changed world or player identity, missing renderer details and stale frames. It leaves the pair running. Call `network_stop` in cleanup even on errors.

Use `--graphics` with the included live_network.py test for an additional metadata-only run. `--allow-hardware` lets the offscreen driver choose the device. Verify `glRenderer` to see what it selected. Both options preserve the selected transport. Local GNS remains the default.

---

### 17. `indy_inspect`

[Read a campaign directory, sector route, face or texture](#inspect-an-indy-world)
without opening the game. Uses the configured Indy GOBs or one verified test CND.

### 18. `indy_run`

[Run the selected world](#reproduce-the-canyonlands-check) in a private
headless process. This tool returns a receipt, optionally with a PNG.
Use `cog_index` to [trace an opening script](#trace-a-placed-cog).
The game process exits after the requested frames. [Continue from F5](#continue-an-indy-run)
with `resume` in a new run.

## Safety & Isolation Boundaries

- **Observation and control.** State queries read the current game. Input uses the ordinary SDL event and binding path with a two-second input lease.
- **Session boundaries.** Standalone live sessions use single-player mode. Multiplayer input is limited to an explicitly launched local pair and is blocked during synchronization. The separate `capture_view` character check remains an offline inspection.
- **Game files.** Indy reads the operator's original archives directly, with writable user state and any test CND isolated in the private session. JK, MotS and DroidWorks sessions copy only explicit clean resource/episode trees into a new `0700` directory outside the source install, set `HOME` and `XDG_*` inside the session, and never import `player/` or `controls/` (preventing stale or empty `.plr` files from breaking startup).
- **Path & link validation**: All path parameters must be absolute POSIX paths free of `..`, NUL bytes, control characters, and forbidden symlinks. Staging targets and output directories reject symlinked ancestors.
- **Process cleanup**: Every child engine, scenario runner, and private Xvfb runs in its own process group (`start_new_session=True`), tracked in a server-wide registry and reaped on `session_stop`, `max_seconds` expiry, MCP stdin `EOF`, `SIGINT`, `SIGTERM`, and `atexit`.

---

## Testing

Run the standard-library unit suite to check protocol framing, path and display policy, mock engine interactions and process cleanup.

```sh
python3 -B tools/openjkdf2-mcp/tests/test_mcp_server.py
```

The separate live check launches two engine processes and requires your configured build and licensed game data. Use the server configuration file containing `binary` and `mots_root` or `jk_root`. This differs from the MCP client file containing `mcpServers`. From the repository root, run the following for MotS co-op.

```sh
python3 -B tools/openjkdf2-mcp/tests/live_network.py \
  --config /absolute/path/to/openjkdf2-mcp.json --game mots --mode coop
```

The live check compares both rosters, sends opposing mouse turns, checks that each turn appears on both sides, compares the two PNG hashes with the reported hashes, and checks shutdown and cleanup. It prints a JSON report and exits with status 0 on success.

To exercise the real JK Zone relay, add `--live-jkzone` to the command above. Choose `--game jk` to use the regular Jedi Knight list. This mode uses the opening mission, tests opposing turns and both captures, then stops without weapon actions. The JSON report records the assigned room and both players’ transport, difficulty and rules. The separate room-list verification in the [relay report](JKZONE_COOP_PROTOCOL.md#2-sharing-a-lobby-with-ordinary-multiplayer) is an independent observation.

For local GNS MotS co-op the check also verifies both players’ starting inventory and first-person models, draws the saber, switches to fists, returns to the sidearm and confirms firing spends energy. The default checks Kyle’s Bryar on Rebel Base. Add `--mission palace` to test Mara’s BlasTech. Two other starts have specific checks. Use `--mission stronghold` to verify both players stay disarmed after trying to equip weapons, or `--mission darkswamp` to verify a drawn saber at spawn. These checks use the default controls and require an agent build with the first-person state fields.

Use `--game jk` for Jedi Knight or `--mode multiplayer` for the standard multiplayer maps. A successful loopback check covers the selected game, mode and level on that host. Remote play, a complete campaign and other maps require separate evidence.

---

## Troubleshooting

- If `network_start` times out, confirm that the configured binary includes agent hooks and GNS. Check that the installation includes the requested episode, and try the stock level for that mode. A successful `engine_doctor` hook probe alone does not test a GNS connection.
- **`agentHooks: false` in `engine_doctor`**: Rebuild `openjkdf2` with `-DOPENJKDF2_AGENT_HOOKS=ON` (the option defaults `OFF`).
- **`sdl-offscreen` fails to create GL context**: Ensure `software: true` (default) and Mesa EGL + `llvmpipe` are installed, or try `backend: "xvfb"` for standalone sessions. Paired sessions require SDL offscreen support.
- **`render_probe` fails on a headless machine**: Install Xvfb and check that a private X11 display can start. The probe uses GLX/X11 and reports an error if its private display cannot start.
- **Level stays on mission objectives screen after `session_start`**: Pass `dismiss_briefing: true` to `session_start`, or tap `Enter` via `session_input` until `levelActive: true` and `menuActive: false`.
- **No `PUPTRACE` records in `session_logs`**: Ensure `puppet_trace: true` was passed to `session_start` and the player has entered an active level (`levelActive: true`).
