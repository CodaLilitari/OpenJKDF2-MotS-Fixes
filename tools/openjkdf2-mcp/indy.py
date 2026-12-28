"""Bounded, opt-in Infernal Machine runs via a separate Jones3D EX executable."""
from __future__ import annotations

from contextlib import contextmanager
import hashlib
import math
import os
from pathlib import Path
import re
import selectors
import struct
import subprocess
import tempfile
import time
from typing import Any

from engine_ops import ProcessRegistry, ServerConfig, stop_process_group
from mcp_stdio import ToolExecutionError, ToolSpec
from paths import (
    atomic_write_json, check_whole_int, ensure_private_dir, read_regular_bytes,
    sha256_file, validate_absolute_path,
)

KEYS = ("Up", "Down", "Left", "Right", "Space", "Ctrl", "Alt", "Shift", "Enter", "Mouse1", "Mouse2")
ARCHIVES = ("Jones3D.GOB", "CD1.GOB", "CD2.GOB")
MAX_LOG = 2 * 1024 * 1024
MAX_STATE = 4 * 1024 * 1024
LIMITS = {"frames": (1, 18000, 935), "step_ms": (1, 100, 33), "timeout_seconds": (1, 300, 90)}
MAX_PRESSES = 64


def _paths(config: ServerConfig) -> tuple[Path, Path, dict[str, int]]:
    if config.indy_binary is None or config.indy_root is None:
        raise ToolExecutionError("Set both indy_binary (Jones3D-headless) and indy_root in the operator config")
    binary = validate_absolute_path(str(config.indy_binary), label="indy_binary",
                                    expect_file=True, reject_ancestor_symlinks=True)
    if not os.access(binary, os.X_OK):
        raise ToolExecutionError("indy_binary is not executable")
    root = validate_absolute_path(str(config.indy_root), label="indy_root",
                                  expect_dir=True, reject_ancestor_symlinks=True)
    if config.sessions_dir.is_relative_to(root) or root.is_relative_to(config.sessions_dir):
        raise ToolExecutionError("Use separate trees for sessions_dir and indy_root")

    def match(parent: Path, name: str) -> Path | None:
        matches = [p for p in parent.iterdir() if p.name.casefold() == name.casefold()]
        if len(matches) > 1:
            raise ToolExecutionError(f"Ambiguous case variants of {name}")
        if matches and matches[0].is_symlink():
            raise ToolExecutionError(f"Linked {name} is not supported")
        return matches[0] if matches else None

    if not match(root, ARCHIVES[0]):
        resource = match(root, "Resource")
        if resource is None or not resource.is_dir():
            raise ToolExecutionError("Expected Jones3D.GOB in indy_root or its Resource directory")
        root = resource
    sizes = {}
    for name in ARCHIVES:
        archive = match(root, name)
        if not archive or not archive.is_file():
            raise ToolExecutionError(f"Missing regular Indy archive {name}")
        size = archive.stat().st_size
        with archive.open("rb") as stream:
            header = stream.read(12)
        if len(header) != 12 or header[:4] != b"GOB ":
            raise ToolExecutionError(f"Invalid GOB header in {name}")
        version, offset = struct.unpack_from("<II", header, 4)
        if version != 20 or not 12 <= offset <= size - 4:
            raise ToolExecutionError(f"Expected an Indy v20 GOB directory in {name}")
        sizes[name] = size
    return binary, root, sizes


# Jones3D EX opens the loose ndy/00_cyn.cnd before the archive version.
# The name in the log is identical for both, so require a real read as well.
OPENING = "00_cyn.cnd"
MAX_TEST_LEVEL = 128 * 1024 * 1024


def _opening_bytes(config: ServerConfig) -> bytes:
    if config.indy_test_level is None:
        raise ToolExecutionError("Configure indy_test_level before requesting a test level")
    file = validate_absolute_path(str(config.indy_test_level), label="indy_test_level",
                                  expect_file=True, reject_ancestor_symlinks=True)
    if file.is_relative_to(config.sessions_dir) or (config.indy_root and file.is_relative_to(config.indy_root)):
        raise ToolExecutionError("Keep the test CND outside the game and session trees")
    data = read_regular_bytes(file, MAX_TEST_LEVEL)
    # Urgon writes the total size, internal world name and version in the
    # fixed CND v3 header. This is a profile check, not a full level parser.
    if (not data or len(data) < 1568 or struct.unpack_from("<I", data, 0)[0] != len(data)
            or data[1220:1231].lower() != b"00_cyn.cnd\0" or struct.unpack_from("<I", data, 1288)[0] != 3):
        raise ToolExecutionError("Expected a rebuilt Canyonlands 00_cyn.cnd with a matching version 3 header")
    return data


