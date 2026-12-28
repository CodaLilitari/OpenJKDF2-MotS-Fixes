#!/usr/bin/env python3
"""Exercise an operator's licensed Infernal Machine installation through real MCP stdio."""
import argparse
import asyncio
import base64
import hashlib
import json
from pathlib import Path
import sys

from live_network import check, run


def add_cog_options(parser):
    parser.add_argument("--cog-index", type=int, metavar="SLOT",
                        help="Compare one opening COG slot across both Canyonlands movement runs")
    parser.add_argument("--expect-entered", type=int, metavar="SURFACE",
                        help="With --cog-index, require one player entry on this surface only after Up")


def check_cog_options(parser, args):
    if args.expect_entered is not None and args.cog_index is None:
        parser.error("--expect-entered requires --cog-index")
    for value in (args.cog_index, args.expect_entered):
        if value is not None and not 0 <= value <= 2**31 - 1:
            parser.error("COG slot and surface must be non-negative 32-bit signed indices")


def verify_entered(control, forward, surface):
    """One Canyonlands player entry on a registered surface, only with movement."""
    check(control["references"] == forward["references"], "Opening COG references changed")
    links = {ref["linkId"] for ref in control["references"]
             if ref["kind"] == "surface" and ref["value"] == surface and ref["eventCandidate"]}
    check(links, f"No enabled link for surface {surface}")

    def entries(sample):
        trace = sample["messages"]
        check(not trace["truncated"], "Need the complete handler trace to compare surface entries")
        # Indy message 6 is entered. Sender type 6 is a surface.
        # The player in this opening is thing 0 (source type 3).
        return [item for item in trace["items"]
                if item["messageId"] == 6 and item["senderType"] == 6 and item["senderIndex"] == surface
                and item["sourceType"] == 3 and item["sourceIndex"] == 0 and item["linkId"] in links]

    check(not entries(control), "Player entered the surface without input")
    hits = entries(forward)
    check(len(hits) == 1, f"Expected one player entry on surface {surface}, saw {len(hits)}")
    return hits[0]


def compare_cogs(report, control, forward, repeat, cog_index, expect_entered):
    first, moved, again = (r["openingCog"] for r in (control, forward, repeat))
    check(first["slot"] == moved["slot"] == cog_index and first["script"] == moved["script"],
          "Opening COG selection changed")
    check(first["references"] == moved["references"], "Opening COG references changed")
    check(moved == again, "Repeat COG trace changed")
    if expect_entered is not None:
        report["entered"] = verify_entered(first, moved, expect_entered)


def verify_save(result, restored):
    info = result["quickSave"]
    path = Path(result["sessionDir"]) / "user" / "SaveGames" / "QUICKSAVE.nds"
    with path.open("rb") as save:
        check(hashlib.file_digest(save, "sha256").hexdigest() == info["sha256"]
              and path.stat().st_size == info["bytes"], "Quicksave differs from its receipt")
    check(info["level"] == result["level"].lower() and info["restored"] == restored,
          "Unexpected quicksave mission or restore status")
    if "levelSource" in info:
        expected = ({"kind": "file", "sha256": result["testLevel"]["sha256"]}
                    if "testLevel" in result else {"kind": "stock"})
        check(info["levelSource"] == expected, "Quicksave identifies the wrong CND")


def resume_keys(frames, resume_frames):
    """Allow a longer observation without silently moving the F5 and F8 inputs."""
    if frames > 18000:
        raise ValueError("The full campaign run cannot exceed 18000 frames per world")
    if not 3 <= resume_frames <= frames - 60:
        raise ValueError("Allow 60 frames between F5 and F8 and at least 3 frames after F8")
    return [{"frame": frames - resume_frames - 60, "key": "F5", "duration": 2},
            {"frame": frames - resume_frames, "key": "F8", "duration": 2}]


def player_differences(first, other):
    fields = ("gameTime", "playerPos", "playerHealth", "playerSector")
    flags = ("controlsDisabled", "invisible", "thingDisabled")
    return ([k for k in fields if first["state"][k] != other["state"][k]]
            + [k for k in flags if first["view"][k] != other["view"][k]])


