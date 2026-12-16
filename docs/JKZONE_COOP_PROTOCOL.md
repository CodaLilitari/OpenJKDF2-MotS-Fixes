# JK Zone Online Co-op Wire Protocol Specification

**Status:** Draft v1 (implemented in `OpenJKDF2-MotS-Fixes`, branch `feat/online-coop`)  
**Audience:** Coordination note for Trist (`jediknight.zone` / `tristamus/OpenJKDF2`) and self-hosted Co-op relay operators  
**License:** 0BSD (matches `OpenJKDF2` and `OpenJKDF2-MotS-Fixes`)  
**Authors:** Richard Andrei Pemberton (`CodaLilitari`) & Vespera (Antigravity, Google DeepMind)

---

## 1. Purpose & Design Goals

`OpenJKDF2-MotS-Fixes` adds first-class online Single-Player Campaign Co-op for both **Jedi Knight: Dark Forces II (JK1)** and **Mysteries of the Sith (MotS)** — including custom Massassi SP `.gob`/`.goo` episodes — over two 0BSD transports:

1. **Valve GameNetworkingSockets (GNS)** — Direct IP / LAN / VPN (`stdComm_GNS.cpp`).
2. **JK Zone WebRTC + Relay** (`stdComm_JKZone.cpp` / `jkzone_net.cpp` / `jkzone_rtc.cpp` / `jkzone_xfer.cpp`) — zero-port-forwarding online play via `jediknight.zone` or a user-configured self-hosted Co-op relay (`jkzoneCoopLobby` registry key / `OPENJKDF2_COOP_RELAY` env var).

Browser clients on `jediknight.zone` (`tristamus/OpenJKDF2`) run `STDCOMM_JKZONE_NETCODE = 2` for competitive multiplayer and do **not** yet include the Co-op AI/COG/progression engine extensions. This document defines the minimal, backward-compatible wire extensions needed to:

- Keep Co-op rooms cleanly isolated from browser DM/CTF rooms.
- Advertise Co-op protocol version, host difficulty, and ruleset in the session entry before `.jkl` load.
- Reuse existing `"JKMT"` P2P `.gob`/`.goo` delta transfer seamlessly for custom SP episodes.
- Degrade safely (fail closed, zero crashes) when speaking to an unmodified netcode-2 relay.

---

## 2. Lobby Isolation: Co-op vs. Browser DM Rooms

### 2.1 Recommended Relay Support (Opt-In `coop` Capability)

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

### 2.2 Fallback Behavior on Unmodified Netcode-2 Relays

When a relay does **not** advertise `coop` in `lobby ...`:

1. Desktop clients send standard `list jk1` or `list mots`.
2. **Normal Multiplayer Join (`jkGUIMultiplayer.c`)** filters **out** any listed room where `(entry.multiModeFlags & MULTIMODEFLAG_COOP) != 0`.
3. **Co-op Join (`jkGUICoop.c`)** lists **only** rooms where `(entry.multiModeFlags & MULTIMODEFLAG_COOP) != 0`.
4. **Browser DM safety:** If a browser client on an unmodified relay ever attempts to join an unmodded Co-op room, the trailing `"JKCP"` bytes (Section 3) fail `mods.js`'s `"JKMD"` tail check cleanly ("unrecognized mod description") rather than loading a broken session. For full UX isolation (hiding Co-op rooms from browser room lists entirely), adding the `MULTIMODEFLAG_COOP` (`0x10000`) filter in `list jk1` / `list mots` and implementing `list jk1-coop` / `list mots-coop` on `jediknight.zone` is recommended.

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
- `"JKMD"` (version `2`) encodes its exact length in its header (`7 + (flags&1 ? 32 : 0) + (flags&2 ? 16 : 0) + nameLen`). Both `jkzone_content.cpp` (`ParseTail`) and browser `mods.js` stop reading `"JKMD"` after `nameLen` bytes and safely ignore trailing bytes.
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

Backward compatibility: `GNSClient::PollIncomingMessages()` accepts both legacy packets (`sizeof(int) + sizeof(jkMultiEntry)`) and extended packets (`sizeof(GNSInfoPacket)`), decoding `coopMeta` via `jkCoop_DecodeMeta()` whenever `m_cbSize >= sizeof(GNSInfoPacket)` and applying host difficulty & Co-op rules prior to `.jkl` loading.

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
- **Co-op protocol check:** Joining a Co-op room checks `cfg.protocolVersion == JK_COOP_PROTOCOL_VERSION` (`1`). If a host advertises a newer/older `"JKCP"` version, the client rejects the join cleanly in UI with a version-mismatch message before loading any level.
- **Extended Co-op DSS packets:** All Co-op gameplay sync packets use IDs `0x4350..0x4358` (`DSS_COOP_CONFIG` through `DSS_COOP_SKILL_TARGET`, ASCII `'C','P'` namespace), strictly above `DSS_MAX` (`66`). Legacy engines ignore unknown message IDs past `DSS_MAX` without crashing or altering `sithMessage_aTypeFuncs[65]`.

### 5.2 Why Hit Rules Default to Classic (HWYS Off) in Co-op

JK Zone's **Hit What You See (HWYS)** system (`jkzone_hits.c` / `jkzone_motion.c`) is designed for PvP combat between remote player clients: attackers rewind a remote player's motion buffer and submit hit claims (`0x434A`) + clock-sync pings (`"JN"`) to that victim's client.

In PvE Co-op:
- Enemies and Dark Jedi bosses are **server-authoritative AI actors**, not remote player clients, so they do not maintain HWYS motion buffers or emit hit receipts.
- Friendly fire defaults to **Off**, meaning player-vs-player hit claims are unnecessary.
- Running HWYS in Co-op adds unnecessary `"JN"` clock-sync ping traffic and could interfere with PvE weapon/saber hit handlers.

Therefore, Co-op sessions hosted over JK Zone **always force `STDCOMM_JKZONE_HITS_CLASSIC`** (`guidInstance.c = "JKHR"`, `guidInstance.d = 0`), leaving the player's normal MP `bClassicHits` preference untouched.

---

## 6. Summary of Minimal Relay Changes for `jediknight.zone`

If Trist wishes to enable native Co-op isolation on `jediknight.zone`, only three small server-side additions are needed:

1. Include `coop` in the `lobby ...` capabilities line sent on connect.
2. When indexing a hosted room (`host` / `update` / `rehost`), inspect `entry.multiModeFlags & 0x10000` (bytes `228..231` / `0xE4..0xE7` little-endian of the 240-byte `jkMultiEntry`, i.e. hex chars `456..463`) to mark the room as Co-op.
3. Exclude Co-op rooms from `list jk1` and `list mots`, and return them for `list jk1-coop` and `list mots-coop` (allowing tail hex up to `288` chars after `jkMultiEntry`).
