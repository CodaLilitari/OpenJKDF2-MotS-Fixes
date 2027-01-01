"""Path hygiene, validation, and isolated staging helpers for openjkdf2-mcp."""
from __future__ import annotations

from datetime import datetime, timezone
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import stat
import struct
from typing import Any, Sequence
import uuid

MAX_JSON_BYTES = 2 * 1024 * 1024
CAPTURE_MARKER = ".openjkdf2-capture-session"
AGENT_MARKER = ".openjkdf2-agent-session"

VALID_GAMES = ("jk", "mots")
VALID_BACKENDS = ("sdl-offscreen", "xvfb", "native")
ENGINE_NAME_RE = re.compile(r"[A-Za-z0-9_.-]{1,100}\Z")
CHARACTER_NAME_RE = re.compile(r"[A-Za-z0-9_-]{1,31}\Z")
COG_PREFIX_RE = re.compile(r"(?:\*|[A-Za-z0-9_.-]{1,32})\Z")
SHOT_NAME_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,63}\Z")

JK_MARKERS = {0x69973284, 0x699232C4, 0x69923384, 0x69923284}
MOTS_MARKERS = {0x3B426929}


class PathValidationError(ValueError):
    """Raised when a supplied local path or identifier fails safety validation."""


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat()


def sha256_file(path: Path) -> str:
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def check_finite_number(name: str, value: Any, low: float, high: float) -> float:
    if type(value) not in (int, float) or not math.isfinite(value) or not low <= value <= high:
        raise PathValidationError(f"{name} must be a finite number in [{low:g}, {high:g}]")
    return float(value)


def check_whole_int(name: str, value: Any, low: int, high: int) -> int:
    if type(value) is not int or not low <= value <= high:
        raise PathValidationError(f"{name} must be an integer in [{low}, {high}]")
    return value


def check_bool(name: str, value: Any) -> bool:
    if type(value) is not bool:
        raise PathValidationError(f"{name} must be a boolean")
    return value


def validate_game(game: Any, *, live: bool = False) -> str:
    # Only the live session and scenario runners have a dwMain lifecycle.
    if live and game == "droidworks":
        return game
    if not isinstance(game, str) or game not in VALID_GAMES:
        raise PathValidationError(f"game must be one of: {', '.join(VALID_GAMES)}")
    return game


def validate_backend(backend: Any) -> str:
    if not isinstance(backend, str) or backend not in VALID_BACKENDS:
        raise PathValidationError(f"backend must be one of: {', '.join(VALID_BACKENDS)}")
    return backend


def validate_engine_name(value: Any, label: str) -> str:
    if (
        not isinstance(value, str)
        or not ENGINE_NAME_RE.fullmatch(value)
        or ".." in value
        or value in {".", ".."}
    ):
        raise PathValidationError(f"{label} must be a simple ASCII engine name (1..100 chars, no traversal)")
    return value


def validate_character_name(value: Any) -> str:
    if not isinstance(value, str) or not CHARACTER_NAME_RE.fullmatch(value):
        raise PathValidationError("character must match [A-Za-z0-9_-]{1,31}")
    return value


def validate_shot_name(value: Any) -> str:
    if not isinstance(value, str) or not SHOT_NAME_RE.fullmatch(value) or ".." in value:
        raise PathValidationError("shot name must match [A-Za-z0-9][A-Za-z0-9_.-]{0,63} with no '..'")
    return value


def validate_cog_prefixes(prefixes: Any) -> str:
    """Validate 1..16 COG filename prefix tokens (list or comma-separated str) and return comma-separated env value."""
    if isinstance(prefixes, str):
        if not prefixes:
            raise PathValidationError("cog_prefixes string must be non-empty")
        tokens: Any = prefixes.split(",")
    else:
        tokens = prefixes
    if not isinstance(tokens, list) or not 1 <= len(tokens) <= 16:
        raise PathValidationError("cog_prefixes must be a list of 1 to 16 non-empty ASCII tokens")
    cleaned: list[str] = []
    for item in tokens:
        if not isinstance(item, str) or not COG_PREFIX_RE.fullmatch(item):
            raise PathValidationError(
                f"Invalid cog prefix {item!r}: expected '*' or 1..32 chars of [A-Za-z0-9_.-]"
            )
        cleaned.append(item)
    return ",".join(cleaned)


