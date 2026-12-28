"""Engine doctor, posed capture, render probe, scenario runner, and log parsers."""
from __future__ import annotations

import ctypes.util
from dataclasses import dataclass
import json
import math
import os
from pathlib import Path
import re
import select
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any, Callable
import uuid

from mcp_stdio import ToolExecutionError
from paths import (
    CAPTURE_MARKER,
    PathValidationError,
    atomic_write_json,
    build_isolated_env,
    check_bool,
    check_finite_number,
    check_whole_int,
    ensure_private_dir,
    inspect_game_root,
    read_regular_bytes,
    read_regular_json,
    sha256_file,
    stage_isolated_game_dir,
    utc_now,
    validate_absolute_path,
    validate_backend,
    validate_character_name,
    validate_cog_prefixes,
    validate_engine_name,
    validate_game,
    validate_shot_name,
)
import stat
from png_util import (
    ImageError,
    convert_ppm_file_to_png,
    encode_base64_png,
    inspect_png_file,
)

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

try:
    import agent_report as _agent_report  # type: ignore[import-not-found]
    DIAGNOSTIC_MATCHERS = _agent_report.MATCHERS
except Exception:  # pragma: no cover - defensive fallback
    DIAGNOSTIC_MATCHERS = (
        ("model", re.compile(r"rdModel3_LoadEntry|dflt\.3do|too many models", re.I)),
        ("archive", re.compile(r"^(?=.*(?:gob|goo))(?=.*(?:open|signature|version|invalid|bad|fail|error))", re.I)),
        ("material", re.compile(r"^(?=.*(?:rdMaterial|material|\.mat\b))(?=.*(?:magic|revision|header|payload|invalid|bad|fail|error))", re.I)),
        ("keyframe", re.compile(r"^(?=.*(?:keyframe|\.key\b))(?=.*(?:parse|error|fail|invalid))", re.I)),
        ("COG parser", re.compile(r"\bPARSER\b|^(?=.*(?:\bcog\b|syntax))(?=.*(?:error|fail))", re.I)),
        ("audio", re.compile(r"MIX_LoadAudio", re.I)),
        ("diagnostic text", re.compile(r"\b(?:error|warning|failed|failure|cannot|could not)\b", re.I)),
    )

MAX_STDERR_EXCERPT = 16 * 1024
MAX_LOG_SCAN_BYTES = 512 * 1024
MAX_PROBE_LOG_BYTES = 4 * 1024 * 1024

PUPTRACE_HEADER_RE = re.compile(r"^PUPTRACE\s+([0-9]+)(?:\s*(.*))?$")
PUPTRACE_TRACK_RE = re.compile(
    r"^([0-9]+)\s+(\S+)\s+st=([0-9a-fA-F]+)\s+w=([^\s]+)\s+f=([^\s]+)\s+p=(-?[0-9]+)/(-?[0-9]+)$"
)
RENDERPROBE_CAPTURE_RE = re.compile(
    r"^RENDERPROBE_CAPTURE\s+frame=(\d+)\s+drawable=(\d+)x(\d+)\s+scene_fbo=(\d+)x(\d+)"
    r"\s+bloom=(\d+)\s+ssao=(\d+)\s+ssaa=([^\s]+)\s+file=(.+)$"
)
RENDERPROBE_COMPLETE_RE = re.compile(
    r"^RENDERPROBE_COMPLETE\s+frames=(\d+)\s+captures=(\d+)\s+elapsed_ms=(\d+)$"
)
RENDERPROBE_INT_KEYS = {
    "frame",
    "requested_width",
    "requested_height",
    "drawable_width",
    "drawable_height",
    "window_width",
    "window_height",
    "scene_fbo_width",
    "scene_fbo_height",
    "scene_fbo_extra",
    "bloom",
    "ssao",
    "texture_filter",
    "window_flags",
    "prior_gl_error",
    "capture_gl_error",
    "draw_bloom",
    "draw_ssao",
    "software_renderer",
}
RENDERPROBE_FLOAT_KEYS = {"ssaa", "gamma"}


@dataclass
class ServerConfig:
    """Operator-selected engine, game installations and display policy."""

    binary: Path | None
    jk_root: Path | None
    mots_root: Path | None
    sessions_dir: Path
    repo_root: Path = REPO_ROOT
    allow_native: bool = False
    indy_binary: Path | None = None
    indy_root: Path | None = None
    droidworks_root: Path | None = None
    indy_test_level: Path | None = None

    @staticmethod
    def check_path(label: str, configured: Path | None, requested: Any) -> None:
        # Older clients may send a path. Treat it as an assertion, never a
        # selection, and reject mismatches before accessing the requested path.
        if requested is not None and (configured is None or requested != str(configured)):
            raise ToolExecutionError(f"{label} must match the server-configured path")

    def resolve_binary(self, requested: Any = None) -> Path:
        self.check_path("binary", self.binary, requested)
        if self.binary is None:
            raise ToolExecutionError("No engine binary configured. Set --binary or OPENJKDF2_MCP_BINARY")
        path = validate_absolute_path(
            str(self.binary), label="binary", expect_file=True, reject_ancestor_symlinks=True
        )
        if not os.access(path, os.X_OK):
            raise ToolExecutionError(f"Engine binary is not executable: {path}")
        return path

    def resolve_data_root(self, game: str, requested: Any = None) -> Path:
        game = validate_game(game, live=True)
        configured = {"jk": self.jk_root, "mots": self.mots_root, "droidworks": self.droidworks_root}[game]
        self.check_path("data_root", configured, requested)
        if configured is None:
            raise ToolExecutionError(
                f"No {game} data root configured. Set --{game}-root or OPENJKDF2_MCP_{game.upper()}_ROOT"
            )
        return validate_absolute_path(
            str(configured), label=f"{game}_root", expect_dir=True, reject_ancestor_symlinks=True
        )

    def resolve_backend(self, backend: Any) -> str:
        backend = validate_backend(backend)
        if backend == "native" and not self.allow_native:
            raise ToolExecutionError("Native display access requires the server operator to enable --allow-native")
        return backend


