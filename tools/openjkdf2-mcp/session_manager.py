"""Supervised live -agent session lifecycle manager for openjkdf2-mcp."""
from __future__ import annotations

from contextlib import ExitStack
from dataclasses import dataclass, field
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import stat
import subprocess
import sys
import threading
import time
from typing import Any
import uuid

from engine_ops import (
    MAX_LOG_SCAN_BYTES,
    ProcessRegistry,
    ServerConfig,
    parse_puptrace_lines,
    scan_log_diagnostics,
    start_private_xvfb,
    stop_process_group,
)
from mcp_stdio import ToolExecutionError
from paths import (
    atomic_write_json,
    build_isolated_env,
    check_bool,
    check_finite_number,
    check_whole_int,
    ensure_private_dir,
    read_regular_json,
    sha256_file,
    utc_now,
    validate_absolute_path,
    validate_cog_prefixes,
    validate_engine_name,
    validate_game,
)
from png_util import convert_ppm_file_to_png, encode_base64_png

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import agent_report  # type: ignore[import-not-found]
import agent_workspace  # type: ignore[import-not-found]

MAX_ACTIVE_SESSIONS = 8
MAX_STOPPED_HISTORY = 32
MAX_SEQUENCE_STEPS = 32
MAX_STEP_SLEEP = 10.0
MAX_TOTAL_SEQUENCE_SLEEP = 30.0
FRAME_NAME_RE = re.compile(r"frame-([1-9][0-9]{0,9})\.ppm\Z")
SUPPORTED_LOG_SOURCES = ("engine.stdout.log", "engine.stderr.log", "debug.log", "xvfb.log")
# JK_GAMEMODE_VIDEO (1), VIDEO2 (4), VIDEO3 (8), VIDEO4 (10), CUTSCENE (12), MOTS_CUTSCENE (15).
# jkCutscene_Handler skips these only on VK_ESCAPE, not Enter.
CUTSCENE_GUI_STATES = frozenset({1, 4, 8, 10, 12, 15})


@dataclass
class ZoneLaunch:
    """One launch only. Never retain this object in a session or run record."""
    deadline: float
    name: str = field(default_factory=lambda: "Coop test " + secrets.token_hex(4))
    password: str = field(default_factory=lambda: secrets.token_hex(8), repr=False)
    room_id: int | None = None


@dataclass
class ManagedSession:
    session_id: str
    session_dir: Path
    game: str
    episode: str
    map_name: str
    backend: str
    binary: Path
    child: subprocess.Popen[Any]
    display_child: subprocess.Popen[Any] | None
    display: str | None
    started_at: str
    deadline_mono: float
    max_seconds: float
    run_record: dict[str, Any]
    lock: threading.Lock = field(default_factory=threading.Lock)
    stopped: bool = False
    pair_id: str | None = None
    role: str | None = None


def _read_bounded_log_tail(path: Path, max_bytes: int = MAX_LOG_SCAN_BYTES) -> tuple[str, int, bool] | None:
    """Safely read up to the last max_bytes of a regular log file without following symlinks."""
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except FileNotFoundError:
        return None
    except OSError as exc:
        raise ToolExecutionError(f"Cannot safely read {path.name}: {exc.strerror}") from exc
    with os.fdopen(fd, "rb") as stream:
        info = os.fstat(stream.fileno())
        if not stat.S_ISREG(info.st_mode):
            raise ToolExecutionError(f"Log file is not a regular file: {path.name}")
        size = info.st_size
        truncated = False
        if size > max_bytes:
            stream.seek(size - max_bytes)
            truncated = True
        data = stream.read(max_bytes)
    return data.decode("utf-8", errors="replace"), size, truncated


def _read_stderr_excerpt(session_dir: Path, limit: int = 4096) -> str:
    try:
        res = _read_bounded_log_tail(session_dir / "engine.stderr.log", max_bytes=limit)
    except ToolExecutionError:
        return ""
    if res is None:
        return ""
    return res[0].strip()


def _normalize_cog_prefixes_arg(value: Any) -> str:
    if isinstance(value, str):
        tokens = [part for part in value.split(",")]
        return validate_cog_prefixes(tokens)
    return validate_cog_prefixes(value)


def _validate_down_flag(value: Any, label: str = "down") -> int:
    if type(value) is bool:
        return 1 if value else 0
    if type(value) is int and value in (0, 1):
        return value
    raise ToolExecutionError(f"{label} must be boolean (or 0/1)")


