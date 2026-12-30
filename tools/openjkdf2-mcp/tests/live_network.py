#!/usr/bin/env python3
"""Run one real two-engine test through MCP stdio with an absolute --config path.

Example: python3 -B live_network.py --config /path/to/config.json --game jk --mode coop
Use --mission with MotS co-op to test another stock campaign start. Only a compact JSON report goes to stdout.
"""
import argparse
import asyncio
import base64
import hashlib
import json
import math
from pathlib import Path
import sys

SERVER = Path(__file__).resolve().parents[1] / "server.py"
PEERS = ("host", "client")
MISSIONS = {"palace": "s2l1_palace.jkl", "stronghold": "s2l4_stronghold.jkl",
            "darkswamp": "s5l2_darkswamp.jkl"}
TOOLS = {"network_start", "network_state", "network_input", "network_capture", "network_stop"}


def check(condition, message):
    if not condition:
        raise AssertionError(message)


class MCP:
    def __init__(self, process):
        self.process = process
        self.request_id = 0

    async def send(self, **message):
        self.process.stdin.write((json.dumps({"jsonrpc": "2.0", **message}) + "\n").encode())
        await self.process.stdin.drain()

    async def request(self, method, params, timeout=30):
        self.request_id += 1
        async with asyncio.timeout(timeout):
            await self.send(id=self.request_id, method=method, params=params)
            while True:
                line = await self.process.stdout.readline()
                if not line:
                    raise EOFError(f"Server closed stdout during {method}")
                reply = json.loads(line)
                # Notifications and late replies to a timed-out poll may precede stop.
                if reply.get("id") != self.request_id:
                    continue
                if "error" in reply:
                    raise RuntimeError(f"{method} failed with {reply['error']['message']}")
                return reply["result"]

    async def tool(self, name, timeout=30, **arguments):
        result = await self.request("tools/call", {"name": name, "arguments": arguments}, timeout)
        data = result["structuredContent"]
        if result["isError"] or data.get("ok") is not True:
            raise RuntimeError(f"{name} failed with {data.get('error', 'no error detail')}")
        return data, [item for item in result["content"] if item["type"] == "image"]


def angle(value):
    return (value + 180) % 360 - 180


def snapshot(data, report):
    check(data["pair_id"] == report["pair_id"] and data["ready"] is True, "Pair lost readiness")
    observed = {}
    for peer in PEERS:
        check(data[peer]["session_id"] == report["sessions"][peer], f"{peer} session changed")
        net = data[peer]["state"]["network"]
        check(net["role"] == peer and net["coop"] is (report["mode"] == "coop"), f"Wrong {peer} mode or role")
        if report.get("transport") == "jkzone":
            check(net["transport"] == "jkzone" and net["roomId"] == report["roomId"], "Unexpected relay room")
        check(net["localPlayerIndex"] == report["slots"][peer], f"{peer} changed slots")
        check(net["synchronizing"] is False and net["connectedCount"] == 2, f"{peer} not joined")
        roster = {p["index"]: p for p in net["roster"]}
        check(len(net["roster"]) == 2 and set(roster) == set(report["slots"].values()), f"Wrong {peer} roster")
        observed[peer] = {}
        for player, slot in report["slots"].items():
            pose = roster[slot]["orientationPYR"]
            check(pose and math.isfinite(pose[1]), f"Missing {player} yaw on {peer}")
            observed[peer][player] = pose[1]
    return observed


def aligned(yaw):
    return all(abs(angle(yaw["host"][p] - yaw["client"][p])) <= 2.0 for p in PEERS)


async def turns(mcp, report):
    pair = report["pair_id"]
    # Let the initial spawn orientations replicate before measuring player input.
    async with asyncio.timeout(10):
        while True:
            state, _ = await mcp.tool("network_state", pair_id=pair)
            before = report["yawBefore"] = snapshot(state, report)
            if aligned(before):
                break
            await asyncio.sleep(0.1)

    await mcp.tool("network_input", pair_id=pair,
                   host=[{"op": "mouse", "dx": 25, "dy": 0}],
                   client=[{"op": "mouse", "dx": -35, "dy": 0}])
    async with asyncio.timeout(10):
        while True:
            state, _ = await mcp.tool("network_state", pair_id=pair)
            after = report["yawAfter"] = snapshot(state, report)
            # First key is the observer, second key is the player being observed.
            delta = report["yawDelta"] = {
                peer: {p: round(angle(after[peer][p] - before[peer][p]), 4) for p in PEERS}
                for peer in PEERS
            }
            if (aligned(after)
                    and all(abs(delta[o][p]) > 0.25 for o in PEERS for p in PEERS)
                    and all(delta["host"][p] * delta["client"][p] > 0 for p in PEERS)
                    and delta["host"]["host"] * delta["client"]["client"] < 0):
                return
            await asyncio.sleep(0.1)


