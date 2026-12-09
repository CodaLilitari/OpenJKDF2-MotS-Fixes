# Playing a release build

Every release of OpenJKDF2-MotS-Fixes comes with ready-to-run games for
Windows, Linux and macOS. GitHub Actions builds them from the release's tag.
They don't include any game data: you need your own installed Jedi Knight:
Dark Forces II or Mysteries of the Sith. The Steam version works.

## What to download

Open the release's page (the newest is always at
[releases/latest](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/releases/latest))
and pick the file for your computer under **Assets**:

| File | For |
| --- | --- |
| `OpenJKDF2-MotS-Fixes-<tag>-windows-x64.zip` | Windows 10 or 11, 64-bit |
| `OpenJKDF2-MotS-Fixes-<tag>-linux-x64.tar.gz` | 64-bit Linux, built on Ubuntu 24.04 |
| `OpenJKDF2-MotS-Fixes-<tag>-macos-arm64.zip` | Macs with Apple Silicon (M1 and later) |
| `OpenJKDF2-MotS-Fixes-<tag>-macos-x64.zip` | Macs with an Intel processor |

The `.sha256` file beside each holds that file's SHA-256 checksum, and
`SHA256SUMS.txt` inside lists every file's.

## Finding your game

The game looks for your Jedi Knight files in this order:

1. the folder that `OPENJKDF2_ROOT` names (`OPENJKMOTS_ROOT` for Mysteries of
   the Sith)
2. the folder it's started from, when that holds the game's `resource`
   folder (on macOS, the folder that holds `OpenJKDF2.app`)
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
tar -xzf OpenJKDF2-MotS-Fixes-<tag>-linux-x64.tar.gz
cd OpenJKDF2-MotS-Fixes-<tag>-linux-x64
./openjkdf2
```

The game uses the system's OpenAL, GTK 3, libcurl and OpenGL. On Ubuntu 24.04
they come from `sudo apt install libopenal1 libgtk-3-0t64 libcurl4t64`.
`DEPENDENCIES.txt` names each library, the package it came from on the build
machine, and the newest glibc the game needs. Older distributions may not
have that glibc. There, [build the release](DESKTOP_SOURCE_RELEASE.md)
yourself.

## macOS

1. Unzip the file and move `OpenJKDF2.app` where you like.
2. Apple hasn't notarized the app. The first time you open it, macOS stops it:
   go to **System Settings → Privacy & Security** and choose **Open Anyway**.
   On older macOS versions, Control-click the app and choose **Open** instead.
3. Pick your Jedi Knight folder when the game asks.

To point it at a game folder yourself, start it from Terminal:

```sh
OPENJKDF2_ROOT="/path/to/Jedi Knight" OpenJKDF2.app/Contents/MacOS/openjkdf2-64
```

## Mysteries of the Sith

Start the game with `-motsCompat`. It then looks for Mysteries of the Sith,
and `OPENJKMOTS_ROOT` names that folder:

```powershell
$env:OPENJKMOTS_ROOT = 'C:\Games\Mysteries of the Sith'
.\openjkdf2-64.exe -motsCompat
```

On Linux, it's `./openjkdf2 -motsCompat`. On macOS, run
`OpenJKDF2.app/Contents/MacOS/openjkdf2-64 -motsCompat` from Terminal.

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
PE and DLL checks. The Linux and macOS games come from
`scripts/check_desktop_source_build.sh`, then
`scripts/ci/package_release_native.sh` packages them. On Linux, that script
sets the game to look for its libraries beside itself. On macOS, it checks
that the app loads nothing from outside itself and macOS. Each game is
attached to the release as soon as it's built. To build a release's games
again, run the workflow by hand on the release's tag.
