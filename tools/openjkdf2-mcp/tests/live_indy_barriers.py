#!/usr/bin/env python3
"""Replay the nine Infernal Machine web and vine barriers in the actual player.

Uses private temporary profiles, game developer commands for setup only, and real
movement, weapon, interaction and save inputs. Requires original game data.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from live_indy_player import command, require

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from indy import _observation, _opening_cog, _parse_state


@dataclass(frozen=True)
class Barrier:
    level: str
    slot: int
    faces: tuple[int, int]
    sectors: tuple[int, int]
    pose: tuple[float, float, float, float]
    approach: tuple[str, int]
    exit_steps: tuple[tuple[str, int], ...]

    @property
    def name(self):
        return f"{self.level}-{self.slot}"


# Names are CND stems, slots are world COG indices, faces are world surface
# indices. Positions stop short of the intact side. Directions are camera-relative.
BARRIERS = (
    Barrier("05_lag", 30, (4890, 4905), (467, 468), (4.34, -13.87, .402, -131),
            ("up left", 27), (("up", 9), ("up left", 18))),
    Barrier("05_lag", 32, (5179, 5200), (495, 497), (-1.914, 1.769, .9, 90),
            ("right", 20), (("right", 18),)),
    Barrier("06_vol", 22, (5508, 5358), (539, 526), (7.528, 12.244, 1.88882, -90),
            ("down", 15), (("right", 13), ("up", 24), ("left", 13), ("up", 12))),
    Barrier("09_olv", 7, (2233, 2241), (240, 241), (17.673, 8.94, -1.248, -67),
            ("up right", 9), (("up", 9),)),
    Barrier("09_olv", 8, (5573, 5469), (592, 588), (17.25, -.6, -.948, -57),
            ("up right", 7), (("up", 10), ("up right", 7))),
    Barrier("09_olv", 9, (10097, 6340), (1007, 659), (-1.685, 6.37, -.003, -154),
            ("down right", 22), (("down right", 19),)),
    Barrier("09_olv", 10, (6370, 6397), (660, 662), (10.714, 10.82, -.671, 31),
            ("up left", 22), (("up left", 20),)),
    Barrier("09_olv", 13, (8361, 6283), (855, 653), (16.20175, 10.16487, -2.15335, -148),
            ("down right", 33), (("down right", 17),)),
    Barrier("09_olv", 42, (991, 5020), (102, 548), (6.998, 9.138, -1.142, -25),
            ("up", 17), (("up", 23),)),
)


def inputs(case, cut):
    volcano = case.level == "06_vol"
    start = {"05_lag": 900, "06_vol": 500, "09_olv": 840}[case.level]
    x, y, z, yaw = case.pose
    setup = start - (86 if volcano else 2)
    events = [(setup, "cmd devmode 1"), (setup + 1, "cmd wuss"),
              (start, f"cmd warp {x:.6f} {y:.6f} {z:.6f} 0 {yaw:.4f} 0"),
              (start + 2, "cmd devmode 0")]

    def press(frame, keys, duration):
        for key in keys.split():
            events.extend([(frame, f"key {key} down"), (frame + duration, f"key {key} up")])

    # Key numbers are engine scan codes. 7 selects the machete, 63 presses F5.
    if volcano:
        # Three nearby enemies can kill Indy during the two long block pulls.
        # Both branches use the same protection, without changing collision.
        events.append((416, "cmd invul 1"))
        press(420, "7", 4)
        press(506, *case.approach)
        if cut:
            press(531, "ctrl", 12)
        press(551, "63", 3)
        press(588, "space", 4)
        for grab, duration in ((643, 102), (846, 81)):
            press(grab, "ctrl", duration)
            press(grab + 30, "down", duration - 38)
        move, frames = 1090, 1179
    else:
        press(start + 25, *case.approach)
        if case.name == "09_olv-13":
            # Ground movement can stop short of this sloping face. Jump into it
            # and wait for the landing animation before drawing the machete.
            press(start + 30, "alt", 10)
            start += 45
        press(start + 70, "7", 5)
        if cut:
            press(start + 125, "ctrl", 18)
        press(start + 183, "63", 4)
        move, frames = start + 215, start + 310
    for keys, duration in case.exit_steps:
        press(move, keys, duration)
        move += duration + 4
    return frames, [f"frame {f}: {text}" for f, text in sorted(events, key=lambda event: event[0])]


def play(player, data, folder, case, frames, face, options):
    profile = folder / "user"
    profile.mkdir()
    (profile / "Jones.cfg").write_bytes(b'{"version":"1.0.0","startMode":0}\n')
    out, err = command(player, folder, "--headless", "--data", data, "--user-dir", profile,
                       "--frames", frames, "--step", 33, "--state", "state.txt", "--oj-probe", face, *options)
    log = out + "\n" + err
    require(f"stopped: frame limit reached (frames={frames})" in log, "Game stopped early")
    probe = _observation(log, case.level + ".cnd", face, None)["surface"]
    state = (folder / "state.txt").read_bytes()
    return log, probe, state


def check_handlers(log, case, cut):
    cog = _opening_cog(log, case.slot)
    refs = cog["references"]
    require(tuple(r["value"] for r in refs) == case.faces and
            all(r["kind"] == "surface" and r["registered"] and r["mask"] == 0x408 for r in refs),
            "Wrong surface registrations")
    web = case.level == "05_lag"
    alternate = case.level == "09_olv" and case.slot in (8, 10, 42)
    expected = ("gen_Slashweb_talk" if web else "gen_Slashvine_talk" if case.level == "06_vol"
                else "olv_Slashvine_talk2" if alternate else "olv_Slashvine_talk")
    require(cog["script"].lower() == expected.lower() + ".cog", "Wrong COG")
    player_id = {"05_lag": 0, "06_vol": 191, "09_olv": 7}[case.level]
    messages = cog["messages"]
    items = messages["items"]
    require(not messages["truncated"] and items and items[0]["messageId"] == 14, "Missing player contact")
    for event in items:
        require(event["senderType"] == 6 and event["senderIndex"] == case.faces[0]
                and event["sourceType"] == 3 and event["linkId"] == 0, "Unexpected contact source")
        require((event["messageId"] == 14 and event["sourceIndex"] == player_id) or
                (event["messageId"] == 10 and event["sourceIndex"] != player_id), "Unexpected event")
    damage = [event for event in items if event["messageId"] == 10]
    require(len(damage) == int(cut), "Expected damage only in the machete run")
    if cut:
        require(items[0]["timeMs"] < damage[0]["timeMs"], "Expected contact before damage")
    cue = "inxj002.wav" if alternate else "inxj003.wav"
    # The headless log proves a lip-sync request, not audible playback.
    cues = re.findall(r"Sound_GenerateLipSync: Generating lip sync for file sound[\\/](inxj00[23]\.wav)",
                      log, re.I)
    require([name.lower() for name in cues] == [cue], "Missing or repeated contact cue")
    return items, cue


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def check_route(case, cut, log, state, frames, lines):
    receipts = [f"input frame={line.split(':')[0].split()[1]} {line}" for line in lines]
    require([line for line in log.splitlines() if line.startswith("input frame=")] == receipts,
            "Incomplete or reordered input")
    final = _parse_state(state, frames)
    require(final["playerHealth"] > 0 and final["playerSector"] == case.sectors[int(cut)],
            f"Wrong outcome after movement: {final}")
    if case.level == "06_vol":
        block = re.search(rb"^thing 202 7 ([-.\d]+) ", state, re.M)
        expected = 7.369555 if cut else 7.765670
        require(block and abs(float(block[1]) - expected) < .001, "Unexpected block displacement")
    require("submode -1" not in log, "Player tried to animate the FireProjectile skip sentinel")
    return final


def continue_save(player, data, folder, case, cut, save, frames, lines, original, saved):
    # F5 records the completed simulation step. Both load paths receive
    # the same movement relative to that step. Never repeat the warp.
    save_frame, = [int(s.split()[1][:-1]) for s in lines if s.endswith(": key 63 down")]
    pivot = save_frame + 24
    in_game = []
    moves = []
    for line in lines:
        prefix, action = line.split(": ", 1)
        delta = int(prefix.split()[1]) - save_frame
        if delta <= 0 or action.startswith("key 63 "):
            in_game.append(line)
        else:
            require(delta > 5 and action.startswith("key "), "Unexpected setup after the save")
            moves.append((delta, action))

    # Scan code 66 is F8. Re-run the F5 setup in a private second profile,
    # then load *that* save in the running game before continuing.
    in_game.extend([f"frame {pivot}: key 66 down", f"frame {pivot + 2}: key 66 up"])
    direct = []
    if case.level == "06_vol":
        # Invulnerability is a process-local test setting. Restore it in
        # the fresh process and leave developer mode before movement.
        direct.extend(["frame 3: cmd devmode 1", "frame 4: cmd invul 1", "frame 5: cmd devmode 0"])

    results = {}
    for name, keys, offset, options in (
        ("direct", direct, 0, ["--load", save]),
        ("inGame", in_game, pivot, ["--level", case.level + ".cnd"]),
    ):
        target = folder / name
        target.mkdir()
        last = offset + frames - save_frame
        keys.extend(f"frame {offset + delta}: {action}" for delta, action in moves)
        raw = ("\n".join(keys) + "\n").encode("ascii")
        (target / "input.txt").write_bytes(raw)
        log, probe, state = play(player, data, target, case, last, case.faces[0],
                                 [*options, "--oj-view", last, "--input", "input.txt"])
        if not offset:
            require(probe == dict(original, cel=1 if cut else -1), "Wrong barrier at restart")
        else:
            other = target / "user" / "SaveGames" / "QUICKSAVE.nds"
            require(digest(other.read_bytes()) == saved, "F8 path used a different save")
        for marker in ("RESTORE: free slot order=", "RESTORE: shared keyframe rates="):
            require(log.count(marker) == 1, f"{name} missing or repeated {marker}")
        final = check_route(case, cut, log, state, last, keys)
        # Local launcher frame numbers differ. Keep time, positions,
        # health, sector and every reported thing in the comparison.
        comparable, count = re.subn(rb"^frame \d+\r?$", b"frame", state, flags=re.M)
        require(count == 1, "Unexpected frame header")
        results[name] = {"frames": last, "inputSha256": digest(raw), "traceSha256": digest(state),
                         "worldSha256": digest(comparable), "playerSector": final["playerSector"]}
    require(results["direct"]["worldSha256"] == results["inGame"]["worldSha256"],
            "Continued world state differs between fresh load and F8")
    return results


def route(player, data, folder, case, cut):
    folder.mkdir()
    frames, lines = inputs(case, cut)
    raw = ("\n".join(lines) + "\n").encode("ascii")
    (folder / "input.txt").write_bytes(raw)
    log, original, state = play(player, data, folder, case, frames, case.faces[0], [
        "--level", case.level + ".cnd", "--oj-cog", case.slot, "--oj-view", frames, "--input", "input.txt"])
    events, cue = check_handlers(log, case, cut)
    final = check_route(case, cut, log, state, frames, lines)

    save = folder / "user" / "SaveGames" / "QUICKSAVE.nds"
    saved = digest(save.read_bytes())
    # Reload the same pre-traversal save into two independent profiles. A game
    # run probes one surface at a time. Verify the true opposite side as well.
    snapshots, cels = [], []
    for face in case.faces:
        target = folder / str(face)
        target.mkdir()
        _, probe, snapshot = play(player, data, target, case, 3, face, ["--load", save, "--oj-view", 3])
        require(probe == dict(original, index=face, cel=1 if cut else -1),
                f"Wrong restored barrier on surface {face}: {probe}")
        restored = _parse_state(snapshot, 3)
        require(restored["playerSector"] == case.sectors[0] and restored["playerHealth"] > 0,
                "Expected a live player on the approach side of the save")
        snapshots.append(digest(snapshot))
        cels.append(probe["cel"])
    require(snapshots[0] == snapshots[1] and digest(save.read_bytes()) == saved,
            "Changing the observed face changed the restored state or save")
    continued = continue_save(player, data, folder, case, cut, save, frames, lines, original, saved)
    require(digest(save.read_bytes()) == saved, "Continuation overwrote the input save")
    return {"frames": frames, "inputSha256": digest(raw), "cue": cue, "messages": events,
            "continuation": continued,
            "traceSha256": digest(state), "saveSha256": saved, "restoredSha256": snapshots[0],
            "restoredCels": cels, "playerSector": final["playerSector"]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", required=True, type=Path, help="Built OpenJedaii launcher")
    parser.add_argument("--data", required=True, type=Path, help="Original installed game directory")
    parser.add_argument("--case", choices=[case.name for case in BARRIERS], help="Run just one placement")
    args = parser.parse_args()
    player, data = args.player.resolve(strict=True), args.data.resolve(strict=True)
    require(player.is_file() and data.is_dir(), "Provide a player file and an installed game directory")
    results = []
    for case in BARRIERS:
        if args.case and args.case != case.name:
            continue
        report = {"case": case.name, "faces": case.faces, "sectors": case.sectors}
        for branch in ("control", "cut"):
            try:
                with tempfile.TemporaryDirectory(prefix="oj-barrier-") as temp:
                    report[branch] = route(player, data, Path(temp) / branch, case, branch == "cut")
            except (ValueError, RuntimeError, OSError, subprocess.SubprocessError) as exc:
                raise SystemExit(f"{case.name} / {branch}: {exc}") from exc
        results.append(report)
        print(f"{case.name} passed both routes, four face checks and four continuations", file=sys.stderr, flush=True)
    print(json.dumps(results, indent=2))


if __name__ == "__main__":
    main()
