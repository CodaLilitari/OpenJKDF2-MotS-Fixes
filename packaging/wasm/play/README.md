# Play tests

These play the web build in real browsers, two or three at a time, against a small stand-in for the jediknight.zone lobby (`lobby.mjs`). They read both games and compare them: every thing in the level, every wall and sector, what each player carries. The tests in `../test` don't need the game. These do.

Everything runs on one computer and nothing leaves it. The game's files have to be your own. The browsers keep a copy of them under `WORK`: delete that folder when you're done.

## Running one

1. Get the engine. The WebAssembly workflow on this branch leaves it as `jkweb-play-test`. To build it yourself, build the web engines as the workflow does, then run `bash packaging/wasm/play/build.sh play-web`.
2. In this folder, run `npm install` and `npx @puppeteer/browsers install chrome-headless-shell@stable`.
3. Run a test:

```sh
export GAME="/path/to/Star Wars Jedi Knight"   # or to Mysteries of the Sith
export CHROME=/path/to/chrome-headless-shell
bash run.sh campaign-tour.mjs /path/to/play-web 2,3,4
```

`run.sh` needs Linux (WSL will do), about 2 GB of free memory, and Python with Pillow for the screenshots. It lists its other settings at the top.

The engine is the tree's own plus `testhook.inc`, which lets a test end a level, use everything in it, or ask what a player carries. The host's cheats are always on in it, so don't play with others on it.

## The tests

Each says at its top how to call it. Those marked with a star also work with Mysteries of the Sith.

| Test | What it plays |
| --- | --- |
| `campaign-tour.mjs` * | The campaign with two players, through any list of levels |
| `campaign-fight.mjs` | Both players shoot the first level's enemies |
| `campaign-saber.mjs` | Both players go at a level's enemies with the saber |
| `campaign-alone.mjs` * | The guest goes ahead alone: do the enemies there wake up, also for one who has died once? |
| `campaign-bodies.mjs` * | Enemies thrown about in the host's game: do they lie at one place in both? |
| `campaign-scene.mjs` | The scene that some of Jedi Knight's levels begin with, such as before a boss |
| `campaign-late-join.mjs` * | The host uses everything in a level, then someone joins |
| `campaign-secrets.mjs` * | Someone joins after the host has found secrets |
| `campaign-gear.mjs` * | What each player carries, level by level |
| `campaign-leave.mjs` * | Leaving between levels, the end of the campaign, and starting it again |
| `campaign-vote.mjs` | The light or dark vote |
| `host-alone.mjs` | The host alone, level after level |
| `memory.mjs` | How much memory each player's browser takes |
| `experimental-coop.mjs`, `experimental-coop-watch.mjs` | An Experimental Co-op room, and someone watching it |
| `match-join-times.mjs` | How long two joiners wait, at the start and at the next level |
| `match-next-level.mjs` * | From the end of an ordinary match into the next level |
| `join-changes.mjs`, `join-bodies.mjs` * | What a joiner misses when the level changes during or before the join |
| `number-reused.mjs`, `link-drops.mjs`, `connection-dead.mjs` | A joiner's number used again, a direct link that drops, and a connection that dies unnoticed |
| `chat-line.mjs` | Whether the chat line stays closed after a message |
