#!/usr/bin/env python3
"""Check a built OpenJedaii player on Windows or Linux. No MCP client required."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


def require(condition, message):
    if not condition:
        raise ValueError(message)


def command(player, cwd, *args):
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", LC_ALL="C")
    for name in ("HOME", "APPDATA", "LOCALAPPDATA", "XDG_DATA_HOME", "XDG_CONFIG_HOME",
                 "XDG_CACHE_HOME", "XDG_RUNTIME_DIR", "TMPDIR", "TEMP", "TMP"):
        env[name] = str(cwd)
    run = subprocess.run([str(player), "-indy", *map(str, args)], cwd=cwd, env=env,
                         stdin=subprocess.DEVNULL, capture_output=True, text=True,
                         encoding="utf-8", errors="replace", timeout=150,
                         creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    require(run.returncode == 0, f"Player exited with {run.returncode}: {run.stderr[-400:]}")
    return run.stdout, run.stderr


def opening(player, data, folder, *, save=None, edited=None):
    """Use a new writable profile, including when restoring another profile's save."""
    folder.mkdir(exist_ok=True)
    profile = folder / "user"
    profile.mkdir()
    options = ["--level", "00_cyn.cnd"] if save is None else ["--load", save]
    if edited is not None:
        options = ["--file", edited]
    out, err = command(player, folder, "--headless", "--data", data, "--user-dir", profile,
                       *options, "--frames", 935, "--step", 33, "--state", "trace.txt",
                       "--oj-view", 935, "--oj-probe", 626)
    log = out + "\n" + err
    require("OpenJedaii world frame=1 level=00_cyn.cnd " in log, "Wrong opening world")
    require("stopped: frame limit reached (frames=935)" in log, "Run ended early")
    require("00_cyn_opening.cog:" not in log.lower(), "Opening script warning")
    expected = ("OpenJedaii view frame=935 camera=1 sector=72 playerSector=72 "
                "controlsDisabled=0 invisible=0 thingDisabled=0 ")
    require(expected in log, "The opening did not return to the player on the ledge")
    state = (folder / "trace.txt").read_bytes()
    require(b"frame 935" in state and b"playerSector 72" in state, "Invalid final player trace")
    report = {"traceSha256": hashlib.sha256(state).hexdigest(), "camera": 1, "sector": 72,
              "dataWarnings": log.count("does not match a known release"),
              "cogWarnings": len(re.findall(r"Cog .+?\.cog:", log, re.I))}
    if edited is not None:
        require("OpenJedaii file read level=00_cyn.cnd" in log.splitlines(), "Missing game read")
        match = re.search(r"OpenJedaii probe frame=1 surface=626 material=(-?\d+) width=(\d+) "
                          r"height=(\d+) cels=(\d+) cel=-?\d+ nameHex=([a-f0-9]+)", log)
        require(match, "Missing live ledge binding")
        report["binding"] = dict(zip(("slot", "width", "height", "cels"), map(int, match.groups()[:4])))
        report["binding"]["name"] = bytes.fromhex(match[5]).decode("latin-1")
        report["gameRead"] = True
    return report


def smoke(player, root):
    """Exercise the actual CLI and SDL I/O on a synthetic, untextured triangle."""
    level = bytearray(1568 + 16)  # Header, empty sound and material tables.
    level[1220:1230] = b"00_cyn.cnd"
    struct.pack_into("<If", level, 1288, 3, 2.0)
    for offset, count in ((1384, 3), (1424, 1), (1432, 1)):
        struct.pack_into("<I", level, offset, count)
    level.extend(struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0))
    level.extend(struct.pack("<i16xi16x3fII", -1, -1, 0, 0, 1, 3, 3))  # Face, corner count.
    for i in range(3):
        level.extend(struct.pack("<Ii4f", i, -1, 1, 1, 1, 1))
    level.extend(struct.pack("<216xIII16x", 0, 1, 3))  # Sector.
    level.extend(struct.pack("<4I", 3, 0, 1, 2))
    struct.pack_into("<I", level, 0, len(level))
    directory = struct.pack("<III128s", 1, 12, len(level), b"ndy\\00_cyn.cnd")
    header = struct.pack("<4sII", b"GOB ", 20, 12 + len(level))
    data = root / "Resource"
    data.mkdir()
    (data / "jones3d.gob").write_bytes(header + level + directory)
    listing = json.loads(command(player, root, "--data", root, "--list")[0])
    require(listing["count"] == 1 and listing["levels"][0]["level"] == "00_cyn.cnd",
            "Could not enumerate the fixture")
    world = json.loads(command(player, root, "--data", root, "--inspect", "--surface", 0,
                               "--route", 0, 0)[0])
    require(world["vertices"] == 3 and world["surface"]["material"] == -1
            and world["surface"]["normal"] == [0, 0, 1] and world["route"]["sectors"] == [0],
            "Incorrect triangle readback")
    return {"fixture": "triangle", "geometryEnd": world["geometryEnd"]}