async def campaign_weapons(mcp, report):
    """Check both stock avatars after the delayed multiplayer equip would have fired."""
    pair = report["pair_id"]
    mission = report["mission"]
    mara = mission is not None
    sidearm, pistol = (132, "blsv") if mara else (122, "bryv")
    suffix = "_m.3do" if mara else ".3do"
    history = report["weapons"] = {}
    phases = [
        ("spawn", None, sidearm, pistol),
        ("saber", "digit1", 131, "sabv"),
        ("fists", "digit1", 121, "fistv"),
        ("sidearm", "digit2", sidearm, pistol),
        ("fire", "lctrl", sidearm, pistol),
    ]
    if mission == "stronghold":
        phases = [("spawn", None, 121, "fistv"), ("saber-blocked", "digit1", 121, "fistv"),
                  ("sidearm-blocked", "digit2", 121, "fistv")]
    elif mission == "darkswamp":
        phases = [("spawn", None, 131, "sabv")]
    for phase, key, weapon, mesh in phases:
        report["stage"] = "weapon-" + phase
        if key:
            steps = [{"op": "tap", "key": key}]
            await mcp.tool("network_input", pair_id=pair, host=steps, client=steps)
        # Allow each engine to finish its mount/retract animation in game time.
        async with asyncio.timeout(15):
            since = {}
            while True:
                data, _ = await mcp.tool("network_state", pair_id=pair)
                snapshot(data, report)
                times = {p: data[p]["state"]["gameTimeMs"] for p in PEERS}
                if not since:
                    since = times
                if all(times[p] - since[p] >= 1200 for p in PEERS):
                    break
                await asyncio.sleep(0.15)
        history[phase] = {}
        for peer in PEERS:
            player = data[peer]["state"]["player"]
            inv = player["inventory"]
            item = history[phase][peer] = {k: player[k] for k in ("weapon", "povModel", "saberOn", "saberLength")}
            item["energy"] = inv["11"]
            item["owned"] = [b for b in range(121, 141) if inv.get(str(b), 0) > 0]
            if mission == "stronghold":
                check(item["owned"] == [121] and item["energy"] == 0, f"{peer} escaped disarm")
            else:
                check({121, 131, sidearm}.issubset(item["owned"]), f"{peer} lost a starting weapon")
            check(inv["67"] == int(mara), f"{peer} wrong avatar")
            check(item["weapon"] == weapon and item["povModel"] == mesh + suffix,
                  f"{peer} wrong {phase} selection or hand model")
            check(item["saberOn"] is (weapon == 131)
                  and (item["saberLength"] > 0.1 if weapon == 131 else item["saberLength"] == 0),
                  f"{peer} blade disagrees with {phase} weapon")
            if phase == "fire":
                check(item["energy"] < history["sidearm"][peer]["energy"], f"{peer} did not spend energy")


