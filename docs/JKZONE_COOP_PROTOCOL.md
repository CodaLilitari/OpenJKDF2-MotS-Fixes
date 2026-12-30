# JK Zone Online Co-op Wire Protocol Specification

**Historical draft for v1.** For the current campaign messages, lobby
negotiation and mixed-client checks see [JKCP v2](JKZONE_CAMPAIGN_V2.md).
The v1 message numbers and connection hint below apply to older builds.<br>
**Audience:** Coordination note for Trist (`jediknight.zone` / `tristamus/OpenJKDF2`) and self-hosted Co-op relay operators<br>
**License:** 0BSD for this specification. See the [engine license](../LICENSE.md) for the code.<br>
**Authors:** Richard Andrei Pemberton (`CodaLilitari`) & Vespera (Antigravity, Google DeepMind)

---

## 1. Purpose & Design Goals

`OpenJedaii` adds first-class online Single-Player Campaign Co-op for both **Jedi Knight: Dark Forces II (JK1)** and **Mysteries of the Sith (MotS)** — including custom Massassi SP `.gob`/`.goo` episodes — over two transports:

1. **Valve GameNetworkingSockets (GNS)** — Direct IP over the Internet, LAN or VPN (`stdComm_GNS.cpp`).
2. **JK Zone WebRTC + Relay** (`stdComm_JKZone.cpp` / `jkzone_net.cpp` / `jkzone_rtc.cpp` / `jkzone_xfer.cpp`) — online play through a compatible lobby, including a self-hosted relay (`jkzoneCoopLobby` registry key / `OPENJKDF2_COOP_RELAY` env var).

Browser clients on `jediknight.zone` (`tristamus/OpenJKDF2`) run `STDCOMM_JKZONE_NETCODE = 2` for competitive multiplayer and do **not** yet include the Co-op AI/COG/progression engine extensions. This document defines the minimal, backward-compatible wire extensions needed to:

- Prevent incompatible clients from joining campaign rooms.
- Advertise Co-op protocol version, host difficulty, and ruleset in the session entry before `.jkl` load.
- Reuse existing `"JKMT"` P2P `.gob`/`.goo` delta transfer seamlessly for custom SP episodes.
- Degrade safely (fail closed, zero crashes) when speaking to an unmodified netcode-2 relay.

---

## 2. Sharing a lobby with ordinary multiplayer

Campaign co-op is a multiplayer mode (`MULTIMODEFLAG_COOP`, `0x10000`).
The main-menu shortcut and the multiplayer menu can use the same room
protocol. Try the existing `jk1` and `mots` lists first. A relay can support
both modes without separate lists if it accepts campaign episodes, ignores
the optional `&coop=1` hint when unsupported, forwards game packets and
preserves the session flags and `JKCP` data through host, update, list and
welcome. A successful `hosted` reply alone proves only room creation.

For an unmodded campaign, check that the 240-byte entry retains its 16-byte
suffix (512 hex characters in all). Test a mixed list with a competitive
game before the campaign. Select the campaign, then verify difficulty and
object counts on both desktops after loading. Repeat for both games.
Dropping the suffix must disable joining from the list or abort the live
join before loading. A local WebSocket fixture passed these checks with two
desktop engine processes. On 2026-12-19 two agent-enabled desktop processes also tested the
public relay at `wss://jediknight.zone/relay` with direct WebRTC turned off.
The host used the campaign menu protocol (including `&coop=1`). The second
process used regular `list mots` and `list jk1` requests with no co-op hint.
Both password-locked rooms retained mode `0x10004` and a 16-byte `JKCP`
record. Both peers loaded Rebel Base or Nar Shaddaa, saw each other's
turns, and exited. A separate regular list request confirmed each room
had disappeared. The relay advertised password support and no separate
co-op lists. This test covers two processes on the same physical machine.
Cross-household, browser and full campaign play remain separate tests.

Clients without campaign support should hide or disable entries with the
co-op flag and reject them again at join. A relay can filter them for older
clients if those clients cannot be updated.

