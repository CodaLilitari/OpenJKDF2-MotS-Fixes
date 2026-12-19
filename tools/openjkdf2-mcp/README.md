# openjkdf2-mcp

Pure-stdlib Python 3.11+ local stdio MCP server for `OpenJKDF2-MotS-Fixes`.

## Files

- `server.py` — executable MCP stdio entry point, config loader, and 10-tool registry (`python3 -B tools/openjkdf2-mcp/server.py`)
- `mcp_stdio.py` — zero-dependency JSON-RPC 2.0 stdio transport (NDJSON + `Content-Length:` framing, strict stdout isolation)
- `paths.py` — strict local path/symlink validation, JK/MotS root inspection, and clean `0700` isolated staging
- `png_util.py` — pure-stdlib P6 PPM parser, lossless PNG encoder, and PNG IHDR/CRC inspector
- `engine_ops.py` — `engine_doctor`, `capture_view`, `render_probe`, `run_scenario`, `PUPTRACE`/`RENDERPROBE` parsers, and process-group/Xvfb lifecycle
- `session_manager.py` — supervised live `-agent` session manager (`session_start`, `session_state`, `session_input`, `session_capture`, `session_logs`, `session_stop`) with watchdog reaper
- `scenario_runner.py` — isolated subprocess wrapper invoking `scripts/agent_scenario.py`
- `example_config.json` — sample JSON config for `--config`
- `tests/test_mcp_server.py` — pure-stdlib `unittest` suite covering protocol framing, path/image utilities, parsers, all 10 tools, and subprocess EOF cleanup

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

Full tool reference, hook contracts, safety invariants, and troubleshooting are documented in [`docs/OPENJKDF2_MCP.md`](../../docs/OPENJKDF2_MCP.md).
