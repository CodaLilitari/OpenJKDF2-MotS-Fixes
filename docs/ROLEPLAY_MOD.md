# OpenJKDF2 Roleplay Mod — User & Mapper Guide

An **OpenJKDF2-native Roleplay Mod** for *Star Wars Jedi Knight: Dark Forces II* (JKDF2) designed to work **out of the box on unmodified classic multiplayer roleplay maps** — including **Drazen Isle** (`town.gob`), **Dralloc Hotel & Casino** (`DRALHOTL.GOB`), **Caesar's Palace** (`caesars.gob`), **Jedi's High School**, **JKrpg – Barons Hed**, and **Manticeville RPG** — without clobbering map-bundled `kyle.cog` scripts or editing `.jkl` files.

---

## 1. Architecture, Compatibility & Installation

### Does This Fundamentally Change the Engine?
**No — the engine changes are strictly additive, non-breaking, and runtime-toggleable (`rp_enabled 0` disables the entire subsystem).**
- **Unchanged wire protocol & save format:** Zero new DSS packet IDs were added (`enum DSS_ID` is untouched). RP chat (`/me`, `/say`, `/ooc`, `/roll`, `/pa`) rides standard `DSS_CHAT` (`arg1 = -1` raw text), and poses use standard `DSS_PLAYKEY` over 64 reserved static-world keyframe slots (`0x8000 | idx`). Before writing any `.jks` savegame, `jkRoleplay_BeforeSave()` stands the player up and restores sector lighting so save files stay 100% vanilla-compatible.
- **Unchanged stock gameplay & map scripts:** Vanilla `SITH_SURFACE_COG_LINKED` and `SITH_TF_CAPTURED` doors, switches, casino consoles, Drazen Isle's custom `kyle.cog` and secret sliding bed (`#79`), and JKLE HQ's 8 wired council chairs (`#108–115`) always execute first untouched.
- **Self-contained code footprint:** All logic lives in two isolated C files (`src/Gameplay/jkRoleplay.c`, `src/Gameplay/jkRoleplayPure.c`) connected via minimal guarded call sites across existing engine modules (all **16/16** host regression groups pass).

### Compatibility Matrix (Vanilla JKDF2, Upstream OpenJKDF2, JKDF2Web & Cross-Play)

Because the universal map-agnostic features rely on C hooks (Activate fallback, Geoset-0 3DO geometry solver, slash-command chat intercept, `rp_sit_armed.key` lower-body layering + `sithActor_SetHeadPYR` torso yaw, and 13 new `rp*` COG verbs), **`rp_mod.gob` is NOT a standalone drop-in mod for unmodified retail JK 1.01, unmodified upstream OpenJKDF2, or unmodified upstream JKDF2Web.** Here is the exact breakdown:

| Client / Target | Universal Engine RP Features (`/sit`, Activate furniture, seated gunplay, `/me`, `/time`, 13 `rp*` verbs) | Pure Stock-JK Assets in `rp_mod.gob` (`rp_jukebox.cog`, `rp_wardrobe.cog`, 19 `rp_*.key` files) | Multiplayer Cross-Play With `feat/roleplay-mod` Peers |
| :--- | :--- | :--- | :--- |
| **`OpenJKDF2-MotS-Fixes` (fork main — Windows, Linux, macOS)** | **Full support** (Windows x64 MinGW & Linux x64 Release verified; 0 warnings, 16/16 host regressions pass) | **Full support** (auto-mounted via `mods/rp_mod.gob` or `-path`) | Uses existing multiplayer messages. Live two-client whisper and duel acceptance remains open. |
| **JKDF2Web / Emscripten WASM compiled *from* `feat/roleplay-mod`** | **Portable C support** (`jkRoleplay*.c` uses zero Win32/POSIX-only APIs; WASM build from this branch is not yet live smoke-tested) | **Full support** (when `rp_mod.gob` / keys are bundled in virtual FS) | **Full parity** when running the `feat/roleplay-mod` WASM build |
| **Unmodified upstream OpenJKDF2 / upstream JKDF2Web** | **Not active** (C hooks & `rp*` verbs are absent; `mods/rp_mod.gob` mounts harmlessly without crashing) | **Reusable** — `rp_jukebox.cog`, `rp_wardrobe.cog`, and all 19 `rp_*.key` files work if referenced by a map/JKL | **Safe partial cross-play** — RP chat (`/me`, `/ooc`, `/roll`, `/pa`), positions, and seated blaster projectiles (`DSS_FIRE`) work cleanly; `sithKeyFrame_GetByIdx()` safely returns `NULL` on unknown static `rp_*.key` IDs (no crash, remote peers just stay in stock standing pose) |
| **Vanilla / Retail `JediKnight.EXE` 1.01** | **Not compatible** (requires `feat/roleplay-mod` engine binary; the 4 `rp*`-verb toolkit COGs require OpenJKDF2) | **Reusable** — `rp_jukebox.cog` & `rp_wardrobe.cog` compile with 0 errors/0 warnings in strict retail JK mode; all 19 `rp_*.key` files use standard 18-node `ky.3do` `.KEY` syntax if wired in a retail JKL | **Safe partial cross-play** (via `jk-cross-server` / DirectPlay): sees RP chat lines and gunfire cleanly; unknown static `DSS_PLAYKEY` indices are safely ignored |

