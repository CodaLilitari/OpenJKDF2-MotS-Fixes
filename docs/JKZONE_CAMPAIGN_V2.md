# Campaign co-op between desktop and JK Zone

This branch speaks **JKCP v2** for Jedi Knight and Mysteries of the Sith.
Match the game, episode, gameplay content and campaign protocol on both sides.
The release tag tells you which desktop code you have. A v1 desktop release
cannot play a v2 campaign. Ordinary competitive rooms keep their own protocol.

## Playing together

1. Use the same JK Zone relay. On desktop, choose **Multiplayer → Host Co-op**
   and **JK Zone Online**, or find the campaign under **Multiplayer → Join Game**.
   On a campaign-capable browser build, select the same game and use its campaign
   controls. Either side can host a fresh mission.
2. Start with the original campaign. The browser checks `JK1.GOB` for JK and
   `JKM.GOO` for MotS, including the mission filename. A room appearing in a
   list does not guarantee that a client has its episode. Avoid mixing gameplay mods.
3. Wait for both players to enter the level. Try a door, a lift, a switch and
   a weapon change. At the end of the mission, confirm the next map on both
   machines. In JK, have everyone finish choosing powers and mark Ready.
4. On a desktop host you can also load a save. Keep a backup and use the same
   episode. The guest receives a world snapshot. A browser host starts fresh.

[Direct IP with Valve GNS](BINARY_RELEASES.md#experimental-campaign-co-op)
is a separate desktop transport. For mixed games use JK Zone, including on
a LAN. [WebRTC and relay fallback](JKZONE.md#direct-links) apply to both
campaign and competitive rooms.

## Matching the room to the game

The client advertises `coop=2` on the relay connection. Preserve the campaign
flag and the 16-byte `JKCP` record following `JKMD` in the room entry across
hosting, updates, listing and welcome. A GNS host also carries the record
in its session information. Multi-byte fields are little-endian.

| Offset | Size | Value |
| --- | --- | --- |
| 0 | 4 | ASCII `JKCP` |
| 4 | 1 | 2 |
| 5 | 1 | Difficulty from 0 (easy) to 2 (hard) |
| 6 | 2 | Flags, bit mask 1 for MotS, 2 for a saved start, 4 for the dark path |
| 8 | 4 | Rules chosen by the host |
| 12 | 4 | Zero, reserved |

Rule masks in hex are friendly fire `01`, classic wipe `02`, enemy scaling
`04`, desktop custom skin preference `08`, synchronized cutscenes `10`,
host cheats `20` and hidden teammate names `40`. A browser host omitting
the desktop skin preference still allows player choices. Examples from a
desktop host at medium difficulty with the default rules follow.

| Campaign | Record in hex |
| --- | --- |
| Fresh JK | `4a4b4350020100003c00000000000000` |
| Saved MotS | `4a4b4350020103003c00000000000000` |

Desktop can decode older metadata for inspection. To join it requires
version 2, the right game, a valid difficulty and zero reserved bytes.
A missing record is insufficient. See [the join check](../src/Platform/Networking/jkCoopJoin.h)
and [the shared layout](../src/Gameplay/jkCoop.h).

## Keeping the mission in sync

Tristamus’s browser campaign provides the v2 message contract. This integration
combines it with the desktop campaign work by Vespera and Red and the desktop
save, lobby and transport paths. The host owns the campaign scripts, mission
step, checkpoints and world changes. Guests still control their own movement.
A late join needs both the initial snapshot and the changes made during it.
Clear the previous transfer before reusing a player's network ID.

* The campaign range runs from `0x4350` to `0x435E`. In v2 `0x4359` is
  SHOW, `0x435D` is SEEN and `0x435E` is FOES. See
  [the message numbers](../src/types_enums.h). Changing the advertised version
  alone cannot make v1 interoperable.
* In a JK Zone campaign the host sends WELCOME to all peers after syncing
  the new player. Browser peers expect the host to announce the new seat.
  A second welcome for the same active seat is harmless. Direct IP and
  competitive games keep their existing join sequence.
* A path move can carry both stop indices as well as position and angles. A pivot still uses
  the v2 level verb. The sector plus one, starting position and optional
  orientation let a guest start the turn from the correct transform. Zero
  means there is no sector hint. The receiver also accepts the shorter v2
  layouts. Use updated peers for the full correction.
* Keep the host's animation and puppet identifiers when restoring actions
  on a guest. A local save can lack the optional network fields. Keep the
  load path separate from the network reader.
* A lost direct connection can replay missed ordered events via the relay
  when both peers support recovery. The fast movement stream stays independent.
  Reconnecting a data channel cannot restore a lost relay session.

## Checking changes

Run these focused tests from the source root on Linux.

```sh
python3 src/Tests/run_shared_lobby_test.py --cxx g++
python3 src/Tests/run_coop_test.py --cc gcc --sanitize
python3 src/Tests/run_coop_world_test.py --cc gcc --sanitize
```

[The paired game test](COOP_LEVEL_COMPARISON.md) requires your own game
data. For mixed testing, run a local campaign-capable relay and check each
game in both hosting directions. Record both map names, player slots and
positions. Confirm that a dropped ordered event arrives exactly once and
in order after the direct link goes away, that the link returns and that a
level change keeps the party together. Repeat with direct links disabled.
With a third player in the room, check that each peer sees the new name
once. Have that player leave, reuse the slot with a different name and
check the departure and arrival separately. A level change should avoid
repeat announcements for returning teammates. Also join a restored desktop
save from a browser.
Use a keyboard-only setup if headless Chromium floods the renderer with
raw pointer events.

These are development instructions. Local tests do not establish the version
deployed on a public relay, network behavior across routers, or full campaign
playability on every build. The [v1 draft](JKZONE_COOP_PROTOCOL.md) remains
available as design history.
