# Handoff: the campaign pilot

December 23, 2026. This branch keeps the two scripted players in case they are needed
again. It isn't meant to be merged. The fixes they led to have pull requests of their
own.

## Which branch has what

| Branch | What | Where it goes |
| --- | --- | --- |
| `red/campaign-pilot` | The pilots, the survey, the plans, the workbench, and an engine with everything below merged in | Stays here |
| `red/coop-fixes` | Only the fixes, without the pilots | [#29](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/pull/29), on top of [#26](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/pull/26) |
| `red/upstream-lit-face-clip` | The crash at a lit wall | [shinyquagsire23/OpenJKDF2#571](https://github.com/shinyquagsire23/OpenJKDF2/pull/571) |
| `red/upstream-archive-handles` | The archive that runs out of handles | [shinyquagsire23/OpenJKDF2#572](https://github.com/shinyquagsire23/OpenJKDF2/pull/572) |
| `red/jkweb-lit-face-clip` | The crash at a lit wall, for JKWeb's desktop builds | [tristamus/OpenJKDF2#246](https://github.com/tristamus/OpenJKDF2/pull/246) |

To test newer co-op code, merge it into this branch. The pilots only touch
`src/Main/stdAgent*.c`, the places in the engine that call them, and `tools/campaign-pilot`.

## Starting on a new machine

1. Build and prepare as [the guide](../../docs/CAMPAIGN_PILOT.md#running-it) says. Mapping
   all 39 levels takes some hours on two cores, once. The maps of December 23 are kept on
   Andrei's PC, in two archives with a README (`red-pilot-kit`), because they come from the
   game's files. Unpacked in the work folder, they save those hours.
2. `play 07yun` is the quickest test: half a minute. Then `play s1l1_rebelbase` for
   Mysteries of the Sith.
3. `workbench/farm.py` with `jk` plays all light-side levels, and with `mots` those of
   Mysteries of the Sith.
4. `campaign`, then `check` on its folder. That takes about 40 minutes per game at three
   times the speed, and wants two cores to itself.

On four cores, two pairs at seven times the speed work well. With three pairs, guests
lose the connection.

## Where the pilots are weak

A level that fails now and then at one of these isn't a co-op bug:

- **Jedi Knight 2 and 18:** small lifts that both want. They wait for each other, and
  sometimes for too long.
- **Jedi Knight 9:** whoever falls off the pipeline comes back through a crawlspace, and
  two can't pass each other in there.
- **Jedi Knight 19a:** the jump across the hall, under fire.
- **Mysteries 2:** the platform over the pit takes a few tries.
- **Mysteries 8:** the climb out of the water at the shore.
- **Mysteries 9:** a minute to get into the last crate. If they miss it, the level begins
  again for both, which is right.

## What to look at first after a change to the engine

- **Deaths in a row at the same place.** The count is in `result.json`. The runs in
  `results/` had about 50 per player for Jedi Knight.
- **`DISAGREE` lines** in the logs: a creature that is dead in one game and alive in the
  other.
- **A step that only the host or only the guest never gets past.** Most real bugs looked
  like that.

## Left for later

- Medium and Hard, three or four players, `--lag` over a whole campaign, lost packets.
- The four levels of the dark path (`16b`, `17b`, `20b`, `21b`) have been played twice,
  the others many times.
