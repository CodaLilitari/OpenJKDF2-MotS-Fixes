#!/usr/bin/env python3
"""Local stdio MCP server for OpenJedaii (Python 3.11+ stdlib only)."""
from __future__ import annotations

import argparse
import atexit
import json
import os
from pathlib import Path
import signal
import sys
import threading
from typing import Any

# Ensure sibling modules resolve cleanly when invoked as `python3 -B tools/openjkdf2-mcp/server.py`.
SERVER_DIR = Path(__file__).resolve().parent
if str(SERVER_DIR) not in sys.path:
    sys.path.insert(0, str(SERVER_DIR))

from engine_ops import (
    ProcessRegistry,
    ServerConfig,
    capture_view,
    engine_doctor,
    render_probe,
    run_scenario_tool,
)
from mcp_stdio import StdioMCPServer, ToolSpec
from paths import (
    PathValidationError,
    check_bool,
    ensure_private_dir,
    read_regular_json,
    validate_absolute_path,
)
from session_manager import SessionManager
from network_sessions import network_specs
from indy import indy_doctor, indy_inspect_spec, indy_spec

VERSION = "1.10.0"
SERVER_NAME = "openjkdf2-mcp"
SERVER_INSTRUCTIONS = (
    "OpenJedaii single-player and paired multiplayer MCP server. GNS is local. Live JK Zone campaign tests require explicit opt-in. "
    "Unifies -capture (sed-engine-capture-v1 / sdl-offscreen), -renderprobe, -agent live sessions, "
    "OPENJKDF2_PUPPET_TRACE=1, and agent_scenario/agent_report workflows. "
    "For two players use network_start followed by network_state, network_input, network_capture or network_graphics_run, and network_stop. "
    "Use session_start or run_scenario for DroidWorks missions with --droidworks-root. "
    "Use indy_inspect for maps and materials, indy_run for isolated play with licensed data. "
    "Continue an Indy quicksave with its quickSave.resume, same level and any original level_sha256. "
    "Never mutates source JK/MotS/DroidWorks installations; all sessions run in private 0700 isolated staging directories."
)

CONFIG_ALLOWED_KEYS = {"binary", "jk_root", "mots_root", "droidworks_root", "sessions_dir", "allow_native", "indy_binary", "indy_root",
                       "indy_test_level"}


def _default_sessions_dir() -> Path:
    return Path(f"/tmp/openjkdf2-mcp-sessions-{os.getuid()}")


def load_config(argv: list[str] | None = None) -> ServerConfig:
    return _parse_options(argv)[0]