### 2.1 Optional list isolation for older clients

When a relay supports Co-op room isolation, it advertises `coop` in its existing capability line on WebSocket connect:

```text
lobby links pw turn chat coop
```

And accepts the following backward-compatible extensions on `/relay?net=2&pw=1[&coop=1]`:

| Direction | Command / Query | Semantics |
| --- | --- | --- |
| Client -> Relay | WebSocket query `&coop=1` | Optional hint indicating a Co-op-capable desktop client connecting from the Co-op menu. |
| Client -> Relay | `list jk1-coop` / `list mots-coop` | Lists **only** active Co-op rooms (`entry.multiModeFlags & 0x10000` or hosted on the Co-op channel) for JK1 or MotS respectively. |
| Client -> Relay | `list jk1` / `list mots` | Lists **only** standard Multiplayer rooms — excludes rooms whose `jkMultiEntry.multiModeFlags` has `MULTIMODEFLAG_COOP` (`0x10000`) set so browser DM players never see incompatible Co-op sessions. |
| Client -> Relay | `host <hex>` / `update <hex>` | Unchanged syntax. The relay inspects `entry.multiModeFlags & 0x10000` (bytes `228..231` / `0xE4..0xE7` LE of the 240-byte `jkMultiEntry`, hex chars `456..463`, or the presence of the `"JKCP"` tail) to classify the room into `jk1-coop` or `mots-coop` automatically. |

Because classification is derived from `MULTIMODEFLAG_COOP` (`0x10000`) inside the existing `host <hex>` payload, **no new `host-coop` verb is required** (though relays may also tag rooms by `&coop=1` query parameter if desired).

### 2.2 Ordinary lists on netcode-2 relays

When a relay does **not** advertise `coop` in `lobby ...`:

1. Desktop clients send standard `list jk1` or `list mots`.
2. **Multiplayer Join (`jkGUIMultiplayer.c`)** displays both modes with a local filter. Selecting a campaign skips the competitive character picker. The selected room ID and mode are checked before opening it and the live welcome must agree before content transfer.
3. **Co-op Join (`jkGUICoop.c`)** lists **only** rooms where `(entry.multiModeFlags & MULTIMODEFLAG_COOP) != 0`.
4. **Browser clients** depend on the relay and browser implementation. Desktop filtering cannot hide a room from another client. Filter by the mode flag in the browser or use relay-side filtering.

### 2.3 Configurable Self-Hosted Co-op Relay URL

Desktop Co-op clients support a dedicated relay address independent of the standard MP `jkzoneLobby` setting:

1. Environment variable override: `OPENJKDF2_COOP_RELAY` (if set and non-empty).
2. Persistent registry key: `jkzoneCoopLobby` (wide string in `registry.json`, editable directly from the Co-op Host/Join UI).
3. Default fallback: `jediknight.zone` (or `OPENJKDF2_JKZONE` if `OPENJKDF2_COOP_RELAY` and `jkzoneCoopLobby` are unset).

---

## 3. Binary Wire Layout: `"JKCP"` Co-op Session Metadata

Host difficulty (`jkPlayer_setDiff`) **must** be known before the joiner loads the `.jkl` because `sithThing_Load` filters `NOEASY` / `NOMED` / `NOHARD` static things at level-load time (`519+` static things differ by difficulty in JK1; `239+` in MotS). Any mismatch shifts static `aThings[]` indices and breaks entity sync immediately.

Co-op metadata is therefore carried in the **session advertisement / welcome payload** using a fixed **16-byte little-endian** `"JKCP"` block:

| Offset | Size | Type | Field | Description |
| ---: | ---: | --- | --- | --- |
| `0` | 4 | `char[4]` | `magic` | ASCII `'J'`, `'K'`, `'C'`, `'P'` (`0x50434B4A` as `uint32_t` LE) |
| `4` | 1 | `uint8_t` | `protocolVersion` | Wire protocol version; currently `1` (`JK_COOP_PROTOCOL_VERSION`) |
| `5` | 1 | `uint8_t` | `difficulty` | `0` = Easy, `1` = Medium, `2` = Hard (clamped to `0..2`) |
| `6` | 2 | `uint16_t` LE | `metaFlags` | Bit `0x0001`: MotS session (`JK_COOP_METAFLAG_MOTS`); Bit `0x0002`: Loaded from Co-op Save (`JK_COOP_METAFLAG_FROMSAVE`) |
| `8` | 4 | `uint32_t` LE | `rules` | `JK_COOP_RULE_*` bitmask (see table below) |
| `12` | 4 | `uint32_t` LE | `reserved` | Reserved for future minor fields; `0` in v1 |

### 3.1 `rules` Bitmask (`enum jkCoopRuleFlags`)

| Bit | Constant | Default | Meaning |
| --- | --- | --- | --- |
| `0x00000001` | `JK_COOP_RULE_FRIENDLY_FIRE` | **Off (0)** | Allow player-to-player damage (weapon, saber, Force). |
| `0x00000002` | `JK_COOP_RULE_CLASSIC_WIPE` | **Off (0)** | Reload last checkpoint/level if all active players are dead simultaneously (when Off: Casual checkpoint/teammate respawn). |
| `0x00000004` | `JK_COOP_RULE_ENEMY_SCALING` | **On (1)** | Scale hostile actor (`+20%`/extra player) and Dark Jedi/boss (`+50%`/extra player) max HP by active Co-op player count. |
| `0x00000008` | `JK_COOP_RULE_ALLOW_CUSTOM_SKINS` | **On (1)** | Allow selectable skins from `models.dat` alongside `"Campaign Default (Kyle / Mara)"`. |
| `0x00000010` | `JK_COOP_RULE_SYNC_CUTSCENES` | **On (1)** | Synchronize in-level camera/control locks and inter-level `.smk`/`.san` cutscenes across peers. |
| `0x00000020` | `JK_COOP_RULE_HOST_CHEATS` | **On (1)** | Allow host `/warp` and unstuck recovery commands during Co-op. |

Default `rules` value: `0x0000003C` (`ENEMY_SCALING | ALLOW_CUSTOM_SKINS | SYNC_CUTSCENES | HOST_CHEATS`).

### 3.2 Framing on JK Zone (Appended After `"JKMD"`)

On JK Zone, `host`, `update`, `welcome`, and `list` carry the session entry as lowercase hexadecimal:

```text
<jkMultiEntry (sizeof(jkMultiEntry)*2 hex chars)>
[<JKMD mod tail (variable length, self-delimiting)>]
[<JKCP coop tail (32 hex chars = 16 bytes, only when MULTIMODEFLAG_COOP is set)>]
```

**Parser compatibility rules:**
- `"JKMD"` (version `2`) encodes its exact length in its header (`7 + (flags&1 ? 32 : 0) + (flags&2 ? 16 : 0) + nameLen`). A client that can parse the mod metadata may still lack support for campaign gameplay.
- Co-op-aware desktop clients parse the trailing `32` hex characters (`"4a4b4350..."`, case-insensitive) into `jkCoopSessionConfig`, strip the `"JKCP"` suffix before handing the remaining `"JKMD"` prefix (possibly empty) to `jkzone::content`, and apply `jkCoop_ApplySessionConfig()` **before** `.jkl` load.
- Relays allowing hex tails should permit up to `288` hex characters (`144` bytes) after `jkMultiEntry` (`JKZONE_MAX_TAIL_HEX` `256` + `JK_COOP_META_HEX_SIZE` `32`).

### 3.3 Framing on Valve GNS (`GNSInfoPacket`)

On Valve GNS (`stdComm_GNS.cpp`), `GNSInfoPacket` appends the same 16-byte `coopMeta[16]` field after `jkMultiEntry entry`:

