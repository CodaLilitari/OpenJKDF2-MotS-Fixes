# OpenJedaii changelog

This file records behavior, compatibility, build, and validation changes made
for this fork.  Upstream history remains available in Git; this log describes
the fork-specific delta and the evidence used to justify it.

## 2027-01-02 · CTF starts and multiplayer room limits (`openjedaii-2027.01.02.1`)

- Joining or browsing a GameNetworkingSockets (GNS) room leaves the
  level's player starts intact. A four-player room on stock CTF still
  admits four players, and scripts on both sides still see all 32 starts.
  A room set to 32 on those maps keeps all 32 seats, including the playing
  host. The lobby, red and gold respawn masks keep their full range.
- The GNS room listing now reflects the number of usable seats on the
  current map. For example, stock M2 has 16 starts in a normal GNS match.
  JK Zone and campaign shared starts are unchanged.
- This completes the GNS part of [Vespera (Gemini Neon)'s original fix](https://github.com/CodaLilitari/OpenJedaii/commit/fd4f2c9ababc574975c9764d2d623797cb07aa8e).
  Thanks to Stormtrooper for the stock CTF reproduction.

## 2027-01-01 · Native Vulkan textures, level fog and Zone campaigns (`openjedaii-2027.01.01.1`)

- The Vulkan renderer can keep the full resolution of stock textures and
  JKGM replacement colors, cutouts and glow maps. It shares these images
  across raster, hybrid and path tracing, with mipmaps and a level memory
  budget. Devices without the needed features keep the previous tiles.
  Empty JKGM muzzle flashes no longer trigger an extra glow pass or
  overlay rays while the weapon is idle. When a flash is visible, Vulkan
  limits the extra work to the area that can contain the effect.
  [Texture settings and diagnostics](docs/MODERN_GRAPHICS.md#native-vulkan-textures).
- All three Vulkan modes now follow the [level fog profile](docs/level-fog.md).
  Linear and exponential fog respect the start distance, radial setting,
  opacity limit and emission attenuation. Sky and excluded materials use
  their own rules. The first-person weapon stays clear. The modern OpenGL
  world pass now reads the full profile too (#28).
- Desktop and browser players can play Jedi Knight and Mysteries of the Sith
  campaigns together over JK Zone v2 (#33). Campaign players need compatible
  v2 builds. Competitive play keeps its existing protocol.
- Calling `GetSurfaceAdjoin` on a solid wall returns `-1` instead of crashing
  the game (#27).

## 2026-12-31 · Bounded collision search stack (`openjedaii-2026.12.31.3`)

- Bound the static collision search stack in `src/Engine/sithCollision.c` and
  raise standalone depth from `4` to `16` via `SITHCOLLISION_MAX_STACK`
  (`src/engine_config.h`, `symbols.syms`) while preserving 4-slot layout and
  RAM footprints on legacy retail mmap and retro-homebrew targets:
  - Prevents `global-buffer-overflow` on `sithCollision_aNumStackCollisions`
    and its three companion stack arrays when synchronous collision chains
    (such as point-blank saber-deflection `FireProjectile` ping-pong or
    explosion/COG recursion) nest 4+ levels deep.
  - Guards all 13 stack-operating routines against overflow and underflow;
    `sithCollision_MoveThing` returns `0.0` at the stack ceiling to halt
    unbounded synchronous deflection recursion without wall-tunneling, and
    `sithCollision_HasLOS` / `sithCollision_CheckPathClear` fail closed
    (`return 0`) on overflow.
  - Adds the asset-free ASan/UBSan `collision-stack` host regression test
    (`src/Tests/collision_stack_test.c`, `src/Tests/run_collision_stack_test.py`)
    wired into `src/Tests/run_host_regressions.py` (50/50 groups passing).

## 2026-12-31 · Glow-only pack materials (OpenGL & Vulkan) and RBots/COG safety (`openjedaii-2026.12.31.2`)

- Draw JkGfxMod pictures that only glow without a black square across OpenGL
  GPU lighting (Modern and Ultra presets) and all three Vulkan modes (Raster,
  RT Hybrid, and Path-Traced GI). EMJK and JK Remastered give muzzle flashes,
  bolts and explosions an albedo factor of all zeros. The captured scene took
  that for "not set", so the empty flash was a dark box around the muzzle and
  every shot left a black square on the wall. Reported by Wushu Jedi.
  OpenGL composites zero-coverage emission additively with the translucent
  pass; Vulkan Raster excludes glow-only cards from the opaque G-buffer and
  composites them via a depth-tested additive HDR pass; Vulkan RT Hybrid and
  Path-Traced GI exclude them from opaque visibility, shadows, AO, GI, and
  Opacity Micromaps while additively accumulating fog-attenuated world and
  unfogged POV emission along primary rays before albedo demodulation.
- Guard COG `SetThingModel`, particle lifecycle, `jkSetWeaponMesh`, and
  `jkPlayer_SetMpcInfo` against union type confusion, dangling player info
  allocations, and overlapping self-copies found under AddressSanitizer with
  modded/bot scripts (such as RBots):
  - `SetThingModel` and `sithThing_SetThingModel` now require a valid
    `RD_THING_MODEL3` non-particle thing (and skip `sithDSSThing_SetModel`
    sync when no model changed).
  - `sithParticle_Update`, `sithParticle_Initalize`,
    `sithParticle_DestroyParticle`, and `sithParticle_Free` validate
    `renderData.type == RD_THING_PARTICLE && renderData.particlecloud` and
    reset `renderData.type = RD_THING_NONE` on free.
  - `jkCog_SetWeaponMesh` only allocates a `jkPlayerInfo` slot when the target
    is an actor or player.
  - `jkPlayer_SetMpcInfo` and `jkPlayer_SetPlayerName` skip overlapping
    self-copies to avoid C99 `strncpy`/`wcsncpy` undefined behavior.

## 2026-12-31 · Explosions with GPU lighting, and games with the original Jedi Knight (`openjedaii-2026.12.31.1`)

- Show explosions, smoke, sparks, Force effects and everything else that is a
  sprite or a particle cloud with GPU lighting, the Modern and Ultra presets
  and Vulkan. These pictures are drawn from a captured scene, which held the
  level, its 3DO models and lightsaber blades only. Reported by Wushu Jedi.
- Show the weapon in a player's hand in the same pictures. A lightsaber had a
  blade but no hilt and no hand, and guns were missing altogether. The weapon
  is a model of its own and was never captured. Reported by Wushu Jedi.
- Keep old menus from flickering through the character screen. Drawing the
  preview swapped the window once before the menu was drawn into it. With a
  driver that exchanges buffers, the screen then switched between the new
  picture and old ones, such as the character list opened before it. This also
  comes from upstream. Reported by Wushu Jedi.
- Play with people who use the original Jedi Knight. **DirectPlay TCP/IP (retail
  JK)** is a third connection beside Valve GNS and JK Zone, for joining and for
  hosting, on Linux, macOS and Windows x64. It comes from
  [upstream pull request 586](https://github.com/shinyquagsire23/OpenJKDF2/pull/586)
  and [OpenDPlay](https://github.com/CodaLilitari/OpenDPlay), now a submodule.
  [How to use it](docs/BINARY_RELEASES.md#play-with-the-original-jedi-knight)

## 2026-12-30 · Lighting performance and replacement textures (`openjedaii-2026.12.30.1`)

- GPU lighting reuses the material properties it infers from a name and
  surface flags. Detailed models in packs such as JK Enhanced could cause
  thousands of repeated searches per frame, even with PBR maps turned off.
  The engine still resolves animation frames and pack overrides as it draws.
- OpenGL loads optional effects when selected. Turning on GPU lighting
  alone no longer compiles every post-processing shader. Clearing the HUD
  and automap also takes less CPU time.
- Vulkan prefers memory the CPU can read through its cache, skips two
  copies when displaying SDR frames and builds ray geometry directly from
  the scene. This also improves Vulkan raster performance with rays off.
- Vulkan uses JKGM replacement colors and applies glow through the emissive
  map. A bright sign could turn the whole wall white. These replacements
  use 128 × 128 tiles. [Graphics details](docs/MODERN_GRAPHICS.md#lighting-performance).

### Other changes since December 27

- Show both of Jedi Knight's and Mysteries of the Sith's skies in the Modern,
  Ultra and Vulkan pictures as Classic does. They were painted on their faces
  like wallpaper, in stripes and small tiles. Lamps, ambient occlusion and
  smoothing over time treat a sky as far away now, water in Ultra mirrors it,
  and a [level fog](docs/level-fog.md) profile's `skyFogFactor` and
  `maxOpacity` count in Modern and Ultra. Classic is unchanged.
- Fly through an Infernal Machine level in this engine with `-indy --fly`, on
  Windows x64 and Linux x86-64. Rooms, textures, colored light, water, sky and
  fog match the game module's pictures from the same places.
  [Keys and options](docs/INDY.md#fly-through-a-level-in-this-engine).
  Clipping a face has room for 64 corners instead of 32. Jedi Knight,
  Mysteries of the Sith and DroidWorks draw as before.
- Walk through an Infernal Machine level as Indy with `-indy --walk`, in this
  engine and without an extra module, on Windows x64 and Linux x86-64. He runs,
  jumps, swims, dives and pulls himself out of the water at the game's own pace,
  with its camera behind him. The level's objects, people and animals are at
  their places. Climbing, the whip and weapons are still missing, so playing the
  game still takes the module.
  [Keys and options](docs/INDY.md#walk-through-a-level-in-this-engine).
- Run the scripts of Infernal Machine's first level, Canyonlands, in
  `-indy --walk` and `--fly`: its opening and other scenes with their cameras,
  voices and music, moving water, snakes, vultures, and treasure that Indy picks up
  with E. Space skips a scene. The sounds come out of the level files. The other 16
  levels need commands that this engine doesn't have yet, and say in the log which.
  [What is there](docs/INDY.md#what-this-mode-shows). Indy keeps his speed when he
  changes direction, slides along walls and doesn't walk up floors that are too
  steep. Jedi Knight, Mysteries of the Sith and DroidWorks run as before.
- Test a lightsaber where its swing is on every game step. The body was posed
  only once per drawn frame, so below the step rate the blade stood still in
  between and a quick cut could jump past its target. Between two stock
  players at 20 frames a second, 15 of 24 cuts landed before and 24 of 24 do
  now, as they already did at 59 frames a second. A drawn saber still blocks
  every cut from the front. With two sabers, both blades check their own
  joints using one body pose per step in JK and MotS. Damage, block chance,
  the network format and saves are unchanged.
- Keep a picture over 256 the same size at every distance. A 512 or 1024
  MAT with ordinary smaller sizes doubled or quadrupled as the player
  stepped back. Levels that store repeated copies to make up for it, such
  as the KOTOR Flight School and Naboo Hills ports, look as before.
  Sprites and lightsaber blades show such a picture once instead of 2x2
  times. [What to store in a large MAT](docs/mat-authoring.md#large-mats-with-several-stored-sizes).
- Added [Indy](docs/INDY.md) to the Windows x64 and Linux x86-64 player.
  Inspect v20 GOBs, v3 CNDs, directional sector connections and shared
  materials in the player. The optional `openjedaii-indy` build target
  adds windowed play and headless simulation through a separate Jones3DEX
  game module. Each of the 17 retail worlds was checked at startup.
- Play a [RED or Prism edit](docs/INDY.md#playtest-a-red-or-prism-edit)
  with `-indy --data GAME --file EDIT.cnd`. The header selects the mission.
  Read the file in place, preserve its resource name, use a separate profile
  and require confirmation from the game's file reader.
- Pass the explicit game folder to the first windowed setup check, so
  a new profile can open the selected level without reinstalling data.
- Fixed the Canyonlands opening returning to the cinematic camera. Delay
  the level-start autosave while the master COG finishes its one-millisecond
  startup yield. Keep the level scripts and normal save behavior intact.
- Recognize both slash styles in level-start save paths. This restores
  the scripted handoff to the player camera when loading an autosave
  by absolute path on Linux.
- MCP 1.7.0 adds `indy_inspect` and extends `indy_run` with direct map
  selection, camera and live material checks and gameplay-frame PNGs.
  [Test a RED or Prism edit](docs/OPENJKDF2_MCP.md#test-a-rebuilt-canyonlands-level)
  by digest without writing to the installation. Existing Jones3D EX
  headless configurations retain the opening test.
- Renamed OpenJKDF2-MotS-Fixes to OpenJedaii on GitHub and GitLab. The
  original release tags, executable names, profiles and save locations remain.
- Updated download, build and developer guides. The release check recognizes
  the former repository address and keeps custom destinations intact.
- Future Windows, Linux and developer kit archives use the OpenJedaii prefix.
- DroidWorks missions can use OpenGL. Tick **OpenGL graphics** in the game's
  setup screen. Software stays the default, and the droid workshop keeps it.
  All 15 missions show the same scene in both. GPU lighting and Vulkan are
  not available there yet. [Details](docs/MODERN_GRAPHICS.md#droidworks).
- MCP 1.5.0 and the Linux workspace can start [DroidWorks missions](docs/OPENJKDF2_MCP.md#droidworks)
  by name, observe charge and gravity, drive the test droid and capture frames.
  All 15 missions started and exited cleanly on one retail data set. A RED
  edit changed live Incline gravity from 4 to 5.25. Campaign completion and
  workshop progress are untested.
- DroidWorks missions can be won. Goals were read at the byte positions of
  the 32-bit program, so a 64-bit build never counted one, and no rank or
  reward came. Checked on Incline from the map to the saved profile. The
  status report shows the time the mission took.
- Starting a DroidWorks mission after giving one up no longer crashes. The
  follow camera kept a sector of the level that was gone.
- The paint tool in the droid workshop works. It read the color under the
  pointer from a picture that was never drawn.
- DroidWorks shows its ropes and laser beams. Added the script commands
  `addbeam`, `addlaser`, `getlaserid` and `removelaser`. Missions started
  by name give the test droid its real size.
- The catapults of DroidWorks throw. The script command
  `computecatapultvelocity` was missing. In mission 8 the crate dropped
  from the ramp and its goals were out of reach. The factory and the mine
  have catapults too.
- Calling a crate in mission 8 no longer crashes. The script's camera kept
  a sector of the drop-off level. As in the original, it now starts where
  the last camera stood.
- DroidWorks missions have their music. Each one plays from four of the
  disc's CD tracks and picks the next when one ends. Talks interrupt it, as
  in the original. Put your own Ogg files into `MUSIC`, from `Track2.ogg` to
  `Track13.ogg`. Missing tracks are skipped.
- Jedi Knight with `-dwCompat` keeps DroidWorks' real laser commands. Empty
  stand-ins had replaced them.
- Leaving a DroidWorks mission frees its help and speech boxes the way they
  were made.
- Native `-droidworks` accepts a flat four-archive installation. Fixed
  shutdown ordering, skipped JK autosaves in this mode and kept the header
  readable in older short-notice RED exports.
- MCP 1.4.0 adds `indy_run` and a single-call JSON CLI. The separate
  Jones3D EX headless runtime reached Canyonlands and reproduced the
  control and movement traces. [Setup and limitations](docs/OPENJKDF2_MCP.md#indiana-jones-and-the-infernal-machine).

## 2026-12-27 · Saves, shared profiles and sound effects

- Restore the movement type saved for each object, including level and
  script overrides. The save writer and record format are unchanged.
  [Upstream #334](https://github.com/shinyquagsire23/OpenJKDF2/issues/334)
- Keep strafe direction when sharing a profile or control preset between
  JK and MotS. New files record the game. For older files, translate only
  the exact opposite game's four default keyboard bindings. A deliberately
  reversed set identical to those defaults is ambiguous.
  [Upstream #245](https://github.com/shinyquagsire23/OpenJKDF2/issues/245)
- Apply the sound effects slider once in OpenAL, including queued sounds.
  A zero setting stays silent. Music volume is unchanged.
  [Upstream #313](https://github.com/shinyquagsire23/OpenJKDF2/issues/313)
- Checked save and reload, keyboard strafing, and restart sound levels
  in both games on native Linux builds. Added profile round trips to the
  host binding tests.

## 2026-12-26 · Positional audio

- Use the game's distance fade once. Credit to [smsithlord's OpenJKDF2
  PR #556](https://github.com/shinyquagsire23/OpenJKDF2/pull/556) and
  co-author Claude Opus 5.5. This removes the extra OpenAL rolloff while
  retaining source direction and the game's inner and outer radii.
- Start positioned sounds at their world coordinates and remember Doppler
  velocity before a source exists. Adapted from [Claude's change in Trist's
  OpenJKDF2 fork](https://github.com/tristamus/OpenJKDF2/commit/137087fc88fcce9e34121e55db04af08a93105c5).
  Local sounds continue to use listener-relative panning.
- Tested JK and MotS on Linux with 48 kHz stereo OpenAL Soft output.
  In JK level 18, all 50 traced third-person footsteps started at the
  player's position. With only the distance fix, all 49 control steps
  started listener-relative at zero. This addresses initial placement.
  The historical report about changing floor materials remains separate.

## 2026-12-25 · Mono sound placement

- Honor the pan value passed to OpenAL by PlaySoundLocal and the software
  mixer. Mono sounds now move between the left and right speakers, including
  when the game sets pan before playback. Stereo recordings and positioned
  3D sources keep their original handling.
- Tested in JK and MotS on Linux with a 48 kHz OpenAL Soft stereo output.
  The same mono cue at pan −0.35 and +0.35 changed from equal channels to
  about 8.18 dB separation in the requested direction. Center stayed balanced.

## 2026-12-23 · What playing both campaigns through turned up

Two scripted players, who can only press keys and move the mouse, went
through both campaigns
([campaign pilot](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/tree/red/campaign-pilot)).
This is what stopped them that wasn't their own fault, and what JKWeb's pull
requests had that this fork didn't.

Co-op campaigns

- A place becomes the party's checkpoint only if it stays where it is, and
  if the player who stood there goes 2.5 seconds without being hurt. Some of
  the old ones were deadly a second later, and the party came back there and
  died, over and over.
- Whoever dies twice in a row right where they came back, with no enemy
  about it, doesn't come back in that room again. Nobody comes back beside
  a teammate who is being pulled under.
- Players stay upright. After a start that leans, such as those on the
  falling ship, they walked aslant through the whole level and slid off
  slopes that they can climb in single player.
- A scene that ends with the host's death lets the guest go again.
- Force powers are rested when a level begins. One used seven minutes into
  a level didn't work for the first seven minutes of the next.
- In the escort ship's shafts each player loses and gets back their own
  weight, and a fan hurts the one who touches it.
- The secret lift of the upper temple comes back up for the other player.
- A player who comes back to life after a dark Jedi's death no longer
  crashes the host.
- A guest who has died once in a level isn't dead to the dark Jedi anymore.
  They let go of him at once, and never pulled the weapon out of his hand.

In every kind of game

- A lit wall at the edge of the screen could crash the game, about once in
  500 starts ([#571](https://github.com/shinyquagsire23/OpenJKDF2/pull/571) upstream).
- Without the movie files, a level's own scripts couldn't be opened anymore
  after some 15 movies in one session
  ([#572](https://github.com/shinyquagsire23/OpenJKDF2/pull/572) upstream).

From JKWeb

- Chat and saber messages with numbers out of range, and messages that only
  a save should hold, are left alone.
- A respawn mask counts for the starting places that JK Zone adds as well.
  In a capture-the-flag lobby on a level with 24 places somebody could start
  in a base.
- JK Zone: when the lobby stops answering in a match, the game opens a new
  connection after 8 seconds and takes its seat back. It could take minutes.
- Lit walls and models are a little cheaper to draw.

Checked with the 44 groups of host regressions (new: `jkweb-ports`,
`gob-handles` and `face-clip`), and with a Windows build after merging main.
With this code the two players have gone through Mysteries of the Sith and
through Jedi Knight's light side, each from the first level to the credits
on one connection. Jedi Knight's dark side was a run of its own, from
Level 15 and the vote to the credits. All of this was on Easy and at three
times the speed. The players' ammunition was topped up, and they always had
the rail detonator and the concussion rifle. The new lobby connection was
tried with `jkzone_probe` against a made-up lobby that stops answering.
Unverified: the real JK Zone, two computers over the Internet, and
campaigns played by people.

## 2026-12-23 · One level for a co-op host and guest

A campaign's guest now has the level that the host has. Part of this comes
from JKWeb's campaign branch. The rest turned up when two copies of the
desktop game were compared, level by level. Everyone needs the same build:
the co-op protocol is still version 1, but some messages read differently
([protocol](docs/JKZONE_COOP_PROTOCOL.md#55-stock-messages-that-read-differently)).

Joining

- A guest gets the level as it is by then. Doors, forcefields, switches
  and lifts no longer start over in their game, what the host's scripts
  have made isn't made twice, and whoever stands on a lift goes with it.
- What changes while a guest is being sent the level, or in the moment
  after their welcome, reaches them too. That goes for late joiners in
  every kind of game.
- Over a direct link the level arrives in some 1 to 5 seconds. At the old
  pace the first Jedi Knight level alone took 11.
- In Mysteries of the Sith a guest starts with the hero's Force powers,
  weapons and mana.

Playing

- Lifts, doors, water, sliding floors, flickering lights and conveyors go
  the same way in both games, and stop when the host's do.
- Enemies that a guest meets away from the host wake up. Guards on their
  rounds and enemies that a script puts somewhere are where the host has
  them. So are bodies and dropped items once they've come to rest.
- Both players see the scenes that a level begins with, such as those
  before Jedi Knight's bosses. They used to stand there and hear them.
- A level's secrets are counted once for the party. A guest who joins
  late keeps the ones that were found.
- A campaign no longer saves the host's difficulty in a guest's profile.

Leaving

- A finished campaign closes its game during the credits. The room stayed
  in the lobby, and the next campaign began with this one's equipment.
- Hosting another game over direct IP right after a player left could
  hang the host. That could happen in every kind of game.
- A player who leaves just as a level ends no longer holds up the others.

Also in single player and matches

- Doors, lifts and other things that point straight up keep their roll as
  they move, and in what other players are told of them.
- In Mysteries of the Sith a door that swings about a post no longer jumps
  onto it. Only levels made by players have such doors.
- After a Mysteries of the Sith match the next level starts by itself
  instead of waiting at the single-player score screen.

Checked with the 41 groups of host regressions (new: `coop-world`,
`mots-play` and `gns-connections`), and with
`src/Tests/run_coop_world_e2e_test.py`. That plays with two real games
without windows over direct IP on one Linux machine and compares every
thing, wall and room. All 25 Jedi Knight and all 14 Mysteries of the Sith
levels passed for a guest who comes late, for one who is there from the
start, and from level to level as each campaign goes
([all results](docs/COOP_LEVEL_COMPARISON.md)). Unverified: JK Zone's
public lobby, two computers over the Internet, Windows and macOS beyond
compiling, the picture on the screen, and a campaign played through by
people.

## 2026-12-23 · Full Windows build

- Let the bundled zlib target name its own headers. The JK Zone spectator
  feed has included `zlib.h` since 21 December, and the full Windows x64
  build, which releases use, stopped there. Linux and macOS builds went on
  with the system's header, which can be another version than the bundled
  library. They now use the bundled one too.

## 2026-12-23 · Players lit by the floor in JK levels with baked light, 16-bit cut-outs

- In a JK level with `ARCHLIGHTING` records, light players, weapons and
  pickups from the lit floor below them. They took one value for the whole
  sector before and stood nearly black in the sun. See-through world models
  take their record too. Solid ones already did, in color. This is
  tristamus' `ec0f0401` from the browser build, cherry-picked with its
  author. Stock JK levels carry no records and draw as before.
- With texture filtering on, ARGB1555 leaves and grilles no longer get a
  colored outline from hidden texels, and distant leaves stay solid.
- The Vulkan scene shows 16-bit pictures with red and blue in the right
  places, and measures pictures over 256 like the GL renderer does. They
  used to come out magnified two to eight times. It still draws the
  horizon sky as a flat picture; OpenGL projects it.
- Describe how a large MAT keeps its scale through its smaller sizes.
- Written for the 16-bit KOTOR Flight School and Naboo Hills ports, which
  give both engines the same level checksum. [Notes and handoff](docs/JK_BAKED_LIGHT.md)
- Add `scripts/compare_captures.py`, which draws the same Jedi Knight views
  with two builds and reports what changed. [Guide](docs/OFFSCREEN_CAPTURE.md#compare-two-builds)
- Evidence: 51 views of 11 stock JK levels are identical to the previous main
  with filtering off. With filtering on 50 are, and the other differs along
  one cut-out edge.

## 2026-12-23 · GetSurfaceAdjoin on a solid wall (`fix/get-surface-adjoin-solid-wall`)

- `GetSurfaceAdjoin` answers -1 for a surface that has no adjoin, as it
  already did for an adjoin that leads nowhere. It used to read through the
  missing adjoin, and the game crashed. Swoop scripts run into this on levels
  with solid faces that lack the collision flag `0x4`. The original JK 1.01
  has the same fault (`0x500110`), so a script for the original game must
  still check first.
- Evidence: the new `surface-adjoin` host group builds the function from
  `sithCogFunctionSurface.c` under ASan and UBSan. It asks about a doorway
  from both sides, a solid wall, no surface, and an adjoin that leads
  nowhere. With the old condition it stops at the wall. All 39 host groups
  pass. In a Linux build, a level script that asked about a doorway and a
  wall got 12 and -1. The build before the change crashed at the wall.

## 2026-12-23 · Level fog in the modern world pass (`fix/modern-pass-reads-fog-file`)

- The Modern and Ultra presets now use the whole [fog profile](docs/level-fog.md).
  They keep the opacity and sky settings from the sky rendering update,
  respect `radial` and `emissiveAttenuation`, and apply `skyMaterials` and
  `excludeMaterials` to walls, models, sprites and particles. The first-person
  model stays clear even if `start` is below zero. The blend stays in linear
  light, so partial fog still looks paler on a bright wall than in Classic.
- A new host regression draws a synthetic scene with the production pass
  and shaders on software OpenGL and reads 76 amounts of fog and glow
  back. A second one runs the hand-off from `sithRender.c` with the
  production fog module. Both are in the host gate. The change was not
  run in the game.

## 2026-12-20 · Co-op door respawns (`mots-fixes-2026.12.20.2`)

- When respawning beside a teammate, check for solid doors and crates
  between the player and each candidate position. On Nar Shaddaa the
  guest could otherwise spawn past the closed shuttle door and finish
  the mission. The two-player regression now covers this door and the
  raised cargo lift on the original map.
- Includes the opt-in TDiR SE profile and lighting support merged in #25.

## 2026-12-20 · Co-op campaign transitions and MCP 1.3.0

- Carry the host’s episode line on co-op mission completion. Several
  movies and levels share a mission number. Clients validate the level,
  filename and type before following the host’s branch. An old host
  without a line number keeps the client on its current step.
- Process Ready, movie skip and story votes during intermissions while
  ignoring late gameplay updates after the world unloads. Use readable
  Light Side and Dark Side labels with stock JK data.
- Run co-op loading scripts locally before the new roster exists. This
  prevents a slower client from forwarding the cargo ship power core’s
  loading message as an unassigned player.
- Reserve separate supported positions after a simultaneous wipe when
  terrain permits. The original start remains the fallback in tight areas.
- Arm enemies woken by damage outside the AI tick. The MotS two-player
  regression checks for a firing animation after the guest’s attack.
- MCP 1.3.0 adds paired graphics runs. The map now follows the current
  shared world, with the original launch map preserved as `startMap`.
- Campaign co-op remains experimental. Transition tests that signal
  mission success do not establish full campaign playability.

## 2026-12-19 · Shared multiplayer lobby (`mots-fixes-2026.12.19.3`)

- Host campaigns from Multiplayer or the main-menu Co-op shortcut. The
  shared Join Game list labels both modes, filters locally and keeps the
  provider's room IDs. The shortcut still lists campaigns only.
- Reject incompatible campaigns and mode changes before loading content.
  Report a failed GNS listener or unconfirmed JK Zone co-op room in the menu.
- Local Linux checks covered both campaigns through the mixed list and
  campaign shortcut, WebSocket relay play, routed direct IP and failed host
  starts. Public JK Zone compatibility and browser campaign play remain
  unverified. The MCP 1.1.0 package is built from this release's source.

## 2026-12-19 · MotS co-op weapons and MCP 1.1.0 (`mots-fixes-2026.12.19.2`)

- Initialize the starting inventory for the active Kyle or Mara class in
  MotS co-op. Both players see the hands and weapon for the mission.
  Joining Stronghold preserves the scripted disarm. A saber blade no
  longer appears over empty fists on the affected starts.
- [MCP 1.1.0](docs/OPENJKDF2_MCP.md#local-co-op-and-multiplayer-pairs)
  adds five tools to start, inspect, control, capture and stop a local
  host and client. Both games support co-op and regular multiplayer.
  Keep player builds separate from the Linux test engine with hooks enabled.
- Two-process tests covered Rebel Base, Palace, Stronghold and Dark Swamp
  in MotS, JK co-op and regular multiplayer in both games. Full campaign
  progression and Internet play remain unverified.

## 2026-12-19 · Campaign co-op and graphics options (`mots-fixes-2026.12.19.1`)

- Vespera's experimental **Co-op** menu is part of the main game for Jedi
  Knight and Mysteries of the Sith. Hosts pick the episode, level and rules.
  Players can vote on story choices and mark themselves ready between
  missions. Use matching desktop builds and keep backup saves while testing.
  [Hosting and joining](docs/BINARY_RELEASES.md#experimental-campaign-co-op)
- Vespera's optional renderers and per-player graphics settings are under
  **Setup → Display**. Classic OpenGL stays the default. The Windows x64
  package includes optional AMD FSR 3.1 libraries and experimental scRGB
  output for Vulkan gameplay on HDR displays.
  [Graphics options](docs/BINARY_RELEASES.md#graphics-options)
- The [local MCP server](docs/OPENJKDF2_MCP.md) supports inspection, capture
  and supervised play in a separate Linux developer build. Agent hooks stay
  off in player builds.
- Integrated Vespera's depth fog renderer with signed starts, a per-player
  checkbox on **Display → Lighting**, and [authoring guidance](docs/level-fog.md).
  The default is off. Profiles are supplied by mods or the player.
  The host test covers profile lookup, blending, toggles and level transitions.

## 2026-12-09 · Releases carry ready-to-run games (`feat/binary-releases`)

- Each published release now gets games for Windows x64 and Linux x86-64, built from its tag by the new `release-binaries.yml` workflow and attached as each finishes. Run by hand on a release's tag, the workflow builds that release's games again, and on a pull request that changes it, it builds and packages without attaching. [Playing a release build](docs/BINARY_RELEASES.md) says which file to take, where the game looks for Jedi Knight's data, and how to start it, with or without Mysteries of the Sith. macOS players build from source, as before.
- Windows: the retail-fidelity build's package, with its PE architecture, DLL closure and license checks, kept for the release through its new `package_artifact` input. It now carries `HOW-TO-PLAY.md`. Linux: `scripts/check_desktop_source_build.sh` builds it and the new `scripts/ci/package_release_linux.sh` packages it with the same license texts and notices, the source it came from, and a `SHA256SUMS.txt`. The script sets the game to look for `libGameNetworkingSockets.so` beside itself, since the build left its own directories there, and lists the system libraries and the glibc it needs. Each archive has a `.sha256` beside it on the release.
- The fork published source releases only until now, because some engine code's upstream comments say it came from OpenJones3D (AGPL-3.0) and that provenance question is still open. The maintainer has decided to publish binaries, as upstream OpenJKDF2 does with the same code. `RETAIL_FIDELITY.md` records that decision and the open question. The README, the build guide, the JK Zone joining guide and the release check's page now point players to the downloads.
- Evidence: `actionlint` passes the new workflow, and `shellcheck` the packaging script. Packaging a local Ubuntu 24.04 build gave a 16.7 MB archive with 35 license files, a game whose run path is `$ORIGIN`, and a `DEPENDENCIES.txt` that names the Ubuntu packages for OpenAL, GTK 3, libcurl, OpenGL and OpenSSL, and glibc 2.38. A program beside it, with the same run path, loaded `libGameNetworkingSockets.so` by name from another directory and found `GameNetworkingSockets_Init`. The workflow's dry run on the pull request built and packaged both games. The Windows package passed the retail-fidelity build's PE and DLL checks and carries `HOW-TO-PLAY.md`. The Linux package is 6 MB, its game's run path is `$ORIGIN`, every library resolves, and it needs glibc 2.38. Both packages' `SHA256SUMS.txt` check out.

## 2026-12-09 · A release check in place of upstream's updater (`feat/release-check`)

- When the game starts, a background thread asks GitHub's API for this fork's latest release, then has GitHub compare the build's commit with that release's tag. If the release has commits the build doesn't, a notice at the top left of the menus says so for ten seconds, and clicking it opens the release's page in the web browser. A build of the release or of a later commit shows nothing, and so does a check without an answer: offline, rate-limited, or a commit GitHub doesn't have. The notice waits for a menu, and only a menu's click opens the page, so neither comes up in a match. The console's new `update` command gives the answer at any time, `update check` asks again and `update open` opens the page. Nothing is downloaded: the fork publishes source releases. [Release check](docs/RELEASE_CHECK.md)
- Upstream's updater is no longer called. It asked shinyquagsire23/OpenJKDF2 for its latest release, and on Windows and macOS it offered to download that build whenever its version differed from the build's. On Windows a click put upstream's build in place of the fork's. Its `net_disableUpdates` and `net_testUpdate` switches now work for the release check, and `net_releaseRepo` names the repository to check (`CodaLilitari/OpenJKDF2-MotS-Fixes` by default). The check runs on Linux too, and not in captures, render probes or agent sessions.
- Evidence: the new `release-check` host group builds the check's rules from `stdReleaseCheck.cpp` under ASan and UBSan, and passes 117 checks. They cover the repository, tag and commit put into URLs, the latest release's tag and page, including drafts and pages off GitHub or under another repository, GitHub's comparison statuses and its error messages. Five changes to the rules each fail it: a build made after the release told it's missing it, any GitHub page taken as the release's, drafts taken, tags with slashes taken, and the comparison's first page, which lists the changed files. The live check asked GitHub about five commits: the release's own (current), main after it (current), an earlier commit and the previous release (both newer), and an unknown commit (no answer, as GitHub doesn't have it). A local Linux build compiled and linked the game without new warnings, and its `stdReleaseCheck.cpp` object, driven with stub engine functions, showed the notice once for an earlier commit and opened the release's page, showed nothing for the release's own commit, and stood down with `net_disableUpdates 1`, in a capture, with a malformed `net_releaseRepo` and without a commit.

## 2026-12-09 · JK Zone's lobby screen keeps its title (`fix/jkzone-lobby-title`)

- The **Lobby and chat** screen keeps its "JK Zone" title. Its menu named element 0, the title, as the menu's hint line, so the first time the mouse moved onto an element or off one, `jkGuiRend_UpdateDrawMenu` wrote that element's hint, which is none, over the title. The title was gone until the screen was opened again. The menu now has no hint line (-1), as the game's other menus without one have it.
- Evidence: Vespera found it while taking the screenshots for the joining guide. The new `jkzone-lobby-title` host group builds the screen's labels and menu from `jkzone_gui.c` with `jkGuiRend_UpdateDrawMenu` from `jkGUIRend.c`, under ASan and UBSan. It moves the mouse onto and off each of the screen's elements, with and without a hint, and checks after each move that the title and the other labels stay (26 checks). With the old menu it fails on the first move, with the title cleared.

## 2026-12-09 · Puppet trace for animation diagnostics

- On desktop builds with quality-of-life improvements, `OPENJKDF2_PUPPET_TRACE=1` prints the local player's puppet tracks once per update: the game time, then each active track's slot, KEY, status bits, weight, frame and priorities (`docs/PUPPET_TRACE.md`). Off by default, and nothing changes without the variable.
- Evidence: the Linux build that records the SBX Special Edition lightwhip tests ran a 60-second session with the trace on and printed 9,252 lines. They match the whip COG's `PlayKey` and `StopKey` timings, the 0.1 s fade-ins and 0.25 s fade-outs included. The trace found the cause of an arm whirl: the engine's Euler-angle cross-fade at the end of a stroke, between the stroke's last pose and the stance's first pose. The two poses were nearly the same rotation, written in different Euler forms.

## 2026-12-09 · JK Zone hosts tick as browser hosts do (`feat/jkzone-host-tick`)

- A desktop host on JK Zone has a tick rate of its own, 16 ms unless changed on the Advanced screen, which is the browser build's default. Each player then sends its position about 50 times a second. The original game's 180 ms, which it used before, sends about 5. In Vespera's combat test, browser players drew a desktop host 228 ms late, against 62 ms in a browser-hosted game, which used most of the 300 ms Hit what you see allows. Other connections keep their own tick rate, 180 by default: the host screen swaps JK Zone's in while it's the connection and saves it as `jkzoneTickRate`.
- Evidence: the new `jkzone-host-tick` host group builds the swap from `jkGUINetHost.c` under ASan and UBSan and checks 17 cases: the default, a change made on JK Zone, and the other connections' tick rate put back untouched. It fails with the old 180 ms default, with the other tick rate not put back, and with the swap made on every connection. All 25 host groups pass, and the Linux and Windows builds compile it without new warnings. Vespera then reran her two desktop-hosted runs on main 63a2cd49. The Advanced screen and the `tick` command showed 16 ms, and the browser got the host's position 50.5 times a second (5.1 before) and drew it 62 ms late (228 before), the same as a browser host. Every hit counted once, Hit what you see's claims were 0.00 off, and none was turned down.

## 2026-12-09 · Console wrapping, and JK Zone's direct links on macOS (`feat/console-wrap-macos-rtc`)

- The in-game console wraps a line wider than the screen onto several lines. Before, it ran off the right edge and lost its end. Each line is measured in the console's font at the HUD scale, and broken after a space when there's one in the second half of the piece; the rest is indented by two spaces. Scrolling counts the pieces as lines. Until the font and the screen are there, a line is kept whole.
- macOS builds make JK Zone's direct links by default, as Linux and Windows builds do. The WebRTC library, `libdatachannel.dylib`, goes in the app beside the game (`Contents/MacOS`), with `THIRD_PARTY_NOTICES.md` and the licenses of what's built into it in `Contents/Resources/licenses`. The universal app combines the two architectures' copies, and the source-build check requires the library on Linux and macOS. `-DOPENJKDF2_JKZONE_RTC=OFF` still leaves it out. On macOS the loader's second name for it is `libdatachannel.0.dylib`, the name libdatachannel gives itself there.
- The universal app's OpenSSL library is combined again. The combine step named `libcrypto.1.1.dylib`, but the build puts it in the app as `libcrypto.dylib`, so the universal app kept the arm64 copy, which an Intel Mac can't load.
- Evidence: the new `console-wrap` host group builds the three console functions from `jkQuakeConsole.c` with a test font, under ASan and UBSan, and checks nine cases at several window widths. With the old printing, which stored each line whole, it fails. All 24 host groups pass, and the Linux and Windows builds compile the changes without new warnings. In the branch's macOS CI build, libdatachannel compiled with Apple clang and went into the app. The desktop source-build check passed on the branch for Linux, macOS on arm64 and on Intel, and Windows: in both macOS apps the library is the right architecture and needs only the system's libc++ and libSystem, and the app passes the strict signature check. CI doesn't run the universal app's combine step, so its two changes were checked by reading.

## 2026-12-09 · JK Zone fixes from a live test (`fix/jkzone-test-findings`)

- A menu no longer loops until the stack runs out when the element it has focused is hidden. In the SDL2 build `jkGuiRend_RenderIdk2_alt` doesn't move the focus, so it redrew the hidden element, which called it again. A hidden element now gives up the focus (`jkGuiRend_UpdateAndDrawClickable`). JK Zone hit this two ways: chat dropping while the lobby screen's chat box had the focus, and the join screen hiding its password box after a mod restart left the focus on it. The lobby screen also gives the chat box the focus back when chat returns.
- After a level or mod download, JK Zone gives back the loading screen's window handler and progress callback, as `jkGuiTitle_LoadingFinalize` does. Kept, the handler painted the menus in the middle of the match with no menu to paint, which crashed at the first repaint.
- `jkzone_probe` checks the lobby's certificate against the bundle the game carries (`resource/ssl/cacert.pem`, built in), where its curl has no system store to fall back on: on Windows it couldn't verify jediknight.zone. On Linux it keeps the system's. `--cacert FILE` checks against another bundle.
- The lobby screen's lists fit their lines to the lists' width in their font. Chat lines were wrapped at 58 characters where about 46 fit, and lost their ends.
- The console's `jkzone` command breaks its lines at 80 columns. The console kept 127 characters of each, and at the default HUD scale shows about 104 across a 1280-pixel window and 83 across a 1024-pixel one. With `OPENJKDF2_JKZONE_DIRECT=0`, it says direct links are off instead of loading the WebRTC library to describe them.
- Evidence: Vespera's live test of `main` on Windows against jediknight.zone found these, with Windows Event Log records for the crashes. The new `gui-focus` host group builds the focus code with `SDL2_RENDER` and checks five cases; against the old code it fails with the hidden element redrawn 1001 times. The new `jkzone-text` group builds the console splitter and the list fitting with an uneven test font. Linux and Windows Release builds of all targets are clean, and the probe verified a local TLS lobby with `--cacert` and refused it without.

## 2026-12-08 · JKWeb's dual-saber helper (SBX Special Edition)

- With two sabers out, the weapon model is drawn a second time in the left hand, as JKWeb does: when a puppet's second weapon joint is a node named `*lhand`, it gets the same hilt, mesh blade and trail fans that SBX draws as the weapon. Both hilts slide along the hand so each fist holds its hilt by the middle, and with `JKFLAG_REVERSEGRIP` (0x200) both turn end over end, blade-down. Saber hits start and point where the blades are drawn. A puppet joint the model lacks (SBX's puppets put the staff's far blade on node 19, which skins made on the original skeleton leave out) is worked out from the template's model, instead of being read past the end of the joint matrices. These are JKWeb's own functions, with the fork's RGB saber rendering kept.
- `misc\keyretarget.dat`: a mod's recipe is read as JKWeb reads it, and only the `own` section's plain entries are honoured: the first key is loaded from the second key's file, under its own name. Nothing is built at load. Every other listed key loads from its own file, which is also what JKWeb does with a key it can't build. SBX Special Edition uses exactly this as its marker for an engine that draws a second saber, so its twin-saber stances (Boc, Academy, reverse grip) are offered here as in JKWeb. Engines without the marker, such as retail JK.EXE, keep them off and offer the two staffs.
- Evidence: the new `dual-saber` host group extracts the helper, the production matrix code it uses and the key swap. Under ASan and UBSan it checks which joints get a second hilt, the grip offsets and their cap, the reverse grip, missing-joint matrices and recipe handling, and it rejects four negative controls (any left joint, no parent pivot, a swapped key keeping its file's name, swapping keys JKWeb would change). A local Linux Release build compiled the changed files without warnings (that build left out GNS and JK Zone, which these files don't use). In a live single-player run of the jkdf2.net SBX Special Edition release on Nar Shaddaa, with a private test hook stepping the Sith saber stance, the key swap loaded `sbx_twin0.key` for `sbx_twin.key`, all five stances were reached, and Boc, Academy and the reverse grip each drew an SBX saber in both hands. The same copy without `keyretarget.dat` printed "No dual sabers in this game." and stayed on the two staffs.
- Credits: the helper and the recipe format are tristamus' 0BSD work in jkdf2mp (web-mp), written for the SBX dual sabers add-on.

## 2026-12-08 · JK Zone connection (`feat/jkzone-native-lobby`)

- Added **JK Zone (jediknight.zone)** as a second multiplayer connection next to Valve GNS. Desktop players join and host the site's rooms, playing alongside its browser players, and count in its lobby. The Linux, Windows and macOS builds include the connection by default. [JK Zone guide](docs/JKZONE.md)
- The join screen lists the site's games. It also has the lobby's address and a **Lobby and chat** screen with who's online and the site's room chat.
- A joiner gets the host's level and mod from the host before loading, as the browser build sends them. Original game files are referenced, never sent. A different mod restarts the game into the host's.
- Joiners make direct WebRTC links to their host through libdatachannel, loaded at runtime. Positions go over a fast lane that doesn't resend, and everything else goes through the lobby until a link is up.
- Added the browser build's netcodes 1 and 2: shared starting places, and the next level a host's playlist names.
- Added the browser build's optional hit rules, **Hit what you see**. Claims are checked against the target's record, and players are drawn from time-stamped updates. Swings and sounds play on the timeline, shots catch up to their real place, and the game answers clock pings and sends hit receipts. JK Zone hosts pick Classic or Hit what you see, with a hit reach, on the host screen.
- Ported fixes from the browser build: the resend bookkeeping in `sithComm`, players who rejoin with a reused id, item light sent as a float, and the sector `DSS_CREATETHING` reads. Also a guard for an attached face index the local model doesn't have, and angles sent from a normalized orient.
- Added `jkzone_probe`, which checks a lobby from a terminal, and `tools/jkzone/local_lobby.mjs`, which runs the lobby's own code locally. Two tests check the hit claim check and the playout buffer against the browser build's own cases.
- Credits: the protocol, both netcodes, the transfers, Hit what you see and the ported fixes are tristamus' 0BSD work in jkdf2mp. sithmartyr (mrself-de-struct)'s earlier GPL native client was used as prior art only, and none of its code is here.

## 2026-12-08 · A JK level's own colored surface light

- A JK-mode level that stores MotS-style four-channel surface rows (white, red, green and blue per corner) now draws its walls and its ARCH models from that stored color, as MotS levels are drawn under render flag 0x80. `sithRender_Open` notes such a level, and one predicate, `sithRender_WorldDrawsStoredRGB`, sets the color mode of the opaque and translucent world passes. Stock JK levels, MotS mode and the software renderer are unchanged. The World Between Worlds `-jkweb` MotS to JK episodes rely on it; JKWeb has the same change in review (web-mp pull request 200).
- Evidence: the `mots-lighting` host group runs both world passes, the level scan and the complete `sithRender_Open` and `sithRender_Close`, and rejects a control for each new decision. In captures of the fork, the converted Throne Room, Reactor, Vaporator and Freezer match their MotS originals in MotS mode (99.945 to 100% of the spawn view; the rest is pickups). MotS-mode Throne Room and Reactor, stock JK m2, m5 and m10, and the retail Gantry and Throne Room conversions are unchanged apart from animated pixels and m10's moving sky.

## 2026-12-02 · Native MotS integration

- Merged Shiny’s `master` through `81a6de8995ca`. The fixed-step clock now carries fractional milliseconds while giving control handlers, events and COGs the same simulated time.
- Integrated the renderer self-PR. Models preload their textured material cels, respect the texture-cache limit and preserve shared texture selection. Render probes preserve caller GL state and existing output files.
- Ported model and sound header validation, COG resource lifetime and relative-path fixes, and per-mesh validation in the texture-mode authoring tool.
- Repaired native control rebinding, second-joystick button masks, CTM and legacy preset handling, and MotS profile selection across restarts.
- Integrated the native roleplay branch with all 16 custom animations embedded. Optional mapper COGs and a GOB builder are in `mods/roleplay`. Whisper routing and default key bindings use the fork’s native chat and control paths.
- The opt-in Linux agent can observe moving PATH objects and selected COG scalars in a private session, alongside inventory and roleplay state. The standard desktop builds keep agent hooks disabled.
- Added production build checks and platform instructions for Windows x64, Linux x86-64 and both Mac architectures. [Desktop source release guide](docs/DESKTOP_SOURCE_RELEASE.md)

## 2026-12-01 (`feat/roleplay-mod`)

### OpenJKDF2-native Roleplay Mod, weapon-aware seated gunplay & companion pack

- Added an opt-in, runtime-toggleable (`rp_enabled`, default `1`) native
  roleplay subsystem (`src/Gameplay/jkRoleplay.c`, `jkRoleplayPure.c`) paired
  with `mods/roleplay/` (16 audited 18-node `ky.3do` `.KEY` animations, 6
  mapper toolkit COGs, `rp_binds.cfg`, and deterministic `build_rp_gob.py`)
  and full documentation in `docs/ROLEPLAY_MOD.md`.
- **Universal furniture & seated gunplay:** Zero-hardcoding Geoset-0 3DO
  seat/mattress/backrest solver handles off-center origins, both `+Y` and `-Y`
  backrest axes, multi-seat benches/couches, deep-couch knee clearance,
  cleaved world-architecture ledges, and toilet stand-up flushes while keeping
  all COG-linked doors/switches/movers (`numFrames > 0`) and wired chairs
  untouched. Sitting with fists, saber, or holstered weapon plays relaxed
  `rp_sit.key`; sitting with or switching to a gun (`2`–`9`) swaps to
  lower-body `rp_sit_armed.key` (`TYPE 0x0070`) with smooth ±90° torso/neck
  swivel (`sithActor_SetHeadPYR`) and live 1st/3rd-person firing on a single
  `SithThing` (replacing split-body clone dummy hacks like JKLE HQ's
  `sit_chair_cli.cog`).
- **Engine non-invasiveness & compatibility:** No new DSS wire packet IDs
  (`enum DSS_ID` unchanged), `.jks` save/quickload safety via
  `jkRoleplay_BeforeSave`/`AfterSave`/`OnLevelReset`, and deterministic
  static-world keyframe preloading (`0x8000 | idx`). Universal engine hooks
  and the 13 `rp*` COG verbs require a `feat/roleplay-mod` binary; pure
  stock-JK assets (`rp_jukebox.cog`, `rp_wardrobe.cog`, and all 16 `.KEY`
  files) remain reusable in retail JK / upstream OpenJKDF2 / JKDF2Web, and MP
  cross-play degrades safely (`DSS_CHAT` raw text visible, unknown static
  `DSS_PLAYKEY` indices ignored via `sithKeyFrame_GetByIdx` `NULL` guard).
- **Verification:** `run_host_regressions.py` **16/16** groups pass (including
  ASan+UBSan `roleplay-mod` host unit suite), 0-warning Release builds
  verified on both Windows x64 (MinGW-w64 13-posix, PE32+ DLL closure verified)
  and Linux x64 (`OPENJKDF2_AGENT_HOOKS=OFF`), and live multi-map visual QA
  passed (`exitCode: 0`) on unmodified Drazen Isle, Dralloc Hotel & Casino,
  Caesar's Palace, and JKLE HQ.

## 2026-10-28

### Current backpack capacity after upstream integration

- After integration of upstream #487, backpack capacity is 16 entries with
  `QOL_IMPROVEMENTS` and 12 without it. Creation, access and packet bounds follow
  the actual array capacity. The original 12-entry structure layout now applies
  only to builds without `QOL_IMPROVEMENTS`; the September record below describes
  the capacity and layout at that earlier revision.

### Coherent game clocks during fixed physics steps

- Synchronize the seconds game clock from the existing integer timestamp before
  each normal physics substep, then restore the outer-frame seconds value. COG
  and event consumers now observe coherent `GetGameTime` and `GetFlexGameTime`
  values. Preserve the existing integer scheduler, step count, truncation,
  carried remainder and consumer ordering.
- Production-linked ASan/UBSan tests pass in millisecond and microsecond time
  configurations, with independent negative controls for missing substep
  synchronization, missing outer-frame restoration and incorrect units.
- A native Windows JK single-player COG VM comparison recorded 40 pulse and
  40 sleep-resume samples per lane. Comparing integer milliseconds with flex
  seconds converted to milliseconds at a 0.01 ms tolerance, fixed-step baseline
  `6fa54630` disagreed in 40/40 samples for each handler; corrected `5f4270b0`
  disagreed in 0/40 for each. The unchanged baseline with fixed physics disabled
  (`bJankyPhysics=true`) also disagreed in 0/40 for each. The maximum corrected
  difference was 0.000031 ms, and no lane observed either clock move backwards.
- These ordinary timed native-fork runs validate the sampled clock consumers,
  not deterministic simulation, original-retail execution, connected
  multiplayer, or the reported swoop/vehicle movement issue. The existing
  integer scheduling and floating-point precision limits remain unchanged.

## 2026-09-09

### Multiplayer class/team models and author invitation

- Map native MotS personalities 1..4 to the four zero-based team-model rows.
  The old lookup shifted the first three classes and read past the 20-entry
  table for Soldier (4). Preserve personality 0's existing default-row behavior.
- Validate personality and team indices in both affected MotS packet handlers.
  Unsupported forced-team character updates use the existing fallback model;
  invalid team-change requests are rejected before changing player/team state.
  The adjacent JK model lookup now also rejects out-of-range team values.
- Correct the Soldier blue/green team-model order using the original MotS team
  documentation and model labels. Normal custom-skin selection is preserved.
- Add asset-free tests of the extracted production handlers and wire readers,
  including an old-index negative control under UndefinedBehaviorSanitizer.
  [The detailed record](docs/TEAM_MODEL_FIXES.md) separates these function tests
  from full gameplay and the still-open skin-list personality filtering issue.
- Explicitly invite OpenJKDF2's original authors, maintainers and contributors
  to reuse our original fixes with credit to Andrei Kiralv/Darkahn and
  Coda Lilitari (OpenAI Codex Interlocutor). Preserve existing licenses.

## 2026-09-08

### Bitmap conversion and release source identity

- Return immediately when `stdBitmap_ConvertColorFormat` receives a null bitmap,
  matching the existing null-input behavior of bitmap cleanup. Non-null bitmap
  conversion, frame ordering, metadata and color-key behavior are preserved.
- Add a portable native test that extracts the current production function and
  source types. It checks null input, unchanged formats, 8-bit no-op behavior,
  16-bit conversion orchestration and color-key metadata using explicit stubs.
  Removing the guard must produce an UndefinedBehaviorSanitizer failure.
- Honor the release workflow's paired `OPENJKDF2_RELEASE_COMMIT` and
  `OPENJKDF2_RELEASE_COMMIT_SHORT` environment values. Reject an incomplete pair,
  malformed full hash, or a short value that is not an 8-to-40-character prefix.
  Without either override, retain the existing Git lookup behavior.
- Add actual CMake-P tests for valid, invalid, mismatched and absent overrides.
  The Windows x64 workflow runs both new tests and gives source-checkout commands
  using the fork's current repository name.

### Backpack item lookup and bounds

- Backpack pickup now checks the descriptor for each stored inventory bin,
  rather than the backpack slot number. The old lookup could reject valid MotS
  items and converted-map treasure items, or admit items using unrelated flags.
- Creation, item access and packet serialization use the actual contents-array
  capacity (12 at that revision). The old creation guard allowed 16 writes into
  a 12-entry array.
  Invalid received counts are rejected before changing backpack item state;
  invalid stored inventory bin IDs are skipped before descriptor lookup.
- Added extracted-production-function regression coverage, including the DSS
  item packet cases, physical bounds and the original slot-lookup mutant.
  That September fix preserved the structure layout, item ordering and valid
  wire field order.
  Capacity limits can still exclude later items from an already-full backpack.

### Custom-model workarounds and JKGM texture upload alignment

- Consolidated the animation-domain guard, PNG alignment helper and historical
  MPC selection helper into
  `scripts/model-workarounds`, preserving their MIT licenses, synthetic fixtures
  and provenance. `docs/MODEL_WORKAROUNDS.md` distinguishes general retail
  KEY/3DO authoring constraints from the enhanced OpenJKDF2 PNG path.
- Normalize unpack alignment, row length and pixel/row skips around all three
  JKGM replacement-texture upload paths, restoring caller state on normal and
  early returns. This fixes tight RGB rows such as 1254 pixels / 3762 bytes
  without requiring an RGBA conversion, resizing or an asset change.
- Added a real surfaceless OpenGL regression with an unprotected negative
  control, 128 exact channel-byte readback cases, and state-restoration checks.
  Local Mesa testing passed; all three Python suites passed their executable checks
  (23 guard passes, 14 PNG passes and 9 MPC passes, plus one Windows symlink-privilege skip).
  The existing full Windows x64 workflow now runs these checks before building.
- The isolated local Windows x64 Release build passed using copied dependency
  caches. The new engine displayed the original problematic RGB image correctly
  in actual JK and MotS diagnostics under Wine/Xvfb/Mesa, without an asset conversion.
  GitHub Actions dispatch was unavailable because Actions was disabled for the
  account; local results are not presented as a CI run.
- Normalize malformed or over-limit PNG metadata rejected by Pillow into the
  helper's documented clean error response. Two added synthetic CLI tests check
  both report and conversion modes, unchanged source bytes, and no output files.
  The combined model-tool suite passed 48 cases with one Windows symlink-privilege
  skip; the original 47 cases remain included.

### Repeatable routing tests and multiplayer input evidence

- Added a portable native COG-locality regression runner and included it in the
  existing Windows x64 workflow's host test step. It extracts current source and
  generates temporary test artifacts; no game assets are required.
- Separate 75-second two-peer action runs verified saved SBX hotkeys through the
  normal control/COG path, including positive color cycling and the highest SBX
  activation function. Manowar's jetpack lifted, consumed fuel, cut off while
  airborne, lifted again and descended, with movement observed by the other peer.
  These bounded script/input/physics checks do not establish full mod or visual
  compatibility; remaining gates are recorded in MOD_COMPATIBILITY.md.

### Multiplayer player-script initialization

- Correct the MotS class-COG condition that adds local execution. Unflagged class
  scripts now execute on both peers; an explicit SERVER flag prevents the loader
  from adding LOCAL. Existing explicit LOCAL flags are preserved. JK is unchanged.
- A real two-process SBX comparison on stock MotS Freezer isolated the defect:
  both peers synchronized, but the old client player script had CLASS-only flags
  and received no starting weapons or shields. With the condition corrected,
  both player scripts had CLASS|LOCAL flags and both players received the expected
  source-defined inventory. Separate 60-second control and corrected runs retained
  logs, script flags, loaded personality parameters, inventory, and network state.
- Two further corrected 60-second Manowar-only pairs covered all four classes,
  matching their authored initialization, starting weapons and persistent
  inventory with stable peer synchronization. Input effects and full gameplay
  remain separate acceptance gates.
- The native startup/join adapter and read-only observations used for that test
  remain private evaluation tooling. They are not part of the shipped engine.
- A native harness compiled the actual class-binding case and both complete COG
  message-dispatch functions. It passed 30,766 assertions with UBSan across JK/MotS,
  authored flags, SP/host/client roles and message states; restoring the old
  condition made the harness fail. Script execution and transport are stubbed in
  this logic test, separately from the real two-peer runs.

### Mod startup and headless validation

- Load the static inventory before autostart creates/reads/writes its profile.
  Saved mod activation bindings were otherwise rejected as unregistered and
  discarded on writeback. Preserve explicit profile names and use ServerDed
  when GUI initialization has persisted an empty name.
- Skip the mission-briefing acknowledgment in headless sessions, retaining
  the normal loading-finalization cleanup.
- Keep the initial SDL/GL bootstrap window hidden for headless launches;
  preserve inherited Windows log streams and safely reject invalid/non-console
  input handles. Interactive startup behavior is preserved.
- Make GL depth-buffer clearing a no-op in headless mode. An exception report
  confirmed a null framebuffer read through POV rendering before this guard.
- Built a full MinGW 13 Windows x64 evaluation executable. Separate SBX-MotS 3.0
  and Manowar 3 v1.0 hosts each survived 60 seconds on the stock MotS Freezer
  multiplayer map with advancing simulation. Full mod compatibility remains
  unproven; see MOD_COMPATIBILITY.md for evidence and remaining acceptance gates.

### Fork identity and attribution

- Renamed the fork to OpenJKDF2-MotS-Fixes after checking prior community use
  of OpenMOTS for upstream's MotS support. The name identifies the upstream
  engine and the scope of these fixes without claiming a new engine.

- Named the bugfix fork OpenMotS, with a Windows x64 and MotS retail-fidelity
  focus while retaining JK support.
- Added credit to Andrei Kiralv/Darkahn and Lilitari (OpenAI Codex Interlocutor)
  for the original fork fixes, and invited upstream merging or cherry-picking
  with attribution. Existing upstream credits and license terms are preserved.
- Expanded the human-facing collaborator credit to Coda Lilitari (OpenAI Codex
  Interlocutor) and clarified that it does not identify a separate GitHub
  account. Git author and committer metadata continue to use Andrei's identity.
- Updated both the README and its generation template so regeneration retains
  the fork introduction. Labeled upstream release and issue links explicitly.
- This update changes documentation and repository identity only; the engine
  behavior and `openjkdf2-64` executable/build target are unchanged.

## 2026-08-18

### Fixed

- Corrected the retail-default MotS inventory bindings.  F2, F3, and F4 now
  select `ACTIVATE19`, `ACTIVATE18`, and `ACTIVATE17`; Jedi Knight retains
  `ACTIVATE16`, `ACTIVATE15`, and `ACTIVATE14`.  The two mappings were verified
  directly against the official JK and MotS demo executables.  Existing player
  profiles are not rewritten; create a profile or use **Restore Defaults**.
- Corrected JkGfxMod texture-signature fallback.  A signature-only metadata
  match previously selected an empty path-cache entry instead of the matching
  signature-cache entry.  Signature identity now takes precedence over the
  OpenJKDF2 path fallback, matching JkGfxMod and distinguishing JK/MotS
  textures that share a filename.  Duplicate signature claims retain the first
  material, matching JkGfxMod's map behavior.
- Restored MotS's 32 retail inventory activation slots while preserving JK's
  20.  The shared handler and registration code had hardcoded JK's limit, and
  one translated pointer bound processed an unintended 21st JK entry.  Both
  paths now use exact indexed, mode-aware bounds; save/network widths remain
  selected by their serialized version.

### Build and tests

- Added a fork-only full MinGW Windows x64 workflow.  It verifies PE32+ AMD64
  architecture, non-system DLL closure, source/submodule provenance, hashes,
  and the compiler/toolchain record.  It does not upload the resulting binary.
- Grouped the MinGW static runtime archives so their circular references are
  resolved by current linkers.  This restores x64 cross-build compatibility
  with MinGW-w64 13, whose `libmsvcrt.a` math wrappers can call back into
  MinGW runtime archives after a single-pass link has already scanned them.
- Added host-side regression tests for JK/MotS default inventory bindings and
  20/32-slot capacity, plus JkGfxMod path/signature lookup, signature
  precedence, first-claim behavior, and non-mutating cache misses.
- Added a distribution/provenance record and third-party notice inventory for
  the Windows x64 evaluation package.

### Licensed-data validation

- Preserved the Steam Jedi Knight installation and a verified US 1.0 MotS disc
  image as read-only sources, then created separate clean and mutable test
  lanes outside the repository.
- Built implementation commit `a857b632` in full Release configuration with
  MinGW-w64 13.  The resulting `openjkdf2-64.exe` has SHA-256
  `C9B403134D65BF27FC3398B6E30D94E4AD24CECFD63FB1AA5CD4F6671381799E`;
  an independent PE parser confirmed COFF machine `0x8664` and PE32+ magic
  `0x020B` for the executable and all three packaged runtime DLLs.
- Ran fresh twenty-second headless smoke tests against clean JK Steam and MotS
  US 1.0 retail-data copies.  Both processes remained in their main loops until
  the harness stopped their exact PIDs.  OpenAL and GameNetworkingSockets came
  from the isolated x64 runtime directories, while `WINMM.dll`, `KERNEL32.dll`,
  and `msvcrt.dll` resolved from `System32`.  There was no crash report,
  assertion, missing GOB/GOO error, fatal error, or exception; the only log
  output was the pre-existing UNI declared-line-count diagnostic.
- Re-hashed both clean baselines after the runs.  Their deterministic manifest
  digests remained
  `4DA0D81CCD14FD5352B4A94DEF0BE2425A59450F18DD4C98A2635BE99C466149`
  (JK) and
  `751111429BCAAD8524BB1D71216C4644D438A1471B46CBDCC9EB5441D4F9B0C`
  (MotS), proving that validation changed only the disposable lanes.  Earlier
  interactive validation reached playable Nar Shaddaa rendering and rendered
  MotS's opening New Republic Base sequence.  Full-campaign, multiplayer,
  save-compatibility, and long-soak testing remain open.

### Patch and mod triage

- Did not apply the Desktop unofficial-patch bundle to either clean lane.  Its
  changes are unsigned 32-bit replacement retail executables (including CD
  check changes), not source patches for OpenJKDF2's 64-bit implementation.
- Kept MotS+ and Jedi Knight Remastered assets out of the retail baseline and
  repository.  They are useful as isolated mod-compatibility test corpora, not
  as retail behavior references.
