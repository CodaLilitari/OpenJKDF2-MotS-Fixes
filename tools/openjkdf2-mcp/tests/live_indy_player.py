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

from live_indy import add_cog_options, check_cog_options, compare_cogs


def require(condition, message):
    if not condition:
        raise ValueError(message)


def run_player(player, cwd, *args):
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", LC_ALL="C")
    for name in ("HOME", "APPDATA", "LOCALAPPDATA", "XDG_DATA_HOME", "XDG_CONFIG_HOME",
                 "XDG_CACHE_HOME", "XDG_RUNTIME_DIR", "TMPDIR", "TEMP", "TMP"):
        env[name] = str(cwd)
    return subprocess.run([str(player), "-indy", *map(str, args)], cwd=cwd, env=env,
                         stdin=subprocess.DEVNULL, capture_output=True, text=True,
                         encoding="utf-8", errors="replace", timeout=150,
                         creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))


def command(player, cwd, *args):
    run = run_player(player, cwd, *args)
    require(run.returncode == 0, f"Player exited with {run.returncode}: {run.stderr[-400:]}")
    return run.stdout, run.stderr


def opening(player, data, folder, *, save=None, edited=None, cog_index=None, step=False, links=False):
    """Use a new writable profile, including when restoring another profile's save."""
    folder.mkdir(exist_ok=True)
    profile = folder / "user"
    profile.mkdir()
    options = ["--level", "00_cyn.cnd"] if save is None else ["--load", save]
    if edited is not None:
        options = ["--file", edited]
    if links:
        options.append("--oj-cog-links")
    if cog_index is not None:
        options.extend(["--oj-cog", cog_index])
    if step:
        (folder / "step.txt").write_bytes(b"frame 900: key Up down\nframe 920: key Up up\n")
        options.extend(["--input", "step.txt"])
    out, err = command(player, folder, "--headless", "--data", data, "--user-dir", profile,
                       *options, "--frames", 935, "--step", 33, "--state", "trace.txt",
                       "--oj-view", 935, "--oj-probe", 626)
    log = out + "\n" + err
    require("OpenJedaii world frame=1 level=00_cyn.cnd " in log, "Wrong opening world")
    require("stopped: frame limit reached (frames=935)" in log, "Run ended early")
    require("00_cyn_opening.cog:" not in log.lower(), "Opening script warning")
    view = re.findall(r"^OpenJedaii view frame=935 camera=1 sector=(\d+) playerSector=(\d+) "
                      r"controlsDisabled=0 invisible=0 thingDisabled=0 ", log, re.M)
    require(len(view) == 1, "The opening did not return to an active player camera")
    sector, player_sector = map(int, view[0])
    require(step or sector == player_sector == 72, "Unexpected starting sector")
    state = (folder / "trace.txt").read_bytes()
    lines = state.splitlines()
    require(b"frame 935" in lines and f"playerSector {player_sector}".encode() in lines, "Invalid player trace")
    report = {"traceSha256": hashlib.sha256(state).hexdigest(), "camera": 1, "sector": sector,
              "dataWarnings": log.count("does not match a known release"),
              "cogWarnings": len(re.findall(r"Cog .+?\.cog:", log, re.I))}
    if cog_index is not None or links:
        # Reuse the MCP log checks without starting a server or using Linux inotify.
        tools = str(Path(__file__).resolve().parents[1])
        if tools not in sys.path:
            sys.path.insert(0, tools)
        from indy import _cog_table, _opening_cog
        if links:
            report["instances"] = _cog_table(log)
    if cog_index is not None:
        inputs = [line for line in log.splitlines() if line.startswith("input frame=")]
        expected = ["input frame=900 frame 900: key Up down", "input frame=920 frame 920: key Up up"] if step else []
        require(inputs == expected, "Unexpected input receipt")
        positions = [line.split()[1:] for line in lines if line.startswith(b"playerPos ")]
        require(len(positions) == 1 and len(positions[0]) == 3, "Missing player position")
        report.update(playerPos=list(map(float, positions[0])), playerSector=player_sector,
                      eventsConfirmed=len(inputs), openingCog=_opening_cog(log, cog_index, report.get("instances")))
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