def camera_differences(first, other):
    # A matching player position can hide a reversed orbit. Compare the
    # measured eye and look direction at the precision reported by the engine.
    return [key for key in ("camera", "sector", "position", "forward")
            if first["view"][key] != other["view"][key]]


async def restart(mcp, original, frames, *, surface, override=None, keys=()):
    """Load the same immutable F5 file into a new process at the F8 sample time."""
    name = original["level"].lower()
    info = original["quickSave"]
    check("resume" in info, "Use an OpenJedaii server with quickSave.resume support")
    try:
        fresh, images = await mcp.tool("indy_run", level=name, surface=surface, frames=frames,
                                       step_ms=original["stepMs"], timeout=140, timeout_seconds=120,
                                       resume=info["resume"], keys=list(keys), **(override or {}))
    except RuntimeError as exc:
        raise RuntimeError(f"{name} in a fresh process: {exc}") from exc
    check(not images and fresh["eventsConfirmed"] == 2 * len(keys) and fresh["state"]["frame"] == frames
          and fresh["sessionDir"] != original["sessionDir"] and "quickSave" not in fresh,
          f"Expected a clean independent load: {name}")
    check(all(fresh[k] == original[k] for k in ("level", "moduleSha256", "binarySha256", "stepMs")),
          f"Runtime changed across restart: {name}")
    loaded = fresh["loadedSave"]
    check(loaded["readObserved"] and loaded["restored"] and loaded["session"] == info["resume"]["session"]
          and all(loaded.get(k) == info.get(k) for k in ("level", "sha256", "gameTimeMs", "bytes",
                                                        "levelSource", "savedTaskDelaysMs", "nextTaskDelayMs", "restoredSimulation")),
          f"Restore receipts disagree: {name}")
    verify_save(original, restored=True)
    folder = Path(fresh["sessionDir"])
    check(not (folder / "checkpoint" / "QUICKSAVE.nds").exists(), "Staged quicksave left behind")
    if override:
        check(fresh["testLevel"] == original["testLevel"] and fresh["testLevel"]["gameRead"]
              and fresh["world"]["surface"]["material"] == original["world"]["surface"]["material"],
              "Editor override did not survive the restart")
        check(not (folder / "candidate" / name).exists(), "Staged test level left behind")
    return {"session": fresh["sessionDir"], "state": fresh["state"], "view": fresh["view"],
            "stateSha256": fresh["stateSha256"], "loadedSave": loaded, "surface": fresh["world"]["surface"],
            "eventsConfirmed": fresh["eventsConfirmed"], "cameraDifferences": camera_differences(original, fresh),
            "differences": player_differences(original, fresh)}