@contextmanager
def _observe_read(path: Path):
    """Watch one new private file, only during the runner's lifetime."""
    import ctypes
    access, changed = 0x01, 0x02 | 0x04 | 0x400 | 0x800  # access, modify/attrib/delete/move self
    libc = ctypes.CDLL(None, use_errno=True)
    if not hasattr(libc, "inotify_init1") or not hasattr(libc, "inotify_add_watch"):
        raise ToolExecutionError("Test levels require Linux inotify")
    fd = libc.inotify_init1(os.O_CLOEXEC | os.O_NONBLOCK)
    if fd < 0:
        raise ToolExecutionError("Cannot open the test level read monitor")
    try:
        if libc.inotify_add_watch(fd, os.fsencode(path), access | changed) < 0:
            raise ToolExecutionError("Cannot monitor reads of the staged test level")
        yield
        try:
            events = os.read(fd, 4096)
        except BlockingIOError:
            events = b""
        # This watch covers one file, so these events have no filename.
        # Reject invalidation, queue overflow, or any change to the staged copy.
        if not events or any(mask != access or length for _, mask, _, length in struct.iter_unpack("iIII", events)):
            raise ToolExecutionError("No confirmed read of the unchanged test level. Refusing a possible stock fallback")
    finally:
        os.close(fd)