def check(player, data, gameplay, root, edited=None):
    report = {}
    usage, _ = command(player, root, "--help")
    require("OpenJedaii -indy" in usage, "This player predates the Indy profile")
    if data is None:
        return smoke(player, root)
    listing = json.loads(command(player, root, "--data", data, "--list")[0])
    maps = listing["levels"]
    require(len(maps) == listing["count"] == 17, "Expected a complete campaign")
    require([m["number"] for m in maps] == list(range(1, 18)), "Unexpected campaign order")
    require(maps[7]["level"] == "16_jep.cnd", "16_jep.cnd belongs before 08_teo.cnd")
    report["worlds"] = []
    for row in maps:
        level = row["level"]
        options = ["--surface", 626, "--route", 72, 70] if level == "00_cyn.cnd" else []
        world = json.loads(command(player, root, "--data", data, "--inspect", "--level", level, *options)[0])
        require(world["level"] == level and world["version"] == 3, "CND name or version mismatch")
        require(world["sectors"] > 0 and world["surfaces"] > 0, "Empty campaign world")
        if options:
            require(world["route"]["sectors"] == [72, 71, 70], "Unexpected Canyonlands route")
            require(world["surface"]["sector"] == 72 and world["material"]["slot"] == 58,
                    "Expected the installed Canyonlands ledge")
        report["worlds"].append({key: world[key] for key in ("level", "sectors", "surfaces", "materials")})
    shared = json.loads(command(player, root, "--data", data, "--inspect", "--shared")[0])
    require(shared["level"] == "jones3dstatic.cnd" and shared["materials"], "Missing static materials")
    report["sharedMaterials"] = shared["materials"]
    if gameplay:
        report["control"] = opening(player, data, root / "new")
        save = root / "new" / "user" / "SaveGames" / "start_01_CANYON.nds"
        require(save.is_file() and not save.is_symlink(), "Missing level-start autosave")
        original = save.read_bytes()
        report["absolute"] = opening(player, data, root / "absolute path", save=save)
        # Resolve the same save by basename on the second restore.
        folder = save.parent
        report["basename"] = opening(player, data, folder, save=save.name)
        require(original == save.read_bytes(), "Loading a save modified it")
        require(report["absolute"]["traceSha256"] == report["basename"]["traceSha256"],
                "Different gameplay traces for absolute path and basename")
        if edited is not None:
            def digest():
                with edited.open("rb") as fp:
                    return hashlib.file_digest(fp, "sha256").hexdigest()
            before = digest()
            info = json.loads(command(player, root, "--data", data, "--inspect", "--file", edited,
                                      "--surface", 626)[0])
            require(info["level"] == "00_cyn.cnd" and info.get("material"), "Expected textured Canyonlands")
            trial = opening(player, data, root / "edited", edited=edited)
            bound, disk = trial["binding"], info["material"]
            require(bound["name"].lower() == disk["name"].lower() and
                    all(bound[k] == disk[k] for k in ("width", "height", "cels")), "Live binding mismatch")
            require(digest() == before, "The edit changed during the test")
            report["edited"] = dict(trial, fileSha256=before)
    return report


