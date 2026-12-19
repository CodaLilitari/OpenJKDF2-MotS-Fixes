# Campaign co-op in JKWeb

This experimental mode brings the stock Jedi Knight and Mysteries of the Sith campaigns into the regular multiplayer lobby. It adapts Vespera’s co-op implementation and the shared lobby work from [OpenJKDF2-MotS-Fixes](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes). Both players should use the same JKWeb build for testing. A PR build may differ from the public site.

## Start a game

1. Both players pick the same game and use their own full installation. Jedi Knight needs the stock `episode/JK1.GOB` and MotS needs `episode/JKM.GOO` alongside the normal game resources. Leave mods off.
2. The host chooses **Host Co-op** on the room page, selects the game folder and chooses **Set up campaign**. Choose or create a player when prompted. With the original game files already loaded, **Multiplayer → Host Co-op** opens the same dialog.
3. Set the game name, optional password and difficulty. Friendly fire starts off and enemy scaling starts on. Choose **OK**. The two-player session begins on Nar Shaddaa or Rebel Base.
4. The guest chooses **Join** on that game in the shared lobby, picks the matching folder and chooses **Join Co-op**. Alternatively, use **Multiplayer → Join Game** and select the room marked **[Co-op]**. Enter the password if prompted. Let the initial world transfer finish.
5. Check that the host sees the guest join and both players can move. The campaign uses the level’s hero. The Escape menu offers objectives and **Warp to Host / Teammate**.

## What the lobby checks

A campaign uses the normal JK Zone provider, game list and room. The page checks the mode bit. If status omits the mode, a stock campaign episode is labeled unverified and requires a deliberate join. The engine checks both the advertised entry and the current welcome for the campaign flag and JKCP metadata. Changing the selected room, game, map or session settings can require a fresh join. A mismatched game, unavailable local level or unsupported protocol stays out of play.

Each browser checks the campaign archive directory locally. The host does not offer campaign data through custom map or mod transfer. Directory checks confirm the expected files are present. The engine separately checks the loaded world when a guest joins.

Campaigns stay out of Quick Join, Watch and ranked match reporting. The demo, Imperial Network Protocol, playlists, mod campaigns and disk save or restore are outside this flow. A host-only restore could leave guests on different world state. In-session checkpoints and intermissions use the co-op protocol.

## Reproduce the checks

From the repository root, run the following checks without any retail data.

```sh
node packaging/wasm/test/campaign-lobby-test.mjs
node packaging/wasm/test/ladder-test.mjs
sh packaging/wasm/test/passwords-test.sh
python3 packaging/wasm/test/campaign-core-test.py --cc gcc --sanitize
```

The WebAssembly workflow builds Asyncify and JSPI. Serve its web artifact with a compatible lobby. For a multiplayer smoke test, use separate browser profiles and a private room. Keep game data out of the web artifact.

- Repeat the host and join steps for both games. Look for matching world checksums, a join notice, movement from both players and the same enemies and objectives.
- Check wrong passwords, a missing campaign, a full game and switching back to competitive multiplayer. Check that a locked campaign still prompts for the password.
- For longer playtests, verify checkpoint respawn, synchronized doors and goals, level transitions, the ready screen and story votes. Test direct WebRTC and relay fallback separately. A successful first mission join alone does not verify a full campaign.
