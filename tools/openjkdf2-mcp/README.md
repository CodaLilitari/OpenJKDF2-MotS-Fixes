# openjkdf2-mcp

Version 1.10.0 provides 18 local stdio tools for `OpenJedaii` using the Python 3.11+ standard library.

For a guided level or trigger test, use the [Indy skill](../../skills/openjedaii-indy/SKILL.md).

## Files

- `server.py` — executable MCP stdio entry point, config loader, and tool registry (`python3 -B tools/openjkdf2-mcp/server.py`)
- `mcp_stdio.py` — zero-dependency JSON-RPC 2.0 stdio transport (NDJSON + `Content-Length:` framing, strict stdout isolation)
- `paths.py` — strict local path/symlink validation, JK, MotS and DroidWorks root inspection, and clean `0700` isolated staging
- `png_util.py` — pure-stdlib P6 PPM parser, lossless PNG encoder, and PNG IHDR/CRC inspector
- `engine_ops.py` — `engine_doctor`, `capture_view`, `render_probe`, `run_scenario`, `PUPTRACE`/`RENDERPROBE` parsers, and process-group/Xvfb lifecycle
- `session_manager.py` — supervised live `-agent` session manager (`session_start`, `session_state`, `session_input`, `session_capture`, `session_logs`, `session_stop`) with watchdog reaper
- `indy.py` inspects GOB/CND geometry and materials and checks live worlds, camera frames, traces and inputs. See [Indy setup and CLI](../../docs/OPENJKDF2_MCP.md#indiana-jones-and-the-infernal-machine) and `tests/live_indy.py`. [Verify a quicksave](../../docs/OPENJKDF2_MCP.md#verify-an-indy-quicksave) and compare F8 against uninterrupted play and a fresh load on one mission or all 17. Pass [`quickSave.resume`](../../docs/OPENJKDF2_MCP.md#continue-an-indy-run) back to `indy_run` to branch from that save. You can also [test a compiled RED edit](../../docs/OPENJKDF2_MCP.md#test-a-rebuilt-canyonlands-level) by SHA-256.
  Use [`cog_index`](../../docs/OPENJKDF2_MCP.md#trace-a-placed-cog) on a fresh start to compare the links the game registered with the handlers it actually entered. The Canyonlands test can also require a specific surface entry after movement.
- [`compare_indy_links.py`](../../docs/OPENJKDF2_MCP.md#compare-a-whole-level-with-red) compares a saved `cog_links` report and RED's paginated graph offline. It matches parameters by index, checks registration separately from event candidacy, and lists read-only Indy placements and unresolved instances separately.
- `network_sessions.py` manages local co-op and multiplayer pairs, checks both rosters and coordinates input.
- `scenario_runner.py` — isolated subprocess wrapper invoking `scripts/agent_scenario.py`
- `example_config.json` — sample JSON config for `--config`
- `tests/test_mcp_server.py` — pure-stdlib `unittest` suite covering protocol framing, path/image utilities, parsers, mock engine interactions and subprocess EOF cleanup
- `tests/live_network.py` runs a separate live check with your own build and licensed game data.

## Quick Start

1. Build `openjkdf2` with `-DOPENJKDF2_AGENT_HOOKS=ON` (see `../../docs/OPENJKDF2_MCP.md`).
2. Run unit tests:
   ```sh
   python3 -B tools/openjkdf2-mcp/tests/test_mcp_server.py
   ```
3. Copy `example_config.json` outside the checkout. Set the trusted engine and game paths for your machine and choose a private sessions directory. Tool requests can only use the configured engine and installations. SDL offscreen and private Xvfb keep the desktop unused by default.
4. Point your MCP client at `server.py`:
   ```json
   {
     "mcpServers": {
       "openjkdf2": {
         "command": "python3",
         "args": ["-B", "/abs/path/to/tools/openjkdf2-mcp/server.py", "--config", "/abs/path/to/openjkdf2-mcp.json"]
       }
     }
   }
   ```

## DroidWorks mission check

Add `droidworks_root` to your private server configuration. Point it to
your four game archives. Use a matching Linux build with agent hooks.
[Mission setup and RED/Prism overrides](../../docs/OPENJKDF2_MCP.md#droidworks)
cover the original game filenames and the limits of this experimental mode.

```sh
python3 -B tools/openjkdf2-mcp/tests/live_droidworks.py --config /absolute/config.json
```

## Local two-player check

Use a Linux SDL build with agent hooks and GameNetworkingSockets (`PLATFORM_GNS`). Supply your own licensed JK or MotS data. The default pair uses two SDL offscreen processes and a local GNS port.

For modded play, `network_start` accepts one shared `startup` directory, `episode_files`, `puppet_trace` and `cog_prefixes`. Check `stagedAssets` against the intended archives, then check the live states for the expected behavior.

1. Call `network_start` with `{"game":"mots","mode":"coop"}`. You can also use `"game":"jk"` or `"mode":"multiplayer"`.
2. Use the returned `pair_id` with `network_state`. Wait for `ready`, then send a host or client sequence with `network_input`.
3. Check the effect in both rosters with `network_state`. Use `network_capture` for a single pair of images or `network_graphics_run` for a short sequence. The latter returns renderer, brightness and frame timing for each player. Set `include_image` to true to receive the PNGs in host then client order for each sample.
4. Save any evidence before `network_stop` removes both session directories. Stopping either session individually ends the pair too.

### Public JK Zone test

Use the corresponding `PLATFORM_JKZONE` agent build. Run
`network_start` with `{"game":"mots","mode":"coop","transport":"jkzone","allow_live_relay":true}`
only when you intend to advertise a short, password-locked test room on
jediknight.zone. Choose `"jk"` for Nar Shaddaa. The second client selects
the assigned room from the regular list. The MCP connection stays on
local stdio. The game uses the public relay with WebRTC disabled.
Call `network_stop` promptly after the test.

See the [tool reference and live test command](../../docs/OPENJKDF2_MCP.md#local-co-op-and-multiplayer-pairs) for stock maps, limits and a complete input example.