def quicksave(player, data, root):
    """Compare the first 24 frames of a direct load and an in-game F8."""
    actions = ["frame 900: key Down down", "frame 903: key Down up",
               "frame 955: key 63 down", "frame 957: key 63 up"]  # STDKEY_F5
    reload_keys = ["frame 1015: key 66 down", "frame 1017: key 66 up"]  # STDKEY_F8
    path = root / "step" / "user" / "SaveGames" / "QUICKSAVE.nds"
    report = {}
    for name, frames in (("step", 980), ("resume", 24), ("inGame", 1015 + 24)):
        folder = root / name
        profile = folder / "user"
        profile.mkdir(parents=True)
        if name == "resume":
            options = ["--load", path]
        else:
            keys = actions + (reload_keys if name == "inGame" else [])
            (folder / "input.txt").write_text("\n".join(keys) + "\n", encoding="ascii")
            options = ["--level", "00_cyn.cnd", "--input", "input.txt"]
        out, err = command(player, folder, "--headless", "--data", data, "--user-dir", profile,
                           *options, "--frames", frames, "--step", 33, "--state", "trace.txt", "--oj-view", frames)
        log = out + "\n" + err
        require("OpenJedaii world frame=1 level=00_cyn.cnd " in log, "Wrong quicksave world")
        require(f"stopped: frame limit reached (frames={frames})" in log, "Quicksave run ended early")
        require(f"OpenJedaii view frame={frames} camera=1 " in log and
                "playerSector=72 controlsDisabled=0 invisible=0 thingDisabled=0" in log,
                "Player did not regain control on the starting ledge")
        state = (folder / "trace.txt").read_bytes()
        fields = dict(row.split(" ", 1) for row in state.decode().splitlines()
                      if row.startswith(("gameTime ", "playerPos ", "playerSector ", "playerHealth ")))
        require(len(fields) == 4 and fields["playerSector"] == "72", "Missing quicksave player state")
        report[name] = {"gameTime": fields.pop("gameTime"), "player": fields,
                        "traceSha256": hashlib.sha256(state).hexdigest()}
        save_path = profile / "SaveGames" / "QUICKSAVE.nds" if name == "inGame" else path
        require(save_path.is_file() and not save_path.is_symlink() and save_path.stat().st_size > 1188,
                "No quicksave")
        with save_path.open("rb") as save:
            digest = hashlib.file_digest(save, "sha256").hexdigest()
        if name != "resume":
            require([s for s in log.splitlines() if s.startswith("input frame=")] ==
                    [f"input frame={s.split()[1][:-1]} {s}" for s in keys], "Unconfirmed step, F5 or F8")
        if name == "step":
            report.update(sha256=digest, bytes=path.stat().st_size)
        else:
            require(log.count("RESTORE: returning SUCCESS!") == 1, "Expected one successful restore")
            require(report["sha256"] == digest, "Quicksave changed or inputs produced a different save")
            require(report["step"]["player"] == fields, "Restored player differs from the saved player")
    require(report["resume"]["gameTime"] == report["inGame"]["gameTime"],
            "A direct load and F8 reached different game clocks")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--data", type=Path, help="Licensed game directory. Omit for the synthetic CLI check.")
    parser.add_argument("--gameplay", action="store_true", help="Also exercise the installed headless module")
    parser.add_argument("--test-file", type=Path, help="Also playtest this trusted Canyonlands CND")
    parser.add_argument("--quicksave", action="store_true",
                        help="Compare a fresh load of a Canyonlands quicksave with F8")
    args = parser.parse_args()
    try:
        if args.gameplay and not args.data:
            parser.error("--gameplay requires --data")
        if args.quicksave and not args.data:
            parser.error("--quicksave requires --data")
        if args.test_file and not args.gameplay:
            parser.error("--test-file requires --gameplay")
        edited = args.test_file.resolve(strict=True) if args.test_file else None
        player = args.player.resolve(strict=True)
        data = args.data.resolve(strict=True) if args.data else None
        with tempfile.TemporaryDirectory(prefix="OpenJedaii Indy ") as temp:
            root = Path(temp).resolve()
            report = check(player, data, args.gameplay, root, edited)
            if args.quicksave:
                report["quickSave"] = quicksave(player, data, root)
    except (OSError, ValueError, KeyError, subprocess.TimeoutExpired) as exc:
        print(json.dumps({"ok": False, "error": str(exc)}))
        return 1
    print(json.dumps({"ok": True, **report}, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
