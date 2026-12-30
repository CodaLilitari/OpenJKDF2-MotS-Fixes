---
name: openjedaii-indy
description: Inspect Indiana Jones and the Infernal Machine levels, compare RED COG links with OpenJedaii, test a CND or Prism edit, and verify handler delivery or quicksaves through the native player and MCP.
---

# Test an Indy edit in OpenJedaii

Work from the OpenJedaii checkout or its matching developer kit. See the
[player guide](../../docs/INDY.md) and [MCP guide](../../docs/OPENJKDF2_MCP.md#indiana-jones-and-the-infernal-machine).
Use a licensed installation. Keep game files, rebuilt worlds, saves, paths
and session reports private. Work on copies outside game and source trees.
Keep the source NDY, archive order, export options, version and CND digest
together so a run can be reproduced.

## Choose the test

- On Linux or WSL, check `engine_doctor.gameRoots.indy` and the actual
  `indy_run` input schema. For COG tracing, use a matching integrated
  module and MCP 1.10 or later with `cog_index` and `cog_links`.
  `indy_inspect` can inspect the install without the gameplay module.
- For a native Windows or Linux player, use Python 3.11+ from the kit root.
  Pass the OpenJedaii player as `PLAYER` and the licensed installation as
  `DATA`. The script checks the installed levels and exercises the game.

```sh
python -B tools/openjkdf2-mcp/tests/live_indy_player.py --player "$PLAYER" --data "$DATA" --gameplay
```

- For a vine or web regression, run the
  [nine live placements](../../docs/INDY.md#cut-the-nine-vine-and-web-barriers)
  with the matching game module. Use
  `python -B tools/openjkdf2-mcp/tests/live_indy_barriers.py --player "$PLAYER" --data "$DATA"`.
  Add `--case 06_vol-22` to isolate the guarded block. Check the cut and
  intact routes, both faces and movement after fresh load and F8. Report
  developer positioning, equipment and the Volcano protection setting.
- To look at a place without the game module, use the player's
  [`-indy --fly`](../../docs/INDY.md#fly-through-a-level-in-this-engine) with
  `--view` and `--shot`. It shows geometry, objects, light, water, sky and fog.
  To see whether Indy fits through a gap, reaches a floor or gets out of the
  water, use [`-indy --walk`](../../docs/INDY.md#walk-through-a-level-in-this-engine)
  with `--press` and `--shot` and read the position that it prints. Climbing, the
  whip and weapons are missing. A level's scripts run if the engine knows all their
  commands: Canyonlands' do, and the log names the ones that others lack. There
  `use` in `--press` picks something up, `treasure` in the output counts it, and
  `--scene` shows the opening. For everything else test in the module.
- For a material edit, check the original and changed surface bindings in
  `indy_inspect`, then confirm `world.surface` in `indy_run`. Compare
  the same camera and frame before describing a visual change. Use
  [Prism](https://github.com/CodaLilitari/Coda-Prism) to examine an embedded material.
- For [a save test](../../docs/OPENJKDF2_MCP.md#verify-an-indy-quicksave),
  run the live test with `--quicksave`. Reuse the returned `quickSave.resume`
  and the exact CND digest for a continuation. Start fresh to trace COGs.

## Verify the world

List stock missions with `indy_inspect` and `{"list_levels":true}`.
For an edit, have the operator configure the trusted CND as `indy_test_level`.
Compare its SHA-256 to the export record and `gameRoots.indy.testLevel`.
Supply the matching `level` and `level_sha256` on **every** inspection and run.
Without the digest the tool loads installed data. Require `testLevel.sha256`,
`testLevel.readObserved` and, after integrated gameplay, `testLevel.gameRead`.
On the native test use `--test-file` for a rebuilt Canyonlands CND.

## Compare the opening links

1. Keep a complete ordered JSON array from [RED](https://github.com/CodaLilitari/RED/blob/red/main/docs/indy.md#audit-placed-scripts)
   via `sed_cog_links` or `red-agent cog-links`. Follow every `nextOffset`
   from offset zero through null. Keep the same NDY and archive revisions.
2. On a fresh start, ask `indy_run` for `cog_links`. Try this installed example.

```json
{"level":"01_bab.cnd","frames":3,"cog_links":true}
```

3. Set `REPORT` to the session's `cog-links.json` and `HASH` to the returned
   `cogLinks.sha256`. Compare locally with the corresponding RED pages.

```sh
python -B tools/openjkdf2-mcp/compare_indy_links.py --game "$REPORT" --sha256 "$HASH" --red red-pages.json
```

4. Exit 0 means typed links matched. On 1, inspect `differences` by slot
   and parameter. On 2, repair the inputs. On 3, inspect `untyped` and
   `schemaIssue` separately. Preserve unresolved declarations. Account for
   `extraWorldSlots` created by the game. The comparison checks indexed
   bindings and cannot prove source identity or event delivery.
5. On a match, check `positionalOnlyInstances` and `positionalOnlyReferences`.
   These were compared by position. `positionalOnly` lists up to 32 examples.
   For a detailed lookup, call `sed_bindings` with the same level and archives,
   the instance's `cog` and its `scriptSha256` as `expectedScriptSha256`.
   Identify a parameter by its zero-based index, including non-reference
   slots in the count. Preserve repeated names and distinguish index `0`
   from `-1`. Keep `positionalOnly: true` layouts read-only.
6. Compare `matchedRegistrations` with `matchedEventCandidates`. A zero mask
   permits a link to register while excluding events. Check the handler before
   claiming delivery.

## Test one trigger

Identify the zero-based placement slot and script. Select that `cog_index`
at launch. Check `openingCog.references` for registration and the effective
mask. A zero mask can register without becoming an event candidate.
Compare an idle run with two identical movement runs. Verify key delivery,
player position, sector and health before interpreting the trace.

For the edited Canyonlands example only, `CYN_sparkles.cog` slot 15
parameter 1 changes from -1 to surface 668. Add the verified `level_sha256`
to these arguments. Omit `keys` for the idle control.

```json
{"level":"00_cyn.cnd","frames":935,"step_ms":33,"cog_index":15,"keys":[{"frame":900,"key":"Up","duration":20}]}
```

Check `openingCog.messages.items` for `entered` (6) from surface 668
(sender type 6), player thing 0 (source type 3), link ID 0. Record the
game time and code address. The reference run reached it once at 30,907 ms.
Repeat with the link unset and with surface 626 as negative controls.
The same walk went over the ledge by frame 1,000.

Report the count and `messages.truncated`. Only the first 32 entries are
retained. A truncated list cannot establish absence or an exact count for
one event. Treat handler entry, state change and visible effect as separate
observations.