def _parse_options(argv: list[str] | None) -> tuple[ServerConfig, argparse.Namespace]:
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--call", choices=("engine_doctor", "indy_inspect", "indy_run"), help="Run a standalone tool once and print JSON")
    parser.add_argument("--args", help="JSON object for --call (default {})")
    parser.add_argument("--indy-binary", help="Use the same path as --binary for integrated Indy or pin legacy Jones3D-headless")
    parser.add_argument("--droidworks-root", help="Flat DroidWorks GOB set (OPENJKDF2_MCP_DROIDWORKS_ROOT)")
    parser.add_argument("--indy-test-level", help="Optional operator-selected campaign CND for verified tests")
    parser.add_argument("--indy-root", help="Indy install or Resource directory (OPENJKDF2_MCP_INDY_ROOT)")
    parser.add_argument("--config", help="Optional JSON config file for engine, game paths, sessions and display policy")
    parser.add_argument("--binary", help="Pinned path to openjkdf2 binary (env: OPENJKDF2_MCP_BINARY)")
    parser.add_argument("--jk-root", help="Pinned JK1 data root containing resource/ and episode/ (env: OPENJKDF2_MCP_JK_ROOT)")
    parser.add_argument("--mots-root", help="Pinned MotS data root containing resource/ and episode/ (env: OPENJKDF2_MCP_MOTS_ROOT)")
    parser.add_argument(
        "--sessions-dir",
        help="Private 0700 root for isolated sessions (env: OPENJKDF2_MCP_SESSIONS_DIR)",
    )
    parser.add_argument("--allow-native", action="store_true", help="Permit explicit requests to use the desktop display")
    args = parser.parse_args(argv)
    if args.args is not None and not args.call:
        parser.error("--args requires --call")

    file_cfg: dict[str, Any] = {}
    if args.config:
        cfg_path = validate_absolute_path(args.config, label="config", must_exist=True, expect_file=True, reject_symlinks=True)
        loaded = read_regular_json(cfg_path)
        if loaded is None:
            raise PathValidationError(f"Config file not found: {cfg_path}")
        unknown = set(loaded) - CONFIG_ALLOWED_KEYS
        if unknown:
            raise PathValidationError(f"Unknown config file keys: {', '.join(sorted(unknown))}")
        file_cfg = loaded

    def pick(cli_val: str | None, cfg_key: str, env_key: str) -> str | None:
        if cli_val is not None:
            return cli_val
        if cfg_key in file_cfg and file_cfg[cfg_key] is not None:
            if not isinstance(file_cfg[cfg_key], str):
                raise PathValidationError(f"Config '{cfg_key}' must be a string path")
            return file_cfg[cfg_key]
        env_val = os.environ.get(env_key)
        return env_val if env_val else None

    allow_native = check_bool("allow_native", file_cfg.get("allow_native", False))
    binary_raw = pick(args.binary, "binary", "OPENJKDF2_MCP_BINARY")
    jk_raw = pick(args.jk_root, "jk_root", "OPENJKDF2_MCP_JK_ROOT")
    mots_raw = pick(args.mots_root, "mots_root", "OPENJKDF2_MCP_MOTS_ROOT")
    sessions_raw = pick(args.sessions_dir, "sessions_dir", "OPENJKDF2_MCP_SESSIONS_DIR")

    binary_path = (
        validate_absolute_path(binary_raw, label="binary", must_exist=False, reject_ancestor_symlinks=True)
        if binary_raw
        else None
    )
    jk_path = (
        validate_absolute_path(jk_raw, label="jk_root", must_exist=False, reject_ancestor_symlinks=True)
        if jk_raw
        else None
    )
    mots_path = (
        validate_absolute_path(mots_raw, label="mots_root", must_exist=False, reject_ancestor_symlinks=True)
        if mots_raw
        else None
    )
    def optional_path(key: str) -> Path | None:
        value = pick(getattr(args, key), key, "OPENJKDF2_MCP_" + key.upper())
        return (validate_absolute_path(value, label=key, must_exist=False, reject_ancestor_symlinks=True)
                if value is not None else None)

    indy_binary = optional_path("indy_binary")
    indy_root = optional_path("indy_root")
    indy_test_level = optional_path("indy_test_level")
    droid_root = optional_path("droidworks_root")
    sessions = validate_absolute_path(sessions_raw or str(_default_sessions_dir()), label="sessions_dir",
                                      must_exist=False, reject_ancestor_symlinks=True)
    for name, root in (("indy_root", indy_root), ("droidworks_root", droid_root)):
        if root and (sessions.is_relative_to(root) or root.is_relative_to(sessions)):
            raise PathValidationError(f"Use separate trees for sessions_dir and {name}")
    sessions_dir = ensure_private_dir(
        sessions,
        label="sessions_dir",
    )

    return ServerConfig(
        binary=binary_path,
        jk_root=jk_path,
        mots_root=mots_path,
        sessions_dir=sessions_dir,
        allow_native=args.allow_native or allow_native,
        indy_binary=indy_binary,
        indy_root=indy_root,
        indy_test_level=indy_test_level,
        droidworks_root=droid_root,
    ), args


def doctor(args, config, registry, manager):
    report = engine_doctor(args, config, registry, manager.list_sessions())
    if config.indy_binary is not None or config.indy_root is not None or config.indy_test_level is not None:
        check = indy_doctor(config)
        report["gameRoots"]["indy"] = check
        if not check["valid"]:
            report["warnings"].append(f"indy configuration invalid: {check['error']}")
    return report


