# Joining jediknight.zone games, step by step

This guide walks through joining a [jediknight.zone](https://jediknight.zone)
game from this fork's desktop build, and then hosting one. Vespera took the
screenshots in a session on the live site. In it, a desktop player joined a
game hosted in the browser build, then hosted a game of its own. For how the
connection works, and its settings, see the [JK Zone guide](JKZONE.md).

## What you need

- This fork's game. For Windows or Linux, download it from the
  [latest release](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/releases/latest):
  [Playing a release build](BINARY_RELEASES.md) says which file to take and
  how to start it. On a Mac, or to build it yourself, use the
  [desktop build guide](DESKTOP_SOURCE_RELEASE.md). JK Zone is in every build.
- Your own installed Jedi Knight or Mysteries of the Sith. The first time the
  game starts, it asks for your game folder if it can't find it.
- A player. On the main menu, **Players** picks one or makes one. Its name is
  the name you play and chat under on jediknight.zone.
- An internet connection. There's no port to open or forward.

The steps are the same in Mysteries of the Sith, whose screens look a little
different.

## Joining a game

### 1. Main menu: Multiplayer

![The main menu, with the build's version in the corner](images/jkzone/01-main-menu.jpg)

Choose **Multiplayer**. The corner shows the build you're running: here
version 0.9.9, from commit `63a2cd49`.

### 2. Join Game

![The Multiplayer menu: Join Game, Host Game and Multiplayer Characters](images/jkzone/02-multiplayer-menu.jpg)

Choose **Join Game**. **Multiplayer Characters** is where you can make your
multiplayer characters ahead of time, but you can also make one while you
join.

### 3. Pick JK Zone

![Choose a network provider, with JK Zone (jediknight.zone) picked](images/jkzone/03-network-provider.jpg)

Pick **JK Zone (jediknight.zone)** and press **Ok**. The list starts on Valve
GNS each time, so pick JK Zone each time too. Valve GNS is OpenJKDF2's own
connection, to a host's address, and it doesn't reach jediknight.zone.

### 4. Choose a game

![The join list, with a browser player's game picked and its details below](images/jkzone/04-join-list.jpg)

The list holds the games hosted on jediknight.zone for the game you're
running: Jedi Knight games in Jedi Knight, and Mysteries of the Sith games in
Mysteries of the Sith. Pick one, and its details show under the boxes:

- its name, episode and level (`JK1MP` and `m2.jkl` here, Nar Shaddaa Loading
  Terminal in Jedi Training)
- how many are playing, out of how many, the highest Jedi rank it allows, and
  **Password** when it has one
- on the third line, the mod it runs, if any, and **Hit what you see** with its
  hit reach when the host picked those hit rules

The box under the list holds the lobby's address, `jediknight.zone`. Leave it
as it is.

If the list is empty, nobody is hosting for your game right now, and you can
host one yourself (see [Hosting a game](#hosting-a-game)). Games from the
site's free demo aren't listed, because they run other files.

### 5. Type the password, if there is one

![The join screen with the password typed in, blurred here](images/jkzone/05-password.jpg)

For a game with a password, type it into the **Password** box. Then press
**Ok**. The lobby checks the password, and after several wrong ones it makes
you wait a minute before you try again.

### 6. Pick your character

![Load Character: the game's episode, level and rank on the left, your multiplayer characters on the right](images/jkzone/06-character.jpg)

As in any Jedi Knight multiplayer game, pick the multiplayer character you'll
play, or make one with **New**, and press **Ok**. The left side shows the
game's episode, level and highest rank.

### 7. Connecting

![Host contacted - receiving data](images/jkzone/07-host-contacted.jpg)

The game reaches the host through the lobby and gets the match from it.

If you don't have the game's level, or your copy differs from the host's, the
level comes from the host first, and the loading screen shows the progress.
If the host runs a mod you don't have, the game gets the mod and **restarts
into it**. Join the same game again after the restart: it's still picked on
the join screen. [Levels and mods](JKZONE.md#levels-and-mods) has the details.

### 8. Play

![In the match, facing the host](images/jkzone/08-in-game.jpg)

You're in. In this session the host was playing in a web browser on
jediknight.zone.

## Checking the connection: `jkzone` in the console

![The console after the jkzone command](images/jkzone/09-jkzone-console.jpg)

In a match, **Shift+~** opens the console. Type `jkzone` and press Enter:

```
JK Zone lobby jediknight.zone (connected), in room 1414 as id 2;
  direct links built; packets: 1/99 relay, 435/729 direct, 15900/16014 fast
links: player 1: up, fast lane, direct; transfers: no transfers;
  hit rules: Hit what you see (reach 300 ms); player 1: claims, timed motion
```

- **connected**: you're connected to the lobby.
- **in room 1414 as id 2**: the game's number on the lobby, and your player
  id in it. A host sees **hosting** here.
- **packets**: how many went out and came in through the lobby (relay), over
  direct links (direct), and on the direct links' fast lane, which carries
  positions (fast).
- **links**: the link to each other player. **up, fast lane, direct** is the
  best you can have. **through TURN** means a relay server carries the link,
  and **connecting** means it isn't up yet.
- **transfers**: levels and mods that are coming in or going out.
- **hit rules**: the match's hit rules, then how you play with each player.
  **claims, timed motion** means Hit what you see. **Classic** means the
  original game's rules.

## Lobby and chat

![Lobby and chat, in the Free Demo Room](images/jkzone/10-lobby-and-chat.jpg)

**Lobby and chat**, at the bottom of the join screen, opens the site's lobby
inside the game. The top line counts who's on jediknight.zone, and **Online**
lists them. On the right is a room's chat: Nar Shaddaa in Jedi Knight,
Sith: Asteroid in Mysteries of the Sith. **Other room** moves on to the next
of the site's three rooms. This screenshot shows the Free Demo Room, two
presses on from Nar Shaddaa.

You chat under your player name. Type a line, then press Enter or **Say**.
Everyone in the room reads it, on the site too, and the site's chat rules
apply: no links, at most 400 characters a line, slow mode and moderation.
**Back** returns to the join screen.

## Hosting a game

![The host screen with JK Zone's hit rules, the password blurred](images/jkzone/11-host-screen.jpg)

Choose **Multiplayer → Host Game**, pick **JK Zone (jediknight.zone)** and
press **Ok**. Then fill in the host screen as with any connection: the game's
name (VesperaDesk's Game here, after the player's name), how many can play,
the limits, the episode and level, and a password if you want one.

With JK Zone, the screen also has **Hit rules**, under the level list:
**Classic** or **Hit what you see**. Hold the mouse over one, and the line
above the buttons says what it does. [Hit
rules](JKZONE.md#hit-rules-classic-or-hit-what-you-see) explains both.
**Advanced** has the hit reach, which is 300 ms unless you change it, and the
tick rate, 16 ms for JK Zone as in the browser build. JK Zone doesn't use the
**Server Port**: players reach you through the lobby and direct links.

Press **Ok** and pick your character, and the level loads. Your game then
shows up in your game's room on jediknight.zone:

![Your game in the site's Nar Shaddaa room, as Game 2, with a lock for its password](images/jkzone/12-site-room.jpg)

Here it's **Game 2**, with a lock because it has a password. Browser players
join it from there with **Join**, and desktop players find it in their join
list. A browser player who lacks your custom level or mod gets it from you, as
a desktop player does.

## When something goes wrong

- **The join list is empty, but the site shows a game.** Check that the game
  is for the one you're running, and isn't from the free demo. Check that the
  box under the list says `jediknight.zone`. The `OPENJKDF2_JKZONE` environment
  variable, if it's set, points the game at another lobby (see
  [Settings](JKZONE.md#settings)).
- **A wrong password.** The game says so after you pick your character, and
  takes you back to the join screen. After several wrong ones, the lobby asks
  you to wait a minute before you try again.
- **The host plays a newer JK Zone netcode.** The game's message names this
  build's netcode. Get the [latest release](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/releases/latest), then join again. A
  host on an older netcode can't be joined from this build.
- **The game restarts as you join.** It got the host's mod and restarted into
  it. Join again: the game is still picked.
- **"This game needs a level or mod that this game couldn't get."** The level
  or mod didn't come through from the host. Try joining again.
- **The other players move in steps.** Type `jkzone` in the console. If a
  player's link isn't **up**, packets go through the lobby, which carries five
  positions a second. Check that `libdatachannel.dll` (`.so` on Linux) is next
  to the game, or on macOS in the app's `Contents/MacOS`, and that
  `OPENJKDF2_JKZONE_DIRECT` isn't set to `0`.