def _normalize_input_steps(args: dict[str, Any]) -> list[dict[str, Any]]:
    has_seq = args.get("sequence") is not None
    single_op = args.get("action") or args.get("op")
    if has_seq and single_op is not None:
        raise ToolExecutionError("Provide either 'sequence' or a single 'action'/'op', not both")
    if not has_seq and single_op is None:
        raise ToolExecutionError("Provide either 'sequence' (1..32 steps) or a single 'action'/'op'")

    if has_seq:
        raw_steps = args["sequence"]
        if not isinstance(raw_steps, list) or not 1 <= len(raw_steps) <= MAX_SEQUENCE_STEPS:
            raise ToolExecutionError(f"'sequence' must contain 1 to {MAX_SEQUENCE_STEPS} steps")
    else:
        step_keys = {"action", "op", "key", "seconds", "down", "dx", "dy", "button", "text", "command"}
        raw_steps = [{k: args[k] for k in step_keys if k in args and args[k] is not None}]

    normalized: list[dict[str, Any]] = []
    total_sleep = 0.0
    allowed_by_op: dict[str, set[str]] = {
        "tap": {"op", "action", "key", "seconds"},
        "key": {"op", "action", "key", "down"},
        "mouse": {"op", "action", "dx", "dy"},
        "button": {"op", "action", "button", "down"},
        "text": {"op", "action", "text"},
        "release": {"op", "action"},
        "rp_cmd": {"op", "action", "command"},
        "sleep": {"op", "action", "seconds"},
    }
    for idx, step in enumerate(raw_steps, 1):
        if not isinstance(step, dict):
            raise ToolExecutionError(f"Step #{idx} must be an object")
        if "op" in step and "action" in step and step["op"] != step["action"]:
            raise ToolExecutionError(f"Step #{idx} specifies conflicting 'op' and 'action' values")
        op = step.get("op") or step.get("action")
        if not isinstance(op, str) or op not in allowed_by_op:
            raise ToolExecutionError(
                f"Step #{idx} has unsupported op {op!r}; expected tap, key, mouse, button, text, release, rp_cmd, or sleep"
            )
        extra_step = set(step) - allowed_by_op[op]
        if extra_step:
            raise ToolExecutionError(f"Step #{idx} ({op}) has unsupported fields: {', '.join(sorted(extra_step))}")
        if op == "tap":
            if "key" not in step:
                raise ToolExecutionError(f"Step #{idx} (tap) requires 'key'")
            code = agent_workspace.keycode(step["key"])
            secs = check_finite_number(f"step #{idx}.seconds", step.get("seconds", 0.15), 0.001, 1.5)
            total_sleep += secs
            normalized.append({"op": "tap", "key": step["key"], "keycode": code, "seconds": secs})
        elif op == "key":
            if "key" not in step or "down" not in step:
                raise ToolExecutionError(f"Step #{idx} (key) requires 'key' and 'down'")
            code = agent_workspace.keycode(step["key"])
            down = _validate_down_flag(step["down"], f"step #{idx}.down")
            normalized.append({"op": "key", "key": step["key"], "keycode": code, "down": down})
        elif op == "mouse":
            if "dx" not in step or "dy" not in step:
                raise ToolExecutionError(f"Step #{idx} (mouse) requires 'dx' and 'dy'")
            dx = check_whole_int(f"step #{idx}.dx", step["dx"], -2048, 2048)
            dy = check_whole_int(f"step #{idx}.dy", step["dy"], -2048, 2048)
            normalized.append({"op": "mouse", "dx": dx, "dy": dy})
        elif op == "button":
            if "button" not in step or "down" not in step:
                raise ToolExecutionError(f"Step #{idx} (button) requires 'button' and 'down'")
            btn = check_whole_int(f"step #{idx}.button", step["button"], 1, 5)
            down = _validate_down_flag(step["down"], f"step #{idx}.down")
            normalized.append({"op": "button", "button": btn, "down": down})
        elif op == "text":
            text = step.get("text")
            if not isinstance(text, str) or not 1 <= len(text) <= 127 or not text.strip():
                raise ToolExecutionError(f"Step #{idx} (text) requires 1..127 non-blank printable ASCII chars")
            agent_workspace.validate_command(f"text {text}")
            normalized.append({"op": "text", "text": text})
        elif op == "release":
            normalized.append({"op": "release"})
        elif op == "rp_cmd":
            cmd_text = step.get("command")
            if not isinstance(cmd_text, str) or not 1 <= len(cmd_text) <= 127 or not cmd_text.strip():
                raise ToolExecutionError(f"Step #{idx} (rp_cmd) requires 1..127 non-blank printable ASCII chars")
            agent_workspace.validate_command(f"rp_cmd {cmd_text}")
            normalized.append({"op": "rp_cmd", "command": cmd_text})
        elif op == "sleep":
            secs = check_finite_number(f"step #{idx}.seconds", step.get("seconds"), 0.001, MAX_STEP_SLEEP)
            total_sleep += secs
            normalized.append({"op": "sleep", "seconds": secs})

    if total_sleep > MAX_TOTAL_SEQUENCE_SLEEP:
        raise ToolExecutionError(
            f"Combined sleep/tap duration ({total_sleep:.2f}s) exceeds {MAX_TOTAL_SEQUENCE_SLEEP:g}s sequence limit"
        )
    return normalized


class _EngineExitedEarly(Exception):
    def __init__(self, returncode: int) -> None:
        super().__init__(f"Engine exited with code {returncode}")
        self.returncode = returncode


def _stage_receipt(manifest, binary_hash, startup, episode_files):
    """Canonicalize relative paths and hashes only. Do not expose local source paths."""
    rows = sorted((item["path"], item["size"], item["sha256"]) for item in manifest["files"])
    droid = manifest["game"] == "droidworks"
    if droid:
        startup_rows = [row for row in rows if row[0] not in agent_workspace.DROID_ARCHIVES]
    else:
        startup_rows = [row for row in rows if row[0].startswith("startup/")]
    if startup is not None and not startup_rows:
        raise ToolExecutionError("The selected startup directory contains no mod files")
    extra = {"episode/" + path.name for path in episode_files}
    archives = [{"path": path, "sha256": digest} for path, _, digest in rows
                if path in extra or (droid and path in agent_workspace.DROID_ARCHIVES)
                or (path.startswith("startup/") and path.lower().endswith((".gob", ".goo")))]
    marker = manifest["generatedProfileSha256"] if droid else manifest["installMarkerSha256"]
    content = [manifest["game"], binary_hash, marker, rows]
    return {
        "sha256": hashlib.sha256(json.dumps(content, separators=(",", ":")).encode()).hexdigest(),
        "binarySha256": binary_hash,
        "fileCount": len(rows),
        "startupFileCount": len(startup_rows),
        "episodeFileCount": len(extra),
        # Cap replies even for loose-file mods. Each session retains the complete manifest.
        "archiveCount": len(archives),
        "archivesTruncated": len(archives) > 64,
        "archives": archives[:64],
    }