def build_tool_specs(
    config: ServerConfig,
    manager: SessionManager,
    registry: ProcessRegistry,
) -> list[ToolSpec]:
    """Construct the local engine and paired network tools."""
    backend_schema = {
        "type": "string",
        "enum": ["sdl-offscreen", "xvfb"] + (["native"] if config.allow_native else []),
        "default": "sdl-offscreen",
    }
    binary_schema = {"type": "string", "description": "If supplied, must match the server-configured binary."}
    root_schema = {"type": "string", "description": "If supplied, must match the configured root for this game."}
    shot_schema: dict[str, Any] = {
        "type": "object",
        "additionalProperties": False,
        "required": ["sector", "pos", "pyr"],
        "properties": {
            "name": {"type": "string", "description": "Optional simple shot filename stem (e.g. 'corridor')."},
            "width": {"type": "integer", "minimum": 64, "maximum": 2048, "default": 960},
            "height": {"type": "integer", "minimum": 64, "maximum": 2048, "default": 640},
            "sector": {"type": "integer", "minimum": 0, "maximum": 1000000},
            "frame": {"type": "integer", "minimum": 1, "maximum": 120, "default": 3},
            "timeout_ms": {"type": "integer", "minimum": 1000, "maximum": 60000, "default": 30000},
            "pos": {
                "type": "array",
                "items": {"type": "number"},
                "minItems": 3,
                "maxItems": 3,
                "description": "World position [x, y, z].",
            },
            "pyr": {
                "type": "array",
                "items": {"type": "number"},
                "minItems": 3,
                "maxItems": 3,
                "description": "Orientation [pitch, yaw, roll] in degrees (yaw 0 looks along +Y).",
            },
            "fov": {"type": "number", "minimum": 20, "maximum": 140, "default": 90.0, "description": "Horizontal FOV in degrees."},
        },
    }

    shared_options = {
        "startup": {"type": "string", "description": "Absolute path to a dedicated mod directory. Its contents are copied into each session."},
        "episode_files": {"type": "array", "items": {"type": "string"}, "maxItems": 32},
        "cog_prefixes": {
            "oneOf": [
                {"type": "array", "items": {"type": "string"}, "minItems": 1, "maxItems": 16},
                {"type": "string"},
            ],
            "description": "Optional COG script filename prefixes for OPENJKDF2_AGENT_COG_PREFIXES (e.g. ['*'] or ['gb_', '01_']).",
        },
        "puppet_trace": {"type": "boolean", "default": False, "description": "Enable OPENJKDF2_PUPPET_TRACE=1 stdout trace."},
    }
    input_step_schema: dict[str, Any] = {
        "type": "object",
        "properties": {
            "op": {
                "type": "string",
                "enum": ["tap", "key", "mouse", "button", "text", "release", "rp_cmd", "sleep"],
                "description": "Input operation kind (alias: 'action').",
            },
            "action": {
                "type": "string",
                "enum": ["tap", "key", "mouse", "button", "text", "release", "rp_cmd", "sleep"],
                "description": "Alias for 'op'.",
            },
            "key": {"oneOf": [{"type": "string"}, {"type": "integer"}], "description": "Named key (W, Up, Enter, Escape, Digit4, F9) or SDL scancode 1..255."},
            "seconds": {"type": "number", "description": "Duration in seconds (tap: <=1.5s; sleep: <=10s)."},
            "down": {"type": "boolean", "description": "Key/button pressed state for 'key' or 'button'."},
            "dx": {"type": "integer", "minimum": -2048, "maximum": 2048},
            "dy": {"type": "integer", "minimum": -2048, "maximum": 2048},
            "button": {"type": "integer", "minimum": 1, "maximum": 5, "description": "SDL mouse button (1=left, 2=middle, 3=right)."},
            "text": {"type": "string", "minLength": 1, "maxLength": 127},
            "command": {"type": "string", "minLength": 1, "maxLength": 127, "description": "Roleplay command text for 'rp_cmd'."},
        },
    }

    return [
        ToolSpec(
            name="engine_doctor",
            description=(
                "Check OpenJKDF2 binary executable/SHA-256 and whether -DOPENJKDF2_AGENT_HOOKS=ON is compiled in, "
                "inspect Xvfb and EGL/Mesa readiness, validate configured game data roots, and list active managed sessions."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "properties": {
                    "binary": binary_schema,
                    "jk_root": root_schema,
                    "mots_root": root_schema,
                    "droidworks_root": root_schema,
                },
            },
            handler=lambda a: doctor(a, config, registry, manager),
        ),
        ToolSpec(
            name="capture_view",
            description=(
                "Capture 1..16 posed camera shots using OpenJKDF2 -capture (sed-engine-capture-v1) in an isolated temp staging directory. "
                "Defaults to sdl-offscreen + software Mesa (no Xvfb required), converts PPM to PNG, and parses engine sidecar JSON."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "required": ["game", "episode", "map"],
                "properties": {
                    "game": {"type": "string", "enum": ["jk", "mots"]},
                    "episode": {"type": "string", "description": "Episode name (e.g. 'jk1', 'JKM')."},
                    "map": {"type": "string", "description": "Map JKL filename (e.g. '01narshadda.jkl', 's1l1_rebelbase.jkl')."},
                    "shots": {
                        "type": "array",
                        "items": shot_schema,
                        "minItems": 1,
                        "maxItems": 16,
                        "description": "1..16 posed camera definitions (alternative to top-level single-shot fields).",
                    },
                    "name": {"type": "string", "description": "Single-shot name (when omitting 'shots')."},
                    "width": {"type": "integer", "minimum": 64, "maximum": 2048, "default": 960},
                    "height": {"type": "integer", "minimum": 64, "maximum": 2048, "default": 640},
                    "sector": {"type": "integer", "minimum": 0, "maximum": 1000000, "description": "Single-shot sector index."},
                    "frame": {"type": "integer", "minimum": 1, "maximum": 120, "default": 3},
                    "timeout_ms": {"type": "integer", "minimum": 1000, "maximum": 60000, "default": 30000},
                    "pos": {"type": "array", "items": {"type": "number"}, "minItems": 3, "maxItems": 3},
                    "pyr": {"type": "array", "items": {"type": "number"}, "minItems": 3, "maxItems": 3},
                    "fov": {"type": "number", "minimum": 20, "maximum": 140, "default": 90.0},
                    "binary": binary_schema,
                    "data_root": root_schema,
                    "startup": {"type": "string", "description": "Optional absolute path to mod startup directory (-path startup)."},
                    "episode_files": {"type": "array", "items": {"type": "string"}, "maxItems": 32},
                    "backend": backend_schema,
                    "software": {"type": "boolean", "default": True},
                    "multiplayer": {"type": "boolean", "default": False, "description": "Use -mp mode for MP character model inspection."},
                    "character": {"type": "string", "description": "Optional MPC basename when multiplayer=true."},
                    "no_hud": {"type": "boolean", "default": True},
                    "include_image": {"type": "boolean", "default": False, "description": "Attach base64 PNG image content blocks."},
                    "keep_session": {"type": "boolean", "default": False, "description": "Retain full staged capture directory instead of cleaning it up."},
                    "output_dir": {"type": "string", "description": "Optional absolute directory to copy PNGs and sidecar JSONs into."},
                },
            },
            handler=lambda a: capture_view(a, config, registry),
        ),
        ToolSpec(
            name="render_probe",
            description=(
                "Run OpenJKDF2 -renderprobe to capture 3 post-composite backbuffer PNGs (with optional bloom/SSAO), "
                "parse RENDERPROBE_CAPTURE/COMPLETE/FAILED/JKGM_UPLOAD receipts, and parse all .png.txt metadata sidecars."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "required": ["game", "episode", "map"],
                "properties": {
                    "game": {"type": "string", "enum": ["jk", "mots"]},
                    "episode": {"type": "string"},
                    "map": {"type": "string"},
                    "bloom": {"type": "boolean", "default": False},
                    "ssao": {"type": "boolean", "default": False},
                    "width": {"type": "integer", "minimum": 640, "maximum": 4096, "default": 1280},
                    "height": {"type": "integer", "minimum": 480, "maximum": 2160, "default": 720},
                    "frames": {"type": "integer", "minimum": 3, "maximum": 18000, "default": 300},
                    "delay_ms": {"type": "integer", "minimum": 0, "maximum": 60000, "default": 3000},
                    "binary": binary_schema,
                    "data_root": root_schema,
                    "startup": {"type": "string"},
                    "episode_files": {"type": "array", "items": {"type": "string"}, "maxItems": 32},
                    "xvfb": {
                        "type": "boolean", "default": True, "enum": [True, False] if config.allow_native else [True],
                        "description": "Use a private Xvfb display. Disabling requires server permission for desktop use.",
                    },
                    "software": {"type": "boolean", "default": True},
                    "timeout_seconds": {"type": "number", "minimum": 5, "maximum": 600, "default": 150},
                    "output_dir": {"type": "string"},
                    "include_image": {"type": "boolean", "default": False},
                    "keep_session": {"type": "boolean", "default": False},
                },
            },
            handler=lambda a: render_probe(a, config, registry),
        ),
        ToolSpec(
            name="session_start",
            description=(
                "Stage an isolated single-player -agent session via agent_workspace.prepare_session, launch supervised OpenJKDF2 "
                "(default backend sdl-offscreen), wait for agent ping, and return session_id and initial state. "
                "For game=droidworks, supply a mission such as Incline.jkl and omit episode. "
                "Optional startup can contain a RED JKL and loose Prism MAT/CMP overrides. "
                "The droid and mission must be active before the session is returned."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "required": ["game", "map"],
                "properties": {
                    "game": {"type": "string", "enum": ["jk", "mots", "droidworks"]},
                    "episode": {"type": "string", "description": "Required for JK and MotS only."},
                    "map": {"type": "string"},
                    "binary": binary_schema,
                    "data_root": root_schema,
                    **shared_options,
                    "backend": backend_schema,
                    "software": {"type": "boolean", "default": True},
                    "audio": {"type": "boolean", "default": False},
                    "width": {"type": "integer", "minimum": 640, "maximum": 4096, "default": 1024},
                    "height": {"type": "integer", "minimum": 480, "maximum": 2160, "default": 768},
                    "max_seconds": {"type": "number", "minimum": 10, "maximum": 3600, "default": 300},
                    "startup_timeout": {"type": "number", "minimum": 5, "maximum": 120, "default": 60},
                    "wait_for_level": {"type": "boolean", "default": False},
                    "dismiss_briefing": {"type": "boolean", "default": False, "description": "Retry Escape (on cutscene/video guiStates 1,4,8,10,12,15) or Enter (on briefing menus) until levelActive=true, menuActive=false, and player!=null."},
                },
            },
            handler=manager.session_start,
        ),
        ToolSpec(
            name="session_state",
            description=(
                "Query read-only live telemetry state from a running -agent session "
                "(player position/velocity/health/inventory/puppetTracks, paths, cogs, render stats, roleplay, graphics)."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "required": ["session_id"],
                "properties": {
                    "session_id": {"type": "string"},
                    "timeout": {"type": "number", "minimum": 0.5, "maximum": 60, "default": 10},
                },
            },
            handler=manager.session_state,
        ),
        ToolSpec(
            name="session_input",
            description=(
                "Send one ordinary input command or a bounded sequence (1..32 steps) of tap, key, mouse, button, text, "
                "release, rp_cmd, or sleep to a live -agent session, optionally returning fresh state afterward."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "required": ["session_id"],
                "properties": {
                    "session_id": {"type": "string"},
                    "sequence": {
                        "type": "array",
                        "items": input_step_schema,
                        "minItems": 1,
                        "maxItems": 32,
                        "description": "Ordered sequence of 1..32 input steps (total sleep/tap <= 30s).",
                    },
                    "action": {"type": "string", "enum": ["tap", "key", "mouse", "button", "text", "release", "rp_cmd", "sleep"]},
                    "op": {"type": "string", "enum": ["tap", "key", "mouse", "button", "text", "release", "rp_cmd", "sleep"]},
                    "key": {"oneOf": [{"type": "string"}, {"type": "integer"}]},
                    "seconds": {"type": "number"},
                    "down": {"type": "boolean"},
                    "dx": {"type": "integer", "minimum": -2048, "maximum": 2048},
                    "dy": {"type": "integer", "minimum": -2048, "maximum": 2048},
                    "button": {"type": "integer", "minimum": 1, "maximum": 5},
                    "text": {"type": "string", "minLength": 1, "maxLength": 127},
                    "command": {"type": "string", "minLength": 1, "maxLength": 127},
                    "return_state": {"type": "boolean", "default": True},
                    "timeout": {"type": "number", "minimum": 1, "maximum": 60, "default": 10},
                },
            },
            handler=manager.session_input,
        ),
        ToolSpec(
            name="session_capture",
            description=(
                "Capture the live composed frame of a running -agent session (agent/frame-N.ppm), convert to PNG, "
                "and optionally return fresh state and/or an inline base64 PNG image content block."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "required": ["session_id"],
                "properties": {
                    "session_id": {"type": "string"},
                    "include_image": {"type": "boolean", "default": False},
                    "include_state": {"type": "boolean", "default": False},
                    "timeout": {"type": "number", "minimum": 1, "maximum": 60, "default": 15},
                },
            },
            handler=manager.session_capture,
        ),
        ToolSpec(
            name="session_logs",
            description=(
                "Read bounded tails and diagnostic matches (reusing agent_report.MATCHERS) from engine.stdout.log, "
                "engine.stderr.log, debug.log, and xvfb.log, and parse OPENJKDF2_PUPPET_TRACE=1 PUPTRACE lines into structured track records."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "required": ["session_id"],
                "properties": {
                    "session_id": {"type": "string"},
                    "tail_lines": {"type": "integer", "minimum": 1, "maximum": 500, "default": 80},
                    "max_matches": {"type": "integer", "minimum": 1, "maximum": 256, "default": 64},
                    "max_puptrace": {"type": "integer", "minimum": 1, "maximum": 1024, "default": 256},
                    "sources": {
                        "type": "array",
                        "items": {"type": "string", "enum": ["engine.stdout.log", "engine.stderr.log", "debug.log", "xvfb.log"]},
                        "minItems": 1,
                    },
                },
            },
            handler=manager.session_logs,
        ),
        ToolSpec(
            name="session_stop",
            description=(
                "Orderly release + quit a running -agent session, wait for clean exit (force-killing only on timeout), "
                "stop any owned Xvfb, update run.json, and optionally build an HTML/PNG report or clean up the session directory."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "required": ["session_id"],
                "properties": {
                    "session_id": {"type": "string"},
                    "build_report": {"type": "boolean", "default": False},
                    "cleanup": {"type": "boolean", "default": False},
                    "grace_seconds": {"type": "number", "minimum": 0.5, "maximum": 30, "default": 15},
                },
            },
            handler=manager.session_stop,
        ),
        ToolSpec(
            name="run_scenario",
            description=(
                "Validate and execute a bounded JSON mod smoke scenario via scripts/agent_scenario.py "
                "(inline JSON or scenario_path), returning pass/fail status, failed step diagnostics, summary.json, and HTML/PNG report path."
            ),
            input_schema={
                "type": "object",
                "additionalProperties": False,
                "properties": {
                    "scenario": {"type": "object", "description": "Inline scenario JSON object (schemaVersion 1)."},
                    "scenario_path": {"type": "string", "description": "Absolute local path to scenario JSON file."},
                    "game": {"type": "string", "enum": ["jk", "mots", "droidworks"], "description": "Optional override for scenario.launch.game."},
                    "binary": binary_schema,
                    "data_root": root_schema,
                    **shared_options,
                    "backend": backend_schema,
                    "software": {"type": "boolean", "default": True},
                    "audio": {"type": "boolean", "default": False},
                    "width": {"type": "integer", "minimum": 640, "maximum": 4096, "default": 1024},
                    "height": {"type": "integer", "minimum": 480, "maximum": 2160, "default": 768},
                    "timeout_seconds": {"type": "number", "minimum": 1, "maximum": 3600, "default": 180},
                    "build_report": {"type": "boolean", "default": True},
                },
            },
            handler=lambda a: run_scenario_tool(a, config, registry),
        ),
        indy_inspect_spec(config, registry),
        indy_spec(config, registry),
        *network_specs(manager, input_step_schema, shared_options),
    ]


