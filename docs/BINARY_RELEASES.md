# Playing a release build

OpenJedaii desktop releases include ready-to-run games for
Windows and Linux. GitHub Actions builds them from the release's tag. They
don't include any game data: you need your own installed Jedi Knight: Dark
Forces II or Mysteries of the Sith. The Steam version works. On a Mac,
[build the release](DESKTOP_SOURCE_RELEASE.md) yourself.

## What to download

Open the release's page (the newest is always at
[releases/latest](https://github.com/CodaLilitari/OpenJedaii/releases/latest))
and pick the file for your computer under **Assets**. `<version>` is the
four-part number in an `openjedaii-` or legacy `mots-fixes-` tag.

| File | For |
| --- | --- |
| `OpenJedaii-<version>-windows-x64.zip` | Windows 10 or 11, 64-bit |
| `OpenJedaii-<version>-linux-x64.tar.gz` | 64-bit Linux, built on Ubuntu 24.04 |
| `OpenJedaii-<version>-mcp.zip` | Optional developer kit for Linux or WSL, Python 3.11+ |

Downloads through `2026.12.27.1` use the prefix `OpenJKDF2-MotS-Fixes-`.
Keep the original archive name when checking its checksum. Use that prefix
in the Linux commands below if you have one of these older archives.
[Restore update notices on an older build](RELEASE_CHECK.md#older-builds).

The `.sha256` file beside each holds that file's SHA-256 checksum, and
`SHA256SUMS.txt` inside lists every file's.

## Finding your game

The game looks for your Jedi Knight files in this order:

1. the folder that `OPENJKDF2_ROOT` names (`OPENJKMOTS_ROOT` for Mysteries of
   the Sith)
2. the folder it's started from, when that holds the game's `resource`
   folder
3. its own data folder

If it finds nothing, it asks you to pick your Jedi Knight folder, or an
install disc, and copies what it needs into its own data folder. After that
it starts straight away.

## Windows

1. Unzip the file into a new folder.
2. Run `openjkdf2-64.exe`. The first time, pick your Jedi Knight folder when
   it asks.

Windows may warn that it doesn't recognize the app, since the game isn't
signed. Choose **More info**, then **Run anyway**.

To point it at a game folder yourself, start it from PowerShell in its
folder:

```powershell
$env:OPENJKDF2_ROOT = 'C:\Games\Jedi Knight'
.\openjkdf2-64.exe
```

## Linux

```sh
tar -xzf OpenJedaii-<version>-linux-x64.tar.gz
cd OpenJedaii-<version>-linux-x64
./openjkdf2
```

The game uses the system's OpenAL, GTK 3, libcurl and OpenGL. On Ubuntu 24.04
they come from `sudo apt install libopenal1 libgtk-3-0t64 libcurl4t64`.
`DEPENDENCIES.txt` names each library, the package it came from on the build
machine, and the newest glibc the game needs. Older distributions may not
have that glibc. There, [build the release](DESKTOP_SOURCE_RELEASE.md)
yourself.

## Mysteries of the Sith

Start the game with `-motsCompat`. It then looks for Mysteries of the Sith,
and `OPENJKMOTS_ROOT` names that folder:

```powershell
$env:OPENJKMOTS_ROOT = 'C:\Games\Mysteries of the Sith'
.\openjkdf2-64.exe -motsCompat
```

On Linux, it's `./openjkdf2 -motsCompat`.

## Play with the original Jedi Knight

Players with the original game, from the CD or patched to 1.01, can share a
Jedi Knight multiplayer game with you over TCP/IP. They need no changes.

- **Join them:** choose **Multiplayer → Join Game → DirectPlay TCP/IP (retail
  JK)** and enter the host's IPv4 address without a port.
- **Host for them:** choose **Multiplayer → Host Game → DirectPlay TCP/IP (retail
  JK)**. They pick TCP/IP in their game and enter your address.

Everyone needs the same multiplayer level and must reach everyone else directly,
as on a LAN or a shared VPN. The ports are UDP 47624 for finding the game, and
usually TCP 2300–2349 and UDP 2350–2400. Use a throwaway password, because
DirectPlay sends it in clear text.

This connection doesn't cover Mysteries of the Sith or co-op, and it doesn't mix
with Valve GNS or JK Zone in one game. After a disconnect, a full retail host may
keep your slot until it times out.

## Experimental campaign co-op

Vespera's co-op mode is included for both
Jedi Knight and Mysteries of the Sith. Start with a fresh mission.

1. Use matching desktop releases, games, episodes and mods. For MotS,
   everyone starts with `-motsCompat`.
2. Choose **Co-op → Host Co-op → Valve GNS**, then pick the episode,
   level and difficulty. Note the UDP port (default `27020`) and click **OK**.
3. Share the address and port privately. On a LAN or shared VPN use the
   host's address on that network. Over the Internet use a reachable public
   IPv4 address and the external UDP port. The host may need a firewall
   rule and router port forwarding. If the host is behind carrier-grade NAT,
   a shared VPN may be easier. Direct IP does not arrange a relay.
4. Other players choose **Co-op → Join Co-op → Valve GNS** and enter
   `address:port`, for example `192.168.1.20:27020` on a LAN. Wait for
   the room to appear, select it and click **OK**.
5. At **Mission Complete**, finish choosing Jedi powers and click **Ready**.
   If you reopen **Jedi Powers**, click **Ready** again afterwards.

**Multiplayer → Host Co-op** opens the same host settings. For a lobby test,
pick **JK Zone Online** as host. Join through **Multiplayer → Join Game →
JK Zone** on the same relay and select the **[Co-op]** row. The **All games**,
**Competitive** and **Co-op** filters change only which rows are visible.
The main-menu **Co-op → Join Co-op** shortcut still shows campaigns only.
If the shortcut uses a separate relay or the lobby offers isolated lists,
use the shortcut on both desktops. Co-op can share the regular JK and MotS room lists
if the relay passes the [campaign settings](JKZONE_CAMPAIGN_V2.md) through
intact. Two desktop processes on one machine tested the public relay with
both opening missions using the development MCP build. For a browser
teammate, check that the desktop tag and browser both support JKCP v2.
The public relay test above used desktop participants only.

Upgrade both seats together. An older client can replay a previous mission
even if the host has the new campaign fixes. At the story vote, click a
path on each client. The host breaks ties. One player can skip a movie for
the party. Wait for the next menu before pressing another key.

Keep a separate copy of saves you care about. Campaign scripts, cutscenes,
level changes and restoring a co-op save still need testing across both
games.

## Graphics options

**Classic OpenGL** is the default. In **Setup → Display → Renderers**, pick
a preset first, then adjust **Image**, **Lighting** or **Vulkan**. Changing
presets replaces those adjustments. **OK** saves all pages for this player.
**Cancel** discards the changes. If a new renderer causes problems, choose
**Classic OpenGL** again and click **OK**.

Vulkan needs a compatible driver. If ray tracing is unavailable, the game can
fall back to raster rendering, and if Vulkan fails it can fall back to OpenGL.
With a Vulkan renderer selected, the Windows x64 package offers two additional
options on the **Vulkan** page.

- **FSR 3.1** can reduce the resolution of the 3D scene while keeping the HUD
  at window resolution. Only the Windows package bundles AMD's optional
  FidelityFX DLLs. Keep them beside the executable. They may need the x64
  Microsoft Visual C++ Redistributable. If FSR can't start, the game uses
  native resolution. Frame generation is unavailable.
- **HDR output → Auto scRGB** is experimental. Enable HDR in Windows first
  and use an HDR display in windowed or borderless mode. **Paper white** and
  **Peak** adjust brightness during Vulkan gameplay. Menus, captures,
  exclusive fullscreen and unsupported displays use SDR. The extra frame
  transfers can reduce performance. The **Image** page's HDR buffer only
  changes internal rendering precision.

## Linux developer tools

Player builds keep agent hooks off. On this branch, the [MCP 1.7.0 kit](OPENJKDF2_MCP.md)
builds as a separate ZIP with scripts, examples and tests. Its 18 tools
include paired graphics captures, local two-player tests with shared mods and an opt-in live JK Zone
test for each stock campaign opener. For paired tests, build the same tag
on Linux with GameNetworkingSockets and `OPENJKDF2_AGENT_HOOKS=ON`.
Live relay tests also require `PLATFORM_JKZONE`. Playing co-op needs only
the player download and your game data. On main, current x64 desktop
builds support [Indy inspection](INDY.md) with `-indy --inspect`. The regular
player archives do not bundle the optional Jones3DEX game module. Build
that separately for [headless gameplay](OPENJKDF2_MCP.md#indiana-jones-and-the-infernal-machine)
or to [verify a compiled edit](OPENJKDF2_MCP.md#test-a-rebuilt-canyonlands-level).
[DroidWorks missions](OPENJKDF2_MCP.md#droidworks) use the native Linux
agent build and your four game archives. The older releases precede these tests.

## Updating

When a newer release is out, the game says so in its menus, and a click opens
the release's page: see [Release check](RELEASE_CHECK.md). Download the new
file and unpack it over the old one. Your saves and settings live with your
game data, so they stay.

## What's in a package

- the game and the libraries it loads
- `HOW-TO-PLAY.md` (this page), `README-OpenJKDF2.md` and `CHANGELOG_FORK.md`
- `licenses/` and `THIRD_PARTY_NOTICES.md`: the licenses of what the package
  carries
- `SOURCE_URL.txt` and `SUBMODULES.txt`: the exact source it was built from,
  and how to check it out
- `SHA256SUMS.txt`
- on Linux, `DEPENDENCIES.txt` and `LINKAGE.txt`; on Windows, the build's PE
  and toolchain records

`README-RETAIL-FIDELITY.md` covers the build checks, and the open question
about some engine code's provenance (see
[Distribution and provenance](../RETAIL_FIDELITY.md#distribution-and-provenance-boundary)).

## How they're made

`.github/workflows/release-binaries.yml` runs when a release is published.
The Windows game comes from the Windows x64 retail-fidelity build, with its
PE and DLL checks. The Linux game comes from
`scripts/check_desktop_source_build.sh`, then
`scripts/ci/package_release_linux.sh` packages it and sets it to look for its
libraries beside itself. Each game is attached to the release as soon as
it's built. To build a release's games again, run the workflow by hand on the
release's tag.