```c
#pragma pack(push, 4)
typedef struct GNSInfoPacket
{
    int id;
    jkMultiEntry entry;
    uint8_t coopMeta[16]; // "JKCP" wire header when MULTIMODEFLAG_COOP is set; zeroed otherwise
} GNSInfoPacket;
#pragma pack(pop)
```

GNS still accepts legacy session entries for ordinary multiplayer. Co-op requires an extended entry. After discovery the client connects again and waits up to five seconds for the new connection's header. The live entry supplies the level, checksum, difficulty and rules. A missing or incompatible header aborts the join before level loading.

---

## 4. Custom SP Episode Transfer (`"JKMT"`)

No changes to the `"JKMT"` P2P transfer protocol (`jkzone_xfer.cpp`) are required:

- `kRetailEpisodes` in `jkzone_xfer.cpp` already includes `"jk1"` (stock JKDF2 SP campaign, `episode/JK1.gob`) and `"jkm"` (stock MotS SP campaign, `episode/JKM.goo`). Stock campaigns therefore skip map transfer automatically.
- Any custom Massassi SP `.gob`/`.goo` episode is automatically hosted via `content::BeginHosting(episodeGobName)` and transferred to joiners via `"jk-map"` WebRTC DataChannel (or relay fallback) with retail-asset SHA-256 deduplication against `kRetailGob` / `kRetailGoo`.
- Custom player skins continue to work with existing missing-skin fallback on clients that lack an optional model.

---

## 5. Netcode Gating, Extended DSS Packets & Hit Rules

### 5.1 Version & Capability Gating

- **Transport netcode:** Remains `STDCOMM_JKZONE_NETCODE = 2` so desktop clients can coexist on `jediknight.zone` without splitting the relay infrastructure.
- **Co-op settings** must be present for the selected room and the live welcome. Both must identify the current game (JK or MotS), protocol version 1 and a difficulty in the range 0–2. The menu disables joining if the listing lacks compatible settings. JK Zone checks the live welcome before content transfer and applies the settings only when content is ready. Neither transport may substitute cached settings from the other. The level loader needs the host difficulty to assign matching object indices.
- **Extended Co-op DSS packets:** All Co-op gameplay sync packets use IDs `0x4350..0x4359` (`DSS_COOP_CONFIG` through `DSS_COOP_SEEN`, ASCII `'C','P'` namespace), strictly above `DSS_MAX` (`66`). Legacy engines ignore unknown message IDs past `DSS_MAX` without crashing or altering `sithMessage_aTypeFuncs[65]`.

### 5.2 Why Hit Rules Default to Classic (HWYS Off) in Co-op

JK Zone's **Hit What You See (HWYS)** system (`jkzone_hits.c` / `jkzone_motion.c`) is designed for PvP combat between remote player clients: attackers rewind a remote player's motion buffer and submit hit claims (`0x434A`) + clock-sync pings (`"JN"`) to that victim's client.

In PvE Co-op:
- Enemies and Dark Jedi bosses are **server-authoritative AI actors**, not remote player clients, so they do not maintain HWYS motion buffers or emit hit receipts.
- Friendly fire defaults to **Off**, meaning player-vs-player hit claims are unnecessary.
- Running HWYS in Co-op adds unnecessary `"JN"` clock-sync ping traffic and could interfere with PvE weapon/saber hit handlers.

Therefore, Co-op sessions hosted over JK Zone **always force `STDCOMM_JKZONE_HITS_CLASSIC`** (`guidInstance.c = "JKHR"`, `guidInstance.d = 0`), leaving the player's normal MP `bClassicHits` preference untouched.

### 5.3 Who May Send What

The host owns the campaign's state. A message that comes from somebody else than the table allows is left out.

