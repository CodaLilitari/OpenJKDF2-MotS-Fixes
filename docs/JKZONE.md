# JK Zone: playing jediknight.zone from the desktop build

[jediknight.zone](https://jediknight.zone) is the lobby of tristamus' jkdf2mp
browser build of OpenJKDF2. This fork can join its rooms and host rooms there
natively, so desktop and browser players can play together. Desktop players
also show up in the site's lobby counts and can use its room chat.

It's a second multiplayer connection next to Valve GNS. The Linux, Windows
and macOS builds include it by default, with its direct links. The
[latest release](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/releases/latest) has ready-to-run Windows and Linux games
([Playing a release build](BINARY_RELEASES.md)); on a Mac,
[build it](DESKTOP_SOURCE_RELEASE.md).

## Campaign rooms

**Multiplayer → Join Game** shows **[MP]** and **[Co-op]** rooms together on
compatible lobbies. Choose **All games**, **Competitive** or **Co-op** to
filter the current list. A selected campaign shows its difficulty, friendly
fire setting and player count. The **OK** button is unavailable when the room
is closed or its campaign settings are missing or incompatible.

Choose **Multiplayer → Host Co-op** or **Co-op → Host Co-op** to start a
campaign. Both open the same settings. **Co-op → Join Co-op** keeps its
campaign-only list and optional separate relay address. On a relay that
advertises separate co-op lists, use that shortcut for campaign discovery.
Make sure both players select the same game and relay. Two agent-enabled desktop clients used the live JK Zone
relay to play the opening of both campaigns with direct WebRTC disabled.
The regular room list retained the campaign data. Both processes ran on
one machine. Browser campaign play still needs engine support. See [campaign setup](BINARY_RELEASES.md#experimental-campaign-co-op).

## Playing

[Joining jediknight.zone games, step by step](JKZONE_JOINING.md) walks
through joining and hosting with screenshots.

1. **Multiplayer → Join Game**, then pick **JK Zone (jediknight.zone)** as the
   connection.
2. The join screen lists the site's games for the game you're running: Jedi
   Knight or Mysteries of the Sith. The text box above the password box holds
   the lobby's address. It's `jediknight.zone` by default, and you can type
   another lobby there, such as a local test one.
3. Pick a game and press **OK**. For a game with a password, type it in the
   password box. The lobby checks it.
4. **Lobby and chat** (at the bottom of the join screen) opens the in-game
   lobby. It shows who's online, the games being played and a room chat:
   Nar Shaddaa for Jedi Knight, Sith: Asteroid for Mysteries of the Sith.
   **Other room** goes on to the next of the site's three rooms, the Free
   Demo Room among them. You talk under your player name. Type a line and
   press Enter. The site's chat rules apply: no links, 400 characters at
   most, and there's slow mode and moderation.

To host, use **Multiplayer → Host Game** with JK Zone as the connection. The
game goes up in the site's room list as browser hosts' games do.

### Demo rooms, playlists and spectators

In Jedi Knight, use `-jkzoneDemo` to list only Free Demo rooms. Retail
installs can also join those rooms. The client verifies the demo episode
before use. Mysteries of the Sith excludes Jedi Knight demo rooms.

Hosts can set `OPENJKDF2_JKZONE_PLAYLIST` to a comma-separated list of
`episode:map.jkl` entries, with an optional third field for the title.
Set `OPENJKDF2_JKZONE_PLAYLIST_LOOP=1` to repeat the list. The room's
player limit controls admissions. A 10-player room can still use all 32
starts on a CTF map.

A compatible lobby can request a spectator feed from a native game.
The host sends world state, player appearances and requested assets.
Clients supply first-person weapon, animation and HUD updates for
compatible viewers. The lobby controls when the feed opens and closes.
Reconnects can request the same assets again.

### Levels and mods

If you join a game whose level you don't have, or whose copy differs from
yours, the game gets the level from the host before it loads. The loading
screen shows the progress. Original game files never cross the wire. A copy
of an original file inside a custom level is sent as a reference, and your
game fills it in from your own game folder. The finished file is checked
against the host's copy, then saved in `episode/`.

The same goes for mods (a `-path` folder, such as one chosen from the Mods
menu). A host's mod is named in its room by a fingerprint of its files, which
is computed the same way the browser build computes it. If your mod is a
different one, or you aren't running one, the game gets the host's mod into
`jkzone_mods/<fingerprint>` and **restarts into it**. Then join again: the
game is still selected on the join screen. If the host runs no mod and you
do, the game restarts without yours.

When a host's playlist names a custom level as the next one, it starts
coming in the background when the current level ends.

When you host, your custom level and mod go to joiners who lack them the same
way, whether they're browser or desktop players.

### Direct links

As in the browser build, each joiner makes a direct WebRTC link to its host
(`libdatachannel.dll`, `.so` or `.dylib`, next to the game; on macOS it's in
the app, in `Contents/MacOS`). Positions take
a fast lane that never waits on a lost packet. Until a link is up, or if one
can't be made, packets go through the lobby. In that case each player's
position goes to the others five times a second, a limit the browser build
also applies through the lobby. If the WebRTC library is missing, JK Zone
still plays, through the lobby only.

If a direct link drops, two peers that negotiated ordered recovery exchange
receive counts through the lobby. Each side replays the missing tail of
game events before sending newer events for that route. Player positions
keep moving through the lobby. For each other moving object, only its
latest unnumbered position is retained per recipient.

Recovery is limited to the last 20 seconds, 8,000 messages or 4 MiB per
link, whichever comes first. The queue for new events has separate limits
of 8,000 messages and 4 MiB. If the other end doesn't report a count in
10 seconds, new traffic resumes without guessing which events to replay.
A peer without this feature falls back to the lobby immediately. This
doesn't change the campaign protocol or recover map transfers.

The handshake follows [the public JKWeb recovery proposal](https://github.com/tristamus/OpenJKDF2/pull/242)
by Red. Run `python3 src/Tests/run_shared_lobby_test.py` for the offline
queue, position, departure, timeout and limit tests.

### Hit rules: Classic or Hit what you see

A JK Zone host picks the game's hit rules on the host screen. The choice is
under the level lists, and only shows while JK Zone is the connection.

- **Classic** works like the original game. Each game decides the hits on
  its own player, from where it shows the attacker. That view is about a
  round trip behind, so a swing that connects on your screen can miss on the
  other player's.
- **Hit what you see** lets your game decide what your attacks hit, from what
  you saw. The other player's game checks each hit against where its player
  really was before the hit counts. The check allows for up to the **hit
  reach**, set on the Advanced screen (150 to 500 ms, 300 by default).

  Two games that both have Hit what you see also draw each other smoothly
  from time-stamped position updates. Each player's swings and sounds play
  in step with their movement, and shots start as far along their path as
  they really are.

Desktop and browser players play these rules with each other the same way:
this build sends and reads the browser build's messages. Hit what you see
plays between two games only once each has heard the other's hello. An
older game (an older desktop build, say) never says hello, so hits between it
and everyone else stay Classic. The join screen marks the games that play Hit
what you see, with their reach.

The console's `jkzone` command (Shift+~ opens the console in multiplayer)
shows the connection's state, including the match's hit rules and which
players play them with you. Start the game with `-verboseNetworking` for the
network log there too.

## Settings

- The lobby's address is saved as `jkzoneLobby` in `registry.json`.
  The `OPENJKDF2_JKZONE` environment variable overrides it, for example
  `OPENJKDF2_JKZONE=ws://127.0.0.1:8787/relay`.
- `OPENJKDF2_JKZONE_DIRECT=0` turns direct links off, so everything goes
  through the lobby.
- When a spectator asks the host for a mod or map, the host uploads the
  asset to the match feed separately from player transfers. The worker
  can use two connections sharing one rate limit. It reuses connections
  within an asset and compresses 1 MiB blocks with raw DEFLATE when that
  reduces size. A reconnect can request the same asset while a cancelled
  upload from the previous feed is winding down.
  Original file fingerprints, block indices and verification hashes stay
  the same. Live game packets and keyframes use their existing connection.
- Set `OPENJKDF2_JKZONE_FEED_KIBPS` before hosting to pace these uploads.
  The default is 1024 KiB/s of encoded data. The accepted range is 128
  through 4096. Try 2048 on a fast uplink, or 256 if uploading interferes
  with play. Slow links retain a pause between blocks. The rate controls
  average pacing and individual blocks can arrive in bursts. The direct
  links setting only affects player connections.
- Your chat id is saved as `jkzoneChatId`, as a browser keeps one. With it,
  the lobby can tell you apart from someone else using your name.
- A JK Zone host's tick rate, on the Advanced screen, is kept apart from the
  other connections' as `jkzoneTickRate`, and is 16 ms unless you change it,
  as in the browser build. Each player then sends its position about 50 times
  a second. The original game's 180 ms, which other connections keep, sends
  about 5, and the other players then see the host about a quarter of a
  second late, most of the hit reach.
- Build switches: `-DOPENJKDF2_JKZONE=OFF` leaves JK Zone out, and
  `-DOPENJKDF2_JKZONE_RTC=OFF` leaves out its WebRTC library. Direct links are
  on by default on Linux, Windows and macOS. JK Zone needs curl
  and the GNS backend, so a build without them leaves it out, as the quick
  Windows build CI makes with `GITHUB_RUNNER_COMPILE` does.

## Checking a lobby from a terminal: `jkzone_probe`

The build makes `jkzone_probe` next to the game. It runs the connection's
network side without the game:

```
jkzone_probe status                          who's online, and the games
jkzone_probe list                            the games the join screen lists
jkzone_probe --name Kyle chat                the Nar Shaddaa chat (type lines to say them)
jkzone_probe --direct host                   hosts a test room; echoes packets
jkzone_probe --direct join ROOM              joins it, pings the host, says what took the link
jkzone_probe --root GAMEDIR --map NAME host  offers episode/NAME.gob to joiners
jkzone_probe --root GAMEDIR --fetch join ROOM   gets the host's level and mod
```

`--lobby URL` points it at another lobby, `--mots` makes it play as
Mysteries of the Sith, and `--verbose` prints the network log. It checks the
lobby's certificate against the bundle the game carries (on Linux, the
system's), and `--cacert FILE` against another bundle, such as a test
lobby's.

## Testing against a local lobby

`tools/jkzone/local_lobby.mjs` runs the lobby's own code
(`jkdf2mp-bb-server/cloudflare/src/lobby.js`) on this computer, with Node.js 22
or newer and no packages to install:

```
git clone https://github.com/tristamus/jkdf2mp-bb-server
node tools/jkzone/local_lobby.mjs --lobby-src jkdf2mp-bb-server --port 8787
OPENJKDF2_JKZONE=ws://127.0.0.1:8787/relay ./openjkdf2
```

## What's where

| File | What it does |
| --- | --- |
| `src/Platform/Networking/JKZone/stdComm_JKZone.cpp` | The engine's side: the connection, as the GNS backend's calls go to it |
| `jkzone_net.cpp`, `jkzone_ws.cpp` | The lobby's WebSocket (curl), presence, seats, packet routing |
| `jkzone_rtc.cpp` | Direct links: the browser build's peer protocol on libdatachannel's C API |
| `jkzone_xfer.cpp`, `jkzone_content.cpp` | Levels and mods from the host, fingerprints, restarting into a mod |
| `jkzone_lobby.cpp`, `jkzone_gui.c` | The in-game lobby screen: status and room chat |
| `jkzone_level.c` | Host playlist and synchronized level changes |
| `jkzone_feed.cpp` | Spectator packets, keyframes and compressed asset uploads |
| `src/World/sithThing.c` | Netcode 1: shared starting places |
| `jkzone_hits.c`, `jkzone_hitcheck.c` | Hit what you see: hellos, claims and the check a claim passes |
| `jkzone_motion.c`, `jkzone_playout.c` | Drawing other players from their timed updates, and the timeline |
| `jkzone_netcode.h` | What the engine calls for Hit what you see |
| `test/` | The hit check and the buffer, against the browser build's own cases |
| `cmake_modules/build_libdatachannel.cmake` | The WebRTC library and its Mbed TLS |

## Tests

The build makes `jkzone_hitcheck_test` and `jkzone_playout_test` next to the
game. They check the two parts of Hit what you see that need no engine
against the browser build's own test cases. Each prints a count and exits 1
if a check fails.

The `jkzone_feed_test` target exercises packet framing, compression and
pacing. The non-Windows `jkzone_demo_playlist_test` target covers mixed
lobby lists, demo and playlist handling, spectator view packets and room
capacity. The following offline checks exercise the receiver and host
without opening a room or reading game assets.

```sh
python3 -B src/Tests/run_ctf_spawn_slot_test.py --sanitize
python3 -B src/Tests/run_late_join_looks_test.py --sanitize
python3 -B src/Tests/run_stop_key_test.py --sanitize
```

## Credits

The JK Zone protocol, the shared starting places, the named next level, the
reliable-message fixes, the level and mod transfer and Hit what you see are
tristamus' work in the jkdf2mp browser build and its lobby (0BSD, as OpenJKDF2
is). This fork ports and transcribes them. sithmartyr (mrself-de-struct) built an earlier
native client for the web lobby in his GPL fork. It was read as prior art
only, and none of its code is used here.