def check(player, data, gameplay, root, edited=None, cog_index=None, expect_entered=None, links=False):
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
        report["control"] = opening(player, data, root / "new", cog_index=cog_index if edited is None else None,
                                    links=links and edited is None)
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
            trial = opening(player, data, root / "edited", edited=edited, cog_index=cog_index, links=links)
            bound, disk = trial["binding"], info["material"]
            require(bound["name"].lower() == disk["name"].lower() and
                    all(bound[k] == disk[k] for k in ("width", "height", "cels")), "Live binding mismatch")
            require(digest() == before, "The edit changed during the test")
            report["edited"] = dict(trial, fileSha256=before)
        if cog_index is not None:
            still = report["edited" if edited is not None else "control"]
            for name in ("forward", "repeat"):
                report[name] = opening(player, data, root / name, edited=edited, cog_index=cog_index, step=True)
            if edited is not None:
                require(digest() == before, "The edit changed during the movement check")
            moved, again = report["forward"], report["repeat"]
            require(still["playerPos"] != moved["playerPos"], "Player did not move")
            require(moved["traceSha256"] == again["traceSha256"], "Repeat trace changed")
            compare_cogs(report, still, moved, again, cog_index, expect_entered)
    return report


def quicksave(player, data, root, *, edited=None, expected=None):
    """Check direct load against F8 at rest and after camera-relative movement."""
    actions = ["frame 900: key Down down", "frame 903: key Down up",
               "frame 955: key 63 down", "frame 957: key 63 up"]  # STDKEY_F5
    reload_keys = ["frame 1015: key 66 down", "frame 1017: key 66 up"]  # STDKEY_F8
    path = root / "step" / "user" / "SaveGames" / "QUICKSAVE.nds"
    report = {}
    for name, direct, move in (("step", False, False), ("resume", True, False),
                               ("inGame", False, False), ("resumeMove", True, True),
                               ("inGameMove", False, True)):
        folder = root / name
        profile = folder / "user"
        profile.mkdir(parents=True)
        start = 0 if direct else 1015
        frames = 980 if name == "step" else start + (42 if move else 24)
        keys = [] if direct else actions + (reload_keys if name != "step" else [])
        if move:
            keys += [f"frame {start + 35}: key Down down", f"frame {start + 38}: key Down up"]
        options = ["--load", path] if direct else []
        if keys:
            (folder / "input.txt").write_text("\n".join(keys) + "\n", encoding="ascii")
            options.extend(["--input", "input.txt"])
        if not direct and edited is None:
            options.extend(["--level", "00_cyn.cnd"])
        if edited is not None:
            options.extend(["--file", edited, "--oj-probe", 626])
        out, err = command(player, folder, "--headless", "--data", data, "--user-dir", profile,
                           *options, "--frames", frames, "--step", 33, "--state", "trace.txt", "--oj-view", frames)
        log = out + "\n" + err
        require("OpenJedaii world frame=1 level=00_cyn.cnd " in log, "Wrong quicksave world")
        if edited is not None:
            require("OpenJedaii file read level=00_cyn.cnd" in log.splitlines(), "Missing editor file read")
            binding = expected["binding"]["slot"]
            require(f"OpenJedaii probe frame=1 surface=626 material={binding} " in log,
                    "Restored the wrong editor surface binding")
            with edited.open("rb") as fp:
                require(hashlib.file_digest(fp, "sha256").hexdigest() == expected["fileSha256"],
                        "Test CND changed during quicksave")
            report.update(fileSha256=expected["fileSha256"], surface626=binding)
        require(f"stopped: frame limit reached (frames={frames})" in log, "Quicksave run ended early")
        require(f"OpenJedaii view frame={frames} camera=1 " in log and
                "playerSector=72 controlsDisabled=0 invisible=0 thingDisabled=0" in log,
                "Player did not regain control on the starting ledge")
        state = (folder / "trace.txt").read_bytes()
        fields = dict(row.split(" ", 1) for row in state.decode().splitlines()
                      if row.startswith(("gameTime ", "playerPos ", "playerSector ", "playerHealth ")))
        require(len(fields) == 4 and fields["playerSector"] == "72", "Missing quicksave player state")
        views = [s.split(" pos=", 1)[-1] for s in log.splitlines()
                 if s.startswith(f"OpenJedaii view frame={frames} camera=1 ")]
        require(len(views) == 1 and " forward=" in views[0], "Missing camera direction")
        report[name] = {"gameTime": fields.pop("gameTime"), "player": fields, "view": views[0],
                        "traceSha256": hashlib.sha256(state).hexdigest()}
        save_path = path if direct else profile / "SaveGames" / "QUICKSAVE.nds"
        require(save_path.is_file() and not save_path.is_symlink() and save_path.stat().st_size > 1188,
                "No quicksave")
        with save_path.open("rb") as save:
            digest = hashlib.file_digest(save, "sha256").hexdigest()
        if keys:
            require([s for s in log.splitlines() if s.startswith("input frame=")] ==
                    [f"input frame={s.split()[1][:-1]} {s}" for s in keys], "Unconfirmed step, F5 or F8")
        if name == "step":
            with path.open("rb") as save:
                save.seek(-72, os.SEEK_END)
                data_id = expected["fileSha256"].encode("ascii") if edited else bytes(64)
                require(save.read() == struct.pack("<4sI64s", b"OJLV", 64, data_id),
                        "Quicksave did not identify the selected level")
            report.update(sha256=digest, bytes=path.stat().st_size)
        else:
            require(log.count("RESTORE: returning SUCCESS!") == 1, "Expected one successful restore")
            require(report["sha256"] == digest, "Quicksave changed or inputs produced a different save")
            if not move:
                require(report["step"]["player"] == fields, "Restored player differs from the saved player")
    for suffix in ("", "Move"):
        direct, ingame = report["resume" + suffix], report["inGame" + suffix]
        for field in ("gameTime", "player", "view"):
            require(direct[field] == ingame[field], f"Direct load and F8 differ in {field}{suffix}")
    require(report["resumeMove"]["player"]["playerPos"] != report["resume"]["player"]["playerPos"],
            "Down after restore had no effect")
    return report