async def census(mcp, report, frames, compare_input, check_save, compare_resume,
                 mission=None, resume_frames=40, compare_load=False):
    """Check world entry or sample each opening after the same number of frames."""
    directory, _ = await mcp.tool("indy_inspect", list_levels=True)
    check(directory["count"] == 17, "Incomplete campaign")
    check([row["number"] for row in directory["levels"]] == list(range(1, 18)), "Wrong mission order")
    report["campaignFrames"] = frames
    report["campaign"] = []
    unchanged = []
    differences = []
    rows = directory["levels"]
    if mission is not None:
        rows = [row for row in rows if row["number"] == mission]
        check(len(rows) == 1, "Requested mission missing")
        report["mission"] = mission
    actions = resume_keys(frames, resume_frames) if check_save else []
    if check_save:
        report["resumeFrames"] = resume_frames
        report["keys"] = actions
    for row in rows:
        name = row["level"]
        info, _ = await mcp.tool("indy_inspect", level=name, surface=0, timeout=45)
        try:
            result, images = await mcp.tool("indy_run", level=name, surface=0, frames=frames, keys=actions,
                                            timeout=140, timeout_seconds=120)
        except RuntimeError as exc:
            raise RuntimeError(f"{name}: {exc}") from exc
        check(not images and result["level"].lower() == name, f"Incorrect world: {name}")
        for key in ("binarySha256", "moduleSha256", "stepMs"):
            check(report.setdefault(key, result[key]) == result[key], f"Runtime changed at {name}")
        world = result["world"]
        check(all(world[k] == info[k] for k in ("level", "surfaces", "sectors")),
              f"Live geometry differs from the CND: {name}")
        check(0 <= result["state"]["playerSector"] < world["sectors"], f"No player in {name}")
        check(world["surface"]["index"] == 0, "Missing probe")
        check(result["view"]["frame"] == frames and result["state"]["frame"] == frames,
              f"Truncated opening: {name}")
        report["campaign"].append({"level": name, "world": world, "state": result["state"],
                                   "session": result["sessionDir"], "stateSha256": result["stateSha256"],
                                   "view": result["view"], "dataWarnings": result["dataWarnings"],
                                   "cogWarnings": result["cogWarnings"],
                                   "cogWarningsByScript": result["cogWarningsByScript"]})
        if check_save:
            verify_save(result, restored=True)
            check(result["eventsConfirmed"] == 4, f"Missing F5/F8 input at {name}")
            report["campaign"][-1].update(quickSave=result["quickSave"], eventsConfirmed=4)
            if compare_resume:
                # F8 discards the 60 frames since F5. Stop a separate run at
                # the same game clock and compare the actual player state.
                end = frames - (actions[1]["frame"] - actions[0]["frame"])
                try:
                    reference, images = await mcp.tool("indy_run", level=name, surface=0, frames=end,
                                                       keys=actions[:1], timeout=140, timeout_seconds=120)
                except RuntimeError as exc:
                    raise RuntimeError(f"{name} without F8: {exc}") from exc
                verify_save(reference, restored=False)
                check(not images and reference["eventsConfirmed"] == 2 and
                      reference["sessionDir"] != result["sessionDir"] and reference["state"]["frame"] == end,
                      f"Missing independent F5 run: {name}")
                check(all(result[k] == reference[k] for k in ("level", "moduleSha256", "binarySha256", "stepMs"))
                      and result["quickSave"]["gameTimeMs"] == reference["quickSave"]["gameTimeMs"],
                      f"Different runtime or save time: {name}")
                changed = player_differences(result, reference)
                camera = camera_differences(result, reference)
                same_save = result["quickSave"]["sha256"] == reference["quickSave"]["sha256"]
                report["campaign"][-1]["uninterrupted"] = {
                    "session": reference["sessionDir"], "state": reference["state"],
                    "stateSha256": reference["stateSha256"], "quickSave": reference["quickSave"],
                    "view": reference["view"], "differences": changed,
                    "cameraDifferences": camera, "sameSaveBytes": same_save,
                }
                failed = changed + camera + ([] if same_save else ["save bytes"])
                if failed:
                    differences.append(f"{name} ({', '.join(failed)})")
            if compare_load:
                fresh = await restart(mcp, result, resume_frames, surface=0)
                report["campaign"][-1]["restart"] = fresh
                failed = fresh["differences"] + fresh["cameraDifferences"]
                if failed:
                    differences.append(f"{name} fresh load ({', '.join(failed)})")
        if not compare_input:
            continue
        keys = [{"frame": frames - 35, "key": "Up", "duration": 20}]
        trial, images = await mcp.tool("indy_run", level=name, surface=0, frames=frames, keys=keys,
                                      timeout=140, timeout_seconds=120)
        check(not images and trial["eventsConfirmed"] == 2, f"Input receipt mismatch: {name}")
        check(trial["sessionDir"] != result["sessionDir"] and trial["state"]["frame"] == frames,
              f"Invalid second session: {name}")
        check(all(trial[k] == result[k] for k in ("level", "binarySha256", "moduleSha256", "stepMs")),
              f"Different engine, level or timing: {name}")
        moved = result["state"]["playerPos"] != trial["state"]["playerPos"]
        report["campaign"][-1]["inputTest"] = {
            "keys": keys, "eventsConfirmed": trial["eventsConfirmed"], "positionChanged": moved,
            "session": trial["sessionDir"], "state": trial["state"], "view": trial["view"],
            "stateSha256": trial["stateSha256"], "cogWarningsByScript": trial["cogWarningsByScript"],
        }
        if not moved:
            unchanged.append(name)
    check(not differences, f"Restored game comparisons failed: {', '.join(differences)}")
    check(not unchanged, f"No position change after Up in {', '.join(unchanged)}")


