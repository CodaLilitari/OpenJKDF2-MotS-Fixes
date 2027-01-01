# Fork host regression gate

Run the same asset-free gate locally and in CI from the repository root:

```sh
python3 -B src/Tests/run_host_regressions.py run --output /tmp/openjk-host-results
```

The output directory must not already exist. A native Linux host needs Python 3,
GCC/G++, CMake, Git, Pillow, the EGL/OpenGL development libraries, and Mesa's
surfaceless software renderer. On Ubuntu these system dependencies are provided
by `build-essential cmake git python3 python3-venv libegl-dev libgl-dev
libgl1-mesa-dri`; install `Pillow==12.3.0` in a virtual environment. Engine
submodules and licensed game data are not required. `--cc` and `--cxx` select
native compilers; do not select a cross compiler.

The gate preserves the existing tests and their sanitizer settings:

| Group | Sanitizers / scope |
| --- | --- |
| Fork helpers | Inventory bindings and material-cache helpers |
| COG locality | UBSan |
| GetSurfaceAdjoin on solid walls | ASan + UBSan |
| Backpacks | UBSan |
| Team models | UBSan |
| Bitmap conversion | UBSan |
| MotS lighting, JK four-channel levels and placed-thing loader | ASan + UBSan |
| POV lighting | ASan + UBSan |
| Item take behavior | ASan + UBSan |
| Capture contract and UI stubs | ASan + UBSan; no window system linked; the [two-build picture comparison](../../docs/OFFSCREEN_CAPTURE.md#compare-two-builds) with stand-in engines |
| Render-probe options | ASan + UBSan |
| Model texture preloads | ASan + UBSan on solid, shared and full-cache cases |
| Replacement signatures | ASan + UBSan on registration and selection |
| Packed material rows | ASan + UBSan |
| Large pictures | ASan + UBSan on the area that each stored size covers |
| Indy levels | ASan + UBSan; the reader, and [the engine's worlds made from made-up levels](#infernal-machine-levels) |
| Version overrides | Actual CMake version logic and temporary Git fixtures |
| Model-workaround tools | Four synthetic Python tool suites |
| Pixel unpack | Production texture upload and surfaceless EGL byte readback with software GL |
| Modern fog | The fog that `sithRender.c` hands the modern scene, with the production fog module; then the production world pass and its shaders on surfaceless EGL with software GL, fog read back as floats |
| Linux agent workspace | ASan + UBSan protocol/session tests; Python staging, client and process-lifecycle tests |
| Native controls | ASan + UBSan on key capture, presets and restart behavior |
| Roleplay | ASan + UBSan host behavior and ordinary chat routing |
| JKWeb ports | ASan + UBSan on chat and saber messages with numbers out of range, messages that only a save holds, and respawn masks on shared starting places |
| GOB handles | ASan + UBSan on a file found in an archive and then loose on disk |
| Face clipping | ASan + UBSan on walls cut at the screen's edge, with memory above 2 GB |
| Saber pose | ASan + UBSan; a live cut is posed for every step, at any frame rate |

The complete gate has a 15-minute deadline and a 5-minute limit per outer
command; individual existing runners retain their shorter internal limits.
It stops on the first failure and returns nonzero. `summary.json` distinguishes
setup failure from group failure, timeout, interruption, and groups not run;
checkpoints can show a running group if execution is interrupted externally.
It also records commands, exit codes, durations, compiler versions, checkout
SHA/status, and sanitizer settings. Separate stdout/stderr files retain the failed group's
diagnostics. Temporary executables and synthetic pixels are cleaned up. The
capture contract's JSON receipt is retained without its pixel file.

The `Fork host regressions` workflow runs on pull requests to main, main pushes,
and manual dispatch. It has a 20-minute job limit, read-only repository
permissions, and cancels superseded runs on the same PR/ref. The existing
Windows fidelity workflow invokes the same host runner before cross
compilation. Its architecture, import-closure, and packaging checks remain
separate. Branch protection is a maintainer setting and is not changed here.

## Evidence collection

```sh
python3 -B src/Tests/run_host_regressions.py collect \
  --host-results /tmp/openjk-host-results \
  --output /tmp/openjk-host-evidence
```

Collection copies only explicitly named UTF-8 text/JSON files, rejects symlinks
and binary contents, and records file hashes and missing records in
`manifest.json`. CI collects under `always()` and uploads the resulting dedicated
evidence directory for 14 days only if validation of the allowlist succeeds.
An early setup failure is reported as a gate that did not run. A failure before
checkout or loss of the runner can prevent collection; the Actions log remains
the source of evidence in that case.

The Windows workflow also allows named source/toolchain records, PE architecture
and import reports, and package file hashes. It excludes executables, DLLs,
libraries, images, game data, raw submodule binary patches, and the evaluation
archive. This preserves the distribution boundary in
[RETAIL_FIDELITY.md](../../RETAIL_FIDELITY.md#distribution-and-provenance-boundary).

These source-level regressions and the synthetic EGL test do not launch the
game or establish retail gameplay parity. They do not claim MotS runtime,
multiplayer-session, ordinary screenshot-key, or Windows runtime coverage.

The capture contract harness additionally covers explicit backend selection,
observed graphics receipts, SDL failure paths and the offscreen GL loader policy.
Its separate [real SDL offscreen check](../../docs/OFFSCREEN_CAPTURE.md#reproduce-the-graphics-check)
requires SDL3 and GLEW development libraries and is not added to this
submodule-free host gate. It exercises the shared production graphics boundary,
GLSL drawing and exact PPM readback without launching a game.

## Test the runner itself

```sh
python3 -B src/Tests/test_host_regression_runner.py
```

These tests use harmless Python child commands to check failure/timeout
propagation, partial receipts, setup failures, and the artifact allowlist. They
do not compile or launch the engine.

## Opt-in Linux agent workspace

The additional agent group does not enable hooks in ordinary builds or require
game data. The native parser/session tests compile independently of SDL; the
Python tests use synthetic asset files and small child-process fixtures.
The scenario suite exchanges actual mailbox messages with a fixture process and
checks assertions, timeouts, cancellation, reports, and owned-process cleanup.
The report suite verifies exact RGB conversion, bounded reads, HTML escaping,
and the exclusion of source assets and private paths. These suites are included
in the same host group. The
host workflow also runs on `agent/**` branch pushes. See
[the workspace guide](../../docs/AGENT_WORKSPACE.md) for actual game launches,
which are separate from this asset-free gate.

## Exact floor-query cache

The optional [exact floor-query cache](../../docs/FLOOR_MISS_CACHE.md) has a standalone synthetic regression. Run `python3 -B src/Tests/run_floor_miss_cache_test.py` from the source root.

## DroidWorks over OpenGL

`run_droidworks_view_test.py` checks how DroidWorks' 8-bit screen takes pixels from a mission drawn by OpenGL. Text boxes, pointers and copies of the screen need the view in the screen's own palette. Only open pixels of the game's area may change, each to the closest color, also after a palette change. The gate runs it as `droidworks-view`.

## Large pictures

`run_mip_span_test.py` builds the size rule of the hardware renderer (`rdCache.c`, `std3D.c`) with the check that finds repeated copies and the coordinates of sprites and beams (`rdMaterial.c`), and feeds them synthetic pictures of 8, 16 and 32 bits. Every stored size of a picture has to cover the same part of a surface, sizes that repeat the picture keep their own measure, and nothing changes at 256 and below. The gate runs it as `mip-span`.

## Infernal Machine levels

`run_indy_world_test.py` compiles the code that turns an Infernal Machine level into a world of this engine, together with the engine's own types, globals and the functions that make and free a world. Made-up levels check the light of every corner, all three kinds of pictures with every stored size, openings, rooms, sky and fog. Then every allocation fails once, and nothing may stay behind. It also checks both skies in Jedi Knight's and Indy's measure, their coordinates for the renderers that draw whole faces, and the options of `-indy --fly`. The gate runs it as `indy-world`. With `--gob CD1.GOB` it builds every level in an archive of your own as well.

The same runner builds three more programs. `indy_things_test.c` places made-up objects: their animations, physics, looks, rooms, ways, minds and what only some kinds have, with and without scripts, and there too every allocation fails once. `indy_sprite_test.c` draws sprites that turn to the camera, sprites that lie as their object does, and particles. `indy_scene_test.c` runs what scripts set in motion: things that glide, fade and turn, cameras, waiting, voices, hats and holsters, poses, steep floors and animals. In it somebody turns for ten minutes and must still stand upright. The first one also checks the light that a room gives to its objects and the options of `-indy --walk`.

`indy_objects_test.c` reads the part of a level's file that says what stands in it, from a made-up file that is also cut short at every byte and broken at every count. With archives of your own as arguments it reads every level in them. `indy_sounds_test.c` packs sounds as the game does, compares every sample, and breaks the blocks. It takes archives too. `indy_walk_test.c` compares how Indy runs, jumps and turns, and how the camera follows him, with numbers that were measured on the running game. The gate runs them as `indy-objects`, `indy-sounds` and `indy-walk`.

## DroidWorks missions

`run_droidworks_missions_test.py` builds the engine's own functions for five steps of the game with small stand-ins around them. Each mission has to start with the follow camera in its own level, also after one that was given up. A camera that a script points at something starts where the last one stood. Goals count by rank and by what the droid carries. The paint tool has to pick its color from the part under the pointer. The script commands for lasers, ropes and catapults take their arguments in the original order, and a catapult throws along its arm by power and weight. Jedi Knight with `-dwCompat` must not replace the laser commands with its empty stand-ins. The gate runs it as `droidworks-missions`.

`run_droidworks_music_test.py` plays the engine's mixer and the script commands for music against a stand-in for the CD. A mission names four tracks. Any of them can come first, each plays alone, and the next one comes from the same four. Missing tracks are skipped, talks stop the music until the script asks again, and turning the volume up goes on with the group. Ranges of tracks, as in Jedi Knight, play as before. The gate runs it as `droidworks-music`.

## Menu focus

`run_gui_focus_test.py` builds `jkGUIRend.c`'s focus handling with `SDL2_RENDER` and checks that hiding the focused element lets the focus go, where it used to loop until the stack ran out. The gate runs it as `gui-focus`.

## Console wrap

`run_console_wrap_test.py` builds the in-game console's line storage from `jkQuakeConsole.c` with a test font and checks that a line wider than the screen is stored in pieces that fit, broken at spaces and indented, at a few window widths, and kept whole before the font or the screen is there. The gate runs it as `console-wrap`.

## JK Zone host tick

`run_jkzone_host_tick_test.py` builds the host screen's swap of a JK Zone host's own tick rate (`jkGUINetHost.c`) and checks that a JK Zone host gets it, 16 ms unless changed, that a change made there stays its own, and that the other connections' tick rate is put back untouched. The gate runs it as `jkzone-host-tick`.

## JK Zone lobby title

`run_jkzone_lobby_title_test.py` builds the lobby screen's labels and menu (`jkzone_gui.c`) with the menu renderer's hint-line update (`jkGUIRend.c`), moves the mouse onto and off each of the screen's elements, with and without a hint, and checks that the title and the other labels stay. The gate runs it as `jkzone-lobby-title`.

## Release check

`run_release_check_test.py` builds the rules the [release check](../../docs/RELEASE_CHECK.md) reads GitHub's answers by (`stdReleaseCheck.cpp`): the repository, tag and commit it puts in a URL, the latest release's tag and page, and what the comparison of this build's commit with the release's tag says. The gate runs it as `release-check`. With `--live REPO COMMIT STATE` it also asks GitHub itself about a commit, as the game does, which needs the network and libcurl; the gate leaves that out.

## JK Zone text

`run_jkzone_text_test.py` builds the `jkzone` console command's line splitter (`sithCommand.c`) and the lobby screen's list fitting (`jkzone_lobby.cpp`) with an uneven test font, and checks that console lines stay within 80 columns and list lines within their list's width. The gate runs it as `jkzone-text`.

## Engine subsystem tests

The resource and COG lifecycle tests link `sith_engine`, using the same headers,
objects and platform libraries as the game. They generate small fixtures in
separate build directories and need no retail assets, display or network peer.
There is no test-specific Python runner or extraction of production functions.

On a configured Linux or macOS development machine:

```sh
TARGET_BUILD_TESTS=1 cmake -S . -B /tmp/openjkdf2-tests -DCMAKE_BUILD_TYPE=Debug
cmake --build /tmp/openjkdf2-tests --target resource_test cog_test --parallel 2
ctest --test-dir /tmp/openjkdf2-tests --output-on-failure --no-tests=error
```

- `resource_lifecycle` loads generated BM files through the normal file and
  surface services, checks pixel rows, palette, transparency and frame metadata,
  writes and reloads them, and tears them down. It also loads MATs with several
  cels and mipmaps, checks texinfo bindings and packed pixel rows at different
  depths and widths, and rejects malformed layout/truncated pixel data through
  the public loader. Both success and failure paths use the real cleanup.
- `cog_lifecycle` parses generated COG files with the production compiler, binds
  them through the public thing-argument parser, executes message bytecode, and
  checks script-cache reuse with independent instance symbols and JK/MotS class
  policy. It frees the world and shuts down and restarts the COG subsystem in
  the same process across the JK/MotS cases. It also covers disabled/paused
  scripts, missing handlers, missing files and capacity exhaustion. Client pulse
  cases avoid sending a network message; this is not a remote-peer multiplayer
  test. Full-game restart or mode-switch behavior is not tested. On Linux x86-64
  it also loads two made-up scripts of an Infernal Machine level with the values
  that the level has for them, more than Jedi Knight's scripts can take. It checks
  that they stay off if one of them has a command that nobody knows, waits with one
  of them, and goes back to Jedi Knight.

The resource test uses the existing headless path to bypass GPU uploads. It
checks bitmap conversion metadata and colorkey behavior, but does not claim
converted SDL surface pixels: the SDL VBuffer conversion routine currently
returns its input surface. Rendering, retail equivalence and campaign behavior
are outside these subsystem tests. The resource suite requires the normal
desktop immediate-loading configuration, not the optional deferred/LRU mode.
The existing macOS rasterizer targets and
their platform restrictions remain unchanged. Fixed-point builds are excluded.