class SessionManager:
    """Manages active and recently-stopped live -agent engine sessions."""

    def __init__(self, config: ServerConfig, registry: ProcessRegistry) -> None:
        self._config = config
        self._registry = registry
        self._lock = threading.Lock()
        self._sessions: dict[str, ManagedSession] = {}
        self._stopped: dict[str, dict[str, Any]] = {}
        self._stop_event = threading.Event()
        self._reaper = threading.Thread(target=self._watchdog_loop, name="openjkdf2-mcp-reaper", daemon=True)
        self._reaper.start()

    def _watchdog_loop(self) -> None:
        while not self._stop_event.wait(1.0):
            now = time.monotonic()
            expired_ids: dict[str, str] = {}
            with self._lock:
                for sid, sess in self._sessions.items():
                    if sess.pair_id and sess.child.poll() is not None:
                        expired_ids[sid] = "engine-exit"
                    elif now >= sess.deadline_mono:
                        expired_ids[sid] = "max-seconds"
            for sid, reason in expired_ids.items():
                try:
                    self._stop_session_internal(sid, reason=reason, grace_seconds=3.0)
                except ToolExecutionError:
                    pass  # Its partner or a concurrent stop took ownership.
                except Exception as exc:
                    print(f"[openjkdf2-mcp] watchdog stop error for {sid}: {exc}", file=sys.stderr, flush=True)

    def list_sessions(self) -> list[dict[str, Any]]:
        now = time.monotonic()
        with self._lock:
            out: list[dict[str, Any]] = []
            for sess in self._sessions.values():
                out.append({
                    "session_id": sess.session_id,
                    **({"pair_id": sess.pair_id, "role": sess.role,
                        "transport": sess.run_record["transport"]} if sess.pair_id else {}),
                    "session_dir": str(sess.session_dir),
                    "game": sess.game,
                    "episode": sess.episode,
                    "map": sess.map_name,
                    "backend": sess.backend,
                    "pid": sess.child.pid,
                    "alive": sess.child.poll() is None,
                    "startedAt": sess.started_at,
                    "remainingSeconds": round(max(0.0, sess.deadline_mono - now), 1),
                })
            return out

    def _get_active(self, session_id: Any) -> ManagedSession:
        if not isinstance(session_id, str) or not session_id:
            raise ToolExecutionError("session_id must be a non-empty string")
        with self._lock:
            sess = self._sessions.get(session_id)
        if sess is None or sess.stopped:
            raise ToolExecutionError(f"Unknown or already-stopped session_id: {session_id}")
        return sess

    def _assert_alive_locked(self, sess: ManagedSession) -> None:
        rc = sess.child.poll()
        if rc is not None:
            raise _EngineExitedEarly(rc)

    def _handle_early_exit(self, sess: ManagedSession, rc: int) -> None:
        excerpt = _read_stderr_excerpt(sess.session_dir)
        try:
            self._stop_session_internal(sess.session_id, reason="engine-exit", grace_seconds=1.0)
        except ToolExecutionError:
            pass
        detail = f": {excerpt}" if excerpt else ""
        raise ToolExecutionError(f"Engine process exited unexpectedly with code {rc}{detail}")

    def session_start(self, args: dict[str, Any]) -> dict[str, Any]:
        return self._start(args)

    def pair_members(self, pair_id: str) -> dict[str, ManagedSession]:
        if not isinstance(pair_id, str) or not pair_id:
            raise ToolExecutionError("pair_id must be a non-empty string")
        with self._lock:
            return {s.role: s for s in self._sessions.values() if s.pair_id == pair_id and s.role}

    def _start(self, args: dict[str, Any], *, pair_id: str | None = None,
               role: str | None = None, network: str | None = None,
               zone: ZoneLaunch | None = None,
               expected_stage: dict[str, Any] | None = None) -> dict[str, Any]:
        allowed = {
            "game", "episode", "map",
            "binary", "data_root", "startup", "episode_files",
            "backend", "software", "audio", "width", "height",
            "cog_prefixes", "puppet_trace", "max_seconds", "startup_timeout",
            "wait_for_level", "dismiss_briefing",
        }
        extra = set(args) - allowed
        if extra:
            raise ToolExecutionError(f"Unknown session_start parameters: {', '.join(sorted(extra))}")

        with self._lock:
            if len(self._sessions) >= MAX_ACTIVE_SESSIONS:
                raise ToolExecutionError(
                    f"Maximum concurrent sessions ({MAX_ACTIVE_SESSIONS}) reached; stop an existing session first"
                )

        game = validate_game(args.get("game"), live=not (network or pair_id or zone))
        droid = game == "droidworks"
        episode = validate_engine_name(args.get("episode", "droidworks" if droid else None), "episode")
        map_name = validate_engine_name(args.get("map"), "map")
        backend = self._config.resolve_backend(args.get("backend", "sdl-offscreen"))
        software = check_bool("software", args.get("software", True))
        audio = check_bool("audio", args.get("audio", False))
        width = check_whole_int("width", args.get("width", 1024), 640, 4096)
        height = check_whole_int("height", args.get("height", 768), 480, 2160)
        puppet_trace = check_bool("puppet_trace", args.get("puppet_trace", False))
        max_seconds = check_finite_number("max_seconds", args.get("max_seconds", 300.0), 10.0, 3600.0)
        startup_timeout = check_finite_number("startup_timeout", args.get("startup_timeout", 60.0), 5.0, 120.0)
        wait_for_level = check_bool("wait_for_level", args.get("wait_for_level", False))
        dismiss_briefing = check_bool("dismiss_briefing", args.get("dismiss_briefing", False))

        cog_prefixes_str: str | None = None
        if args.get("cog_prefixes") is not None:
            cog_prefixes_str = _normalize_cog_prefixes_arg(args["cog_prefixes"])

        binary = self._config.resolve_binary(args.get("binary"))
        data_root = self._config.resolve_data_root(game, args.get("data_root"))
        startup_path = (
            validate_absolute_path(args["startup"], label="startup", must_exist=True, expect_dir=True, reject_symlinks=True)
            if args.get("startup") is not None
            else None
        )
        if droid:
            if dismiss_briefing or args.get("episode_files"):
                raise ToolExecutionError("DroidWorks has no JK briefing or extra episode archives")
            try:
                cmd = agent_workspace.droid_command(binary, map_name, episode)
            except agent_workspace.AgentError as exc:
                raise ToolExecutionError(str(exc)) from exc
        episode_files: list[Path] = []
        if args.get("episode_files") is not None:
            raw_eps = args["episode_files"]
            if not isinstance(raw_eps, list) or len(raw_eps) > 32:
                raise ToolExecutionError("episode_files must be a list of up to 32 local .gob/.goo paths")
            for item in raw_eps:
                ep = validate_absolute_path(item, label="episode_file", must_exist=True, expect_file=True, reject_symlinks=True)
                if ep.suffix.lower() not in {".gob", ".goo"}:
                    raise ToolExecutionError(f"episode_file must end with .gob or .goo: {ep.name}")
                episode_files.append(ep)

        binary_hash = sha256_file(binary)
        sessions_root = ensure_private_dir(self._config.sessions_dir, label="sessions_dir")
        session_id = f"sess-{uuid.uuid4().hex[:12]}"
        session_dir = sessions_root / session_id

        try:
            manifest = agent_workspace.prepare_session(
                data_root,
                session_dir,
                game=game,
                startup=startup_path,
                episode_files=episode_files,
                droid_mission=map_name if droid else None,
            )
        except Exception as exc:
            raise ToolExecutionError(f"Failed to stage session: {exc}") from exc

        if not droid:
            cmd = [
                str(binary),
                "-agent",
                "-autostart",
                "-mp" if network else "-sp",
                "-episode",
                episode,
                "-map",
                map_name,
                "-windowGUI",
            ]
            if zone is None:
                cmd.extend(["-debug", "log", "-verbose", "2"])
            if game == "mots":
                cmd.append("-motsCompat")
            if (session_dir / "startup").is_dir():
                cmd.extend(["-path", "startup"])

        extra_env: dict[str, str] = {
            "OPENJKDF2_AGENT_DIR": str(session_dir / "agent"),
            "OPENJKDF2_AGENT_BACKEND": backend,
        }
        if network:
            extra_env["OPENJKDF2_AGENT_NETWORK"] = network
        # No session may inherit a relay destination, secret or previous room.
        unset_env = [key for key in os.environ if key.startswith("OPENJKDF2_AGENT_ZONE_")]
        unset_env.extend(["OPENJKDF2_JKZONE", "OPENJKDF2_COOP_RELAY", "OPENJKDF2_JKZONE_DIRECT"])
        if zone is not None:
            unset_env.extend(["OPENJKDF2_PUPPET_TRACE", "OPENJKDF2_AGENT_COG_PREFIXES"])
            extra_env.update(
                OPENJKDF2_AGENT_ZONE_NAME=zone.name,
                OPENJKDF2_AGENT_ZONE_PASSWORD=zone.password,
                OPENJKDF2_JKZONE="wss://jediknight.zone/relay",
                OPENJKDF2_COOP_RELAY="wss://jediknight.zone/relay",
                OPENJKDF2_JKZONE_DIRECT="0",
            )
            if role == "client":
                extra_env["OPENJKDF2_AGENT_ZONE_ROOM"] = str(zone.room_id)
        if cog_prefixes_str is not None:
            extra_env["OPENJKDF2_AGENT_COG_PREFIXES"] = cog_prefixes_str
        if puppet_trace:
            extra_env["OPENJKDF2_PUPPET_TRACE"] = "1"

        run_record: dict[str, Any] = {
            "schemaVersion": 1,
            "startedAt": utc_now(),
            "binarySha256": binary_hash,
            "command": cmd,
            "backend": backend,
            "softwareGL": software,
            "nullAudio": not audio,
            "puppetTrace": puppet_trace,
            "physicsOverrides": False,
            "deterministicSimulation": False,
            "status": "starting",
        }
        if cog_prefixes_str is not None:
            run_record["cogPrefixes"] = cog_prefixes_str.split(",")

        if network:
            run_record.update(pair_id=pair_id, role=role, network=network,
                              transport="jkzone" if zone else "gns")
            if zone:
                run_record["roomName"] = zone.name
                if role == "client":
                    run_record["roomId"] = zone.room_id
        display_child: subprocess.Popen[Any] | None = None
        display_name: str | None = None
        child: subprocess.Popen[Any] | None = None

        try:
            if pair_id or droid:
                staged = _stage_receipt(manifest, binary_hash, startup_path, episode_files)
                if expected_stage is not None and staged != expected_stage:
                    raise ToolExecutionError("Staged assets or binary differ between host and client")
                run_record["stagedAssets"] = staged
            # Exclusive run.json marker matching agent_workspace.run_session.
            with (session_dir / "run.json").open("x", encoding="utf-8") as stream:
                stream.write("{}\n")
            need_xvfb = backend == "xvfb" or (backend == "native" and not os.environ.get("DISPLAY"))
            if backend == "sdl-offscreen":
                unset_env.extend(["DISPLAY", "WAYLAND_DISPLAY"])
                extra_env["SDL_VIDEO_DRIVER"] = "offscreen"
                extra_env["SDL_VIDEODRIVER"] = "offscreen"
                extra_env["OPENJKDF2_AGENT_WIDTH"] = str(width)
                extra_env["OPENJKDF2_AGENT_HEIGHT"] = str(height)
            elif need_xvfb:
                display_child, display_name = start_private_xvfb(
                    session_dir, width=width, height=height, registry=self._registry
                )
                extra_env["DISPLAY"] = display_name
                run_record["display"] = display_name
                unset_env.append("WAYLAND_DISPLAY")
                extra_env["SDL_VIDEO_DRIVER"] = "x11"
                extra_env["SDL_VIDEODRIVER"] = "x11"

            env = build_isolated_env(session_dir, binary, software=software, audio=audio, extra=extra_env, unset=unset_env)
            with ExitStack() as logs:
                # Live relay diagnostics can include echoed protocol data.
                stdout_f = stderr_f = subprocess.DEVNULL
                if zone is None:
                    stdout_f = logs.enter_context((session_dir / "engine.stdout.log").open("xb"))
                    stderr_f = logs.enter_context((session_dir / "engine.stderr.log").open("xb"))
                elif time.monotonic() >= zone.deadline:
                    raise ToolExecutionError("JK Zone launch lifetime expired")
                child = subprocess.Popen(
                    cmd,
                    cwd=session_dir,
                    env=env,
                    stdin=subprocess.DEVNULL,
                    stdout=stdout_f,
                    stderr=stderr_f,
                    start_new_session=True,
                )
            self._registry.register(child)
            run_record["pid"] = child.pid
            atomic_write_json(session_dir / "run.json", run_record)

            client = agent_workspace.Client(session_dir, timeout=1.0)
            startup_deadline = time.monotonic() + startup_timeout
            if zone:
                startup_deadline = min(startup_deadline, zone.deadline)
            ping_result: dict[str, Any] | None = None
            while True:
                if child.poll() is not None:
                    excerpt = _read_stderr_excerpt(session_dir)
                    detail = f": {excerpt}" if excerpt else ""
                    raise ToolExecutionError(f"Engine exited before ready (code {child.returncode}){detail}")
                if time.monotonic() >= startup_deadline:
                    excerpt = _read_stderr_excerpt(session_dir)
                    detail = f" (stderr: {excerpt})" if excerpt else ""
                    raise ToolExecutionError(f"Engine did not answer agent ping within {startup_timeout:g}s{detail}")
                try:
                    ping_resp = client.request("ping")
                    ping_result = ping_resp["result"]
                    break
                except agent_workspace.AgentError:
                    time.sleep(0.1)

            run_record["status"] = "ready"
            run_record["readyAt"] = utc_now()
            atomic_write_json(session_dir / "run.json", run_record)

            state_client = agent_workspace.Client(session_dir, timeout=5.0)
            state_obj = state_client.request("state")["result"]

            if wait_for_level or dismiss_briefing or droid:
                level_deadline = time.monotonic() + min(startup_timeout, 45.0)
                if zone:
                    level_deadline = min(level_deadline, zone.deadline)
                last_tap = 0.0
                while time.monotonic() < level_deadline:
                    if child.poll() is not None:
                        raise ToolExecutionError(f"Engine exited while waiting for level (code {child.returncode})")
                    level_ready = bool(state_obj.get("levelActive")) and state_obj.get("player") is not None
                    menu_clear = (not dismiss_briefing) or (not state_obj.get("menuActive"))
                    if level_ready and menu_clear:
                        break
                    now = time.monotonic()
                    if dismiss_briefing and (now - last_tap) >= 1.0:
                        gui_state = state_obj.get("guiState")
                        dismiss_key = (
                            "Escape"
                            if (not state_obj.get("menuActive") and gui_state in CUTSCENE_GUI_STATES)
                            else "Enter"
                        )
                        try:
                            state_client.tap(dismiss_key, seconds=0.1)
                            last_tap = time.monotonic()
                        except agent_workspace.AgentError:
                            pass
                    time.sleep(0.15)
                    state_obj = state_client.request("state")["result"]

            if droid:
                try:
                    if not agent_workspace.droid_ready(state_obj, map_name):
                        raise ToolExecutionError("DroidWorks did not reach an active mission with a player")
                except agent_workspace.AgentError as exc:
                    raise ToolExecutionError(str(exc)) from exc
            managed = ManagedSession(
                session_id=session_id,
                session_dir=session_dir,
                game=game,
                episode=episode,
                map_name=map_name,
                backend=backend,
                binary=binary,
                child=child,
                display_child=display_child,
                display=display_name,
                started_at=run_record["startedAt"],
                deadline_mono=zone.deadline if zone else time.monotonic() + max_seconds,
                max_seconds=max_seconds,
                run_record=run_record,
                pair_id=pair_id,
                role=role,
            )
            with self._lock:
                self._sessions[session_id] = managed

            return {
                "ok": True,
                "session_id": session_id,
                "session_dir": str(session_dir),
                "pid": child.pid,
                "game": game,
                "episode": episode,
                "map": map_name,
                "backend": backend,
                "software": software,
                "puppetTrace": puppet_trace,
                "cogPrefixes": cog_prefixes_str.split(",") if cog_prefixes_str is not None else None,
                "maxSeconds": max_seconds,
                "levelReady": bool(state_obj.get("levelActive")) and state_obj.get("player") is not None,
                **({"stagedAssets": staged} if pair_id or droid else {}),
                "ping": ping_result,
                "state": state_obj,
            }
        except BaseException as exc:
            run_record.update(status="failed", error=str(exc), finishedAt=utc_now())
            if child is not None:
                stop_process_group(child)
                self._registry.unregister(child)
                run_record["exitCode"] = child.returncode
            if display_child is not None:
                stop_process_group(display_child)
                self._registry.unregister(display_child)
            try:
                atomic_write_json(session_dir / "run.json", run_record)
            except OSError:
                pass
            if pair_id:
                shutil.rmtree(session_dir)
            raise

    def session_state(self, args: dict[str, Any]) -> dict[str, Any]:
        allowed = {"session_id", "timeout"}
        extra = set(args) - allowed
        if extra:
            raise ToolExecutionError(f"Unknown session_state parameters: {', '.join(sorted(extra))}")
        timeout = check_finite_number("timeout", args.get("timeout", 10.0), 0.5, 60.0)
        sess = self._get_active(args.get("session_id"))
        try:
            with sess.lock:
                self._assert_alive_locked(sess)
                try:
                    resp = agent_workspace.Client(sess.session_dir, timeout=timeout).request("state")
                except agent_workspace.AgentError as exc:
                    raise ToolExecutionError(f"state command failed: {exc}") from exc
        except _EngineExitedEarly as exc:
            self._handle_early_exit(sess, exc.returncode)
        return {
            "ok": True,
            "session_id": sess.session_id,
            "requestId": resp["id"],
            "state": resp["result"],
        }

    def session_input(self, args: dict[str, Any], *, pair_id: str | None = None) -> dict[str, Any]:
        allowed = {
            "session_id", "sequence",
            "action", "op", "key", "seconds", "down", "dx", "dy", "button", "text", "command",
            "return_state", "timeout",
        }
        extra = set(args) - allowed
        if extra:
            raise ToolExecutionError(f"Unknown session_input parameters: {', '.join(sorted(extra))}")

        steps = _normalize_input_steps(args)
        return_state = check_bool("return_state", args.get("return_state", True))
        timeout = check_finite_number("timeout", args.get("timeout", 10.0), 1.0, 60.0)
        sess = self._get_active(args.get("session_id"))
        if sess.run_record.get("transport") == "jkzone" and sess.pair_id != pair_id:
            raise ToolExecutionError("Use network_input on the private JK Zone pair")
        if sess.game == "droidworks" and any(step["op"] in ("text", "rp_cmd") for step in steps):
            raise ToolExecutionError("DroidWorks does not have JK chat or roleplay commands")
        if sess.pair_id and any(step["op"] == "rp_cmd" for step in steps):
            raise ToolExecutionError("Roleplay commands are unavailable in network play")

        receipts: list[dict[str, Any]] = []
        fresh_state: Any = None
        try:
            with sess.lock:
                self._assert_alive_locked(sess)
                client = agent_workspace.Client(sess.session_dir, timeout=timeout)
                try:
                    for step in steps:
                        op = step["op"]
                        if op == "tap":
                            res = client.tap(step["keycode"], seconds=step["seconds"])
                            receipts.append({
                                "op": "tap",
                                "key": step["key"],
                                "keycode": step["keycode"],
                                "seconds": step["seconds"],
                                "downId": res["down"]["id"],
                                "upId": res["up"]["id"],
                            })
                        elif op == "key":
                            res = client.request(f"key {step['keycode']} {step['down']}")
                            receipts.append({"op": "key", "keycode": step["keycode"], "down": bool(step["down"]), "id": res["id"], "result": res["result"]})
                        elif op == "mouse":
                            res = client.request(f"mouse {step['dx']} {step['dy']}")
                            receipts.append({"op": "mouse", "dx": step["dx"], "dy": step["dy"], "id": res["id"], "result": res["result"]})
                        elif op == "button":
                            res = client.request(f"button {step['button']} {step['down']}")
                            receipts.append({"op": "button", "button": step["button"], "down": bool(step["down"]), "id": res["id"], "result": res["result"]})
                        elif op == "text":
                            res = client.request(f"text {step['text']}")
                            receipts.append({"op": "text", "id": res["id"], "result": res["result"]})
                        elif op == "release":
                            res = client.request("release")
                            receipts.append({"op": "release", "id": res["id"], "result": res["result"]})
                        elif op == "rp_cmd":
                            res = client.request(f"rp_cmd {step['command']}")
                            receipts.append({"op": "rp_cmd", "command": step["command"], "id": res["id"], "result": res["result"]})
                        elif op == "sleep":
                            time.sleep(step["seconds"])
                            receipts.append({"op": "sleep", "seconds": step["seconds"]})
                    fresh_state = client.request("state")["result"] if return_state else None
                except agent_workspace.AgentError as exc:
                    try:
                        client.request("release")
                    except Exception:
                        pass
                    raise ToolExecutionError(f"Input step failed: {exc}") from exc
        except _EngineExitedEarly as exc:
            self._handle_early_exit(sess, exc.returncode)

        payload: dict[str, Any] = {
            "ok": True,
            "session_id": sess.session_id,
            "stepsExecuted": len(receipts),
            "receipts": receipts,
        }
        if return_state:
            payload["state"] = fresh_state
        return payload

    def session_capture(self, args: dict[str, Any]) -> tuple[dict[str, Any], list[str]]:
        allowed = {"session_id", "include_image", "include_state", "timeout"}
        extra = set(args) - allowed
        if extra:
            raise ToolExecutionError(f"Unknown session_capture parameters: {', '.join(sorted(extra))}")
        include_image = check_bool("include_image", args.get("include_image", False))
        include_state = check_bool("include_state", args.get("include_state", False))
        timeout = check_finite_number("timeout", args.get("timeout", 15.0), 1.0, 60.0)
        sess = self._get_active(args.get("session_id"))

        try:
            with sess.lock:
                self._assert_alive_locked(sess)
                client = agent_workspace.Client(sess.session_dir, timeout=timeout)
                try:
                    resp = client.request("capture")
                    state_obj = client.request("state")["result"] if include_state else None
                except agent_workspace.AgentError as exc:
                    raise ToolExecutionError(f"capture command failed: {exc}") from exc
        except _EngineExitedEarly as exc:
            self._handle_early_exit(sess, exc.returncode)

        cap = resp["result"]
        filename = cap.get("file")
        if not isinstance(filename, str) or not FRAME_NAME_RE.fullmatch(filename):
            raise ToolExecutionError(f"Invalid capture filename returned by engine: {filename!r}")
        ppm_path = sess.session_dir / "agent" / filename
        png_path = ppm_path.with_suffix(".png")
        conv = convert_ppm_file_to_png(ppm_path, png_path, levels=include_state)
        raw_png = conv.pop("_raw_png")

        if cap.get("width") is not None and conv["width"] != cap["width"]:
            raise ToolExecutionError("Captured PPM width does not match engine receipt")
        if cap.get("height") is not None and conv["height"] != cap["height"]:
            raise ToolExecutionError("Captured PPM height does not match engine receipt")

        payload: dict[str, Any] = {
            "ok": True,
            "session_id": sess.session_id,
            "requestId": resp["id"],
            "file": filename,
            "ppmPath": conv["ppmPath"],
            "pngPath": conv["pngPath"],
            "width": conv["width"],
            "height": conv["height"],
            "renderedFrame": cap.get("renderedFrame"),
            "monotonicMs": cap.get("monotonicMs"),
            "ppmSha256": conv["ppmSha256"],
            "pngSha256": conv["pngSha256"],
            "pngBytes": conv["pngBytes"],
        }
        if include_state:
            payload["state"] = state_obj
            payload["levels"] = conv["levels"]

        images = [encode_base64_png(raw_png)] if include_image else []
        return payload, images

    def session_logs(self, args: dict[str, Any]) -> dict[str, Any]:
        allowed = {"session_id", "tail_lines", "max_matches", "max_puptrace", "sources"}
        extra = set(args) - allowed
        if extra:
            raise ToolExecutionError(f"Unknown session_logs parameters: {', '.join(sorted(extra))}")

        session_id = args.get("session_id")
        if not isinstance(session_id, str) or not session_id:
            raise ToolExecutionError("session_id must be a non-empty string")
        tail_lines = check_whole_int("tail_lines", args.get("tail_lines", 80), 1, 500)
        max_matches = check_whole_int("max_matches", args.get("max_matches", 64), 1, 256)
        max_puptrace = check_whole_int("max_puptrace", args.get("max_puptrace", 256), 1, 1024)

        sources_raw = args.get("sources")
        if sources_raw is None:
            sources = list(SUPPORTED_LOG_SOURCES)
        else:
            if not isinstance(sources_raw, list) or not sources_raw:
                raise ToolExecutionError("sources must be a non-empty list of log filenames")
            for item in sources_raw:
                if item not in SUPPORTED_LOG_SOURCES:
                    raise ToolExecutionError(f"Unsupported log source {item!r}; allowed: {', '.join(SUPPORTED_LOG_SOURCES)}")
            sources = list(dict.fromkeys(sources_raw))

        with self._lock:
            active_sess = self._sessions.get(session_id)
            stopped_info = self._stopped.get(session_id)

        if active_sess is not None:
            session_dir = active_sess.session_dir
            is_active = active_sess.child.poll() is None and not active_sess.stopped
        elif stopped_info is not None:
            session_dir = Path(stopped_info["session_dir"])
            is_active = False
            if stopped_info.get("cleanedUp") or not session_dir.is_dir():
                raise ToolExecutionError(f"Session {session_id} was already cleaned up; logs are no longer on disk")
        else:
            raise ToolExecutionError(f"Unknown session_id: {session_id}")

        logs: list[dict[str, Any]] = []
        puptrace_summary: dict[str, Any] = {"totalLines": 0, "truncated": False, "records": []}
        for name in sources:
            read = _read_bounded_log_tail(session_dir / name, max_bytes=MAX_LOG_SCAN_BYTES)
            if read is None:
                continue
            text, total_bytes, truncated = read
            diag = scan_log_diagnostics(text, source=name, tail_lines=tail_lines, max_matches=max_matches)
            diag["sizeBytes"] = total_bytes
            diag["truncated"] = truncated
            logs.append(diag)
            if name == "engine.stdout.log":
                puptrace_summary = parse_puptrace_lines(text, limit=max_puptrace)

        return {
            "ok": True,
            "session_id": session_id,
            "active": is_active,
            "session_dir": str(session_dir),
            "logs": logs,
            "puppetTrace": puptrace_summary,
        }

    def _stop_session_internal(
        self,
        session_id: str,
        *,
        reason: str = "client-stop",
        grace_seconds: float = 15.0,
        build_report: bool = False,
        cleanup: bool = False,
    ) -> dict[str, Any]:
        # Claim the pair atomically before waiting on per-engine locks. A
        # watchdog, EOF or single-member stop must never leave an orphan.
        with self._lock:
            sess = self._sessions.get(session_id)
            if sess is None:
                raise ToolExecutionError(f"Unknown or already-stopped session_id: {session_id}")
            if sess.pair_id and build_report:
                raise ToolExecutionError("Pair sessions are ephemeral. Capture logs before stopping")
            group = [s for s in self._sessions.values() if s.pair_id == sess.pair_id] if sess.pair_id else [sess]
            for member in group:
                self._sessions.pop(member.session_id)
        if not sess.pair_id:
            return self._finish(sess, reason, grace_seconds, build_report, cleanup)

        results = {}
        errors = []
        for member in sorted(group, key=lambda s: s.role != "client"):
            try:
                results[member.role] = self._finish(member, reason, grace_seconds, False, True)
            except Exception as exc:
                errors.append(f"{member.role}: {exc}")
        if errors:
            raise ToolExecutionError("Pair stop failed: " + "; ".join(errors))
        return {"ok": True, "pair_id": sess.pair_id, **results}

    def _finish(self, sess: ManagedSession, reason: str, grace_seconds: float,
                build_report: bool, cleanup: bool) -> dict[str, Any]:
        session_id = sess.session_id
        with sess.lock:
            sess.stopped = True
            record = sess.run_record
            record["stopReason"] = reason

            if sess.child.poll() is None:
                for cmd_text in ("release", "quit"):
                    try:
                        agent_workspace.Client(sess.session_dir, timeout=3.0).request(cmd_text)
                    except agent_workspace.AgentError as exc:
                        record.setdefault("shutdownErrors", []).append(str(exc))
                try:
                    sess.child.wait(timeout=grace_seconds)
                except subprocess.TimeoutExpired:
                    record["forcedStop"] = True
            else:
                if reason == "client-stop":
                    record["stopReason"] = "engine-exit"

            stop_process_group(sess.child)
            self._registry.unregister(sess.child)
            record["exitCode"] = sess.child.returncode

            if sess.display_child is not None:
                stop_process_group(sess.display_child)
                self._registry.unregister(sess.display_child)

            if record.get("forcedStop") or record.get("exitCode") != 0:
                record["status"] = "failed"
                record.setdefault("error", f"Engine did not finish cleanly: exit {record.get('exitCode')}")
            else:
                record["status"] = "completed"
            record["finishedAt"] = utc_now()
            try:
                atomic_write_json(sess.session_dir / "run.json", record)
            except OSError:
                pass

            report_path: str | None = None
            summary_path: str | None = None
            if build_report:
                report_dir = sess.session_dir / "report"
                try:
                    agent_report.build_report(sess.session_dir, report_dir)
                    report_path = str(report_dir / "index.html")
                    summary_path = str(report_dir / "summary.json")
                except Exception as exc:
                    raise ToolExecutionError(f"Session stopped, but report generation failed: {exc}") from exc

            if cleanup:
                shutil.rmtree(sess.session_dir)

        stopped_entry = {
            "session_id": sess.session_id,
            "session_dir": str(sess.session_dir),
            "cleanedUp": cleanup,
            "finishedAt": record["finishedAt"],
        }
        with self._lock:
            self._stopped[session_id] = stopped_entry
            while len(self._stopped) > MAX_STOPPED_HISTORY:
                oldest = next(iter(self._stopped))
                self._stopped.pop(oldest, None)

        return {
            "ok": True,
            "session_id": sess.session_id,
            "session_dir": str(sess.session_dir),
            "cleanedUp": cleanup,
            "exitCode": record.get("exitCode"),
            "forcedStop": bool(record.get("forcedStop", False)),
            "cleanExit": (not record.get("forcedStop") and record.get("exitCode") == 0),
            "run": record,
            "reportPath": report_path,
            "summaryPath": summary_path,
        }

    def session_stop(self, args: dict[str, Any]) -> dict[str, Any]:
        allowed = {"session_id", "build_report", "cleanup", "grace_seconds"}
        extra = set(args) - allowed
        if extra:
            raise ToolExecutionError(f"Unknown session_stop parameters: {', '.join(sorted(extra))}")
        session_id = args.get("session_id")
        if not isinstance(session_id, str) or not session_id:
            raise ToolExecutionError("session_id must be a non-empty string")
        build_report = check_bool("build_report", args.get("build_report", False))
        cleanup = check_bool("cleanup", args.get("cleanup", False))
        grace_seconds = check_finite_number("grace_seconds", args.get("grace_seconds", 15.0), 0.5, 30.0)
        if build_report and cleanup:
            raise ToolExecutionError("Cannot combine build_report=true with cleanup=true (cleanup deletes the report)")
        return self._stop_session_internal(
            session_id,
            reason="client-stop",
            grace_seconds=grace_seconds,
            build_report=build_report,
            cleanup=cleanup,
        )

    def shutdown_all(self) -> None:
        """Stop all managed sessions and any remaining child processes cleanly."""
        self._stop_event.set()
        with self._lock:
            active_ids = list(self._sessions.keys())
        for sid in active_ids:
            try:
                self._stop_session_internal(sid, reason="server-shutdown", grace_seconds=2.0)
            except Exception:
                pass
        self._registry.cleanup_all()