def create_mcp_server(
    config: ServerConfig,
) -> tuple[StdioMCPServer, SessionManager, ProcessRegistry]:
    """Assemble the StdioMCPServer, SessionManager, and ProcessRegistry (testable without global fds)."""
    registry = ProcessRegistry()
    manager = SessionManager(config, registry)
    shutdown_lock = threading.Lock()
    did_shutdown = False

    def shutdown_once() -> None:
        nonlocal did_shutdown
        with shutdown_lock:
            if did_shutdown:
                return
            did_shutdown = True
        manager.shutdown_all()

    server = StdioMCPServer(
        name=SERVER_NAME,
        version=VERSION,
        instructions=SERVER_INSTRUCTIONS,
        on_shutdown=shutdown_once,
    )
    for spec in build_tool_specs(config, manager, registry):
        server.register_tool(spec)
    return server, manager, registry


def main(argv: list[str] | None = None) -> int:
    try:
        config, options = _parse_options(argv)
    except (PathValidationError, OSError, ValueError) as exc:
        print(f"[openjkdf2-mcp] configuration error: {exc}", file=sys.stderr, flush=True)
        return 2

    server, manager, registry = create_mcp_server(config)
    shutdown_lock = threading.Lock()
    did_shutdown = False

    def cleanup_all() -> None:
        nonlocal did_shutdown
        with shutdown_lock:
            if did_shutdown:
                return
            did_shutdown = True
        manager.shutdown_all()
        registry.cleanup_all()

    atexit.register(cleanup_all)

    def _on_signal(signum: int, _frame: Any) -> None:
        print(f"[openjkdf2-mcp] received signal {signum}; shutting down child sessions", file=sys.stderr, flush=True)
        raise SystemExit(0)

    signal.signal(signal.SIGINT, _on_signal)
    signal.signal(signal.SIGTERM, _on_signal)

    if options.call:
        try:
            args = json.loads(options.args if options.args is not None else "{}")
            if not isinstance(args, dict):
                raise ValueError("--args must be a JSON object")
            response = server.handle_message({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                                              "params": {"name": options.call, "arguments": args}})
            if response is None or "result" not in response:
                raise ValueError("Tool call rejected")
            result = response["result"]
            print(result["content"][0]["text"])
            return 1 if result.get("isError") else 0
        except ValueError as exc:
            print(json.dumps({"ok": False, "error": str(exc)}))
            return 2
        finally:
            cleanup_all()

    # Dedicate original fd 1 exclusively to JSON-RPC protocol output and redirect
    # fd 1 + sys.stdout to stderr so no stray print() can ever corrupt the MCP wire.
    protocol_fd = os.dup(1)
    os.dup2(2, 1)
    sys.stdout = sys.stderr

    in_stream = sys.stdin.buffer
    out_stream = os.fdopen(protocol_fd, "wb", buffering=0)
    try:
        server.serve(in_stream, out_stream)
    except (KeyboardInterrupt, SystemExit):
        pass
    finally:
        cleanup_all()
        try:
            out_stream.close()
        except OSError:
            pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
