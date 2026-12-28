"""Opt-in native level inspection and bounded Infernal Machine gameplay."""
from __future__ import annotations

from contextlib import ExitStack, contextmanager
import hashlib
import json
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
from png_util import convert_indy_bmp_to_png, encode_base64_png
from paths import (
    atomic_write_json, check_bool, check_whole_int, ensure_private_dir, read_regular_bytes,
    read_regular_json, sha256_file, validate_absolute_path,
)

# JonesHeadless.c accepts a fixed set of names plus engine key numbers.
# Look defaults to Insert (STDKEY_INSERT in stdKeys.h). Only accept names
# from clients, even for keys without a named headless spelling.
KEY_TOKENS = {"Insert": str(0xD2), "F5": str(0x3F), "F8": str(0x42)}
KEYS = ("Up", "Down", "Left", "Right", "Space", "Ctrl", "Alt", "Shift", "Enter", "Mouse1", "Mouse2", *KEY_TOKENS)
ARCHIVES = ("Jones3D.GOB", "CD1.GOB", "CD2.GOB")
MAX_LOG = 2 * 1024 * 1024
MAX_STATE = 4 * 1024 * 1024
MAX_SAVE = 16 * 1024 * 1024
SAVE_PATH = "user/SaveGames/QUICKSAVE.nds"
# sith/types.h NdsHeader v13. Keep only version, level, milliseconds and thumbnail flag.
NDS_HEADER = struct.Struct("<i64x128s128xI592xi264x")
NDS_THUMBNAIL_BYTES = 128 * 96 * 3
LIMITS = {"frames": (1, 18000, 935), "step_ms": (1, 100, 33), "timeout_seconds": (1, 300, 90)}
MAX_PRESSES = 64
LEVELS = ("00_cyn.cnd", "01_bab.cnd", "02_riv.cnd", "03_shs.cnd", "05_lag.cnd",
          "06_vol.cnd", "07_tem.cnd", "16_jep.cnd", "08_teo.cnd", "09_olv.cnd",
          "10_sea.cnd", "11_pyr.cnd", "12_sol.cnd", "13_nub.cnd", "14_inf.cnd",
          "15_aet.cnd", "17_pru.cnd")
OPENING = LEVELS[0]
MAX_TEST_LEVEL = 128 * 1024 * 1024
MAX_INDEX = 2**31 - 1


def _level(args: dict[str, Any]) -> str:
    level = args.get("level", OPENING)
    if not isinstance(level, str) or level.lower() not in LEVELS:
        raise ToolExecutionError("Choose an Indy campaign filename from indy_inspect with list_levels")
    return level.lower()


def _integrated(config: ServerConfig) -> bool:
    # Explicitly pointing both options at the same player enables -indy.
    # Never try a new command on an arbitrary JK or legacy Jones executable.
    return config.binary is not None and config.indy_binary == config.binary


def _module(player: Path) -> Path:
    file = player.parent / "indy" / "OpenJedaii-Indy-headless"
    if not file.is_file() or not os.access(file, os.X_OK):
        raise ToolExecutionError("Install the optional OpenJedaii-Indy-headless module in indy/ beside the player")
    return validate_absolute_path(str(file), label="Indy runtime", expect_file=True,
                                  reject_ancestor_symlinks=True)


def _paths(config: ServerConfig) -> tuple[Path, Path, dict[str, int]]:
    if config.indy_binary is None or config.indy_root is None:
        raise ToolExecutionError("Set indy_binary to the OpenJedaii player or Jones3D-headless and set indy_root")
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


# Only the legacy game discovers loose files in ndy/. An integrated run
# passes the approved copy explicitly, outside the resource search path.
def _level_bytes(config: ServerConfig) -> tuple[str, bytes]:
    if config.indy_test_level is None:
        raise ToolExecutionError("Configure indy_test_level before requesting a test level")
    file = validate_absolute_path(str(config.indy_test_level), label="indy_test_level",
                                  expect_file=True, reject_ancestor_symlinks=True)
    if file.is_relative_to(config.sessions_dir) or (config.indy_root and file.is_relative_to(config.indy_root)):
        raise ToolExecutionError("Keep the test CND outside the game and session trees")
    data = read_regular_bytes(file, MAX_TEST_LEVEL)
    # Retail headers may contain a path. Never use that path for staging.
    if (not data or len(data) < 1568 or struct.unpack_from("<I", data, 0)[0] != len(data)
            or b"\0" not in data[1220:1284] or struct.unpack_from("<I", data, 1288)[0] != 3):
        raise ToolExecutionError("Expected a complete campaign CND with a matching version 3 header")
    field = data[1220:1284].split(b"\0", 1)[0].replace(b"\\", b"/").split(b"/")[-1].lower()
    level = next((name for name in LEVELS if name.encode("ascii") == field), None)
    if not level or (not _integrated(config) and level != OPENING):
        raise ToolExecutionError("Unsupported campaign level for this Indy runtime")
    return level, data


@contextmanager
def _observe_read(path: Path, label: str):
    """Watch one new private file, only during the runner's lifetime."""
    import ctypes
    access, changed = 0x01, 0x02 | 0x04 | 0x400 | 0x800  # access, modify/attrib/delete/move self
    libc = ctypes.CDLL(None, use_errno=True)
    if not hasattr(libc, "inotify_init1") or not hasattr(libc, "inotify_add_watch"):
        raise ToolExecutionError("Staged Indy inputs require Linux inotify")
    fd = libc.inotify_init1(os.O_CLOEXEC | os.O_NONBLOCK)
    if fd < 0:
        raise ToolExecutionError(f"Cannot open the {label} read monitor")
    try:
        if libc.inotify_add_watch(fd, os.fsencode(path), access | changed) < 0:
            raise ToolExecutionError(f"Cannot monitor reads of the staged {label}")
        yield
        try:
            events = os.read(fd, 4096)
        except BlockingIOError:
            events = b""
        # This watch covers one file, so these events have no filename.
        # Reject invalidation, queue overflow, or any change to the staged copy.
        if not events or any(mask != access or length for _, mask, _, length in struct.iter_unpack("iIII", events)):
            raise ToolExecutionError(f"No confirmed read of the unchanged {label}. Refusing a possible stock fallback")
    finally:
        os.close(fd)