async def quicksave(mcp, report, override, compare_load):
    """Save on solid ground, move again, and prove that F8 undoes the second step."""
    actions = [{"frame": 900, "key": "Down", "duration": 3},
               {"frame": 955, "key": "F5", "duration": 2},
               {"frame": 970, "key": "Down", "duration": 6},
               {"frame": 1010, "key": "F8", "duration": 2}]
    runs = {}
    for count, trial in enumerate(("saved", "continued", "restored"), 2):
        result, images = await mcp.tool("indy_run", timeout=140, timeout_seconds=120, frames=1040,
                                        step_ms=33, keys=actions[:count], surface=626, **override)
        check(not images and result["eventsConfirmed"] == count * 2, "Missing quicksave inputs")
        check(result["level"].lower() == "00_cyn.cnd" and result["state"]["frame"] == 1040,
              "Incomplete Canyonlands run")
        if override:
            check(result["testLevel"]["gameRead"] and result["testLevel"]["sha256"] == override["level_sha256"],
                  "The game did not read the selected level")
        verify_save(result, restored=(trial == "restored"))
        for key in ("binarySha256", "moduleSha256"):
            check(report.setdefault(key, result[key]) == result[key], "Runtime changed")
        runs[trial] = result
        report[trial] = result
    check(len({r["sessionDir"] for r in runs.values()}) == 3, "Session reused")
    check(len({r["quickSave"]["sha256"] for r in runs.values()}) == 1, "Quicksaves differ")
    saved, continued, restored = (r["state"] for r in runs.values())
    check(saved["playerPos"] != continued["playerPos"], "Second step did not move the player")
    check(all(saved[k] == restored[k] for k in ("playerPos", "playerHealth", "playerSector")),
          "Quickload did not restore the saved player")
    check(restored["gameTime"] < continued["gameTime"], "Game clock did not return to the save")
    if not compare_load:
        return
    original = runs["restored"]
    start = original["quickSave"]["loadKeyFrame"]
    fresh = await restart(mcp, original, restored["frame"] - start, surface=626, override=override)
    report["restart"] = fresh
    check(not fresh["differences"] and not fresh["cameraDifferences"], "Direct load differs from F8")

    # Turned away from the camera before F5. A new process must keep that
    # orbit so Down still takes a step in the same world-space direction.
    move = {"frame": 35, "key": "Down", "duration": 3}
    trial, images = await mcp.tool("indy_run", timeout=140, timeout_seconds=120, frames=start + 42,
                                   step_ms=33, surface=626, keys=actions + [dict(move, frame=start + 35)],
                                   **override)
    verify_save(trial, restored=True)
    check(not images and trial["eventsConfirmed"] == 10 and trial["state"]["frame"] == start + 42
          and trial["quickSave"]["sha256"] == original["quickSave"]["sha256"]
          and trial["state"]["playerPos"] != restored["playerPos"], "No confirmed step after F8")
    moved = await restart(mcp, trial, 42, surface=626, override=override, keys=[move])
    report["afterMove"] = {"key": move, "inGame": trial, "restart": moved}
    check(not moved["differences"] and not moved["cameraDifferences"], "Movement differs after load")


