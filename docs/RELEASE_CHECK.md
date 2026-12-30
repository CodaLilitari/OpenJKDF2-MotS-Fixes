# Release check: a notice when a newer release is out

When the game starts, it asks GitHub whether this fork has a release that the
build you're running doesn't have. If there's one, a notice says so in the
menus, and clicking it opens the release's page.

## Older builds

The repository moved from `CodaLilitari/OpenJKDF2-MotS-Fixes` to
`CodaLilitari/OpenJedaii`. Older versions can miss release notices after a
repository rename. In the in-game console, enter these two lines separately.

```text
net_releaseRepo CodaLilitari/OpenJedaii
update check
```

Builds from this source use the new address automatically, even if a profile
still names the old fork. A custom repository or a disabled check stays as set.
The check opens a release page only at your request.

## What it does

1. When the game starts, a background thread asks GitHub's API for the fork's
   latest release.
2. GitHub then compares the commit your build was made from with that
   release's tag.
3. If the release has commits that your build doesn't, a notice shows at the
   top left of the menus for ten seconds:

   ```
   A new OpenJedaii release is out: mots-fixes-2026.12.10.1
   Click here to open its page on GitHub.
   ```

   Clicking it opens the release's page in your web browser.

A build of the latest release, or of a later commit, is current, and the game
shows nothing. The check never holds up the game: offline, or when GitHub
doesn't answer, the game starts as usual and shows nothing. The notice waits
for a menu, so it never comes up in the middle of a match.

The check itself downloads and installs nothing. The release's page has the
new games for Windows and Linux: download yours and unpack it over the old one
([Playing a release build](BINARY_RELEASES.md)). On a Mac, or if you build
from source, build the new release with the
[desktop build guide](DESKTOP_SOURCE_RELEASE.md).

## The console's `update`

The console (Shift+~ in multiplayer, ~ in single player) has an `update`
command:

- `update` says whether a newer release is out, with its page. If the last
  check got no answer, it asks GitHub again.
- `update check` asks GitHub again anyway.
- `update open` opens the latest release's page.

## Settings

These are console variables. Type the name and a value in the console, such
as `net_disableUpdates 1`. The game keeps them in `openjkdf2_cvars.json`.

| Variable | What it does |
| --- | --- |
| `net_disableUpdates 1` | Turns the check off. It's upstream OpenJKDF2's switch for its own updater, so a setting you made there still holds. |
| `net_testUpdate 1` | Shows the notice even when your build is current, to see how it looks. |
| `net_releaseRepo owner/name` | Checks another GitHub repository's releases. It's `CodaLilitari/OpenJedaii` unless you change it. |

## What it sends

The check makes two HTTPS requests to `api.github.com` each time the game
starts:

- one for the latest release
- one for the comparison, which names your build's commit and the release's
  tag

There's no account or token. Like any website, GitHub sees your IP address.
It answers 60 such requests an hour from one address, and a check past that
limit shows nothing.

The game doesn't check in a screen capture, a render probe or an agent
session.

## Upstream's updater

OpenJKDF2's own updater asked shinyquagsire23/OpenJKDF2 for its latest
release. On Windows and macOS, whenever that release's version differed from
the build's, it offered to download upstream's build, and on Windows a click
put that build in place of this one. The fork no longer calls it, so an
upstream release can't replace a fork build. Its
switches `net_disableUpdates` and `net_testUpdate` work for the release check
instead.

## Where it lives

| File | What it does |
| --- | --- |
| `src/Platform/Common/stdReleaseCheck.cpp` | The check: its thread, GitHub's two answers, the notice's text and the page |
| `src/Main/jkQuakeConsole.c` | Starts the check, and shows the notice when a menu is up |
| `src/Main/sithCommand.c` | The console's `update` |
| `src/Tests/run_release_check_test.py` | The host regression group `release-check`, and a `--live` check against GitHub |