@contextmanager
def _indy_session(config: ServerConfig, args: dict[str, Any], *, isolate_saves: bool = False):
    """Validate the exact snapshot before allocating any session files."""
    level = _level(args)
    if "level_sha256" in args:
        digest = args["level_sha256"]
        if not isinstance(digest, str) or not re.fullmatch("[0-9a-f]{64}", digest):
            raise ToolExecutionError("level_sha256 must be 64 lowercase hex digits")
        internal, data = _level_bytes(config)
        if internal != level:
            raise ToolExecutionError("The test CND header does not match the requested level")
        if hashlib.sha256(data).hexdigest() != digest:
            raise ToolExecutionError("The current indy_test_level differs from the requested SHA-256")
    else:
        data = None
    sessions = ensure_private_dir(config.sessions_dir, label="sessions_dir")
    work = Path(tempfile.mkdtemp(prefix="indy-", dir=sessions))
    if isolate_saves:
        # Jones migrates ../SaveGames on startup. Keep that directory inside
        # the fresh session too, so F8 can never pick up a previous quicksave.
        work = ensure_private_dir(work / "play")
    if data is None:
        yield work, None
        return
    receipt = {"level": level, "sha256": digest, "bytes": len(data), "readObserved": False}
    directory = work / ("candidate" if _integrated(config) else "ndy")
    snapshot = _private_input(directory, level, data, "test level")
    del data
    with snapshot:
        yield work, receipt
    receipt["readObserved"] = True