def validate_absolute_path(
    value: Any,
    *,
    label: str = "path",
    must_exist: bool = True,
    expect_dir: bool = False,
    expect_file: bool = False,
    reject_symlinks: bool = True,
    reject_ancestor_symlinks: bool = False,
) -> Path:
    """Strictly validate an absolute local POSIX path without traversal or forbidden links."""
    if not isinstance(value, str) or not value or "\x00" in value:
        raise PathValidationError(f"{label} must be a non-empty local path string")
    if any(ord(ch) < 32 for ch in value):
        raise PathValidationError(f"{label} must not contain control characters")
    if value.startswith("//") or "\\" in value:
        raise PathValidationError(f"{label} must be a standard POSIX local path")
    raw = Path(value)
    if not raw.is_absolute() or ".." in raw.parts:
        raise PathValidationError(f"{label} must be an absolute path with no '..' components")
    canonical = Path(os.path.abspath(raw))

    if reject_ancestor_symlinks:
        for part in (canonical, *canonical.parents):
            if os.path.lexists(part):
                info = part.lstat()
                if stat.S_ISLNK(info.st_mode):
                    raise PathValidationError(f"{label} must not traverse symlinked directories: {part}")
    elif reject_symlinks and os.path.lexists(canonical):
        info = canonical.lstat()
        if stat.S_ISLNK(info.st_mode):
            raise PathValidationError(f"{label} must not be a symlink: {canonical}")

    if must_exist:
        if not os.path.lexists(canonical):
            raise PathValidationError(f"{label} does not exist: {canonical}")
        if expect_dir and not canonical.is_dir():
            raise PathValidationError(f"{label} must be an existing directory: {canonical}")
        if expect_file and not canonical.is_file():
            raise PathValidationError(f"{label} must be an existing regular file: {canonical}")
    return canonical


def ensure_private_dir(path: Path, *, label: str = "directory") -> Path:
    """Ensure a private 0700 directory owned by this user exists, rejecting symlinks."""
    validated = validate_absolute_path(
        str(path),
        label=label,
        must_exist=False,
        reject_symlinks=True,
        reject_ancestor_symlinks=True,
    )
    if not os.path.lexists(validated):
        validated.mkdir(parents=True, mode=0o700, exist_ok=True)
        os.chmod(validated, 0o700)
    info = validated.lstat()
    if not stat.S_ISDIR(info.st_mode):
        raise PathValidationError(f"{label} is not a directory: {validated}")
    if info.st_uid != os.getuid() or (info.st_mode & 0o077):
        raise PathValidationError(f"{label} must be owned by current user with mode 0700: {validated}")
    return validated