def stop_process_group(child: subprocess.Popen[Any] | None, *, grace: float = 3.0) -> None:
    """Terminate a child process created with start_new_session=True and its entire process group."""
    if child is None:
        return
    deadline = time.monotonic() + grace
    try:
        os.killpg(child.pid, signal.SIGTERM)
    except ProcessLookupError:
        pass
    except PermissionError:
        try:
            child.terminate()
        except OSError:
            pass
    while time.monotonic() < deadline:
        child.poll()
        try:
            os.killpg(child.pid, 0)
        except ProcessLookupError:
            break
        except PermissionError:
            if child.poll() is not None:
                break
        time.sleep(0.01)
    try:
        os.killpg(child.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    except PermissionError:
        try:
            child.kill()
        except OSError:
            pass
    try:
        child.wait(timeout=5)
    except subprocess.TimeoutExpired:
        pass


def _terminate_pid_group(pid: int, *, grace: float = 1.0) -> None:
    """Terminate an identified process group cleanly (SIGTERM -> grace -> SIGKILL)."""
    deadline = time.monotonic() + grace
    for sig in (signal.SIGTERM,):
        try:
            os.killpg(pid, sig)
        except ProcessLookupError:
            return
        except PermissionError:
            try:
                os.kill(pid, sig)
            except OSError:
                return
    while time.monotonic() < deadline:
        try:
            os.killpg(pid, 0)
        except ProcessLookupError:
            return
        except PermissionError:
            break
        time.sleep(0.02)
    try:
        os.killpg(pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    except PermissionError:
        try:
            os.kill(pid, signal.SIGKILL)
        except OSError:
            pass


def reap_orphaned_scenario_processes(session_dir: Path) -> list[int]:
    """Belt-and-suspenders cleanup for scenario child engine/Xvfb processes in separate PGIDs.

    Verifies exact process identity via `/proc/<pid>/environ` (`OPENJKDF2_AGENT_DIR=<session>/agent`)
    and `/proc/<pid>/fd/{1,2}` (`<session>/xvfb.log`) before signaling, so unrelated processes are never touched.
    """
    if not sys.platform.startswith("linux"):
        return []
    expected_env = f"OPENJKDF2_AGENT_DIR={session_dir / 'agent'}".encode("utf-8")
    expected_xvfb_log = str(session_dir / "xvfb.log")
    my_uid = os.getuid()
    my_pid = os.getpid()
    targets: set[int] = set()

    def _matches_engine_env(pid: int) -> bool:
        try:
            env_path = Path(f"/proc/{pid}/environ")
            if env_path.stat().st_uid != my_uid:
                return False
            raw = env_path.read_bytes()
            return expected_env in raw.split(b"\x00")
        except OSError:
            return False

    def _matches_xvfb_log(pid: int) -> bool:
        try:
            proc_dir = Path(f"/proc/{pid}")
            if proc_dir.stat().st_uid != my_uid:
                return False
            for fd_name in ("1", "2"):
                try:
                    target = os.readlink(proc_dir / "fd" / fd_name)
                except OSError:
                    continue
                if target == expected_xvfb_log:
                    return True
        except OSError:
            return False
        return False

    run_record = None
    try:
        run_record = read_regular_json(session_dir / "run.json")
    except PathValidationError:
        run_record = None
    if isinstance(run_record, dict):
        recorded_pid = run_record.get("pid")
        if type(recorded_pid) is int and recorded_pid > 1 and recorded_pid != my_pid:
            if _matches_engine_env(recorded_pid):
                targets.add(recorded_pid)

    proc_root = Path("/proc")
    if proc_root.is_dir():
        try:
            entries = list(proc_root.iterdir())
        except OSError:
            entries = []
        for entry in entries:
            if not entry.name.isdigit():
                continue
            pid = int(entry.name)
            if pid <= 1 or pid == my_pid or pid in targets:
                continue
            if _matches_engine_env(pid) or _matches_xvfb_log(pid):
                targets.add(pid)

    reaped: list[int] = []
    for pid in sorted(targets):
        _terminate_pid_group(pid, grace=1.0)
        reaped.append(pid)
    return reaped


class ProcessRegistry:
    """Thread-safe tracker of all active child subprocesses for guaranteed teardown."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._children: dict[subprocess.Popen[Any], tuple[float, Callable[[], None] | None]] = {}

    def register(
        self,
        child: subprocess.Popen[Any],
        *,
        grace: float = 3.0,
        cleanup: Callable[[], None] | None = None,
    ) -> None:
        with self._lock:
            self._children[child] = (grace, cleanup)

    def unregister(self, child: subprocess.Popen[Any] | None) -> None:
        if child is None:
            return
        with self._lock:
            self._children.pop(child, None)

    def cleanup_all(self) -> None:
        with self._lock:
            snapshot = list(self._children.items())
            self._children.clear()
        for child, (grace, cleanup) in snapshot:
            stop_process_group(child, grace=grace)
            if cleanup is not None:
                try:
                    cleanup()
                except Exception:
                    pass


X11_SOCKET_DIR = Path("/tmp/.X11-unix")
X11_UNIX_SOCK_RE = re.compile(r"@?/tmp/\.X11-unix/X([0-9]+)\b")


def _x11_socket_dir_readonly() -> bool:
    """Detect WSLg/container setups where /tmp/.X11-unix exists but is read-only."""
    if not X11_SOCKET_DIR.exists():
        return False
    try:
        st_rdonly = getattr(os, "ST_RDONLY", 1)
        if os.statvfs(X11_SOCKET_DIR).f_flag & st_rdonly:
            return True
    except OSError:
        pass
    return not os.access(X11_SOCKET_DIR, os.W_OK)


def _candidate_x11_displays(count: int = 16) -> list[int]:
    """Select unused X11 display numbers in 99..899 avoiding filesystem and abstract sockets."""
    used: set[int] = set()
    try:
        for entry in X11_SOCKET_DIR.iterdir():
            if entry.name.startswith("X") and entry.name[1:].isdigit():
                used.add(int(entry.name[1:]))
    except OSError:
        pass
    try:
        net_unix = Path("/proc/net/unix").read_text(encoding="utf-8", errors="replace")
        for match in X11_UNIX_SOCK_RE.finditer(net_unix):
            used.add(int(match.group(1)))
    except OSError:
        pass

    span = 801  # 99..899 inclusive
    start = int.from_bytes(os.urandom(2), "big") % span
    candidates: list[int] = []
    for offset in range(span):
        disp = 99 + ((start + offset) % span)
        if disp not in used:
            candidates.append(disp)
            if len(candidates) >= count:
                break
    return candidates


def start_private_xvfb(
    log_dir: Path,
    width: int = 1024,
    height: int = 768,
    *,
    registry: ProcessRegistry | None = None,
) -> tuple[subprocess.Popen[Any], str]:
    """Launch an isolated Xvfb display and wait for its reported display number.

    When /tmp/.X11-unix is read-only (such as WSL2/WSLg), Xorg's dynamic -displayfd scan
    fails with EROFS across 0..65535; in that case we pass explicit unused :<N> display
    candidates (using Linux abstract UNIX sockets with -nolisten tcp) and retry on collision.
    """
    executable = shutil.which("Xvfb")
    if not executable:
        raise ToolExecutionError("Xvfb is not installed or not on PATH; use backend 'sdl-offscreen' or install Xvfb")

    readonly_x11 = _x11_socket_dir_readonly()
    attempts: list[int | None] = _candidate_x11_displays(16) if readonly_x11 else [None]
    if not attempts:
        raise ToolExecutionError("No free X11 display numbers available in 99..899 for read-only /tmp/.X11-unix")

    default_log = log_dir / "xvfb.log"
    log_path = default_log if not os.path.lexists(default_log) else log_dir / f"xvfb-{uuid.uuid4().hex[:8]}.log"

    for attempt_idx, candidate in enumerate(attempts):
        read_fd, write_fd = os.pipe()
        child: subprocess.Popen[Any] | None = None
        should_retry = False
        try:
            log_flags = (
                (os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW)
                if attempt_idx == 0
                else (os.O_WRONLY | os.O_TRUNC | os.O_NOFOLLOW)
            )
            log_fd = os.open(log_path, log_flags, 0o600)
            with os.fdopen(log_fd, "wb") as log_file:
                argv = [
                    executable,
                    "-displayfd",
                    str(write_fd),
                    "-screen",
                    "0",
                    f"{width}x{height}x24",
                    "-nolisten",
                    "tcp",
                    "-noreset",
                ]
                if candidate is not None:
                    argv.append(f":{candidate}")
                child = subprocess.Popen(
                    argv,
                    pass_fds=(write_fd,),
                    stdin=subprocess.DEVNULL,
                    stdout=log_file,
                    stderr=log_file,
                    start_new_session=True,
                )
            if registry is not None:
                registry.register(child)
            os.close(write_fd)
            write_fd = -1
            deadline = time.monotonic() + 10.0
            reported = b""
            while not reported.endswith(b"\n"):
                if time.monotonic() >= deadline:
                    raise ToolExecutionError("Xvfb did not report a display within 10 seconds")
                ready, _, _ = select.select([read_fd], [], [], 0.05)
                if not ready:
                    if child.poll() is not None:
                        if candidate is not None and not reported and child.returncode != 0 and attempt_idx + 1 < len(attempts):
                            should_retry = True
                            break
                        raise ToolExecutionError(f"Xvfb exited early (code {child.returncode}); see {log_path}")
                    continue
                chunk = os.read(read_fd, 32)
                if not chunk:
                    try:
                        child.wait(timeout=1.0)
                    except subprocess.TimeoutExpired:
                        pass
                    if candidate is not None and not reported and child.poll() not in (None, 0) and attempt_idx + 1 < len(attempts):
                        should_retry = True
                        break
                    raise ToolExecutionError(f"Xvfb returned incomplete display line; see {log_path}")
                if len(reported) + len(chunk) > 32:
                    raise ToolExecutionError(f"Xvfb returned oversized display line; see {log_path}")
                reported += chunk

            if should_retry:
                stop_process_group(child)
                if registry is not None:
                    registry.unregister(child)
                child = None
                continue

            display = reported[:-1]
            if not display.isdigit() or child.poll() is not None:
                raise ToolExecutionError(f"Xvfb failed to start; see {log_path}")
            return child, ":" + display.decode("ascii")
        except BaseException:
            if child is not None:
                stop_process_group(child)
                if registry is not None:
                    registry.unregister(child)
            raise
        finally:
            os.close(read_fd)
            if write_fd != -1:
                os.close(write_fd)

    raise ToolExecutionError(f"Xvfb failed across {len(attempts)} display candidates; see {log_path}")


def read_bounded_text(path: Path, max_bytes: int, *, from_tail: bool = False) -> str:
    """Safely read up to max_bytes from a regular log file without failing on oversized logs."""
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except FileNotFoundError:
        return ""
    except OSError:
        return ""
    with os.fdopen(fd, "rb") as stream:
        info = os.fstat(stream.fileno())
        if not stat.S_ISREG(info.st_mode):
            return ""
        if from_tail and info.st_size > max_bytes:
            stream.seek(info.st_size - max_bytes)
        data = stream.read(max_bytes)
    return data.decode("utf-8", errors="replace")


def _safe_float(raw: str) -> float | None:
    try:
        val = float(raw)
    except ValueError:
        return None
    return val if math.isfinite(val) else None


def parse_puptrace_lines(text: str, *, limit: int = 256) -> dict[str, Any]:
    """Parse OPENJKDF2_PUPPET_TRACE=1 stdout lines into structured records."""
    records: list[dict[str, Any]] = []
    total = 0
    for line in text.splitlines():
        match = PUPTRACE_HEADER_RE.match(line.strip())
        if not match:
            continue
        total += 1
        if len(records) >= limit:
            continue
        game_time_ms = int(match.group(1))
        rest = (match.group(2) or "").strip()
        tracks: list[dict[str, Any]] = []
        if rest:
            for part in rest.split("|"):
                seg = part.strip()
                if not seg:
                    continue
                tmatch = PUPTRACE_TRACK_RE.match(seg)
                if not tmatch:
                    continue
                status_hex = tmatch.group(3)
                status_int = int(status_hex, 16)
                tracks.append({
                    "slot": int(tmatch.group(1)),
                    "key": tmatch.group(2),
                    "status": status_int,
                    "statusHex": f"0x{status_hex.lower()}",
                    "weight": _safe_float(tmatch.group(4)),
                    "frame": _safe_float(tmatch.group(5)),
                    "lowPriority": int(tmatch.group(6)),
                    "highPriority": int(tmatch.group(7)),
                })
        records.append({
            "gameTimeMs": game_time_ms,
            "tracks": tracks,
        })
    return {
        "totalLines": total,
        "truncated": total > limit,
        "records": records,
    }


def parse_renderprobe_streams(stdout_text: str, stderr_text: str) -> dict[str, Any]:
    """Parse RENDERPROBE_CAPTURE, RENDERPROBE_COMPLETE, RENDERPROBE_FAILED, and RENDERPROBE_JKGM_UPLOAD."""
    captures: list[dict[str, Any]] = []
    complete: dict[str, Any] | None = None
    failures: list[str] = []
    jkgm_uploads: list[dict[str, Any]] = []
    jkgm_parse_errors: int = 0

    for line in stdout_text.splitlines():
        stripped = line.strip()
        if not stripped:
            continue
        cmatch = RENDERPROBE_CAPTURE_RE.match(stripped)
        if cmatch:
            captures.append({
                "frame": int(cmatch.group(1)),
                "drawable": [int(cmatch.group(2)), int(cmatch.group(3))],
                "sceneFbo": [int(cmatch.group(4)), int(cmatch.group(5))],
                "bloom": bool(int(cmatch.group(6))),
                "ssao": bool(int(cmatch.group(7))),
                "ssaa": _safe_float(cmatch.group(8)),
                "file": cmatch.group(9),
            })
            continue
        done_match = RENDERPROBE_COMPLETE_RE.match(stripped)
        if done_match:
            complete = {
                "frames": int(done_match.group(1)),
                "captures": int(done_match.group(2)),
                "elapsedMs": int(done_match.group(3)),
            }
            continue
        if stripped.startswith("RENDERPROBE_JKGM_UPLOAD "):
            raw_json = stripped[len("RENDERPROBE_JKGM_UPLOAD "):].strip()
            try:
                parsed = json.loads(raw_json)
                if isinstance(parsed, dict):
                    jkgm_uploads.append(parsed)
                else:
                    jkgm_parse_errors += 1
            except ValueError:
                jkgm_parse_errors += 1
            continue
        if stripped.startswith("RENDERPROBE_FAILED"):
            failures.append(stripped)

    for line in stderr_text.splitlines():
        stripped = line.strip()
        if stripped.startswith("RENDERPROBE_FAILED"):
            failures.append(stripped)

    return {
        "captures": captures,
        "complete": complete,
        "failures": failures,
        "jkgmUploads": jkgm_uploads,
        "jkgmParseErrors": jkgm_parse_errors,
    }


def parse_renderprobe_meta_txt(text: str) -> dict[str, Any]:
    """Parse one frame-NNNNNN.png.txt metadata sidecar."""
    meta: dict[str, Any] = {}
    for line in text.splitlines():
        if not line.strip():
            continue
        key, sep, value = line.partition("=")
        if not sep or not key:
            continue
        key = key.strip()
        value = value.strip()
        if key in RENDERPROBE_INT_KEYS:
            try:
                meta[key] = int(value)
                continue
            except ValueError:
                pass
        if key in RENDERPROBE_FLOAT_KEYS:
            parsed_f = _safe_float(value)
            if parsed_f is not None:
                meta[key] = parsed_f
                continue
        meta[key] = value
    return meta


def scan_log_diagnostics(
    text: str,
    *,
    source: str,
    tail_lines: int = 80,
    max_matches: int = 64,
) -> dict[str, Any]:
    """Extract agent_report-compatible diagnostic matches and bounded tail from log text."""
    lines = text.splitlines()
    matches: list[dict[str, Any]] = []
    matched_count = 0
    for idx, line in enumerate(lines, 1):
        cats = [name for name, pattern in DIAGNOSTIC_MATCHERS if pattern.search(line)]
        if cats:
            matched_count += 1
            if len(matches) < max_matches:
                matches.append({
                    "line": idx,
                    "categories": cats,
                    "text": line[:1024],
                })
    start_tail = max(0, len(lines) - tail_lines)
    tail = [{"line": idx + 1, "text": lines[idx][:1024]} for idx in range(start_tail, len(lines))]
    return {
        "source": source,
        "totalLines": len(lines),
        "matchedLineCount": matched_count,
        "matches": matches,
        "tail": tail,
    }


def _probe_binary_agent_hooks(binary: Path, registry: ProcessRegistry) -> dict[str, Any]:
    """Safely invoke `binary -agent` with no session dir to detect OPENJKDF2_AGENT_HOOKS support."""
    info: dict[str, Any] = {
        "path": str(binary),
        "executable": os.access(binary, os.X_OK),
        "sizeBytes": binary.stat().st_size,
        "sha256": sha256_file(binary),
        "agentHooks": None,
        "probeExitCode": None,
        "probeStderr": "",
    }
    if not info["executable"]:
        info["probeError"] = "Binary is not executable"
        return info

    with tempfile.TemporaryDirectory(prefix="openjkdf2-doctor-") as tmpdir:
        tmp_path = Path(tmpdir)
        env = build_isolated_env(
            tmp_path, binary, software=True, audio=False, unset=("DISPLAY", "WAYLAND_DISPLAY"),
            extra={"SDL_VIDEO_DRIVER": "offscreen", "SDL_VIDEODRIVER": "offscreen"},
        )
        child: subprocess.Popen[bytes] | None = None
        try:
            child = subprocess.Popen(
                [str(binary), "-agent"],
                cwd=tmp_path,
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                start_new_session=True,
            )
            registry.register(child)
            _, stderr_bytes = child.communicate(timeout=8.0)
            stderr_text = stderr_bytes[:MAX_STDERR_EXCERPT].decode("utf-8", errors="replace").strip()
            info["probeExitCode"] = child.returncode
            info["probeStderr"] = stderr_text
            if "does not include OPENJKDF2_AGENT_HOOKS" in stderr_text:
                info["agentHooks"] = False
            elif "agent:" in stderr_text:
                info["agentHooks"] = True
            else:
                info["agentHooks"] = None
        except subprocess.TimeoutExpired:
            stop_process_group(child)
            info["probeError"] = "Timed out probing -agent flag"
        except OSError as exc:
            info["probeError"] = f"Failed to run binary probe: {exc}"
        finally:
            if child is not None:
                stop_process_group(child)
                registry.unregister(child)
    return info


def _probe_gl_readiness() -> dict[str, Any]:
    egl_lib = ctypes.util.find_library("EGL")
    gl_lib = ctypes.util.find_library("GL")
    dri_candidates = [
        Path("/usr/lib/x86_64-linux-gnu/dri/swrast_dri.so"),
        Path("/usr/lib/aarch64-linux-gnu/dri/swrast_dri.so"),
        Path("/usr/lib64/dri/swrast_dri.so"),
        Path("/usr/lib/dri/swrast_dri.so"),
        Path("/usr/lib/x86_64-linux-gnu/dri/libdril_dri.so"),
        Path("/usr/lib/aarch64-linux-gnu/dri/libdril_dri.so"),
    ]
    dri_found = [str(p) for p in dri_candidates if p.exists()]
    return {
        "eglLibrary": egl_lib,
        "glLibrary": gl_lib,
        "mesaSoftwareDriFound": dri_found,
        "eglReady": bool(egl_lib and gl_lib),
    }


def engine_doctor(
    args: dict[str, Any],
    config: ServerConfig,
    registry: ProcessRegistry,
    active_sessions: list[dict[str, Any]],
) -> dict[str, Any]:
    """Inspect binary, runtime hooks, display/EGL readiness, configured game roots, and active sessions."""
    allowed = {"binary", "jk_root", "mots_root", "droidworks_root"}
    extra = set(args) - allowed
    if extra:
        raise ToolExecutionError(f"Unknown engine_doctor parameters: {', '.join(sorted(extra))}")

    warnings: list[str] = []
    binary_report: dict[str, Any] | None = None
    # Check the entire request before even a diagnostic probe launches the engine.
    for key in ("binary", "jk_root", "mots_root", "droidworks_root"):
        config.check_path(key, getattr(config, key), args.get(key))
    if config.binary is not None:
        try:
            binary_path = config.resolve_binary()
            binary_report = _probe_binary_agent_hooks(binary_path, registry)
            if binary_report.get("agentHooks") is False:
                warnings.append(
                    "Configured binary was built without -DOPENJKDF2_AGENT_HOOKS=ON; live session tools will fail."
                )
        except (PathValidationError, ToolExecutionError) as exc:
            binary_report = {"path": str(config.binary), "valid": False, "error": str(exc)}
            warnings.append(str(exc))
    else:
        warnings.append("No engine binary configured. Set --binary or OPENJKDF2_MCP_BINARY.")

    game_roots: dict[str, Any] = {}
    for game, root in (("jk", config.jk_root), ("mots", config.mots_root)):
        if root is None:
            continue
        report = inspect_game_root(root, game)
        game_roots[game] = report
        if not report["valid"]:
            warnings.append(f"{game} root invalid: {report.get('error') or report['missing']}")

    if config.droidworks_root is not None:
        import agent_workspace as workspace
        entry = {"game": "droidworks", "path": str(config.droidworks_root),
                 "valid": False, "foundContainers": []}
        game_roots["droidworks"] = entry
        try:
            files = workspace.droid_archives(config.resolve_data_root("droidworks"))
            entry.update(valid=True, foundContainers=[src.name for src, _ in files])
        except (OSError, PathValidationError, ToolExecutionError, workspace.AgentError) as exc:
            entry["error"] = str(exc)
            warnings.append(f"droidworks root invalid: {exc}")
    xvfb_path = shutil.which("Xvfb")
    gl_info = _probe_gl_readiness()
    if not xvfb_path and not gl_info["eglReady"]:
        warnings.append("Neither Xvfb nor EGL/GL libraries were detected.")

    return {
        "ok": True,
        "platform": sys.platform,
        "pythonVersion": sys.version.split()[0],
        "sessionsDir": str(config.sessions_dir),
        "binary": binary_report,
        "environment": {
            "xvfbPath": xvfb_path,
            "display": os.environ.get("DISPLAY"),
            "waylandDisplay": os.environ.get("WAYLAND_DISPLAY"),
            "gl": gl_info,
            "defaultCaptureBackend": "sdl-offscreen",
            "nativeAllowed": config.allow_native,
        },
        "gameRoots": game_roots,
        "activeSessions": active_sessions,
        "warnings": warnings,
    }


def _normalize_capture_shots(args: dict[str, Any]) -> list[dict[str, Any]]:
    single_keys = {"sector", "pos", "pyr", "width", "height", "frame", "timeout_ms", "fov", "name"}
    has_shots = "shots" in args and args["shots"] is not None
    has_single = any(key in args and args[key] is not None for key in ("sector", "pos", "pyr"))
    if has_shots and has_single:
        raise ToolExecutionError("Provide either 'shots' array OR top-level single-shot fields, not both")
    if not has_shots and not has_single:
        raise ToolExecutionError("Provide 'shots' (1..16 camera objects) or top-level 'sector', 'pos', and 'pyr'")

    raw_shots = args["shots"] if has_shots else [{k: args[k] for k in single_keys if k in args and args[k] is not None}]
    if not isinstance(raw_shots, list) or not 1 <= len(raw_shots) <= 16:
        raise ToolExecutionError("'shots' must be an array of 1 to 16 camera objects")

    normalized: list[dict[str, Any]] = []
    seen_names: set[str] = set()
    allowed_shot_keys = {"name", "width", "height", "sector", "frame", "timeout_ms", "pos", "pyr", "fov"}
    for idx, item in enumerate(raw_shots, 1):
        if not isinstance(item, dict):
            raise ToolExecutionError(f"Shot #{idx} must be an object")
        bad = set(item) - allowed_shot_keys
        if bad:
            raise ToolExecutionError(f"Shot #{idx} has unsupported fields: {', '.join(sorted(bad))}")
        name = validate_shot_name(item.get("name", f"shot-{idx:02d}"))
        if name.lower() in seen_names:
            raise ToolExecutionError(f"Duplicate shot name: {name}")
        seen_names.add(name.lower())

        width = check_whole_int(f"shot {name}.width", item.get("width", 960), 64, 2048)
        height = check_whole_int(f"shot {name}.height", item.get("height", 640), 64, 2048)
        if width * height > 2_097_152:
            raise ToolExecutionError(f"shot {name} exceeds 2,097,152 pixel limit ({width}x{height})")
        if "sector" not in item:
            raise ToolExecutionError(f"shot {name} requires 'sector'")
        sector = check_whole_int(f"shot {name}.sector", item["sector"], 0, 1_000_000)
        frame = check_whole_int(f"shot {name}.frame", item.get("frame", 3), 1, 120)
        timeout_ms = check_whole_int(f"shot {name}.timeout_ms", item.get("timeout_ms", 30000), 1000, 60000)

        pos = item.get("pos")
        if not isinstance(pos, list) or len(pos) != 3:
            raise ToolExecutionError(f"shot {name}.pos must be a [x, y, z] list of 3 numbers")
        pos_f = [check_finite_number(f"shot {name}.pos[{i}]", v, -1e6, 1e6) for i, v in enumerate(pos)]

        pyr = item.get("pyr")
        if not isinstance(pyr, list) or len(pyr) != 3:
            raise ToolExecutionError(f"shot {name}.pyr must be a [pitch, yaw, roll] list of 3 numbers")
        pyr_f = [check_finite_number(f"shot {name}.pyr[{i}]", v, -1e6, 1e6) for i, v in enumerate(pyr)]

        fov = check_finite_number(f"shot {name}.fov", item.get("fov", 90.0), 20.0, 140.0)
        normalized.append({
            "name": name,
            "width": width,
            "height": height,
            "sector": sector,
            "frame": frame,
            "timeout_ms": timeout_ms,
            "pos": pos_f,
            "pyr": pyr_f,
            "fov": fov,
        })
    return normalized


def _validate_episode_files(raw: Any) -> list[Path]:
    if raw is None:
        return []
    if not isinstance(raw, list) or len(raw) > 32:
        raise ToolExecutionError("episode_files must be a list of up to 32 local .gob/.goo paths")
    paths: list[Path] = []
    for item in raw:
        path = validate_absolute_path(item, label="episode_file", must_exist=True, expect_file=True, reject_symlinks=True)
        if path.suffix.lower() not in {".gob", ".goo"}:
            raise ToolExecutionError(f"episode_file must end with .gob or .goo: {path.name}")
        paths.append(path)
    return paths


def _write_clean_output_copy(src: Path, dst: Path) -> None:
    data = read_regular_bytes(src, limit=32 * 1024 * 1024)
    if data is None:
        raise ToolExecutionError(f"Missing expected output file: {src.name}")
    tmp = dst.with_name(f".{dst.name}.{uuid.uuid4().hex}.tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(tmp, dst)
    finally:
        tmp.unlink(missing_ok=True)


def capture_view(
    args: dict[str, Any],
    config: ServerConfig,
    registry: ProcessRegistry,
) -> tuple[dict[str, Any], list[str]]:
    """Run posed camera capture(s) via `-capture` (sed-engine-capture-v1) in an isolated temp stage."""
    allowed = {
        "game", "episode", "map", "shots",
        "name", "width", "height", "sector", "frame", "timeout_ms", "pos", "pyr", "fov",
        "binary", "data_root", "startup", "episode_files",
        "backend", "software", "multiplayer", "character", "no_hud",
        "include_image", "keep_session", "output_dir",
    }
    extra = set(args) - allowed
    if extra:
        raise ToolExecutionError(f"Unknown capture_view parameters: {', '.join(sorted(extra))}")

    game = validate_game(args.get("game"))
    episode = validate_engine_name(args.get("episode"), "episode")
    map_name = validate_engine_name(args.get("map"), "map")
    shots = _normalize_capture_shots(args)

    backend = config.resolve_backend(args.get("backend", "sdl-offscreen"))
    software = check_bool("software", args.get("software", True))
    multiplayer = check_bool("multiplayer", args.get("multiplayer", False))
    no_hud = check_bool("no_hud", args.get("no_hud", True))
    include_image = check_bool("include_image", args.get("include_image", False))
    keep_session = check_bool("keep_session", args.get("keep_session", False))

    character: str | None = None
    if args.get("character") is not None:
        if not multiplayer:
            raise ToolExecutionError("'character' is only permitted when multiplayer=true")
        character = validate_character_name(args["character"])

    binary = config.resolve_binary(args.get("binary"))
    data_root = config.resolve_data_root(game, args.get("data_root"))
    startup_path = (
        validate_absolute_path(args["startup"], label="startup", must_exist=True, expect_dir=True, reject_symlinks=True)
        if args.get("startup") is not None
        else None
    )
    episode_files = _validate_episode_files(args.get("episode_files"))

    output_dir: Path | None = None
    if args.get("output_dir") is not None:
        output_dir = validate_absolute_path(
            args["output_dir"],
            label="output_dir",
            must_exist=False,
            reject_symlinks=True,
            reject_ancestor_symlinks=True,
        )
        if os.path.lexists(output_dir) and not output_dir.is_dir():
            raise ToolExecutionError(f"output_dir is not a directory: {output_dir}")
        output_dir.mkdir(parents=True, mode=0o700, exist_ok=True)
        if not output_dir.is_dir():
            raise ToolExecutionError(f"output_dir is not a directory: {output_dir}")

    sessions_root = ensure_private_dir(config.sessions_dir, label="sessions_dir")
    run_id = f"capture-{uuid.uuid4().hex[:12]}"
    stage_dir = sessions_root / run_id
    staging_manifest = stage_isolated_game_dir(
        data_root,
        stage_dir,
        game=game,
        marker_name=CAPTURE_MARKER,
        marker_content="openjkdf2-mcp-capture-v1\n",
        startup=startup_path,
        episode_files=episode_files,
        include_media=False,
    )

    artifact_dir: Path | None = output_dir
    xvfb_child: subprocess.Popen[Any] | None = None
    xvfb_display: str | None = None
    shot_results: list[dict[str, Any]] = []
    images_b64: list[str] = []
    overall_ok = True

    try:
        if artifact_dir is None and not keep_session:
            artifact_dir = ensure_private_dir(sessions_root / "artifacts", label="artifacts_dir") / run_id
            artifact_dir.mkdir(mode=0o700, exist_ok=False)

        need_xvfb = backend == "xvfb" or (backend == "native" and not os.environ.get("DISPLAY"))
        if need_xvfb:
            max_w = max(1024, max(s["width"] for s in shots))
            max_h = max(768, max(s["height"] for s in shots))
            xvfb_child, xvfb_display = start_private_xvfb(stage_dir, width=max_w, height=max_h, registry=registry)

        for shot in shots:
            shot_name = shot["name"]
            ppm_path = stage_dir / f"{shot_name}.ppm"
            png_path = stage_dir / f"{shot_name}.png"
            sidecar_path = stage_dir / f"{shot_name}.ppm.json"
            req_path = stage_dir / f"request-{shot_name}.txt"

            req_text = (
                "sed-engine-capture-v1\n"
                f"{shot['width']} {shot['height']} {shot['sector']} {shot['frame']} {shot['timeout_ms']}\n"
                f"{shot['pos'][0]:.17g} {shot['pos'][1]:.17g} {shot['pos'][2]:.17g} "
                f"{shot['pyr'][0]:.17g} {shot['pyr'][1]:.17g} {shot['pyr'][2]:.17g} {shot['fov']:.17g}\n"
                f"{ppm_path}\n"
            )
            req_path.write_text(req_text, encoding="ascii")
            req_path.chmod(0o600)

            cmd = [
                str(binary),
                "-capture",
                "-autostart",
                "-mp" if multiplayer else "-sp",
            ]
            if game == "mots":
                cmd.append("-motsCompat")
            if no_hud:
                cmd.append("-noHUD")
            cmd.extend(["-episode", episode, "-map", map_name])
            if startup_path is not None:
                cmd.extend(["-path", "startup"])
            if character is not None:
                cmd.extend(["-character", character])

            extra_env: dict[str, str] = {
                "OPENJKDF2_CAPTURE_REQUEST": str(req_path),
                "OPENJKDF2_CAPTURE_BACKEND": backend,
            }
            unset_env: list[str] = []
            if backend == "sdl-offscreen":
                unset_env.extend(["DISPLAY", "WAYLAND_DISPLAY"])
                extra_env["SDL_VIDEO_DRIVER"] = "offscreen"
                extra_env["SDL_VIDEODRIVER"] = "offscreen"
            elif xvfb_display is not None:
                unset_env.append("WAYLAND_DISPLAY")
                extra_env["DISPLAY"] = xvfb_display
                extra_env["SDL_VIDEO_DRIVER"] = "x11"
                extra_env["SDL_VIDEODRIVER"] = "x11"

            env = build_isolated_env(stage_dir, binary, software=software, audio=False, extra=extra_env, unset=unset_env)
            outer_timeout = shot["timeout_ms"] / 1000.0 + 20.0
            started = time.monotonic()
            child: subprocess.Popen[Any] | None = None
            timed_out = False
            stderr_text = ""
            exit_code: int | None = None
            shot_stdout_log = stage_dir / f"{shot_name}.stdout.log"
            shot_stderr_log = stage_dir / f"{shot_name}.stderr.log"
            try:
                with shot_stdout_log.open("wb") as out_f, shot_stderr_log.open("wb") as err_f:
                    child = subprocess.Popen(
                        cmd,
                        cwd=stage_dir,
                        env=env,
                        stdin=subprocess.DEVNULL,
                        stdout=out_f,
                        stderr=err_f,
                        start_new_session=True,
                    )
                registry.register(child)
                try:
                    exit_code = child.wait(timeout=outer_timeout)
                except subprocess.TimeoutExpired:
                    timed_out = True
                    stop_process_group(child)
                    exit_code = child.returncode
            finally:
                if child is not None:
                    stop_process_group(child)
                    registry.unregister(child)

            stderr_text = read_bounded_text(shot_stderr_log, MAX_STDERR_EXCERPT, from_tail=True)

            elapsed = round(time.monotonic() - started, 3)
            entry: dict[str, Any] = {
                "name": shot_name,
                "ok": False,
                "exitCode": exit_code,
                "timedOut": timed_out,
                "elapsedSeconds": elapsed,
                "requested": {
                    "width": shot["width"],
                    "height": shot["height"],
                    "sector": shot["sector"],
                    "frame": shot["frame"],
                    "pos": shot["pos"],
                    "pyr": shot["pyr"],
                    "fov": shot["fov"],
                },
                "stderrExcerpt": stderr_text.strip()[:4096],
            }

            if timed_out or exit_code != 0:
                entry["error"] = (
                    f"Capture timed out after {outer_timeout:g}s"
                    if timed_out
                    else f"Engine exited with code {exit_code}"
                )
                overall_ok = False
                shot_results.append(entry)
                continue

            try:
                sidecar = read_regular_json(sidecar_path)
                if sidecar is None:
                    raise ToolExecutionError(f"Missing engine sidecar JSON: {sidecar_path.name}")
                conv = convert_ppm_file_to_png(ppm_path, png_path)
                raw_png = conv.pop("_raw_png")
                if conv["width"] != shot["width"] or conv["height"] != shot["height"]:
                    raise ToolExecutionError(
                        f"Captured PPM size {conv['width']}x{conv['height']} does not match requested "
                        f"{shot['width']}x{shot['height']}"
                    )
                if backend in ("sdl-offscreen", "xvfb"):
                    graphics = sidecar.get("graphics")
                    expected_driver = "offscreen" if backend == "sdl-offscreen" else "x11"
                    if not isinstance(graphics, dict) or graphics.get("sdlVideoDriver") != expected_driver:
                        raise ToolExecutionError(
                            f"Capture sidecar graphics report missing or driver mismatch (expected {expected_driver!r})"
                        )

                final_png_path = png_path
                final_sidecar_path = sidecar_path
                if artifact_dir is not None:
                    final_png_path = artifact_dir / f"{shot_name}.png"
                    final_sidecar_path = artifact_dir / f"{shot_name}.ppm.json"
                    _write_clean_output_copy(png_path, final_png_path)
                    _write_clean_output_copy(sidecar_path, final_sidecar_path)

                entry.update({
                    "ok": True,
                    "width": conv["width"],
                    "height": conv["height"],
                    "pngPath": str(final_png_path),
                    "sidecarPath": str(final_sidecar_path),
                    "ppmPath": str(ppm_path) if keep_session else None,
                    "ppmSha256": conv["ppmSha256"],
                    "pngSha256": conv["pngSha256"],
                    "pngBytes": conv["pngBytes"],
                    "sidecar": sidecar,
                })
                if include_image:
                    images_b64.append(encode_base64_png(raw_png))
            except (ToolExecutionError, PathValidationError, ImageError, OSError) as exc:
                entry["error"] = str(exc)
                overall_ok = False
            shot_results.append(entry)
    finally:
        if xvfb_child is not None:
            stop_process_group(xvfb_child)
            registry.unregister(xvfb_child)
        if not keep_session:
            shutil.rmtree(stage_dir, ignore_errors=True)

    payload: dict[str, Any] = {
        "ok": overall_ok,
        "game": game,
        "episode": episode,
        "map": map_name,
        "backend": backend,
        "software": software,
        "multiplayer": multiplayer,
        "character": character,
        "binarySha256": sha256_file(binary),
        "stagingDir": str(stage_dir),
        "stagingCleaned": not keep_session,
        "outputDir": str(artifact_dir) if artifact_dir is not None else str(stage_dir),
        "stagingManifest": staging_manifest,
        "shots": shot_results,
    }
    return payload, images_b64


def render_probe(
    args: dict[str, Any],
    config: ServerConfig,
    registry: ProcessRegistry,
) -> tuple[dict[str, Any], list[str]]:
    """Run `-renderprobe` post-composite backbuffer capture and parse PNGs, sidecars, and JKGM uploads."""
    allowed = {
        "game", "episode", "map",
        "bloom", "ssao", "width", "height", "frames", "delay_ms",
        "binary", "data_root", "startup", "episode_files",
        "xvfb", "software", "timeout_seconds", "output_dir",
        "include_image", "keep_session",
    }
    extra = set(args) - allowed
    if extra:
        raise ToolExecutionError(f"Unknown render_probe parameters: {', '.join(sorted(extra))}")

    game = validate_game(args.get("game"))
    episode = validate_engine_name(args.get("episode"), "episode")
    map_name = validate_engine_name(args.get("map"), "map")
    bloom = check_bool("bloom", args.get("bloom", False))
    ssao = check_bool("ssao", args.get("ssao", False))
    width = check_whole_int("width", args.get("width", 1280), 640, 4096)
    height = check_whole_int("height", args.get("height", 720), 480, 2160)
    frames = check_whole_int("frames", args.get("frames", 300), 3, 18000)
    delay_ms = check_whole_int("delay_ms", args.get("delay_ms", 3000), 0, 60000)
    software = check_bool("software", args.get("software", True))
    use_xvfb = check_bool("xvfb", args.get("xvfb", True))
    if not use_xvfb:
        config.resolve_backend("native")
    timeout_seconds = check_finite_number("timeout_seconds", args.get("timeout_seconds", 150.0), 5.0, 600.0)
    include_image = check_bool("include_image", args.get("include_image", False))
    keep_session = check_bool("keep_session", args.get("keep_session", False))

    binary = config.resolve_binary(args.get("binary"))
    data_root = config.resolve_data_root(game, args.get("data_root"))
    startup_path = (
        validate_absolute_path(args["startup"], label="startup", must_exist=True, expect_dir=True, reject_symlinks=True)
        if args.get("startup") is not None
        else None
    )
    episode_files = _validate_episode_files(args.get("episode_files"))

    final_out_dir: Path | None = None
    if args.get("output_dir") is not None:
        final_out_dir = validate_absolute_path(
            args["output_dir"],
            label="output_dir",
            must_exist=False,
            reject_symlinks=True,
            reject_ancestor_symlinks=True,
        )
        if os.path.lexists(final_out_dir) and not final_out_dir.is_dir():
            raise ToolExecutionError(f"output_dir is not a directory: {final_out_dir}")
        final_out_dir.mkdir(parents=True, mode=0o700, exist_ok=True)
        if not final_out_dir.is_dir():
            raise ToolExecutionError(f"output_dir is not a directory: {final_out_dir}")

    sessions_root = ensure_private_dir(config.sessions_dir, label="sessions_dir")
    run_id = f"probe-{uuid.uuid4().hex[:12]}"
    stage_dir = sessions_root / run_id
    staging_manifest = stage_isolated_game_dir(
        data_root,
        stage_dir,
        game=game,
        startup=startup_path,
        episode_files=episode_files,
        include_media=False,
    )

    xvfb_child: subprocess.Popen[Any] | None = None
    images_b64: list[str] = []
    started = time.monotonic()

    try:
        probe_out_dir = stage_dir / "probe-out"
        probe_out_dir.mkdir(mode=0o700, exist_ok=False)

        if final_out_dir is None and not keep_session:
            final_out_dir = ensure_private_dir(sessions_root / "probes", label="probes_dir") / run_id
            final_out_dir.mkdir(mode=0o700, exist_ok=False)

        extra_env: dict[str, str] = {}
        unset_env: list[str] = []
        if use_xvfb:
            xvfb_child, display = start_private_xvfb(
                stage_dir, width=max(width, 1024), height=max(height, 768), registry=registry
            )
            extra_env["DISPLAY"] = display
            extra_env["SDL_VIDEO_DRIVER"] = "x11"
            extra_env["SDL_VIDEODRIVER"] = "x11"
            unset_env.append("WAYLAND_DISPLAY")

        env = build_isolated_env(stage_dir, binary, software=software, audio=False, extra=extra_env, unset=unset_env)
        cmd = [
            str(binary),
            "-renderprobe",
            "-autostart",
            "-sp",
            "-episode",
            episode,
            "-map",
            map_name,
            "-renderout",
            str(probe_out_dir),
            "-renderwidth",
            str(width),
            "-renderheight",
            str(height),
            "-renderframes",
            str(frames),
            "-renderdelayms",
            str(delay_ms),
            "-renderbloom",
            "1" if bloom else "0",
            "-renderssao",
            "1" if ssao else "0",
        ]
        if game == "mots":
            cmd.append("-motsCompat")
        if startup_path is not None:
            cmd.extend(["-path", "startup"])

        child: subprocess.Popen[Any] | None = None
        timed_out = False
        stdout_text = ""
        stderr_text = ""
        exit_code: int | None = None
        probe_stdout_log = stage_dir / "probe.stdout.log"
        probe_stderr_log = stage_dir / "probe.stderr.log"
        try:
            with probe_stdout_log.open("wb") as out_f, probe_stderr_log.open("wb") as err_f:
                child = subprocess.Popen(
                    cmd,
                    cwd=stage_dir,
                    env=env,
                    stdin=subprocess.DEVNULL,
                    stdout=out_f,
                    stderr=err_f,
                    start_new_session=True,
                )
            registry.register(child)
            try:
                exit_code = child.wait(timeout=timeout_seconds)
            except subprocess.TimeoutExpired:
                timed_out = True
                stop_process_group(child)
                exit_code = child.returncode
        finally:
            if child is not None:
                stop_process_group(child)
                registry.unregister(child)

        stdout_text = read_bounded_text(probe_stdout_log, MAX_PROBE_LOG_BYTES, from_tail=False)
        stderr_text = read_bounded_text(probe_stderr_log, MAX_PROBE_LOG_BYTES, from_tail=True)

        parsed = parse_renderprobe_streams(stdout_text, stderr_text)
        captured_files: list[dict[str, Any]] = []
        for png_file in sorted(probe_out_dir.glob("frame-*.png")):
            sidecar_file = png_file.with_name(png_file.name + ".txt")
            png_meta, raw_png = inspect_png_file(png_file)
            sidecar_bytes = read_regular_bytes(sidecar_file, limit=65536)
            sidecar_meta = (
                parse_renderprobe_meta_txt(sidecar_bytes.decode("utf-8", errors="replace"))
                if sidecar_bytes is not None
                else None
            )

            out_png = png_file
            out_txt = sidecar_file
            if final_out_dir is not None:
                out_png = final_out_dir / png_file.name
                _write_clean_output_copy(png_file, out_png)
                if sidecar_bytes is not None:
                    out_txt = final_out_dir / sidecar_file.name
                    _write_clean_output_copy(sidecar_file, out_txt)

            captured_files.append({
                "name": png_file.name,
                "pngPath": str(out_png),
                "metadataPath": str(out_txt) if sidecar_bytes is not None else None,
                "width": png_meta["width"],
                "height": png_meta["height"],
                "bytes": png_meta["bytes"],
                "sha256": png_meta["sha256"],
                "metadata": sidecar_meta,
            })
            if include_image:
                images_b64.append(encode_base64_png(raw_png))

        ok = (
            not timed_out
            and exit_code == 0
            and parsed["complete"] is not None
            and not parsed["failures"]
            and len(captured_files) == 3
        )
        payload: dict[str, Any] = {
            "ok": ok,
            "game": game,
            "episode": episode,
            "map": map_name,
            "requested": {
                "width": width,
                "height": height,
                "frames": frames,
                "delayMs": delay_ms,
                "bloom": bloom,
                "ssao": ssao,
            },
            "xvfb": use_xvfb,
            "software": software,
            "exitCode": exit_code,
            "timedOut": timed_out,
            "elapsedSeconds": round(time.monotonic() - started, 3),
            "binarySha256": sha256_file(binary),
            "stagingDir": str(stage_dir),
            "stagingCleaned": not keep_session,
            "outputDir": str(final_out_dir) if final_out_dir is not None else str(probe_out_dir),
            "stagingManifest": staging_manifest,
            "complete": parsed["complete"],
            "captureEvents": parsed["captures"],
            "failures": parsed["failures"],
            "jkgmUploads": parsed["jkgmUploads"],
            "jkgmParseErrors": parsed["jkgmParseErrors"],
            "files": captured_files,
            "stderrExcerpt": stderr_text.strip()[:4096],
        }
        return payload, images_b64
    finally:
        if xvfb_child is not None:
            stop_process_group(xvfb_child)
            registry.unregister(xvfb_child)
        if not keep_session:
            shutil.rmtree(stage_dir, ignore_errors=True)


def run_scenario_tool(
    args: dict[str, Any],
    config: ServerConfig,
    registry: ProcessRegistry,
) -> dict[str, Any]:
    """Validate and execute a bounded JSON mod smoke scenario via scripts/agent_scenario.py."""
    allowed = {
        "scenario", "scenario_path", "game", "binary", "data_root",
        "startup", "episode_files", "backend", "software", "audio",
        "width", "height", "cog_prefixes", "puppet_trace",
        "timeout_seconds", "build_report",
    }
    extra = set(args) - allowed
    if extra:
        raise ToolExecutionError(f"Unknown run_scenario parameters: {', '.join(sorted(extra))}")

    has_inline = args.get("scenario") is not None
    has_path = args.get("scenario_path") is not None
    if has_inline == has_path:
        raise ToolExecutionError("Provide exactly one of 'scenario' (inline JSON object) or 'scenario_path'")

    if has_path:
        sc_path = validate_absolute_path(
            args["scenario_path"], label="scenario_path", must_exist=True, expect_file=True, reject_symlinks=True
        )
        raw_obj = read_regular_json(sc_path)
        if raw_obj is None:
            raise ToolExecutionError(f"Scenario file not found: {sc_path}")
        scenario_obj = raw_obj
    else:
        if not isinstance(args["scenario"], dict):
            raise ToolExecutionError("'scenario' must be a JSON object")
        scenario_obj = json.loads(json.dumps(args["scenario"], allow_nan=False))

    if args.get("game") is not None:
        game = validate_game(args["game"], live=True)
        if isinstance(scenario_obj.get("launch"), dict):
            scenario_obj["launch"]["game"] = game
    else:
        launch = scenario_obj.get("launch")
        if not isinstance(launch, dict) or launch.get("game") not in ("jk", "mots", "droidworks"):
            raise ToolExecutionError("scenario.launch.game must be 'jk', 'mots' or 'droidworks'")
        game = launch["game"]

    backend = config.resolve_backend(args.get("backend", "sdl-offscreen"))
    software = check_bool("software", args.get("software", True))
    audio = check_bool("audio", args.get("audio", False))
    puppet_trace = check_bool("puppet_trace", args.get("puppet_trace", False))
    build_report = check_bool("build_report", args.get("build_report", True))
    width = check_whole_int("width", args.get("width", 1024), 640, 4096)
    height = check_whole_int("height", args.get("height", 768), 480, 2160)
    timeout_seconds = check_finite_number("timeout_seconds", args.get("timeout_seconds", 180.0), 1.0, 3600.0)
    cog_prefixes = validate_cog_prefixes(args["cog_prefixes"]) if args.get("cog_prefixes") is not None else None

    binary = config.resolve_binary(args.get("binary"))
    data_root = config.resolve_data_root(game, args.get("data_root"))
    startup_path = (
        validate_absolute_path(args["startup"], label="startup", must_exist=True, expect_dir=True, reject_symlinks=True)
        if args.get("startup") is not None
        else None
    )
    episode_files = _validate_episode_files(args.get("episode_files"))

    # Pre-validate scenario via scripts/agent_scenario.py before launching a child process.
    import agent_scenario as _agent_scenario  # type: ignore[import-not-found]
    try:
        validated_spec = _agent_scenario.validate_scenario(scenario_obj)
    except Exception as exc:
        raise ToolExecutionError(f"Invalid scenario specification: {exc}") from exc

    sessions_root = ensure_private_dir(config.sessions_dir, label="sessions_dir")
    run_id = f"scenario-{uuid.uuid4().hex[:12]}"
    work_dir = sessions_root / f"{run_id}-meta"
    work_dir.mkdir(mode=0o700, exist_ok=False)
    session_dir = sessions_root / run_id

    scenario_file = work_dir / "scenario-input.json"
    request_file = work_dir / "runner-request.json"
    result_file = work_dir / "runner-result.json"
    atomic_write_json(scenario_file, validated_spec)

    runner_req = {
        "repo_root": str(config.repo_root),
        "scenario_file": str(scenario_file),
        "result_file": str(result_file),
        "binary": str(binary),
        "data_root": str(data_root),
        "session": str(session_dir),
        "startup": str(startup_path) if startup_path else None,
        "episode_files": [str(p) for p in episode_files],
        "seconds": timeout_seconds,
        "xvfb": backend == "xvfb",
        "backend": backend,
        "cog_prefixes": cog_prefixes,
        "puppet_trace": puppet_trace,
        "software": software,
        "audio": audio,
        "width": width,
        "height": height,
        "no_report": not build_report,
    }
    atomic_write_json(request_file, runner_req)

    runner_script = Path(__file__).resolve().parent / "scenario_runner.py"
    outer_timeout = timeout_seconds + 45.0
    scenario_grace = 18.0
    started = time.monotonic()
    child: subprocess.Popen[bytes] | None = None
    timed_out = False
    stdout_text = ""
    stderr_text = ""
    exit_code: int | None = None
    scenario_result: dict[str, Any] | None = None
    orphan_cleanup = lambda: reap_orphaned_scenario_processes(session_dir)
    try:
        try:
            child = subprocess.Popen(
                [sys.executable, "-B", str(runner_script), str(request_file)],
                cwd=config.repo_root,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                start_new_session=True,
            )
            registry.register(child, grace=scenario_grace, cleanup=orphan_cleanup)
            try:
                out_b, err_b = child.communicate(timeout=outer_timeout)
                exit_code = child.returncode
                stdout_text = out_b[:MAX_STDERR_EXCERPT].decode("utf-8", errors="replace")
                stderr_text = err_b[:MAX_STDERR_EXCERPT].decode("utf-8", errors="replace")
            except subprocess.TimeoutExpired:
                timed_out = True
                stop_process_group(child, grace=scenario_grace)
                orphan_cleanup()
                exit_code = child.returncode
        finally:
            if child is not None:
                stop_process_group(child, grace=scenario_grace)
                orphan_cleanup()
                registry.unregister(child)

        scenario_result = read_regular_json(result_file) or read_regular_json(session_dir / "scenario.json")
    finally:
        shutil.rmtree(work_dir, ignore_errors=True)
    summary_path = session_dir / "report" / "summary.json"
    report_html = session_dir / "report" / "index.html"
    summary_obj = read_regular_json(summary_path) if summary_path.is_file() else None

    failed_steps: list[dict[str, Any]] = []
    if isinstance(scenario_result, dict) and isinstance(scenario_result.get("steps"), list):
        for step in scenario_result["steps"]:
            if isinstance(step, dict) and step.get("status") == "failed":
                failed_steps.append({
                    "index": step.get("index"),
                    "name": step.get("name"),
                    "op": step.get("op"),
                    "error": step.get("error"),
                    "mismatches": step.get("mismatches"),
                })

    status = (
        scenario_result.get("status", "failed")
        if isinstance(scenario_result, dict) and not timed_out
        else ("timeout" if timed_out else "failed")
    )
    ok = (status == "passed" and not timed_out and exit_code == 0)

    payload: dict[str, Any] = {
        "ok": ok,
        "status": status,
        "exitCode": exit_code,
        "timedOut": timed_out,
        "elapsedSeconds": round(time.monotonic() - started, 3),
        "backend": backend,
        "sessionDir": str(session_dir),
        "reportPath": str(report_html) if report_html.is_file() else None,
        "summaryPath": str(summary_path) if summary_path.is_file() else None,
        "failedSteps": failed_steps,
        "scenario": scenario_result,
        "summary": summary_obj,
        "stderrExcerpt": stderr_text.strip()[:4096],
    }
    if not ok and not payload.get("error"):
        if timed_out:
            payload["error"] = f"Scenario runner timed out after {outer_timeout:g}s"
        elif isinstance(scenario_result, dict) and scenario_result.get("error"):
            payload["error"] = scenario_result["error"]
        elif stderr_text.strip():
            payload["error"] = stderr_text.strip()[:1024]
    return payload