| Message | From the host | From a guest |
| --- | --- | --- |
| `CONFIG`, `GOAL`, `CUTSCENE`, `LEVEL_VERB` | Taken | Left out |
| `SHARED_INV`, `CHECKPOINT` | Taken | Only by the host. A guest's `CHECKPOINT` can ask for a warp but not set the party's checkpoint |
| `SKILL_TARGET` | Never sent | Only by the host. A Force power on an enemy, for the enemy's script |
| `READY`, `VOTE` | Taken | Taken from players in the session. They are the only Co-op messages read between levels |
| `SEEN` (`0x4359`) | Never sent | Only by the host. An `int32` with the guid of an enemy that is on the guest's screen for the first time |

An enemy's mind sleeps until it has been on a screen, and only the host's game has their minds. `SEEN` wakes the ones that a guest meets alone. A host that doesn't know the message ignores it.

### 5.4 How a Guest Gets the Level

1. The host sends the changed walls and sectors (eight at a time in Co-op), then every thing. Over direct IP or an open JK Zone data channel a thing goes out every 8 ms while less than 16 KB is waiting to be sent, otherwise every 30 ms. Movers go whole (`DSS_THINGFULLDESC`), with their stops.
2. Then which of the level's own things are gone, the script states, the walls, lights and pictures that change by themselves (`DSS_SURFACE`), and the party's quest items and goals.
3. The host has kept a hash of each message so far. It goes over the level a second time, in one frame, and sends only what reads differently by now. Things and closed-off sectors that are gone since are taken back.
4. For each thing that stands on another, or is held to it by a script: `DSS_SYNCTHINGATTACHMENT`, then `DSS_THINGPOS`.
5. The keys that are moving things just now (`DSS_SYNCPUPPET`), and the welcome.
6. From the welcome on, the guest is sent all that everybody hears, though its game says only a moment later that it's there. Only the list of players (`DSS_LEAVEJOIN`) waits for that.

A guest's game runs the level's own start scripts after it has the level. It puts walls, sectors, movers, lights and flags back afterwards as the host sent them, and doesn't make the things again that the host's scripts have made.

Steps 3 and 6 apply to every kind of game, not only Co-op.

### 5.5 Stock Messages That Read Differently

In a campaign:

- `DSS_PATHMOVE` ends with two more `int16`: the stop that the thing is at or has left, and the next one. The guest's thing goes on from there instead of from its own last stop. Move type `3` turns the thing about a stop (the script's `RotatePivot`). A negative speed turns it the other way.
- `DSS_SURFACE` has the guid of the thing whose light or picture changes in the place of its signature, which is each game's own. The guest keeps the host's number of the animation, by which the host stops it.
- `DSS_THINGPOS` also tells of bodies and items, which each game lets fall by itself: up to four times a second while one moves, and once reliably where it has come to rest. A guest's body or item is put exactly there if the message has no velocity.
- `DSS_COOP_LEVEL_VERB` no longer has the verbs `2` (`RotatePivot`), `9` (`SurfaceAnim`) and `10` (`SlideWall`), and `7` (`ThingLight`) only sets a light at once. The messages above took their place. Don't use these numbers for anything else.

In every game:

- `DSS_SYNCTHINGATTACHMENT` counts the side that something stands on in the model's faces. Builds before 2026-12-23 wrote too small a number for all but the first.

JKWeb's campaign branch uses the same forms of all of these, and has `DSS_COOP_SEEN`. `protocolVersion` is still `1`, so a build without these changes can join one that has them. Its lifts and moving walls can then be somewhere else than the host's. Use the same build on both sides.

---

## 6. Optional relay changes for separate lists

A deployment that needs separate lists can use three changes within the existing lobby.

1. Include `coop` in the `lobby ...` capabilities line sent on connect.
2. When indexing a hosted room (`host` / `update` / `rehost`), inspect `entry.multiModeFlags & 0x10000` (bytes `228..231` / `0xE4..0xE7` little-endian of the 240-byte `jkMultiEntry`, i.e. hex chars `456..463`) to mark the room as Co-op.
3. Exclude Co-op rooms from `list jk1` and `list mots`, and return them for `list jk1-coop` and `list mots-coop` (allowing tail hex up to `288` chars after `jkMultiEntry`).