async def exercise(mcp, report, *, level_sha256=None, campaign=False, render=False,
                   campaign_frames=3, compare_input=False, check_save=False, compare_resume=False,
                   mission=None, resume_frames=40, compare_load=False,
                   cog_index=None, expect_entered=None):
    init = await mcp.request("initialize", {"protocolVersion": "2025-03-26"})
    report["server"] = init["serverInfo"]
    await mcp.send(method="notifications/initialized")
    listed = await mcp.request("tools/list", {})
    check({"indy_inspect", "indy_run"} <= {t["name"] for t in listed["tools"]}, "Missing Indy tools")
    doctor, _ = await mcp.tool("engine_doctor", timeout=60)
    indy = doctor["gameRoots"]["indy"]
    check(indy["valid"], "Check engine_doctor.gameRoots.indy")
    integrated = indy["nativeInspection"]
    check(integrated or not (campaign or render or check_save or cog_index is not None),
          "Use the integrated OpenJedaii Indy module")
    if campaign:
        await census(mcp, report, campaign_frames, compare_input, check_save, compare_resume,
                     mission, resume_frames, compare_load)
        return
    override = {} if level_sha256 is None else {"level_sha256": level_sha256}
    if check_save:
        await quicksave(mcp, report, override, compare_load)
        return
    if integrated:
        info, _ = await mcp.tool("indy_inspect", timeout=45, surface=626, route=[72, 70], **override)
        report["inspection"] = info
        check(info["route"]["sectors"] == [72, 71, 70], "Unexpected directed portal path")
    for name in ("control", "forward", "repeat"):
        keys = [] if name == "control" else [{"frame": 900, "key": "Up", "duration": 20}]
        options = {"surface": 626} if integrated else {}
        if cog_index is not None:
            options["cog_index"] = cog_index
        capture = render and name == "control"
        if capture:
            options["capture_frame"] = 935
        seconds = 300 if capture else 120
        result, images = await mcp.tool("indy_run", timeout=seconds + 20, timeout_seconds=seconds,
                                        frames=935, step_ms=33, keys=keys, **options, **override)
        if override:
            test_level = result.get("testLevel", {})
            check(test_level.get("readObserved") and test_level.get("sha256") == level_sha256,
                  "Missing read confirmation for the requested test level")
            if integrated:
                check(test_level.get("gameRead"), "The game did not confirm reading the edited file")
            for folder in ("candidate", "ndy"):
                check(not (Path(result["sessionDir"]) / folder / "00_cyn.cnd").exists(), "Test level left in session")
        else:
            check("testLevel" not in result, "Unexpected loose level")
        check(len(images) == int(capture), "Unexpected capture count")
        if capture:
            png = base64.b64decode(images[0]["data"], validate=True)
            check(images[0]["mimeType"] == "image/png" and png.startswith(b"\x89PNG\r\n\x1a\n")
                  and hashlib.sha256(png).hexdigest() == result["capture"]["pngSha256"],
                  "Capture does not match its receipt")
            check(not result["capture"]["levels"]["allBlack"], "Black camera view")
        if integrated:
            check(result["backend"] == "integrated-headless", "Unexpected backend")
            view = result["view"]
            check(view["frame"] == 935 and view["camera"] == 1 and not view["controlsDisabled"]
                  and not view["invisible"] and not view["thingDisabled"],
                  "Opening did not return to an active player camera")
            log = (Path(result["sessionDir"]) / "runtime.log").read_text(encoding="utf-8")
            check("00_cyn_opening.cog:" not in log.lower(), "Canyonlands opening script error")
            bound, disk = result["world"]["surface"], info["material"]
            check(bound["name"].lower() == disk["name"].lower()
                  and all(bound[k] == disk[k] for k in ("width", "height", "cels")),
                  "The live surface material differs from the inspected CND")
        else:
            check(result["backend"] == "external-headless", "Unexpected legacy backend")
        check(result["level"].lower() == "00_cyn.cnd", "Unexpected opening map")
        check(result["eventsConfirmed"] == 2 * len(keys), "Input receipt mismatch")
        check(result["state"]["frame"] == 935, "Incomplete run")
        with (Path(result["sessionDir"]) / "state.txt").open("rb") as trace:
            check(hashlib.file_digest(trace, "sha256").hexdigest() == result["stateSha256"],
                  "Saved trace differs from the receipt")
        report[name] = result

    control, forward, repeat = (report[name] for name in ("control", "forward", "repeat"))
    for key in ("binarySha256", "moduleSha256"):
        check(len({r.get(key) for r in (control, forward, repeat)}) == 1, "Runtime changed")
    check(control["state"]["playerPos"] != forward["state"]["playerPos"], "Player did not move")
    check(forward["stateSha256"] == repeat["stateSha256"], "Repeat trace changed")
    if cog_index is not None:
        compare_cogs(report, control, forward, repeat, cog_index, expect_entered)
    check(len({r["sessionDir"] for r in (control, forward, repeat)}) == 3, "Session reused")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--level-sha256", help="Use a rebuilt Canyonlands CND with this SHA-256")
    parser.add_argument("--render", action="store_true", help="Capture the player camera in the no-input run")
    parser.add_argument("--quicksave", action="store_true",
                        help="Compare three Canyonlands trials or, with --campaign, test F5/F8 in each world")
    parser.add_argument("--campaign", action="store_true", help="Check all 17 installed maps")
    parser.add_argument("--campaign-frames", type=int, metavar="N",
                        help="Run N frames in each world for --campaign (1 to 18000, default 3)")
    parser.add_argument("--campaign-input", action="store_true",
                        help="With --campaign, repeat each opening with Up (default 1800 frames per run)")
    parser.add_argument("--compare-load", action="store_true",
                        help="With --quicksave, compare F8 with a fresh load and check a second step in Canyonlands")
    parser.add_argument("--compare-resume", action="store_true",
                        help="With --campaign --quicksave, check F5 bytes and compare F8 player and camera with uninterrupted play")
    parser.add_argument("--mission", type=int, choices=range(1, 18), metavar="N",
                        help="With --campaign, test only mission N in the installed list (1 to 17)")
    parser.add_argument("--resume-frames", type=int, metavar="N",
                        help="With --campaign --quicksave, stop N frames after F8 (default 40). "
                             "F5 and F8 stay at 1800 and 1860 unless --campaign-frames sets another end.")
    add_cog_options(parser)
    args = parser.parse_args()
    if args.cog_index is not None and (args.campaign or args.quicksave):
        parser.error("--cog-index requires the Canyonlands movement test")
    check_cog_options(parser, args)
    if args.mission is not None and not args.campaign:
        parser.error("--mission requires --campaign")
    if args.resume_frames is not None and not (args.campaign and args.quicksave):
        parser.error("--resume-frames requires --campaign --quicksave")
    if args.compare_load and not args.quicksave:
        parser.error("--compare-load requires --quicksave")
    if args.compare_resume and not (args.campaign and args.quicksave):
        parser.error("--compare-resume requires --campaign --quicksave")
    if args.campaign_input:
        if not args.campaign or (args.campaign_frames is not None and args.campaign_frames < 36):
            parser.error("--campaign-input requires --campaign and at least 36 frames")
        args.campaign_frames = args.campaign_frames or 1800
    if args.campaign_frames is not None and (not args.campaign or not 1 <= args.campaign_frames <= 18000):
        parser.error("--campaign-frames requires --campaign and a count between 1 and 18000")
    if args.campaign and (args.level_sha256 or args.render):
        parser.error("--campaign cannot use --render or --level-sha256")
    if args.quicksave and (args.campaign_input or args.render):
        parser.error("--quicksave cannot use --campaign-input or --render")
    if args.campaign and args.quicksave:
        if args.resume_frames is None:
            args.resume_frames = 40
        args.campaign_frames = args.campaign_frames or 1860 + args.resume_frames
        try:
            resume_keys(args.campaign_frames, args.resume_frames)
        except ValueError as exc:
            parser.error(str(exc))
    report = {"ok": False}
    try:
        async def exercise_selected(mcp, result):
            await exercise(mcp, result, level_sha256=args.level_sha256, campaign=args.campaign,
                           render=args.render, campaign_frames=args.campaign_frames or 3,
                           compare_input=args.campaign_input, check_save=args.quicksave,
                           compare_resume=args.compare_resume, mission=args.mission,
                           resume_frames=args.resume_frames, compare_load=args.compare_load,
                           cog_index=args.cog_index, expect_entered=args.expect_entered)

        asyncio.run(run(args.config, report, exercise_selected))
        report["ok"] = True
    except (AssertionError, RuntimeError, ValueError, EOFError, OSError, KeyError) as exc:
        report["error"] = str(exc) or type(exc).__name__
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