@contextmanager
def _private_input(directory: Path, name: str, data: bytes, label: str):
    """Expose a read-only snapshot to one launch, then remove that exact file."""
    directory.mkdir(mode=0o700)
    parent = os.open(directory, os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fd = os.open(name, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o400, dir_fd=parent)
        inode = os.fstat(fd).st_ino
        try:
            with os.fdopen(fd, "wb") as target:
                target.write(data)
            del data
            with _observe_read(directory / name, label):
                yield directory / name
        finally:
            # Do not follow replaced paths or retain game content in receipts.
            try:
                if os.stat(name, dir_fd=parent, follow_symlinks=False).st_ino == inode:
                    os.unlink(name, dir_fd=parent)
            except FileNotFoundError:
                pass
    finally:
        os.close(parent)


def indy_doctor(config: ServerConfig) -> dict[str, Any]:
    """Inspect the operator's paths. A positive result does not imply a tested runtime."""
    try:
        binary, data, sizes = _paths(config)
        integrated = _integrated(config)
        report = {"valid": True, "runtime": "OpenJedaii Indy" if integrated else "Jones3D EX",
                  "binary": str(binary), "resourceDir": str(data), "archiveBytes": sizes,
                  "probe": "paths-and-headers", "nativeInspection": integrated}
        if integrated:
            try:
                report["module"] = str(_module(binary))
            except (ValueError, ToolExecutionError, OSError) as exc:
                report.update(valid=False, error=str(exc))
        if config.indy_test_level is not None:
            try:
                level, content = _level_bytes(config)
                report["testLevel"] = {"valid": True, "level": level, "bytes": len(content),
                                       "sha256": hashlib.sha256(content).hexdigest()}
            except (ValueError, ToolExecutionError, OSError) as exc:
                report["testLevel"] = {"valid": False, "error": str(exc)}
        return report
    except (ValueError, ToolExecutionError, OSError) as exc:
        return {"valid": False, "error": str(exc)}


def _script(presses: Any, frames: int) -> tuple[list[str], dict[str, int]]:
    if not isinstance(presses, list) or len(presses) > MAX_PRESSES:
        raise ToolExecutionError(f"keys must be a list of at most {MAX_PRESSES} presses")
    events: list[tuple[int, str, str]] = []
    releases: dict[str, int] = {}
    quick: dict[str, int] = {}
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
        if key in ("F5", "F8"):
            if key in quick or (key == "F8" and ("F5" not in releases or start <= releases["F5"])):
                raise ToolExecutionError("Use one F5, then optionally one F8 after releasing F5 in this run")
            quick[key] = start
        releases[key] = end
        previous = start
        token = KEY_TOKENS.get(key, key)
        events.extend(((start, token, "down"), (end, token, "up")))
    lines = [f"frame {f}: key {key} {action}" for f, key, action in sorted(events, key=lambda row: row[0])]
    return lines, quick


def _saved_task_delays(raw: bytes, offset: int) -> list[int]:
    """Walk the v13 DSS stream up to ENDSECTION, leaving audio and other tails opaque."""
    # Libs/sith/Dss/sithDSS.h and sithGamesave_ReadBlockTypeLength.
    # The task stream follows queue order, including equal deadlines.
    delays = []
    blocks = 0
    while offset + 6 <= len(raw):
        kind, size = struct.unpack_from("<HI", raw, offset)
        offset += 6
        if kind == 44:
            if blocks and not size and offset < len(raw):
                return delays
            break
        if not kind or size > 3072 or offset + size > len(raw):
            break
        if kind == 23:
            if size != 22 or len(delays) == 256:
                raise ToolExecutionError("Invalid Indy task record in the quicksave")
            delays.append(struct.unpack_from("<i", raw, offset)[0])
        offset += size
        blocks += 1
    raise ToolExecutionError("Missing or incomplete world section in the Indy quicksave")


def _save_info(raw: bytes | None, level: str, edit: str | None = None) -> dict[str, Any]:
    # Fixed-width NdsHeader (sith/types.h), optional 128x96 RGB thumbnail,
    # then world data. Only an actual restore proves the game can read it.
    if not raw or len(raw) <= NDS_HEADER.size:
        raise ToolExecutionError("Missing or truncated Indy quicksave")
    version, name, game_ms, thumbnail = NDS_HEADER.unpack_from(raw)
    if (version != 13 or name.split(b"\0", 1)[0].lower() != level.encode("ascii")
            or thumbnail not in (0, 1) or len(raw) <= NDS_HEADER.size + thumbnail * NDS_THUMBNAIL_BYTES):
        raise ToolExecutionError("Indy quicksave header or level mismatch")
    saved_delays = _saved_task_delays(raw, NDS_HEADER.size + thumbnail * NDS_THUMBNAIL_BYTES)
    info = {"level": level, "version": version, "gameTimeMs": game_ms, "savedTaskDelaysMs": saved_delays,
            "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()}
    # OJLV stays last, so the native loader can check it before opening the
    # world. Older modules produce no block. Still require the session receipt.
    if raw[-72:-68] == b"OJLV":
        length, source = struct.unpack_from("<I64s", raw, len(raw) - 68)
        if length != 64 or (source != bytes(64) and not re.fullmatch(rb"[0-9a-f]{64}", source)):
            raise ToolExecutionError("Invalid Indy save level identity")
        digest = None if source == bytes(64) else source.decode("ascii")
        if digest != edit:
            raise ToolExecutionError("Indy save belongs to a different stock or edited level")
        info["levelSource"] = {"kind": "file", "sha256": digest} if digest else {"kind": "stock"}
    return info


def _quicksave(work: Path, level: str, quick: dict[str, int], edit: str | None) -> dict[str, Any]:
    """Distinguish an F5 input from a committed save in this session."""
    path = work / SAVE_PATH
    validate_absolute_path(str(path), label="quicksave", reject_ancestor_symlinks=True, must_exist=False)
    # sithGamesave_Process records lastSaveGame only after SaveFile succeeds.
    # Jones.cfg can use backslashes even on POSIX. Never open its path.
    cfg = read_regular_json(work / "user" / "Jones.cfg") or {}
    gameplay = cfg.get("gameplay")
    last = gameplay.get("lastSaveGame") if isinstance(gameplay, dict) else None
    if not isinstance(last, str) or last.replace("\\", "/") != str(path):
        raise ToolExecutionError("F5 did not commit a quicksave here. Try after the opening with control enabled")
    raw = read_regular_bytes(path, MAX_SAVE)
    info = _save_info(raw, level, edit)
    return {**info, "file": SAVE_PATH, "saveKeyFrame": quick["F5"], "loadKeyFrame": quick.get("F8"),
            "resume": {"session": work.parent.name, "sha256": info["sha256"]},
            "restored": False, "nextTaskDelayMs": None}


def _restore_info(result: dict[str, Any], log: str) -> None:
    """Validate diagnostics belonging to exactly one completed restore."""
    delays = re.findall(r"^sithGamesave\.c\(\d+\): RESTORE: next task in (-?\d{1,10}) ms$", log, re.M)
    if len(delays) > 1:
        raise ToolExecutionError("Unexpected queue in the quicksave restore")
    observed = int(delays[0]) if delays else None
    saved_delays = result["savedTaskDelaysMs"]
    if saved_delays and saved_delays[0] != observed:
        raise ToolExecutionError("First restored task does not match the save. Rebuild the Indy game module")
    result.update(restored=True, nextTaskDelayMs=observed)
    # Older games and saves have no optional simulation receipt.
    receipts = re.findall(r"^(?:ojIndySave\.inc|sithGamesaveExtra\.c)\(\d+\): RESTORE: simulation (.*)$", log, re.M)
    if receipts:
        fields = re.fullmatch(r"frame=(\d{1,10}) actors=(\d{1,3}) sounds=(\d{1,2}) "
                              r"attacks=(\d{1,3}) projectiles=(\d{1,3}) cart=([01])", receipts[0])
        if len(receipts) != 1 or not fields:
            raise ToolExecutionError("Unexpected Indy simulation restore receipt")
        frame, actors, sounds, attacks, shots, cart = map(int, fields.groups())
        if (frame > 0xffffffff or actors > 257 or sounds > 32 or attacks > 256
                or attacks + shots + cart > 513):
            raise ToolExecutionError("Invalid Indy simulation restore counts")
        result["restoredSimulation"] = {
            "frame": frame, "actors": actors, "sounds": sounds, "delayedAttacks": attacks,
            "projectileOwners": shots, "minecart": bool(cart),
        }


def _checkpoint(token: Any, config: ServerConfig, level: str, test_digest: str | None,
                binary: str, module: str, archives: dict[str, int]) -> tuple[bytes, dict[str, Any]]:
    """Read one confirmed F5 file from this operator's private session tree."""
    if (not isinstance(token, dict) or set(token) != {"session", "sha256"}
            or not isinstance(token["session"], str) or not re.fullmatch(r"indy-[a-z0-9_]{8}", token["session"])
            or not isinstance(token["sha256"], str) or not re.fullmatch(r"[0-9a-f]{64}", token["sha256"])):
        raise ToolExecutionError("Pass quickSave.resume from an earlier indy_run")
    root = ensure_private_dir(config.sessions_dir, label="sessions_dir")
    work = root / token["session"] / "play"
    record = validate_absolute_path(str(work / "result.json"), label="Indy session receipt",
                                    expect_file=True, reject_ancestor_symlinks=True)
    result = read_regular_json(record) or {}
    quick = result.get("quickSave")
    if (result.get("ok") is not True or result.get("game") != "indy"
            or result.get("backend") != "integrated-headless" or result.get("sessionDir") != str(work)
            or not isinstance(quick, dict) or quick.get("resume") != token or quick.get("sha256") != token["sha256"]
            or quick.get("file") != SAVE_PATH):
        raise ToolExecutionError("No matching Indy quicksave receipt")
    if (result.get("binarySha256") != binary or result.get("moduleSha256") != module
            or result.get("archiveBytes") != archives):
        raise ToolExecutionError("Indy player, game module or archive sizes changed since the save")
    if (not isinstance(result.get("level"), str) or result["level"].lower() != level
            or quick.get("level") != level):
        raise ToolExecutionError("Select the same mission as the Indy quicksave")
    if "testLevel" in result or test_digest is not None:
        edit = result.get("testLevel")
        if (not isinstance(edit, dict) or not isinstance(test_digest, str) or edit.get("sha256") != test_digest
                or edit.get("level") != level or edit.get("readObserved") is not True or edit.get("gameRead") is not True):
            raise ToolExecutionError("Use the original stock level or the exact saved level_sha256")
    file = validate_absolute_path(str(work / SAVE_PATH), label="saved Indy quicksave",
                                  expect_file=True, reject_ancestor_symlinks=True)
    raw = read_regular_bytes(file, MAX_SAVE)
    if not raw or hashlib.sha256(raw).hexdigest() != token["sha256"]:
        raise ToolExecutionError("Saved Indy quicksave changed")
    info = _save_info(raw, level, test_digest)
    if any(quick.get(k) != value for k, value in info.items()):
        raise ToolExecutionError("Indy save differs from the original receipt")
    return raw, {"session": token["session"], **info}


def _confirm_restores(log: str, levels: list[str], level: str, loaded: dict[str, Any] | None,
                      saved: dict[str, Any] | None) -> None:
    """An initial --load and a later F8 can restore two distinct files."""
    reload_key = saved is not None and saved["loadKeyFrame"] is not None
    expected = ([loaded] if loaded is not None else []) + ([saved] if reload_key else [])
    successes = list(re.finditer(r"^sithGamesave\.c\(\d+\): RESTORE: returning SUCCESS!$", log, re.M))
    loads = [n.lower() for n in levels if n.lower() != "jones3dstatic.cnd"]
    if len(successes) != len(expected) or loads != [level] * (1 + int(reload_key)):
        raise ToolExecutionError("The game did not confirm the requested quicksave/restore sequence")
    if "RESTORE: ignoring damaged savegame extra data" in log:
        raise ToolExecutionError("Damaged extra data in the quicksave restore")
    start = 0
    for receipt, end in zip(expected, successes):
        _restore_info(receipt, log[start:end.start()])
        start = end.end()
    if re.search(r"RESTORE: (?:simulation |next task in )", log[start:]):
        raise ToolExecutionError("Unexpected restore diagnostics after the last confirmed load")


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


def _early_finish(log: bytearray, work: Path, requested: int) -> str:
    """A normal request to finish can precede the frame limit. It is still a failed run."""
    stops = [line for line in log.splitlines() if line.startswith(b"stopped:")]
    if len(stops) != 1:
        return ""
    match = re.fullmatch(rb"stopped: JonesMain_Process\(\) returned 1 \(finish requested\) \(frames=([0-9]{1,5})\)",
                         stops[0])
    if not match or not 0 < (frame := int(match[1])) < requested:
        return ""
    try:
        raw = read_regular_bytes(work / "state.txt", MAX_STATE)
        if not raw:
            return ""
        state = _parse_state(raw, frame)
    except (OSError, ValueError, ToolExecutionError):
        return ""
    return (f": game requested finish at frame {frame} before requested frame {requested} "
            f"(health {state['playerHealth']:g}, player sector {state['playerSector']})")


def _read_process(child: subprocess.Popen, timeout: int, work: Path, frames: int | None) -> str:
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
        reason = re.search(rb"^OpenJedaii Indy: ([ -~]{1,180})$", buf, re.M)
        detail = ": " + reason[1].decode("ascii") if reason else ""
        if frames and b"Jones3D-headless: unknown option '--oj-cog-links'" in buf:
            raise ToolExecutionError("Update the OpenJedaii Indy module for --oj-cog-links support or omit cog_links")
        if frames and b"Jones3D-headless: unknown option '--oj-cog'" in buf:
            raise ToolExecutionError("Update the OpenJedaii Indy module for --oj-cog support or omit cog_index")
        if code == 1 and frames and not detail:
            detail = _early_finish(buf, work, frames)
        raise ToolExecutionError(f"Indy process exited with status {code}{detail}")
    return buf.decode("utf-8", "replace")


def _launch(command: list[str], work: Path, registry: ProcessRegistry, timeout: int,
            frames: int | None = None) -> str:
    env = {k: str(work) for k in ("HOME", "TMPDIR", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME",
                                   "XDG_RUNTIME_DIR")}
    env.update({"PATH": os.defpath, "LC_ALL": "C.UTF-8", "SDL_VIDEODRIVER": "offscreen",
                "SDL_AUDIODRIVER": "dummy", "LP_NUM_THREADS": "4"})
    child = subprocess.Popen(command, cwd=work, env=env, stdin=subprocess.DEVNULL,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
    try:
        registry.register(child)
        return _read_process(child, timeout, work, frames)
    finally:
        stop_process_group(child, grace=0.5)
        registry.unregister(child)
        if child.stdout is not None:
            child.stdout.close()


def indy_inspect(args: dict[str, Any], config: ServerConfig, registry: ProcessRegistry) -> dict[str, Any]:
    """Use the native player only. Inspection never invokes an external game process."""
    if set(args) - {"list_levels", "shared", "level", "level_sha256", "surface", "material", "route"}:
        raise ToolExecutionError("Unsupported Indy inspection field")
    listing = args.get("list_levels", False)
    if not isinstance(listing, bool) or (listing and len(args) != 1):
        raise ToolExecutionError("Use list_levels=true alone to enumerate the installed campaign")
    shared = args.get("shared", False)
    if not isinstance(shared, bool) or (shared and set(args) - {"shared", "material"}):
        raise ToolExecutionError("Use shared=true optionally with a static material slot")
    if not _integrated(config):
        raise ToolExecutionError("Set indy_binary to the same OpenJedaii player as binary for native inspection")
    level = "jones3dstatic.cnd" if shared else _level(args)
    options = []
    for key in ("surface", "material"):
        if key in args:
            options.extend(["--" + key, str(check_whole_int(key, args[key], 0, MAX_INDEX))])
    if "route" in args:
        pair = args["route"]
        if not isinstance(pair, list) or len(pair) != 2:
            raise ToolExecutionError("route must contain the start and end sector indices")
        options.extend(["--route", *(str(check_whole_int("sector", n, 0, MAX_INDEX)) for n in pair)])
    binary, data, _ = _paths(config)
    with _indy_session(config, args) as (work, test_level):
        command = [str(binary), "-indy", "--list" if listing else "--inspect", "--data", str(data)]
        if test_level:
            command.extend(["--file", str(work / "candidate" / level)])
        elif shared:
            command.append("--shared")
        elif not listing:
            command.extend(["--level", level])
        raw = _launch(command + options, work, registry, 30)
    result = json.loads(raw)
    if not isinstance(result, dict) or result.get("game") != "indy":
        raise ToolExecutionError("Invalid native Indy inspection report")
    if listing:
        maps = result.get("levels")
        if (not isinstance(maps, list) or not maps or len(maps) > len(LEVELS) or result.get("count") != len(maps)
                or any(not isinstance(row, dict) or row.get("level") not in LEVELS for row in maps)
                or len({row["level"] for row in maps}) != len(maps)):
            raise ToolExecutionError("Invalid campaign directory")
    elif result.get("level") != level or result.get("version") != 3:
        raise ToolExecutionError("Inspection returned the wrong Indy level or version")
    if test_level is not None:
        result["testLevel"] = test_level
    result.update(ok=True, sessionDir=str(work), binarySha256=sha256_file(binary))
    atomic_write_json(work / "result.json", result)
    return result


def _cog_summary(log: str) -> dict[str, Any]:
    """Keep the count and the most frequent script names. Leave free-form log text on disk."""
    warnings = 0
    counts: dict[str, int] = {}
    # Some retail diagnostics omit the trailing newline. A Jeep cutscene
    # can report two different failing operations on a single output line.
    for match in re.finditer(r"\bCog ([^:\r\n]{1,255}\.[Cc][Oo][Gg]):", log, re.ASCII):
        warnings += 1
        name = match[1]
        if re.fullmatch(r"[\w.-]{1,123}\.[Cc][Oo][Gg]", name, re.ASCII):
            name = name.lower()
            counts[name] = counts.get(name, 0) + 1
    first = sorted(counts.items(), key=lambda pair: (-pair[1], pair[0]))[:32]
    return {"cogWarnings": warnings, "cogWarningsByScript": dict(first),
            "otherCogWarnings": warnings - sum(count for _, count in first)}


def _camera(log: str, frame: int) -> dict[str, Any]:
    rows = re.findall(r"^OpenJedaii view frame=(\d+) camera=(-?\d+) sector=(-?\d+) playerSector=(-?\d+) "
                      r"controlsDisabled=([01]) invisible=([01]) thingDisabled=([01]) visited=(-1|0|1) pos=(\S+) forward=(\S+)$",
                      log, re.M)
    if len(rows) != 1 or int(rows[0][0]) != frame:
        raise ToolExecutionError("Missing or inconsistent Indy camera sample")
    _, index, sector, player, disabled, invisible, thing_disabled, visited, position, forward = rows[0]
    xyz = [[_finite(n) for n in vector.split(",")] for vector in (position, forward)]
    if any(len(v) != 3 for v in xyz):
        raise ToolExecutionError("Invalid Indy camera vector")
    return {"frame": frame, "camera": int(index), "sector": int(sector), "playerSector": int(player),
            "controlsDisabled": disabled == "1", "invisible": invisible == "1",
            "thingDisabled": thing_disabled == "1",
            "surfaceVisited": None if visited == "-1" else visited == "1",
            "position": xyz[0], "forward": xyz[1]}


def _cog_messages(log: str, slot: int) -> dict[str, Any]:
    """Check the bounded list even when a slot had no handlers to report."""
    rows = [line for line in log.splitlines() if line.startswith("OpenJedaii handler")]
    summary = re.fullmatch(r"OpenJedaii handlers slot=([0-9]{1,10}) total=([0-9]{1,20})",
                           rows[-1] if rows else "")
    if not summary or int(summary[1]) != slot:
        raise ToolExecutionError("Missing handler count for the selected COG")
    total = int(summary[2])
    if total >= 2**64 or len(rows) - 1 != min(total, 32):
        raise ToolExecutionError("Inconsistent COG handler count")
    items = []
    for row in rows[:-1]:
        match = re.fullmatch(
            r"OpenJedaii handler slot=([0-9]{1,10}) timeMs=([0-9]{1,10}) message=([0-9]{1,10}) "
            r"address=([0-9]{1,10}) sender=(-?[0-9]{1,10}):(-?[0-9]{1,10}) "
            r"source=(-?[0-9]{1,10}):(-?[0-9]{1,10}) linkId=(-?[0-9]{1,10})", row)
        if not match:
            raise ToolExecutionError("Malformed COG handler record")
        selected, time_ms, message, address, sender, sender_idx, source, source_idx, link = map(int, match.groups())
        if (selected != slot or time_ms > 0xffffffff or message > MAX_INDEX or address > MAX_INDEX
                or any(n < -(2**31) or n > MAX_INDEX for n in (sender, sender_idx, source, source_idx, link))):
            raise ToolExecutionError("Invalid COG handler record")
        items.append({"timeMs": time_ms, "messageId": message, "address": address,
                      "senderType": sender, "senderIndex": sender_idx, "sourceType": source,
                      "sourceIndex": source_idx, "linkId": link})
    return {"total": total, "truncated": total > len(items), "items": items}


def _cog_instance(rows: list[str], slot: int) -> dict[str, Any]:
    """Read one mission instance just before its loading message, never a later reload."""
    header = re.fullmatch(
        r"OpenJedaii cog slot=([0-9]{1,10}) worldSlots=([0-9]{1,10}) nameHex=((?:[0-9a-f]{2}){1,64}) "
        r"parameters=([0-9]{1,3}) references=([0-9]{1,3})", rows[-1] if rows else "")
    if not header:
        raise ToolExecutionError("Missing COG observation. Use an OpenJedaii Indy module with --oj-cog support")
    selected, slots, params, count = map(int, header.group(1, 2, 4, 5))
    name = bytes.fromhex(header[3]).decode("latin-1")
    if (selected != slot or not slot < slots <= MAX_INDEX or not len(rows) - 1 == count <= params <= 256):
        raise ToolExecutionError("Inconsistent opening COG slot or reference count")
    references = []
    previous = -1
    for line in rows[:-1]:
        match = re.fullmatch(
            r"OpenJedaii cog-ref slot=([0-9]{1,10}) parameter=([0-9]{1,3}) kind=(thing|sector|surface|cog) "
            r"value=(-?[0-9]{1,10}) linkId=(-?[0-9]{1,10}) mask=([0-9]{1,10}) registered=([01])", line)
        if not match:
            raise ToolExecutionError("Malformed opening COG reference")
        observed, parameter, value, link, mask = map(int, match.group(1, 2, 4, 5, 6))
        kind, registered = match[3], match[7] == "1"
        if (observed != slot or not previous < parameter < params
                or not -(2**31) <= value <= MAX_INDEX or not -(2**31) <= link <= MAX_INDEX
                or mask > 0xffffffff or (registered and (kind == "cog" or link < 0 or value < 0))):
            raise ToolExecutionError("Inconsistent opening COG reference")
        previous = parameter
        references.append({"parameter": parameter, "kind": kind, "value": value,
                           "linkId": link, "mask": mask, "registered": registered,
                           "eventCandidate": registered and mask != 0})
    return {"slot": slot, "worldSlots": slots, "script": name, "parameterCount": params,
            "references": references}


def _opening_cog(log: str, slot: int, instances: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    if instances is None:
        instance = _cog_instance([s for s in log.splitlines() if s.startswith("OpenJedaii cog")], slot)
    elif 0 <= slot < len(instances):
        instance = instances[slot]
    else:
        raise ToolExecutionError("Selected COG is outside the opening world")
    return {**instance, "messages": _cog_messages(log, slot)}


def _cog_table(log: str) -> list[dict[str, Any]]:
    """Require consecutive slots, including instances with no indexed parameters."""
    rows = [s for s in log.splitlines() if s.startswith(("OpenJedaii cog", "OpenJedaii links"))]
    summary = re.fullmatch(r"OpenJedaii links worldSlots=([0-9]{1,4}) references=([0-9]{1,4})",
                           rows[-1] if rows else "")
    if not summary:
        raise ToolExecutionError("Missing opening link table summary. Check --oj-cog-links support")
    slots, count = map(int, summary.groups())
    if slots > 1024 or count > 8192 or len(rows) != slots + count + 1:
        raise ToolExecutionError("Unexpected opening link table size")
    instances = []
    start = 0
    for index, line in enumerate(rows[:-1]):
        if line.startswith("OpenJedaii cog-ref "):
            continue
        instance = _cog_instance(rows[start:index + 1], len(instances))
        if instance["worldSlots"] != slots:
            raise ToolExecutionError("Opening world slot count changed")
        instances.append(instance)
        start = index + 1
    if start != len(rows) - 1 or len(instances) != slots:
        raise ToolExecutionError("Incomplete opening link table")
    return instances


def _save_cog_links(work: Path, result: dict[str, Any], instances: list[dict[str, Any]]) -> dict[str, Any]:
    # Only the digest and counts travel over stdio. An agent can join the
    # private file to RED's placement and parameter indices locally.
    path = work / "cog-links.json"
    refs = [r for instance in instances for r in instance["references"]]
    counts = {"worldSlots": len(instances), "references": len(refs),
              "registered": sum(r["registered"] for r in refs),
              "eventCandidates": sum(r["eventCandidate"] for r in refs)}
    atomic_write_json(path, {"version": 1, "level": result["level"],
                             "levelSha256": result.get("testLevel", {}).get("sha256"),
                             "binarySha256": result["binarySha256"], "moduleSha256": result["moduleSha256"],
                             **counts, "instances": instances})
    return {**counts, "file": path.name, "bytes": path.stat().st_size, "sha256": sha256_file(path)}


def _observation(log: str, level: str, surface: int | None, capture: int | None) -> dict[str, Any]:
    world = re.findall(r"^OpenJedaii world frame=1 level=(\S+) sectors=(\d+) surfaces=(\d+)$", log, re.M)
    if len(world) != 1 or world[0][0] != level:
        raise ToolExecutionError("No matching live Indy world at the first gameplay frame")
    result = {"level": level, "sectors": int(world[0][1]), "surfaces": int(world[0][2])}
    if surface is not None:
        probes = re.findall(r"^OpenJedaii probe frame=(\d+) surface=(\d+) material=(-?\d+) width=(\d+) "
                            r"height=(\d+) cels=(\d+) cel=(-?\d+) nameHex=([0-9a-f]{0,128})$", log, re.M)
        if (len(probes) != 1 or int(probes[0][0]) != (capture or 1) or int(probes[0][1]) != surface
                or surface >= result["surfaces"]):
            raise ToolExecutionError("Missing or inconsistent live surface probe")
        frame, _, slot, width, height, cels, cel, name = probes[0]
        result["surface"] = {"frame": int(frame), "index": surface, "material": int(slot),
                             "name": bytes.fromhex(name).decode("latin-1"), "width": int(width),
                             "height": int(height), "cels": int(cels), "cel": int(cel)}
    if capture is not None and log.splitlines().count(
            f"OpenJedaii capture frame={capture} file=frame-{capture}.bmp") != 1:
        raise ToolExecutionError("No confirmed capture at the requested gameplay frame")
    return result


def indy_run(args: dict[str, Any], config: ServerConfig, registry: ProcessRegistry):
    if set(args) - {*LIMITS, "keys", "resume", "level_sha256", "level", "surface", "capture_frame", "cog_index", "cog_links"}:
        raise ToolExecutionError("Unsupported Indy run field")
    options = {k: check_whole_int(k, args.get(k, default), low, high)
               for k, (low, high, default) in LIMITS.items()}
    frames = options["frames"]
    script, quick = _script(args.get("keys", []), frames)
    level = _level(args)
    capture = check_whole_int("capture_frame", args["capture_frame"], 1, frames) if "capture_frame" in args else None
    surface = check_whole_int("surface", args["surface"], 0, MAX_INDEX) if "surface" in args else None
    binary, data, sizes = _paths(config)
    integrated = _integrated(config)
    cog = check_whole_int("cog_index", args["cog_index"], 0, MAX_INDEX) if "cog_index" in args else None
    links = check_bool("cog_links", args.get("cog_links", False))
    if (links or cog is not None) and (not integrated or "resume" in args):
        raise ToolExecutionError("COG probes require a fresh level start in the integrated Indy module")
    if (quick or "resume" in args) and not integrated:
        raise ToolExecutionError("Quicksave and quickload require the integrated OpenJedaii Indy module")
    if not integrated and (level != OPENING or surface is not None or capture is not None):
        raise ToolExecutionError("Direct level selection, surface probes and captures require OpenJedaii Indy")
    module = _module(binary) if integrated else None
    digest = sha256_file(binary)
    module_digest = sha256_file(module) if module else None
    loaded = snapshot = None
    if "resume" in args:
        snapshot, loaded = _checkpoint(args["resume"], config, level, args.get("level_sha256"),
                                       digest, module_digest, sizes)
    with ExitStack() as inputs:
        session = _indy_session(config, args, isolate_saves=bool(quick) or loaded is not None)
        work, test_level = inputs.enter_context(session)
        user = ensure_private_dir(work / "user")
        atomic_write_json(user / "Jones.cfg", {"version": "1.0.0", "startMode": 0})
        command = [str(binary)]
        if integrated:
            command.extend(["-indy", "--headless", "--oj-view", str(capture or frames)])
            if test_level is not None:
                command.extend(["--file", str(work / "candidate" / level)])
            if snapshot is not None:
                path = inputs.enter_context(_private_input(work / "checkpoint", "QUICKSAVE.nds",
                                                            snapshot, "quicksave"))
                del snapshot
                command.extend(["--load", str(path)])
            elif test_level is None:
                command.extend(["--level", level])
            if surface is not None:
                command.extend(["--oj-probe", str(surface)])
            if links:
                command.append("--oj-cog-links")
            if cog is not None:
                command.extend(["--oj-cog", str(cog)])
            if capture is not None:
                command.extend(["--render", "gpu", "--oj-shot", str(capture)])
        command.extend(["--user-dir", str(user), "--data", str(data), "--frames", str(frames),
                        "--step", str(options["step_ms"]), "--state", "state.txt"])
        if script:
            (work / "input.txt").write_text("\n".join(script) + "\n", encoding="ascii")
            command.extend(["--input", "input.txt"])
        log = _launch(command, work, registry, options["timeout_seconds"], frames)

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
        **_cog_summary(log),
    }
    if (integrated or test_level is not None) and levels[-1].lower() != level:
        raise ToolExecutionError("The runner did not finish in the requested level")
    if quick or loaded is not None:
        saved = _quicksave(work, level, quick, args.get("level_sha256")) if quick else None
        _confirm_restores(log, levels, level, loaded, saved)
        if saved is not None:
            result["quickSave"] = saved
        if loaded is not None:
            result["loadedSave"] = {**loaded, "readObserved": True}
    if test_level is not None:
        if integrated:
            # The player itself inspects the header and geometry first. An
            # inotify event alone cannot establish a read by the game.
            if f"OpenJedaii file read level={level}" not in log.splitlines():
                raise ToolExecutionError("The game did not confirm a read of the selected CND")
            test_level["gameRead"] = True
        result["testLevel"] = test_level
    if integrated:
        world = _observation(log, level, surface, capture)
        instances = _cog_table(log) if links else None
        if cog is not None:
            result["openingCog"] = _opening_cog(log, cog, instances)
        view = _camera(log, capture or frames)
        final_sector = result["state"]["playerSector"]
        # The chase camera can remain across a portal. An unplaced camera
        # or an early player sample can also lack a sector (-1).
        if (final_sector >= world["sectors"]
                or any(not -1 <= view[k] < world["sectors"] for k in ("sector", "playerSector"))):
            raise ToolExecutionError("Indy sector outside the loaded world")
        if view["frame"] == frames and view["playerSector"] != final_sector:
            raise ToolExecutionError("Indy final player sector differs from the same-frame view")
        result.update(runtime="OpenJedaii Indy", backend="integrated-headless", moduleSha256=module_digest,
                      world=world, view=view)
        if instances is not None:
            result["cogLinks"] = _save_cog_links(work, result, instances)
    if capture is not None:
        info = convert_indy_bmp_to_png(work / f"frame-{capture}.bmp", work / f"frame-{capture}.png")
        png = info.pop("_raw_png")
        result["capture"] = {"frame": capture, **info}
    atomic_write_json(work / "result.json", result)
    if capture is not None:
        return result, [encode_base64_png(png)]
    return result


def _selection_schema() -> dict[str, Any]:
    return {
        "level": {"type": "string", "enum": list(LEVELS), "default": OPENING,
                  "description": "Campaign CND filename in engine order. Legacy Jones supports only 00_cyn.cnd."},
        "level_sha256": {
            "type": "string", "pattern": "^[0-9a-f]{64}$", "minLength": 64, "maxLength": 64,
            "description": "Opt into the operator's compiled test CND by exact hash. Match level to its header. "
                           "Omit for retail. Check engine_doctor.gameRoots.indy.testLevel.",
        },
        "surface": {"type": "integer", "minimum": 0, "maximum": MAX_INDEX,
                    "description": "World surface to inspect or probe at capture_frame (otherwise frame 1)."},
    }


def indy_inspect_spec(config: ServerConfig, registry: ProcessRegistry) -> ToolSpec:
    fields = _selection_schema()
    fields["list_levels"] = {"type": "boolean", "description": "Use true alone for the installed campaign."}
    fields["shared"] = {"type": "boolean", "description": "Read jones3dstatic.cnd, optionally with material."}
    fields["material"] = {"type": "integer", "minimum": 0, "maximum": MAX_INDEX,
                          "description": "Local material slot. Defaults to the selected surface's local material."}
    fields["route"] = {"type": "array", "minItems": 2, "maxItems": 2,
                       "items": {"type": "integer", "minimum": 0, "maximum": MAX_INDEX},
                       "description": "Start and end sectors for a structural movement check, ignoring COG state."}
    return ToolSpec(
        name="indy_inspect",
        description="Inspect Infernal Machine GOBs or a hash-pinned CND in the OpenJedaii player without starting "
                    "a game. List maps or read geometry, surface, material, mip and sector connectivity data.",
        input_schema={"type": "object", "additionalProperties": False, "properties": fields},
        handler=lambda args: indy_inspect(args, config, registry),
    )


def indy_spec(config: ServerConfig, registry: ProcessRegistry) -> ToolSpec:
    fields = {k: {"type": "integer", "minimum": lo, "maximum": hi, "default": default}
              for k, (lo, hi, default) in LIMITS.items()}
    fields.update(_selection_schema())
    fields["cog_links"] = {
        "type": "boolean", "default": False,
        "description": "Write every opening world slot and indexed reference to the private cog-links.json "
                       "and return counts and SHA-256. Integrated fresh starts only. Can accompany cog_index.",
    }
    fields["cog_index"] = {
        "type": "integer", "minimum": 0, "maximum": MAX_INDEX,
        "description": "Observe one zero-based world COG slot before its loading handler. Returns indexed "
                       "references, link registrations and the first 32 handler entries with a total count. "
                       "Requires --oj-cog support and a fresh start without resume.",
    }
    fields["resume"] = {
        "type": "object", "additionalProperties": False, "required": ["session", "sha256"],
        "description": "Copy quickSave.resume from a successful integrated run. Repeat level and any "
                       "level_sha256. The game opens a verified copy in a new profile. No file paths.",
        "properties": {
            "session": {"type": "string", "pattern": "^indy-[a-z0-9_]{8}$"},
            "sha256": {"type": "string", "pattern": "^[0-9a-f]{64}$"},
        },
    }
    fields["capture_frame"] = {
        "type": "integer", "minimum": 1, "maximum": LIMITS["frames"][1],
        "description": "Return one rendered gameplay frame as PNG. Must be <= frames. Requires the integrated "
                       "game module and a GPU backend. Intro sequences count. Allow time for rendering.",
    }
    fields["keys"] = {
        "type": "array", "maxItems": MAX_PRESSES,
        "description": "Ordered presses. Duration is in frames. Release before the last frame. "
                       "Insert activates Look. In OpenJedaii Indy, use F5 once after gaining control to save, "
                       "then optionally F8 once after releasing F5 to restore that run's quicksave.",
        "items": {
            "type": "object", "additionalProperties": False, "required": ["key", "frame", "duration"],
            "properties": {"key": {"type": "string", "enum": list(KEYS)},
                           "frame": {"type": "integer", "minimum": 0, "maximum": LIMITS["frames"][1] - 1},
                           "duration": {"type": "integer", "minimum": 1, "maximum": LIMITS["frames"][1] - 1}},
        },
    }
    return ToolSpec(
        name="indy_run",
        description="Start an isolated Infernal Machine run. Verify keys, return player state and trace hash. "
                    "Use quickSave.resume to continue an earlier run. Probe surfaces, opening COG links or a PNG frame.",
        input_schema={"type": "object", "additionalProperties": False, "properties": fields},
        handler=lambda args: indy_run(args, config, registry),
    )