def check_mismatches(player, data, root, edited):
    """The level name is identical for both saves. Detect a wrong CND before world setup."""
    quick = Path("step/user/SaveGames/QUICKSAVE.nds")
    for name, path, extra in (("original", root / quick, ["--file", edited]),
                              ("modified", root / "editor-save" / quick, [])):
        wd = root / ("mismatch-" + name)
        profile = wd / "user"
        profile.mkdir(parents=True)
        before = path.read_bytes()
        run = run_player(player, wd, "--headless", "--data", data, "--user-dir", profile,
                         "--load", path, *extra, "--frames", 3, "--step", 33, "--oj-view", 3)
        log = run.stdout + "\n" + run.stderr
        require(run.returncode != 0 and "saved CND differs" in log and
                "RESTORE: returning SUCCESS!" not in log and "OpenJedaii file read level=" not in log and
                "OpenJedaii world frame=" not in log, f"Failed to reject {name} save before world setup")
        require(before == path.read_bytes(), "Rejected save changed")


def export_links(root, player, report, destination):
    """Use the same private report format as indy_run. Never replace a user's existing report."""
    from indy import _save_cog_links
    from paths import sha256_file

    source = report.get("edited", report["control"])
    module = player.parent / "indy" / ("OpenJedaii-Indy-headless.exe" if os.name == "nt"
                                       else "OpenJedaii-Indy-headless")
    identity = {"level": "00_cyn.cnd", "binarySha256": sha256_file(player), "moduleSha256": sha256_file(module),
                "testLevel": {"sha256": source.get("fileSha256")}}
    summary = _save_cog_links(root, identity, source.pop("instances"))
    content = (root / summary["file"]).read_bytes()
    with os.fdopen(os.open(destination, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as stream:
        stream.write(content)
    report["cogLinks"] = dict(summary, file=destination.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--data", type=Path, help="Licensed game directory. Omit for the synthetic CLI check.")
    parser.add_argument("--gameplay", action="store_true", help="Also exercise the installed headless module")
    parser.add_argument("--test-file", type=Path, help="Also playtest this trusted Canyonlands CND")
    parser.add_argument("--quicksave", action="store_true",
                        help="Compare fresh loads with F8 in Canyonlands (also the edit with --test-file)")
    add_cog_options(parser)
    parser.add_argument("--cog-links", type=Path, metavar="NEW_FILE",
                        help="With --gameplay, save all opening Canyonlands links as a new JSON file")
    args = parser.parse_args()
    check_cog_options(parser, args)
    if (args.cog_index is not None or args.cog_links) and not args.gameplay:
        parser.error("COG probes require --gameplay")
    if args.cog_links and (args.cog_links.exists() or args.cog_links.is_symlink()):
        parser.error("--cog-links needs a new output path")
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
            report = check(player, data, args.gameplay, root, edited, args.cog_index, args.expect_entered,
                           links=args.cog_links is not None)
            if args.quicksave:
                report["quickSave"] = quicksave(player, data, root)
                if edited:
                    report["editedQuickSave"] = quicksave(player, data, root / "editor-save",
                                                         edited=edited, expected=report["edited"])
                    check_mismatches(player, data, root, edited)
                    report["rejectedMismatchedSaves"] = True
            if args.cog_links:
                export_links(root, player, report, args.cog_links)
    except (AssertionError, RuntimeError, OSError, ValueError, KeyError, subprocess.TimeoutExpired) as exc:
        print(json.dumps({"ok": False, "error": str(exc)}))
        return 1
    print(json.dumps({"ok": True, **report}, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
