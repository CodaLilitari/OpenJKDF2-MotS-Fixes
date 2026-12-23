# Campaign co-op in JKWeb

This experimental mode brings the stock Jedi Knight and Mysteries of the Sith campaigns into the regular multiplayer lobby. It adapts Vespera’s co-op implementation and the shared lobby work from [OpenJKDF2-MotS-Fixes](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes). Both players should use the same JKWeb build for testing. A PR build may differ from the public site.

## Start a game

1. Both players pick the same game and use their own full installation. Jedi Knight needs the stock `episode/JK1.GOB` and MotS needs `episode/JKM.GOO` alongside the normal game resources. Leave mods off.
2. The host chooses **Host Co-op** on the room page, selects the game folder and chooses **Set up campaign**. Choose or create a player when prompted. With the original game files already loaded, **Multiplayer → Host Co-op** opens the same dialog.
3. Set the game name, optional password and difficulty. Friendly fire starts off and enemy scaling starts on. Choose **OK**. The two-player session begins on Nar Shaddaa or Rebel Base.
4. The guest chooses **Join** on that game in the shared lobby, picks the matching folder and chooses **Join Co-op**. Alternatively, use **Multiplayer → Join Game** and select the room marked **[Co-op]**. Enter the password if prompted. Let the initial world transfer finish.
5. Check that the host sees the guest join and both players can move. The campaign uses the level’s hero. The Escape menu offers objectives and **Warp to Host / Teammate**.

## What the lobby checks

A campaign uses the normal JK Zone provider, game list and room. What marks it is the `JKCP` record its host adds to the game's entry. The co-op mode flag isn't enough, because **Experimental Co-op** (Host, Advanced) sets it too. Those rooms stay ordinary rooms: anyone can join or watch them, their maps and mods are shared, and they play by the rules they had before.

The page goes by the `campaign` field of the lobby's status, which a lobby sets for entries that carry the record. When a lobby doesn't send the field, a stock campaign level that has the co-op flag, or lists no mode at all, is labeled unverified and requires a deliberate join. The engine then checks the record in both the advertised entry and the current welcome. Changing the selected room, game, map or session settings can require a fresh join. A mismatched game, unavailable local level or unsupported protocol stays out of play.

Each browser checks the campaign archive directory locally. The host does not offer campaign data through custom map or mod transfer. Directory checks confirm the expected files are present. The engine separately checks the loaded world when a guest joins.

The campaign belongs to the host. Settings, objectives, checkpoints, cutscenes and level changes count only when they come from the host, while quest items, warp requests and which enemies a guest sees also go from a guest to the host. The host's difficulty lasts for the session and isn't saved to a guest's player profile. A guest who joins later gets the level as it is by then: opened doors, used switches, moved lifts and who stands on them, keys, secrets and objectives. The host's game runs the enemies, and either player wakes one by seeing it. Bodies and dropped things lie where they do in the host's game. The game's room closes when the campaign ends.

Campaigns stay out of Quick Join, Watch and ranked match reporting. The demo, Imperial Network Protocol, playlists, mod campaigns and disk save or restore are outside this flow. A host-only restore could leave guests on different world state. In-session checkpoints and intermissions use the co-op protocol.

## Reproduce the checks

From the repository root, run the following checks without any retail data.

```sh
node packaging/wasm/test/campaign-lobby-test.mjs
sh packaging/wasm/test/passwords-test.sh
sh packaging/wasm/test/sithcomm-test.sh
sh packaging/wasm/test/scripted-test.sh
python3 packaging/wasm/test/campaign-core-test.py --cc gcc --sanitize
sh packaging/wasm/test/campaign-late-join-test.sh
sh packaging/wasm/test/campaign-movers-test.sh
sh packaging/wasm/test/campaign-enemies-test.sh
sh packaging/wasm/test/campaign-bodies-test.sh
sh packaging/wasm/test/key-on-a-mover-test.sh
```

The WebAssembly workflow builds Asyncify and JSPI. Serve its web artifact with a compatible lobby. For a multiplayer smoke test, use separate browser profiles and a private room. Keep game data out of the web artifact.

- Repeat the host and join steps for both games. Look for matching world checksums, a join notice, movement from both players and the same enemies and objectives.
- Check wrong passwords, a missing campaign, a full game and switching back to competitive multiplayer. Check that a locked campaign still prompts for the password.
- Host an ordinary game with **Experimental Co-op** ticked, and check that a second browser can join it and watch it.
- For longer playtests, verify checkpoint respawn, synchronized doors and goals, level transitions, the ready screen and story votes. Test direct WebRTC and relay fallback separately. A successful first mission join alone does not verify a full campaign.