def read_regular_bytes(path: Path, limit: int = MAX_JSON_BYTES) -> bytes | None:
    """Safely read a regular file without following symlinks or blocking on FIFOs."""
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except FileNotFoundError:
        return None
    except OSError as exc:
        raise PathValidationError(f"Cannot safely read {path.name}: {exc.strerror}") from exc
    with os.fdopen(fd, "rb") as stream:
        info = os.fstat(stream.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_size > limit:
            raise PathValidationError(f"Invalid or oversized file: {path.name}")
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise PathValidationError(f"File exceeds size limit: {path.name}")
    return data


def read_regular_json(path: Path, limit: int = MAX_JSON_BYTES) -> dict[str, Any] | None:
    data = read_regular_bytes(path, limit=limit)
    if data is None:
        return None
    try:
        parsed = json.loads(data.decode("utf-8"))
    except (UnicodeDecodeError, ValueError) as exc:
        raise PathValidationError(f"Invalid JSON in {path.name}: {exc}") from exc
    if not isinstance(parsed, dict):
        raise PathValidationError(f"Expected JSON object in {path.name}")
    return parsed


def atomic_write_json(path: Path, payload: Any) -> None:
    target = Path(path)
    tmp = target.with_name(f".{target.name}.{uuid.uuid4().hex}.tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            json.dump(payload, stream, indent=2, ensure_ascii=False, allow_nan=False)
            stream.write("\n")
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(tmp, target)
    finally:
        tmp.unlink(missing_ok=True)


def find_child_ci(directory: Path, name: str) -> Path | None:
    found = [entry for entry in directory.iterdir() if entry.name.lower() == name.lower()]
    if len(found) > 1:
        raise PathValidationError(f"Ambiguous case variants for {name} in {directory}")
    return found[0] if found else None


def _collect_asset_tree(
    source: Path,
    prefix: str,
    *,
    skip_top_dirs: frozenset[str] = frozenset(),
) -> list[tuple[Path, Path]]:
    if not source.is_dir() or source.is_symlink():
        raise PathValidationError(f"Asset directory must be a real directory: {source}")
    resolved = source.resolve()
    collected: list[tuple[Path, Path]] = []
    for root_str, dirnames, filenames in os.walk(resolved, followlinks=False):
        root_path = Path(root_str)
        dirnames.sort()
        filenames.sort()
        kept_dirs: list[str] = []
        for dname in dirnames:
            dpath = root_path / dname
            if root_path == resolved and dname.lower() in skip_top_dirs:
                continue
            if dpath.is_symlink():
                raise PathValidationError(f"Symlinked asset is not accepted: {dpath}")
            kept_dirs.append(dname)
        dirnames[:] = kept_dirs
        for fname in filenames:
            fpath = root_path / fname
            if fpath.is_symlink():
                raise PathValidationError(f"Symlinked asset is not accepted: {fpath}")
            if not fpath.is_file() or not fpath.resolve().is_relative_to(resolved):
                raise PathValidationError(f"Asset is not a regular contained file: {fpath}")
            collected.append((fpath, Path(prefix) / fpath.relative_to(resolved)))
    return collected


def inspect_game_root(root_path: str | Path, game: str) -> dict[str, Any]:
    """Inspect a JK or MotS game data directory without modifying it."""
    game = validate_game(game)
    report: dict[str, Any] = {
        "game": game,
        "path": str(root_path),
        "valid": False,
        "missing": [],
        "foundContainers": [],
        "hasInstallMarker": False,
        "installMarkerValid": None,
    }
    try:
        root = validate_absolute_path(str(root_path), label=f"{game}_root", must_exist=True, expect_dir=True, reject_ancestor_symlinks=True)
    except PathValidationError as exc:
        report["error"] = str(exc)
        return report

    report["path"] = str(root)
    files_lower: dict[str, Path] = {}
    for folder in ("resource", "episode"):
        child = find_child_ci(root, folder)
        if child is None or not child.is_dir() or child.is_symlink():
            report["missing"].append(f"{folder}/")
            continue
        for entry in sorted(child.rglob("*")):
            if entry.is_file() and not entry.is_symlink():
                rel = (Path(folder) / entry.relative_to(child)).as_posix().lower()
                files_lower[rel] = entry

    if game == "jk":
        required = ("resource/res2.gob", "episode/jk1.gob")
        sound_any = ("resource/res1hi.gob", "resource/res1low.gob")
        valid_magic = JK_MARKERS
    else:
        required = ("resource/jkmres.goo", "episode/jkm.goo")
        sound_any = ("resource/jkmsndhi.goo", "resource/jkmsndlo.goo")
        valid_magic = MOTS_MARKERS

    for req in required:
        if req in files_lower:
            report["foundContainers"].append(req)
        else:
            report["missing"].append(req)

    found_sound = [item for item in sound_any if item in files_lower]
    report["foundContainers"].extend(found_sound)
    if not found_sound:
        report["missing"].append(" or ".join(sound_any))

    marker = files_lower.get("resource/jk_.cd")
    if marker is not None:
        report["hasInstallMarker"] = True
        try:
            raw = marker.read_bytes()
            report["installMarkerValid"] = len(raw) == 4 and struct.unpack("<I", raw)[0] in valid_magic
        except OSError:
            report["installMarkerValid"] = False

    report["valid"] = not report["missing"] and (report["installMarkerValid"] is not False)
    return report


def stage_isolated_game_dir(
    data_root: Path,
    session_dir: Path,
    *,
    game: str,
    marker_name: str | None = None,
    marker_content: str = "",
    startup: Path | None = None,
    episode_files: Sequence[Path] = (),
    include_media: bool = False,
) -> dict[str, Any]:
    """Copy clean resource/episode assets into a fresh 0700 isolated session directory.

    Never imports player/ or controls/ profiles and never mutates data_root.
    """
    game = validate_game(game)
    src_root = validate_absolute_path(
        str(data_root), label="data_root", must_exist=True, expect_dir=True, reject_symlinks=True
    )
    dst_session = validate_absolute_path(
        str(session_dir),
        label="session_dir",
        must_exist=False,
        reject_symlinks=True,
        reject_ancestor_symlinks=True,
    )
    if os.path.lexists(dst_session):
        raise PathValidationError(f"Staging directory already exists: {dst_session}")
    if dst_session.resolve().is_relative_to(src_root.resolve()):
        raise PathValidationError("Staging directory must be outside source game installation")
    if not dst_session.parent.is_dir():
        raise PathValidationError(f"Staging parent directory does not exist: {dst_session.parent}")

    folders = ("resource", "episode", "music", "video") if include_media else ("resource", "episode")
    files: list[tuple[Path, Path]] = []
    for folder in folders:
        child = find_child_ci(src_root, folder)
        if child is not None:
            skip = frozenset({"video", "music"}) if (not include_media and folder == "resource") else frozenset()
            files.extend(_collect_asset_tree(child, folder, skip_top_dirs=skip))

    names = {dst.as_posix().lower() for _, dst in files}
    if game == "jk":
        required = {"resource/res2.gob", "episode/jk1.gob"}
        sound = {"resource/res1hi.gob", "resource/res1low.gob"}
        valid_magic = JK_MARKERS
        default_magic = 0x699232C4
    else:
        required = {"resource/jkmres.goo", "episode/jkm.goo"}
        sound = {"resource/jkmsndhi.goo", "resource/jkmsndlo.goo"}
        valid_magic = MOTS_MARKERS
        default_magic = 0x3B426929

    if not required.issubset(names) or not names.intersection(sound):
        raise PathValidationError(f"Source {src_root} is missing required {game} resource/episode containers")

    marker_sources = [src for src, dst in files if dst.as_posix().lower() == "resource/jk_.cd"]
    marker_bytes = struct.pack("<I", default_magic)
    if marker_sources:
        raw_marker = marker_sources[0].read_bytes()
        if len(raw_marker) != 4 or struct.unpack("<I", raw_marker)[0] not in valid_magic:
            raise PathValidationError("resource/jk_.cd install marker is invalid for selected game")
        marker_bytes = raw_marker
    files = [(src, dst) for src, dst in files if dst.as_posix().lower() != "resource/jk_.cd"]

    if startup is not None:
        startup_path = validate_absolute_path(
            str(startup), label="startup", must_exist=True, expect_dir=True, reject_symlinks=True
        )
        files.extend(_collect_asset_tree(startup_path, "startup"))

    for ep in episode_files:
        ep_path = validate_absolute_path(
            str(ep), label="episode_file", must_exist=True, expect_file=True, reject_symlinks=True
        )
        if ep_path.suffix.lower() not in {".gob", ".goo"}:
            raise PathValidationError(f"Episode file must be .gob or .goo: {ep_path.name}")
        files.append((ep_path, Path("episode") / ep_path.name))

    destinations = [dst.as_posix().lower() for _, dst in files]
    if len(destinations) != len(set(destinations)):
        raise PathValidationError("Staged asset destinations collide (case-insensitive)")

    total_bytes = sum(src.stat().st_size for src, _ in files)
    if shutil.disk_usage(dst_session.parent).free < total_bytes + 64 * 1024 * 1024:
        raise PathValidationError("Insufficient free disk space to stage isolated session")

    dst_session.mkdir(mode=0o700)
    try:
        os.chmod(dst_session, 0o700)
        manifest_files: list[dict[str, Any]] = []
        for src, rel in files:
            target = dst_session / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, target)
            manifest_files.append({
                "path": rel.as_posix(),
                "size": target.stat().st_size,
            })
        cd_marker = dst_session / "resource" / "jk_.cd"
        cd_marker.parent.mkdir(parents=True, exist_ok=True)
        cd_marker.write_bytes(marker_bytes)

        for xdg_sub in ("data", "config", "cache", "state", "runtime"):
            (dst_session / "xdg" / xdg_sub).mkdir(parents=True, mode=0o700, exist_ok=True)

        if marker_name:
            marker_path = dst_session / marker_name
            marker_path.write_text(marker_content, encoding="ascii")
            marker_path.chmod(0o600)

        manifest = {
            "schemaVersion": 1,
            "createdAt": utc_now(),
            "game": game,
            "dataSource": str(src_root),
            "assetBytes": total_bytes,
            "fileCount": len(manifest_files),
            "generatedInstallMarker": not bool(marker_sources),
            "installMarkerSha256": hashlib.sha256(marker_bytes).hexdigest(),
        }
        atomic_write_json(dst_session / "staging.json", manifest)
        return manifest
    except BaseException:
        shutil.rmtree(dst_session, ignore_errors=True)
        raise


def build_isolated_env(
    session_dir: Path,
    binary_path: Path,
    *,
    software: bool = True,
    audio: bool = False,
    extra: dict[str, str] | None = None,
    unset: Sequence[str] = (),
) -> dict[str, str]:
    """Build a child process environment confined to session_dir."""
    env = os.environ.copy()
    for key in ("DW_AUTO_MISSION", "DW_AUTO_WORKSHOP", "OPENDROIDWORKS_ROOT",
                "OPENJKDF2_DW_INSTALL_PATH", "OPENJKDF2_DW_SOURCE_PATH",
                "OPENJKDF2_CAPTURE_REQUEST", "OPENJKDF2_CAPTURE_BACKEND", "OPENJKDF2_AGENT_DIR",
                "OPENJKDF2_AGENT_BACKEND", "OPENJKDF2_AGENT_COG_PREFIXES", "OPENJKDF2_AGENT_WIDTH",
                "OPENJKDF2_AGENT_HEIGHT", "OPENJKDF2_AGENT_NETWORK", "OPENJKDF2_PUPPET_TRACE"):
        env.pop(key, None)
    for key in unset:
        env.pop(key, None)

    env["HOME"] = str(session_dir)
    for var, sub in (
        ("XDG_DATA_HOME", "xdg/data"),
        ("XDG_CONFIG_HOME", "xdg/config"),
        ("XDG_CACHE_HOME", "xdg/cache"),
        ("XDG_STATE_HOME", "xdg/state"),
        ("XDG_RUNTIME_DIR", "xdg/runtime"),
    ):
        target = session_dir / sub
        target.mkdir(parents=True, mode=0o700, exist_ok=True)
        env[var] = str(target)

    if software:
        env["LIBGL_ALWAYS_SOFTWARE"] = "1"
        env["GALLIUM_DRIVER"] = "llvmpipe"
        env["LP_NUM_THREADS"] = "1"
        env["MESA_SHADER_CACHE_DISABLE"] = "true"
    if not audio:
        env["SDL_AUDIO_DRIVER"] = "dummy"
        env["SDL_AUDIODRIVER"] = "dummy"
        env["ALSOFT_DRIVERS"] = "null"

    existing_ld = env.get("LD_LIBRARY_PATH", "")
    env["LD_LIBRARY_PATH"] = str(binary_path.parent) + (os.pathsep + existing_ld if existing_ld else "")
    if extra:
        env.update(extra)
    return env