### Why Core RP Lives in OpenJKDF2 C
Classic JKDF2 RP maps frequently ship custom `cog/kyle.cog` files (for example, Drazen Isle adds 8 treasure-map `SetInvFlags` lines to `cog/kyle.cog`, and JKLE HQ ships its own `kyle.cog`). Overriding `kyle.cog` in a global mod GOB breaks map-specific scripts and still hits retail JK's 4-track puppet limit, tight JKL keyframe tables, lack of chat/input hooks, and split-body dummy hacks (like JKLE HQ's `-52.6 JKU` `sit_dummy.3do` workaround).

Instead, the OpenJKDF2 Roleplay Mod splits cleanly into two layers:
1. **Native Engine Subsystem (`src/Gameplay/jkRoleplay.c`, `jkRoleplayPure.c`)**: Universal Activate-to-sit/sleep, weapon-aware seated gunplay with ±90° upper-body aim swivel, 15 pose/emote states, RP slash & console commands, walk/holster/peace modes, 3rd-person orbit & photo camera, universal door locks, dynamic time-of-day lighting, credit wallet, live skin switcher, prop spawner, HUD prompts, and 13 new COG verbs.
2. **Companion Asset Pack (`rp_mod.gob` / `mods/roleplay/`)**: 19 custom `3do\key\rp_*.key` animations for the stock 18-node `ky.3do` rig (compatible with all 28 `misc/models.dat` multiplayer skins), 6 drop-in mapper toolkit COGs (`cog\rp_*.cog`), and ergonomic keybind presets (`rp_binds.cfg`).

### Installing & Running
- **Players:** Start the engine with your licensed game data. The build embeds all 19 KEY animations. Mappers can build the optional `mods/roleplay/rp_mod.gob` and place it in the game’s `mods/` directory to load the six toolkit COGs.
- **Loose development folder (`-path`):** Pass `-path mods/roleplay` (pointing to the folder containing `3do/key/rp_*.key` and `cog/rp_*.cog`).
- **Disabling at runtime:** Run `rp_enabled 0` in the console (`~`) or set `"rp_enabled": false` in `openjkdf2_cvars.json`.
- **Quick-bind RP hotkeys in-game:** Press `T` (chat) and type `/rpbinds` (or open the Quake console with `~` and type `rp_binds`).
- **Building from source:** Because `CMakeLists.txt` discovers `src/*/*.c` via `file(GLOB ...)` without `CONFIGURE_DEPENDS`, run `cmake -B <build_dir>` once to reconfigure any pre-existing build directory after pulling `src/Gameplay/jkRoleplay*.c`.

---

## 2. Universal Activate-to-Sit & Activate-to-Sleep

Walk up to almost any chair, sofa, couch, bench, barstool, toilet, bed, or elevated ledge on **any unmodified JKDF2 map** and press **`Activate` (`Space`)**:

- **Zero-Hardcoding Geoset-0 Furniture Solver:** Inspects the 3DO's Geoset-0 mesh & hierarchy bounds automatically:
  - Finds exact seat/mattress height from the largest upward-facing horizontal polygon (`fn.z > 0.90`).
  - Fixes off-center JED-exported 3DO origins automatically (such as Caesar's Palace `couch.3do` and `chair.3do` or Drazen Isle `comchair1.3do`).
  - Auto-detects backrest/headboard orientation from the upper-35% vertex centroid — getting **both** LucasArts stock `-Y`-facing chairs (`sofa.3do`, `chair3.3do`, `chair3m.3do`, `chr4.3do`, `chair2.3do`, `toilet2.3do`) **and** custom JED `+Y`-facing furniture (`couch.3do`, `chair.3do`, `comchair1.3do`, `cumfychair.3do`) right without per-map tables.
  - **Multi-Seat Benches & Couches:** On wide furniture (`> 0.22 JKU`, such as `sofa.3do`, `caesars:couch.3do`, and `drazen:bench.3do`), projects your approach/aim point onto the long axis so multiple players can sit side-by-side.
  - **Beds:** Aligns your head smoothly onto the pillow (`+Y` on stock `bed.3do`) with torso head-pitch bending disabled so your back rests flush on the mattress.
- **Weapon-Aware Seated Gunplay & ±90° Upper-Body Swivel:**
  - Sitting with **Fists (`1`)**, **Lightsaber (`0`)**, or **Holstered (`/holster`)** plays relaxed full-body `rp_sit.key` (hands resting on thighs).
  - Sitting with any **gun/ranged weapon (`2`–`9`)** equipped — or pressing `2`–`9` while already seated — dynamically swaps to lower-body-only `rp_sit_armed.key` (`TYPE 0x0070`, priority `2`/`6`) layered beneath stock `kystand2.key` and `kyfire.key` / `kyfirebg.key`, letting you draw, aim, and fire cleanly from any chair, sofa, bench, or ledge without standing up! Pressing `1` (Fists) or `/holster` relaxes back to `rp_sit.key`.
  - Moving the mouse or turn keys while seated (when Orbit Camera is off) smoothly swivels your upper body ±90° (`headPYR.y` split 75% torso / 25% neck), rotating both 1st/3rd-person cameras and projectile aim rays cleanly in sync. Weapon firing is blocked only while holstered or lying asleep (`POSE_SLEEP`).
  - `stdAgent` telemetry exposes `"seatedArmed"` (bool) and `"headYaw"` (degrees) inside `"roleplay"`.
- **World-Architecture Elevated Ledge Fallback:** Activating a non-COG-linked upward surface elevated `0.032–0.110 JKU` above your standing floor with clear headroom sits you on cleaved stone benches, booths, and counters (such as Drazen's plaza benches and Barons Hed's 29 cleaved benches).
- **Strict Activate Precedence (Never Breaks Map Scripts):**
  - If already seated/sleeping/posing, pressing **`Activate`**, **Jump**, or **any movement key** cleanly stands you up at your saved safe `exitPos` and restores your prior camera, collision, and eye offset.
  - Vanilla COG-linked surfaces and captured doors/elevators/switches/movers (`moveType == SITH_MT_PATH` or `numFrames > 0`) ALWAYS execute first — preserving Drazen Isle's secret sliding bed (`#79` in `sec=1135`), hotel doors, security cameras, wardrobes, and Caesar's/Dralloc casino machines.
  - **Toilet Bonus:** Captured toilets (`toilet2.3do` / `soundpot` / `toilet` / `shitter` wired to `wavcons.cog` in Dralloc Hotel & Caesar's Palace) let you sit cleanly on Activate and trigger their flush sound when you stand up!

### Tested Iconic RP Map Highlights
| Map | File | Works Out-of-the-Box |
| :--- | :--- | :--- |
| **Drazen Isle** | `town.gob` (`jkl/town.jkl`) | Cafe & Gaming Lounge `minichair3`, Resort Lounge `sofa`, Town Square multi-seat `bench`, Resort Hotel `bed`s, Boat Captain `comchair1`, cleaved plaza benches, `/time night` ("Drazen Isle at Night"), while preserving custom `kyle.cog` and secret sliding bed `#79`. |
| **Dralloc Hotel & Casino** | `DRALHOTL.GOB` (`jkl/dralhotl.jkl`) | Main Lobby `sofa`s, Casino Bar `barstool`s, Restaurant `chair04`, 6 Guest Room `bed`s, Penthouse double `bed`s, and `soundpot` toilets (sit + stand-up flush). |
| **Caesar's Palace** | `caesars.gob` (`jkl/caesars.jkl`) | Rooftop VIP multi-seat `couch`es (off-center origin + `-Y` backrest), Restaurant `chair3`, Lounge `chair04`, VIP custom `chair`, Hotel Suite & Master Suite `bed`s, and restroom stall `toilet`s. |
| **JKLE HQ** | `JKLEHQ.gob` (`jkl/jklehq.jkl`) | All 22+ unwired furniture items including Bridge `captchair.3do`, Dormitory `chair2.3do`, `chair04`, `chair3`, and `bed`s (relaxed with fists, armed ±90° gunplay with guns) while leaving SM Sith Lord's 8 COG-wired council chairs (`#108–115`, `sit_chair_cli.cog`) untouched. |

---

## 3. Slash Commands (`/cmd`) & Console Commands (`rp_*`)

Type `/command` in **in-game chat (`T`)** (works in both single-player and multiplayer!) or type the matching `rp_*` command in the **Quake console (`~`)** / keybinds.

### Performances

Use these commands in a session with Roleplay enabled by the host. Type the slash form in chat or use the console binding. Neither command can start while dead or in a duel.

* **`/taunt`** or **`rp_taunt`** cycles through a chin lift, a dismissive turn and a double challenge. The current skin can add a three-clip voice cycle. Unvoiced skins gesture silently. Taunts produce no chat, local echo or cooldown messages. Wait 2.5 seconds between calls. A new skin starts its own cycle on the next eligible call.
* In **Setup → Controls**, bind **Taunt (Roleplay)** and **Flourish (Roleplay)** separately. Both start unassigned. Press once per action. Holding a button does not repeat it. The multiplayer host must enable Roleplay. Chat and the console take priority over both buttons.
* Stand still with your weapon ready. Movement, combat and weapon changes interrupt the gesture. Only the torso, neck and head are keyed, preserving both hands on two-handed weapons. If all puppet tracks are busy, the voice can still play. Use matching builds on all peers for the new animations.
* **`/flourish`** or **`rp_flourish`** plays the move for the equipped weapon. Stand still with a free animation track. Move, change equipment or repeat the command to cancel. Allow 1.25 seconds between starts. The display does no saber damage. A mod without a matching move reports that locally.

Use the same pack on every machine. The sender chooses a preloaded static sound or KEY and uses the existing sound or animation messages. The tables do not transfer assets or introduce a new packet type. Use space-separated rows, one per line, and filenames of at most 31 characters including the extension. Examples for a mod with a saber in inventory bin 10 follow.

| Optional pack file | Example row | Meaning |
| --- | --- | --- |
| `misc/taunts.dat` | `hero.3do one.wav two.wav three.wav` | One row per model, up to 256 rows. Preload all three sounds in the static world. |
| `misc/taunts.dat` | `@grip.3do hero.3do` | An optional grip model shares the named skin’s clips and cycle. Each alias points directly to a voice row. The first matching row wins. |
| `misc/flourish.dat` | `10 @hero.3do spin.key` | Up to 128 rows. For the bin, `@model.3do` wins over a matching `class.pup`, then `*`. First valid match at the winning specificity wins. |
| `misc/flourishfx.dat` | `spin.key 18 4 1` | KEY, frame, operation and stage. Use `6 0` for off, `4 1` and `5 2` for successive display stages. Start and end off, with at least three strictly increasing cues. |
| `misc/flourishsnd.dat` | `spin.key 18 2` | KEY, frame and sample index 0–3. Leave at least 18 frames between sound cues. |

Each cue file supports 512 rows, up to 64 display cues or 32 sounds per KEY. Cues follow the active animation frame. A stalled frame cannot retrigger a sound. An expired cue is skipped. The weapon's **local** inventory COG receives trigger 1414 with the operation, stage or sample, 1414 and the actor index as parameters. Operation 7 requests a swing sample. The mod supplies the fan visuals and sound bank. Malformed cue schedules disable the affected cue set.

### Poses & Emotes
| Chat Slash Command | Console Command | Description |
| :--- | :--- | :--- |
| `/sit` | `rp_sit` | Sit on the nearest chair/sofa/bench/ledge in front of you, or fall back to sitting cross-legged on the ground. |
| `/sitground` | `rp_sitground` | Sit cross-legged directly on the floor (`rp_sitground.key`). |
| `/sleep` | `rp_sleep` | Lie down supine on a nearby bed or directly on the ground (`rp_sleep.key`). |
| `/stand` | `rp_stand` | Stand up cleanly from any locked pose/emote. |
| `/emote <name>` | `rp_emote <name>` | Play any emote by name (`bow`, `wave`, `salute`, `drink`, `smoke`, `cheer`, `clap`, `dance`, `meditate`, `kneel`, `lean`, `surrender`, `sitground`, `sit`, `sleep`). |
| `/bow`, `/wave`, `/salute`, `/drink`, `/smoke`, `/cheer`, `/clap` | `rp_emote <name>` | One-shot emote shortcuts. Upper-body emotes (`wave`, `salute`, `drink`, `smoke`, `cheer`, `clap`) layer seamlessly **while seated** on chairs or barstools! |
| `/dance`, `/meditate`, `/kneel`, `/lean`, `/surrender` | `rp_emote <name>` | Persistent/looping full-body RP pose shortcuts (break on movement, Jump, or `/stand`). |

### Roleplay Chat, Dice & Identity
| Chat Slash Command | Console Command | Description |
| :--- | :--- | :--- |
| `/me <action>` | `rp_me <action>` | Third-person narrative action (`* <RPName> <action> *`), broadcast cleanly via `DSS_CHAT` (`arg1=-1`). |
| `/say <text>` | `rp_say <text>` | In-character local speech (`<RPName> says: "<text>"`). |
| `/w <player name>: <text>` / `/whisper <player name>: <text>` | `rp_whisper <player name>: <text>` | Send a whisper to one connected player using their in-game name. Names containing spaces are supported. |
| `/shout <text>` | `rp_shout <text>` | Loud wide-area shout (`[Shout] <RPName>: <text>`). |
| `/ooc <text>` | `rp_ooc <text>` | Out-of-character chat (`[OOC] <RPName>: <text>`). |
| `/pa <text>` | `rp_pa <text>` | Drazen-style Public Announcement broadcast (`[PA] <RPName>: <text>`). |
| `/roll [NdM[+K]]` | `rp_roll [expr]` | Tabletop RP dice roller: `/roll` (1d20), `/roll 100` (1d100), `/roll 2d6`, `/roll 3d8+2`. Displays individual rolls and total. |
| `/rpname <name>` | `rp_name <name>` | Set your persisted In-Character display name (stored in CVAR; use `/rpname` in chat `T` to preserve mixed case since the Quake console `~` lowercases CVAR input). |
| `/rptitle <title>` | `rp_title <title>` | Set an optional role/title badge (e.g., `Bartender`, `Mayor`, `Jedi Master`; use `/rptitle` in chat `T` for mixed case). |

### Stance, Immersion, Camera & World Tools
| Chat Slash Command | Console Command | Description |
| :--- | :--- | :--- |
| `/walk` | `rp_walk` | Toggle persistent RP walk speed (0.5× gait even when Always Run is enabled). |
| `/holster` | `rp_holster` | Toggle weapon holster: disables active lightsaber blade, hides POV & world weapon mesh, switches to unarmed stance, and blocks firing until unholstered or weapon select `1`–`9`. |
| `/peace` | `rp_peace` | Toggle pacifist / safe-zone damage immunity. |
| `/cam` / `/orbit` | `rp_cam` | Toggle 3rd-person wall-collided mouse-orbit camera around your character (ideal while seated or emoting). |
| `/photo` | `rp_photo` | Toggle HUD & RP prompts visibility for clean machinima / RP screenshots. |
| `/lock` / `/unlock` | `rp_lock` / `rp_unlock` | Lock or unlock the door you are looking at (blocks activation while locked with `"Door is locked."`). |
| `/knock` | `rp_knock` | Knock on a door with audible/narrative feedback (`* <RPName> knocks on the door *`). |
| `/skin [name\|next\|list]` | `rp_skin [...]` | Cycle through `misc/models.dat` multiplayer skins or switch to a named `ky*.3do` live in-game. |
| `/credits` | `rp_credits` | Display your persisted RP credit balance. |
| `/pay <name> <amount>` | `rp_pay <name> <amt>` | Reports that transfers are unavailable. Each peer stores its own wallet, so this command leaves both balances intact. |
| `/givecredits <amount>` | `rp_givecredits <amt>` | Adjust/grant credits (GM / sandbox economy helper). |
| `/time <preset\|0..24\|reset>` | `rp_time <arg>` | Real-time Day/Night ambient & tint controller (`dawn`, `day`, `dusk`, `night`, hour `0..24`, or `reset` to restore original level lighting). Makes **Drazen Isle at Night** work live! |
| `/spawnprop <type\|list>` | `rp_spawnprop <type>` | Spawn furniture/props (`chair`, `sofa`, `bed`, `barstool`, `bench`, `table`, or loaded template) in front of you. |
| `/delprop` | `rp_delprop` | Delete the last spawned RP prop. |
| `/rpbinds` | `rp_binds` | Apply ergonomic default RP single-key hotkeys (saved to `openjkdf2_binds.json`). |
| `/rphelp` | `rp_help` | Print the in-game RP command quick reference. |

---

## 4. Default Hotkeys (`rp_binds.cfg`)

Running `/rpbinds` (or `rp_binds` in console) replaces any custom bindings on the nine shortcut keys with the defaults from [`mods/roleplay/rp_binds.cfg`](../mods/roleplay/rp_binds.cfg):

| Key | Command | Action |
| :---: | :--- | :--- |
| **`Space`** *(stock)* | `Activate` | Context-aware Sit on Chair/Sofa/Bench/Ledge or Sleep on Bed (press again or move to stand up) |
| **`N`** | `rp_sit` | Sit on nearby furniture or cross-legged on ground |
| **`B`** | `rp_sleep` | Lie down on nearby bed or ground |
| **`M`** | `rp_walk` | Toggle persistent RP walk speed |
| **`H`** | `rp_holster` | Toggle weapon holster / unarmed stance |
| **`P`** | `rp_cam` | Toggle 3rd-person orbit camera |
| **`J`** | `rp_emote bow` | Respectful Jedi bow |
| **`I`** | `rp_emote meditate` | Lotus meditation pose |
| **`L`** | `rp_emote dance` | Cantina dance loop |
| **`U`** | `rp_emote wave` | Friendly wave (layers cleanly while seated!) |

> **Note:** OpenJKDF2's built-in `bind <key> <command>` accepts single-character keys (excluding `,`, which `sithCommand_CmdBind` treats as a token delimiter) and automatically persists them in `openjkdf2_binds.json`. See [`mods/roleplay/rp_binds.cfg`](../mods/roleplay/rp_binds.cfg) for additional optional binds (see the commented examples in the file).

---

## 5. Custom `.KEY` Animation Suite (`3do\key\rp_*.key`)

All 19 animations target the stock **18-node `ky.3do` hierarchy** (nodes `0..17`, zero slot-18+ collisions) and work across all **28 stock `misc/models.dat` player skins**. They preload deterministically into reserved static-world slots (`0x8000 | idx`, with standalone `rdKeyframe_LoadEntry` fallback) so they work on **every map** regardless of JKL `sizeKeyframes` limits and replicate in multiplayer via `DSS_PLAYKEY`.

### Lower-Body Layered Armed Sit (`TYPE 0x0070`, Priority `2` / HighPri `6`, Flag `0x04`)
- `3do\key\rp_sit_armed.key` — Keys only root/hip/leg nodes (`0, 2, 3, 4, 8, 9, 10, 14`) at `SIT_HIP_BOTTOM_Z = -0.040 JKU`, leaving `node 1`, `k_torso`, arms, neck, and head free for stock `kystand2.key`, `kydrawgn.key`, and `kyfire.key`/`kyfirebg.key` so seated players can aim ±90° and fire guns on a single `SithThing` with zero waist gap or leg pop.

### Full-Body Poses & Emotes (`TYPE 0xFFFF`, Priority `4` / HighPri `6`)
| File | PlayKey Flag | Alignment / Behavior |
| :--- | :---: | :--- |
| `3do\key\rp_sit.key` | `0x04` (hold) | Smooth sit-down; `k_hip` underside aligned to `SIT_HIP_BOTTOM_Z = -0.040 JKU`. |
| `3do\key\rp_sitground.key` | `0x04` (hold) | Cross-legged floor sit; floor contact `-0.120 JKU`. |
| `3do\key\rp_sleep.key` | `0x04` (hold) | Supine flat sleep; back flush at `SLEEP_BACK_Z = -0.120 JKU`, head `+Y`, feet `-Y`. |
| `3do\key\rp_meditate.key` | `0x00` (loop) | Lotus Jedi meditation with gentle breathing rhythm; floor contact `-0.120 JKU`. |
| `3do\key\rp_kneel.key` | `0x04` (hold) | Formal one-knee kneel; floor contact `-0.120 JKU`. |
| `3do\key\rp_lean.key` | `0x04` (hold) | Casual arms-folded cantina lean; floor contact `-0.120 JKU`. |
| `3do\key\rp_dance.key` | `0x00` (loop) | Seamless looping cantina groove; feet grounded at `-0.120 JKU`. |
| `3do\key\rp_surrender.key` | `0x04` (hold) | Hands-up surrender pose; floor contact `-0.120 JKU`. |
| `3do\key\rp_bow.key` | `0x28` (once + fade) | Respectful Jedi/martial arts bow and return to stand. |

### Upper-Body Layered Emotes (`TYPE 0x000F`, Priority `5` / HighPri `7`, Flag `0x28`)
These animate upper-body joints only so they **layer cleanly over `rp_sit.key`** — allowing seated patrons to wave, drink, smoke, salute, cheer, and clap without standing up!
- `3do\key\rp_wave.key` — Friendly right-hand wave
- `3do\key\rp_salute.key` — Crisp salute
- `3do\key\rp_drink.key` — Cantina mug/glass sip (also triggered by `rp_bartender.cog`)
- `3do\key\rp_smoke.key` — Cantina puff gesture
- `3do\key\rp_cheer.key` — Double-arm celebratory cheer
- `3do\key\rp_clap.key` — Enthusiastic clapping

The three `rp_taunt*.key` gestures use upper-body priorities 6 and 8. They animate nodes 15–17 without keying the arms or weapon.

---

## 6. OpenJKDF2 Native RP COG Verb Reference

Mappers building custom OpenJKDF2 RP levels can call these 13 native verbs directly from COG scripts:

| Verb Signature | Returns / Semantics |
| :--- | :--- |
| `int rpGetPose(thing player)` | Active pose ID: `0=NONE`, `1=SIT`, `2=SITGROUND`, `3=SLEEP`, `4=MEDITATE`, `5=KNEEL`, `6=LEAN`, `7=DANCE`, `8=SURRENDER`, `9=EMOTE`. |
| `int rpSetPose(thing player, int poseId)` | Places `player` into pose `poseId` (`0..8`; `0` stands up). Returns `1` on success, `0` on failure. |
| `int rpPlayEmote(thing player, int emoteId)` | Plays emote `1=bow, 2=wave, 3=salute, 4=drink, 5=smoke, 6=cheer, 7=clap, 8=dance, 9=meditate, 10=kneel, 11=lean, 12=surrender, 13=sitground, 14=sit, 15=sleep`. |
| `int rpSitOnThing(thing player, thing target)` | Runs the Geoset-0 solver on `target`, saves safe `exitPos`/camera state, snaps `player`, and enters `SIT` or `SLEEP`. Returns `1` on success, `0` if unrecognized. |
| `int rpStandUp(thing player)` | Cleanly stands `player` up to saved `exitPos` and restores camera/physics. Returns `1` if stood up. |
| `int rpIsHolstered(thing player)` | Returns `1` if `player`'s weapon is currently holstered, else `0`. |
| `void rpSetHolster(thing player, int state)` | Holsters (`1`) or unholsters (`0`) `player`'s weapon. |
| `int rpIsWalking(thing player)` | Returns `1` if RP walk toggle is active, else `0`. |
| `void rpSetWalk(thing player, int state)` | Enables (`1`) or disables (`0`) RP walk speed mode. |
| `int rpGetCredits(thing player)` | Returns `player`'s current RP credit balance. |
| `int rpAddCredits(thing player, int delta)` | Adds `delta` (positive or negative, clamped `>= 0`) to `player`'s credit balance and returns the new balance. |
| `void rpSetTimeOfDay(flex hour)` | Applies real-time day/night lighting for `hour` in `[0.0, 24.0]`; pass `< 0.0` to reset to original map lighting. |
| `void rpSetPeaceMode(int enabled)` | Enables (`1`) or disables (`0`) safe-zone / pacifist damage immunity. |

---

## 7. Mapper COG Toolkit (`mods/roleplay/cog/`)

Six clean, modular, `jk-mots-cog-workshop`-compliant COGs are included in `mods/roleplay/cog/` (and packed into `rp_mod.gob` under `cog\`):

| COG File | Compatibility | Purpose & Highlights |
| :--- | :--- | :--- |
| [`rp_jukebox.cog`](../mods/roleplay/cog/rp_jukebox.cog) | **Pure Stock JK 1.01 + OpenJKDF2** *(0 RED errors/warnings)* | Multi-track cantina jukebox (1–6 tracks), Next & Stop buttons, album cover MAT cel cycling (`0=Off`, `1..6=Track`), area chat announcements, and clean `shutdown:` audio stop. |
| [`rp_wardrobe.cog`](../mods/roleplay/cog/rp_wardrobe.cog) | **Pure Stock JK 1.01 + OpenJKDF2** *(0 RED errors/warnings)* | Multiplayer-synced 10-outfit changing rack (`flags=0x240` + `SendTrigger`). Fixes Manticeville `clothes1.cog`'s remote-player identity bug by applying `SetThingModel` to GUID-translated `GetSenderRef()` + silent late-join resync in `join:`. |
| [`rp_furniture.cog`](../mods/roleplay/cog/rp_furniture.cog) | **OpenJKDF2 RP Native** | Drop-in controller for up to 4 custom furniture things (`seat0..seat3`), supporting custom local `(right, forward, up)` offsets, facing overrides, multi-seat bench/sofa slot projection (`1..4` seats), custom poses (`SIT`/`SITGROUND`/`SLEEP`/`MEDITATE`), and seat sounds. |
| [`rp_hotel_door.cog`](../mods/roleplay/cog/rp_hotel_door.cog) | **OpenJKDF2 RP Native** | Claimable/rentable private hotel suite door combining Drazen `suite_sr.cog` (interior privacy lock + exterior Occupied/Vacant MAT swap) and Shelva `buyroomhotel.cog` (credit rental via `rpGetCredits`/`rpAddCredits`), with visitor door knocking, lease expiry, tenant-death/disconnect auto-vacate, and jam-safe `arrived`/`blocked` door movement. |
| [`rp_bartender.cog`](../mods/roleplay/cog/rp_bartender.cog) | **OpenJKDF2 RP Native** | Interactive cantina bartender / counter serving 5 randomized Star Wars drinks (Corellian Ale, Jawa Juice, Spotchka, Blue Milk, Lum), credit payment, layered `rpPlayEmote(player, 4)` (`rp_drink`) usable while seated on barstools, optional minor heal, and cantina banter. |
| [`rp_safezone.cog`](../mods/roleplay/cog/rp_safezone.cog) | **OpenJKDF2 RP Native** | Multi-sector peace & holster safe zone (up to 8 adjoined sectors `zone0..zone7`) calling `rpSetHolster`, `rpSetPeaceMode`, and optional `rpSetWalk`. Checks `GetThingSector(player)` on `exited:` so crossing internal doorways inside a multi-sector lobby never flickers or spams messages, and resets cleanly on `killed`/`newplayer`/`shutdown`. |

### Example JKL `SECTION: COGS` Integration Snippets
```text
# 1. Pure-JK Cantina Jukebox (4 tracks, album MAT display on surface 142)
0: rp_jukebox.cog  24 140 141 142 4 01cantinaband02.wav 00industrialamb01.wav 00river01.wav 00rumbleamb01.wav 01cantinaband02.wav 01cantinaband02.wav lgclick1.wav 0.9 1.5 6.0 1 0.5

# 2. Pure-JK MP-Synced Wardrobe Rack (10 stock ky*.3do skins, sequential cycle)
1: rp_wardrobe.cog  31 -1 1 8801 10 0 ky.3do kyA10.3do kyA9.3do kyH4.3do kyA12.3do kyM13.3do kyA16.3do kyA17.3do kyA18.3do kyE6.3do activate02.wav 0.6

# 3. OpenJKDF2 Private Hotel Suite (50 credits, 5-min lease, status monitor on surface 88)
2: rp_hotel_door.cog  42 85 86 87 88 2.0 4.0 50 300.0 df_door2-1.wav activate01.wav deactivate03.wav punch01.wav beep2.wav crpickup01.wav

# 4. OpenJKDF2 Cantina Bartender (10 credits per drink, +5 HP refresh)
3: rp_bartender.cog  55 92 10 2.5 5.0 bactause01.wav crpickup01.wav beep2.wav

# 5. OpenJKDF2 Multi-Seat Custom Bench (3 seats spaced 0.09 JKU apart, pose=SIT)
4: rp_furniture.cog  60 -1 -1 -1 1 3 0.09 0 0.0 0.0 0.06 0 16metalcreak01.wav 1

# 6. OpenJKDF2 3-Sector Lobby Safe Zone (holster + peace mode, keep holstered on exit)
5: rp_safezone.cog  10 11 12 -1 -1 -1 -1 -1 1 1 0 0 activate04.wav deactivate04.wav
```

> **JKL Parameter Ordering Note:** Every COG file header lists its externally bound symbols in exact declaration order. Remember that Sith ignores `='...'` default initializers on `vector` symbols (which is why `rp_furniture.cog` exposes `flex offsetRight/offsetForward/offsetUp` instead of a defaulted `vector`).

---

## 8. Building & Verifying `rp_mod.gob`

Use the deterministic packager [`mods/roleplay/build_rp_gob.py`](../mods/roleplay/build_rp_gob.py):

```bash
# Full reproducible build (requires all 19 3do/key/rp_*.key + 6 cog/rp_*.cog)
python3 mods/roleplay/build_rp_gob.py --manifest mods/roleplay/rp_mod.gob.manifest.json

# Verify an existing GOB (checks GOB v0x14 header, canonical backslash paths,
# non-overlapping spans, SHA-256 roundtrip, plus red-agent archive cross-check)
python3 mods/roleplay/build_rp_gob.py --verify-only mods/roleplay/rp_mod.gob

# Partial COG-only build during development before .key files exist
python3 mods/roleplay/build_rp_gob.py --allow-missing-keys --output /tmp/rp_cogs_only.gob
```

---

## 9. Static Validation & Companion Tooling Fixes (`RED` & `blender-sith`)

All 6 COGs were checked with both **RED** (`red-agent cog-compile <file> jk --strict` & `cog-check`) and **`jk-mots-cog-workshop`** (`cog_workshop.py --offline inspect --target jk`):

| COG | `red-agent cog-compile jk --strict` | `cog_workshop.py inspect --target jk` |
| :--- | :--- | :--- |
| `rp_jukebox.cog` | **PASS** — `0` errors, `0` warnings (`672` code words, `38/256` symbols, `4/32` handlers) | **PASS** — `0` findings, `0` warnings |
| `rp_wardrobe.cog` | **PASS** — `0` errors, `0` warnings (`515` code words, `39/256` symbols, `6/32` handlers) | **PASS** — `0` findings, `0` warnings |
| `rp_furniture.cog` | `0` warnings, `0` syntax/retail errors; passes strict with `--extra-verbs` for the 4 `rp*` verbs (`rpgetpose`, `rpsetpose`, `rpsitonthing`, `rpstandup`) | `0` warnings; exact same 4 `rp*` verbs |
| `rp_hotel_door.cog` | `0` warnings, `0` syntax/retail errors; passes strict with `--extra-verbs` for the 2 `rp*` verbs (`rpgetcredits`, `rpaddcredits`) | `0` warnings; exact same 2 `rp*` verbs |
| `rp_bartender.cog` | `0` warnings, `0` syntax/retail errors; passes strict with `--extra-verbs` for the 3 `rp*` verbs (`rpgetcredits`, `rpaddcredits`, `rpplayemote`) | `0` warnings; exact same 3 `rp*` verbs |
| `rp_safezone.cog` | `0` warnings, `0` syntax/retail errors; passes strict with `--extra-verbs` for the 4 `rp*` verbs (`rpisholstered`, `rpsetholster`, `rpsetpeacemode`, `rpsetwalk`) | `0` warnings; exact same 4 `rp*` verbs |

### Upstream Tool Fixes Landed During Development
1. **[`CodaLilitari/RED@fix/cog-preflight-and-vector-defaults`](https://github.com/CodaLilitari/RED/tree/fix/cog-preflight-and-vector-defaults)** (`2246824c`, **202/202** CTest PASS): Fixed all 5 `RED 0.9.0` COG preflight/compiler bugs discovered while validating these scripts — hex/numeric literal splitting (`0x80` → `x80`), 6 missing `cog.l` keywords (`else`, `do`, `break`, `continue`, `goto`, `stop`), missing JSON report payload on `cog-check --strict` exit 5, quoted `X == 0` `vectorDefaultIgnored` suppression (`'0.0 0.0 0.06'`), and added `--extra-verbs` / `--extra-verb` support for OpenJKDF2 extension verb allowlists.
2. **[`CodaLilitari/blender-sith@fix/keylint-cli-and-joint-policy`](https://github.com/CodaLilitari/blender-sith/tree/fix/keylint-cli-and-joint-policy)** (`90d4404c`, **504/504** core + **117/117** companion + **828/828** Blender 5.1.2 app tests PASS): Added `python3 -m sith.audit.keylint` CLI entrypoint, resolved the `JOINTS 18` vs `joints_64` contradiction in `modelBinding.py`, and added `replaceDrivenTracks=True` to `keyImporter.importKey` for layered upper-body emote previewing.