async def exercise(mcp, report):
    init = await mcp.request("initialize", {"protocolVersion": "2025-03-26"})
    report["server"] = init["serverInfo"]
    check(init["serverInfo"]["name"] == "openjkdf2-mcp", "Unexpected server")
    await mcp.send(method="notifications/initialized")
    listed = await mcp.request("tools/list", {})
    required = TOOLS | ({"network_graphics_run"} if report.get("graphicsRequested") else set())
    missing = required - {t["name"] for t in listed["tools"]}
    check(not missing, f"Missing tools {sorted(missing)}")

    report["stage"] = "start"
    level = {"episode": "JKM", "map": MISSIONS[report["mission"]]} if report["mission"] else {}
    live = report["transport"] == "jkzone"
    if live:
        level.update(transport="jkzone", allow_live_relay=True)
    data, _ = await mcp.tool("network_start", timeout=180, game=report["game"], mode=report["mode"],
                             width=640, height=480, software=not report.get("allowHardware", False),
                             max_seconds=60 if live else 240, **level)
    pair = report["pair_id"] = data["pair_id"]
    try:
        if live:
            report.update(roomId=data["roomId"], roomName=data["roomName"])
            check(data["transport"] == "jkzone" and data["roomId"] > 0, "Live room not confirmed")
            report["peers"] = {p: {k: data[p]["state"]["network"][k] for k in
                                ("transport", "roomId", "coopDifficulty", "coopRules")} for p in PEERS}
        report["episode"] = data["episode"]
        report["map"] = data["map"]
        report["world"] = data["host"]["state"]["world"]
        report["connected"] = {p: data[p]["state"]["network"]["connectedCount"] for p in PEERS}
        sessions = report["sessions"] = {p: data[p]["session_id"] for p in PEERS}
        slots = report["slots"] = {p: data[p]["state"]["network"]["localPlayerIndex"] for p in PEERS}
        check(all(sessions.values()) and len(set(sessions.values())) == 2, "Expected distinct sessions")
        check(all(type(s) is int and s >= 0 for s in slots.values()) and len(set(slots.values())) == 2,
              "Expected two distinct local slots")
        snapshot(data, report)
        report["stage"] = "turns"
        await turns(mcp, report)

        report["stage"] = "capture"
        capture, images = await mcp.tool("network_capture", pair_id=pair)
        check(len(images) == 2, "Expected two PNGs")
        report["pngSha256"] = {}
        for peer, image in zip(PEERS, images):
            raw = base64.b64decode(image["data"], validate=True)
            check(image["mimeType"] == "image/png" and raw.startswith(b"\x89PNG\r\n\x1a\n")
                  and raw[12:16] == b"IHDR" and raw.endswith(b"\x00\x00\x00\x00IEND\xaeB\x60\x82"),
                  f"Invalid {peer} PNG")
            digest = report["pngSha256"][peer] = hashlib.sha256(raw).hexdigest()
            check(digest == capture[peer]["pngSha256"], f"Wrong {peer} PNG digest or order")
        if report.get("graphicsRequested"):
            report["stage"] = "graphics"
            run, images = await mcp.tool("network_graphics_run", pair_id=pair, timeout=60)
            check(not images and run["pair_id"] == pair and len(run["samples"]) == 3,
                  "Expected three metadata-only samples from this pair")
            for sample in run["samples"]:
                for peer in PEERS:
                    receipt = sample[peer]
                    check(receipt["session_id"] == sessions[peer] and receipt["glRenderer"]
                          and receipt["stateFrame"] >= receipt["renderedFrame"],
                          f"Inconsistent graphics receipt for {peer}")
            report["graphics"] = run["samples"]
        if not live and report["game"] == "mots" and report["mode"] == "coop":
            await campaign_weapons(mcp, report)
        report["stage"] = "stop"
    finally:
        stopped, _ = await mcp.tool("network_stop", pair_id=pair)
        report["stop"] = {p: {k: stopped[p][k] for k in ("cleanExit", "cleanedUp")} for p in PEERS}
        check(all(v is True for peer in report["stop"].values() for v in peer.values()), "Unclean pair stop")


async def run(config, report, exercise_fn=exercise):
    process = await asyncio.create_subprocess_exec(
        sys.executable, "-B", str(SERVER), "--config", str(config),
        stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, limit=16 * 1024 * 1024,
    )
    try:
        await exercise_fn(MCP(process), report)
    finally:
        process.stdin.close()
        try:
            report["serverExit"] = await asyncio.wait_for(process.wait(), 30)
        except TimeoutError:
            process.terminate()
            try:
                await asyncio.wait_for(process.wait(), 10)
            except TimeoutError:
                process.kill()
                await process.wait()
            raise RuntimeError("Server did not exit on EOF")
    check(report["serverExit"] == 0, "Server exited unsuccessfully")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--game", choices=("jk", "mots"), default="jk")
    parser.add_argument("--mode", choices=("coop", "multiplayer"), default="coop")
    parser.add_argument("--mission", choices=MISSIONS, help="Alternate MotS campaign start (default Rebel Base)")
    parser.add_argument("--live-jkzone", action="store_true",
                        help="Create a temporary, publicly listed password-locked JK Zone campaign and join it over the relay")
    parser.add_argument("--graphics", action="store_true", help="Sample graphics and frame levels on both seats")
    parser.add_argument("--allow-hardware", action="store_true",
                        help="Allow driver-selected acceleration and report the actual renderer")
    args = parser.parse_args()
    if args.live_jkzone and (args.mode != "coop" or args.mission):
        parser.error("--live-jkzone requires the stock opening co-op mission")
    if args.mission and (args.game, args.mode) != ("mots", "coop"):
        parser.error("--mission requires --game mots --mode coop")
    if not args.config.is_absolute():
        parser.error("--config requires an absolute path")
    report = {"ok": False, "transport": "jkzone" if args.live_jkzone else "gns", "game": args.game, "mode": args.mode, "mission": args.mission, "stage": "initialize"}
    report.update(graphicsRequested=args.graphics or args.allow_hardware, allowHardware=args.allow_hardware)
    try:
        asyncio.run(run(args.config, report))
    except Exception as exc:
        report["error"] = f"{type(exc).__name__} {exc}".strip()
    else:
        report.update(ok=True, stage="complete")
    print(json.dumps(report, allow_nan=False))
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