@contextmanager
def _indy_session(config: ServerConfig, args: dict[str, Any]):
    """Validate the exact snapshot before allocating any session files."""
    if "level_sha256" in args:
        digest = args["level_sha256"]
        if not isinstance(digest, str) or not re.fullmatch("[0-9a-f]{64}", digest):
            raise ToolExecutionError("level_sha256 must be 64 lowercase hex digits")
        data = _opening_bytes(config)
        if hashlib.sha256(data).hexdigest() != digest:
            raise ToolExecutionError("The current indy_test_level differs from the requested SHA-256")
    else:
        data = None
    sessions = ensure_private_dir(config.sessions_dir, label="sessions_dir")
    work = Path(tempfile.mkdtemp(prefix="indy-", dir=sessions))
    if data is None:
        yield work, None
        return
    receipt = {"level": OPENING, "sha256": digest, "bytes": len(data), "readObserved": False}
    directory = work / "ndy"
    directory.mkdir(mode=0o700)
    parent = os.open(directory, os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fd = os.open(OPENING, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o400, dir_fd=parent)
        inode = os.fstat(fd).st_ino
        try:
            with os.fdopen(fd, "wb") as target:
                target.write(data)
            del data
            with _observe_read(directory / OPENING):
                yield work, receipt
            receipt["readObserved"] = True
        finally:
            # Do not follow replaced paths or retain game content in receipts.
            try:
                if os.stat(OPENING, dir_fd=parent, follow_symlinks=False).st_ino == inode:
                    os.unlink(OPENING, dir_fd=parent)
            except FileNotFoundError:
                pass
    finally:
        os.close(parent)


def indy_doctor(config: ServerConfig) -> dict[str, Any]:
    """Inspect the operator's paths. A positive result does not imply a tested runtime."""
    try:
        binary, data, sizes = _paths(config)
        report = {"valid": True, "runtime": "Jones3D EX", "binary": str(binary),
                  "resourceDir": str(data), "archiveBytes": sizes, "probe": "paths-and-headers"}
        if config.indy_test_level is not None:
            try:
                content = _opening_bytes(config)
                report["testLevel"] = {"valid": True, "level": OPENING, "bytes": len(content),
                                       "sha256": hashlib.sha256(content).hexdigest()}
            except (ValueError, ToolExecutionError, OSError) as exc:
                report["testLevel"] = {"valid": False, "error": str(exc)}
        return report
    except (ValueError, ToolExecutionError, OSError) as exc:
        return {"valid": False, "error": str(exc)}


def _script(presses: Any, frames: int) -> list[str]:
    if not isinstance(presses, list) or len(presses) > MAX_PRESSES:
        raise ToolExecutionError(f"keys must be a list of at most {MAX_PRESSES} presses")
    events: list[tuple[int, str, str]] = []
    releases: dict[str, int] = {}
    previous = -1
    for press in presses:
        if not isinstance(press, dict) or set(press) != {"frame", "duration", "key"}:
            raise ToolExecutionError("Each key press requires exactly frame, duration and key")
        key = press["key"]
        if key not in KEYS:
            raise ToolExecutionError(f"Key must be one of {', '.join(KEYS)}")
        start = check_whole_int("frame", press["frame"], 0, frames - 1)
        end = start + check_whole_int("duration", press["duration"], 1, frames)
        if start < previous or end >= frames or start <= releases.get(key, -1):
            raise ToolExecutionError("Order presses by frame, separate repeats and release before the final frame")
        releases[key] = end
        previous = start
        events.extend(((start, key, "down"), (end, key, "up")))
    return [f"frame {f}: key {key} {action}" for f, key, action in sorted(events, key=lambda row: row[0])]


def _finite(value: str) -> float:
    result = float(value)
    if not math.isfinite(result):
        raise ToolExecutionError("Non-finite Indy state")
    return result


def _parse_state(raw: bytes, frames: int) -> dict[str, Any]:
    """Check the whole trace, including the active row count, before reporting a player."""
    state: dict[str, Any] = {}
    seen: set[int] = set()
    required = {"frame", "gameTime", "playerPos", "playerHealth", "playerSector", "things", "activeThings"}
    for line in raw.decode("utf-8").splitlines():
        if line.startswith("cvar "):
            if line.startswith("cvar game.profile "):
                state["profile"] = line.split(" ", 2)[-1][:64]
            continue
        fields = line.split()
        name = fields[0] if fields else ""
        if name == "thing" and len(fields) == 6:
            index = int(fields[1])
            if index in seen or not 0 <= index < state.get("things", 0) or int(fields[2]) <= 0:
                raise ToolExecutionError("Invalid active thing in Indy state")
            for value in fields[3:]:
                _finite(value)
            seen.add(index)
        elif name in required and name not in state and len(fields) == (4 if name == "playerPos" else 2):
            if name == "playerPos":
                state[name] = [_finite(value) for value in fields[1:]]
            elif name in ("gameTime", "playerHealth"):
                state[name] = _finite(fields[1])
            else:
                state[name] = int(fields[1])
        else:
            raise ToolExecutionError("Unexpected or duplicate row in Indy state")
    if (not required.issubset(state) or state["frame"] != frames or state["gameTime"] < 0
            or state["playerSector"] < 0 or not seen or len(seen) != state["activeThings"]):
        raise ToolExecutionError("Indy state lacks a complete world and player at the requested frame")
    return state


def _read_process(child: subprocess.Popen, timeout: int) -> str:
    """Drain a combined pipe without retaining unbounded engine output."""
    deadline = time.monotonic() + timeout
    buf = bytearray()
    assert child.stdout is not None
    with selectors.DefaultSelector() as poll:
        poll.register(child.stdout, selectors.EVENT_READ)
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not poll.select(remaining):
                raise ToolExecutionError("Indy run timed out")
            chunk = os.read(child.stdout.fileno(), 65536)
            if not chunk:
                break
            if len(buf) + len(chunk) > MAX_LOG:
                raise ToolExecutionError("Indy run exceeded the log limit")
            buf.extend(chunk)
    try:
        code = child.wait(timeout=max(0, deadline - time.monotonic()))
    except subprocess.TimeoutExpired as exc:
        raise ToolExecutionError("Indy run timed out") from exc
    if code != 0:
        raise ToolExecutionError(f"Jones3D-headless exited with status {code}")
    return buf.decode("utf-8", "replace")


def indy_run(args: dict[str, Any], config: ServerConfig, registry: ProcessRegistry) -> dict[str, Any]:
    if set(args) - {*LIMITS, "keys", "level_sha256"}:
        raise ToolExecutionError("Only frames, step_ms, timeout_seconds, keys and level_sha256 are accepted")
    options = {k: check_whole_int(k, args.get(k, default), low, high)
               for k, (low, high, default) in LIMITS.items()}
    frames = options["frames"]
    script = _script(args.get("keys", []), frames)
    binary, data, sizes = _paths(config)
    digest = sha256_file(binary)
    with _indy_session(config, args) as (work, test_level):
        user = ensure_private_dir(work / "user")
        atomic_write_json(user / "Jones.cfg", {"version": "1.0.0", "startMode": 0})
        command = [str(binary), "--user-dir", str(user), "--data", str(data), "--frames", str(frames),
                   "--step", str(options["step_ms"]), "--state", "state.txt"]
        if script:
            (work / "input.txt").write_text("\n".join(script) + "\n", encoding="ascii")
            command.extend(["--input", "input.txt"])
        env = {k: str(work) for k in ("HOME", "TMPDIR", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME")}
        env.update({"PATH": os.defpath, "LC_ALL": "C.UTF-8"})
        child = subprocess.Popen(command, cwd=work, env=env, stdin=subprocess.DEVNULL,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
        try:
            registry.register(child)
            log = _read_process(child, options["timeout_seconds"])
        finally:
            stop_process_group(child, grace=0.5)
            registry.unregister(child)
            if child.stdout is not None:
                child.stdout.close()

    (work / "runtime.log").write_text(log, encoding="utf-8")
    if f"Game data: using '{data}' (found by the --data option)." not in log:
        raise ToolExecutionError("Jones3D EX did not confirm the configured resource directory")
    if f"stopped: frame limit reached (frames={frames})" not in log.splitlines():
        raise ToolExecutionError("Jones3D EX did not reach the requested frame limit")
    expected = [f"input frame={line.split()[1][:-1]} {line}" for line in script]
    received = [line for line in log.splitlines() if line.startswith("input frame=")]
    if received != expected or "can't be delivered" in log:
        raise ToolExecutionError("Jones3D EX did not confirm every requested input at the expected frame")
    levels = re.findall(r"seconds to load ([a-zA-Z0-9_-]+\.cnd)\.", log, re.I)
    if not levels or levels[-1].lower() == "jones3dstatic.cnd":
        raise ToolExecutionError("No loaded Indy level confirmed")
    raw = read_regular_bytes(work / "state.txt", MAX_STATE)
    if not raw:
        raise ToolExecutionError("Missing Jones3D EX state file")
    result = {
        "ok": True, "game": "indy", "runtime": "Jones3D EX", "backend": "external-headless",
        "sessionDir": str(work), "level": levels[-1], "state": _parse_state(raw, frames),
        "stateSha256": hashlib.sha256(raw).hexdigest(), "binarySha256": digest, "archiveBytes": sizes,
        "stepMs": options["step_ms"], "eventsConfirmed": len(expected),
        "dataWarnings": [name for name in ARCHIVES if f"'{name}' does not match a known release" in log],
        "cogWarnings": sum("Cog " in line and ".cog:" in line.lower() for line in log.splitlines()),
    }
    if test_level is not None:
        if levels[-1].lower() != OPENING:
            raise ToolExecutionError("The runner did not finish in the requested level")
        result["testLevel"] = test_level
    atomic_write_json(work / "result.json", result)
    return result


def indy_spec(config: ServerConfig, registry: ProcessRegistry) -> ToolSpec:
    fields = {k: {"type": "integer", "minimum": lo, "maximum": hi, "default": default}
              for k, (lo, hi, default) in LIMITS.items()}
    fields["level_sha256"] = {
        "type": "string", "pattern": "^[0-9a-f]{64}$", "minLength": 64, "maxLength": 64,
        "description": "Opt into the operator's compiled 00_cyn.cnd with its exact SHA-256. "
                       "Omit to use the installed level. Check engine_doctor.gameRoots.indy.testLevel.",
    }
    fields["keys"] = {
        "type": "array", "maxItems": MAX_PRESSES,
        "description": "Ordered presses. Duration is in frames. Release before the last frame.",
        "items": {
            "type": "object", "additionalProperties": False, "required": ["key", "frame", "duration"],
            "properties": {"key": {"type": "string", "enum": list(KEYS)},
                           "frame": {"type": "integer", "minimum": 0, "maximum": LIMITS["frames"][1] - 1},
                           "duration": {"type": "integer", "minimum": 1, "maximum": LIMITS["frames"][1] - 1}},
        },
    }
    return ToolSpec(
        name="indy_run",
        description="Start a fresh Infernal Machine game in the separately configured Jones3D EX headless runtime. "
                    "Confirm scripted key delivery and return final player state, diagnostics and trace hash. No images.",
        input_schema={"type": "object", "additionalProperties": False, "properties": fields},
        handler=lambda args: indy_run(args, config, registry),
    )
