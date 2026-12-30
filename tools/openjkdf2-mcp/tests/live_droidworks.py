#!/usr/bin/env python3
"""Exercise an owned DroidWorks installation over the real stdio MCP transport."""
import argparse
import asyncio
import base64
import hashlib
import json
import math
from pathlib import Path

from live_network import check, run


async def exercise(mcp, report):
    init = await mcp.request("initialize", {"protocolVersion": "2025-03-26"})
    report["server"] = init["serverInfo"]
    await mcp.send(method="notifications/initialized")
    tools = {t["name"]: t for t in (await mcp.request("tools/list", {}))["tools"]}
    choices = tools["session_start"]["inputSchema"]["properties"]["game"]["enum"]
    check("droidworks" in choices, "Server has no DroidWorks game option")
    doctor, _ = await mcp.tool("engine_doctor", timeout=60)
    check(doctor["gameRoots"]["droidworks"]["valid"], "DroidWorks archives did not pass inspection")
    request = {"game": "droidworks", "map": "Incline.jkl", "backend": report["backend"],
               "width": 640, "height": 480, "max_seconds": 90}
    startup = report.pop("startup", None)
    if startup:
        request["startup"] = startup
    start, _ = await mcp.tool("session_start", timeout=90, **request)
    sid = start["session_id"]
    try:
        report["stagedAssets"] = start["stagedAssets"]["sha256"]
        check(start["levelReady"] and start["stagedAssets"]["archiveCount"] == 4,
              "Incomplete mission or asset set")

        async def sample():
            data, images = await mcp.tool("session_capture", session_id=sid,
                                          include_state=True, include_image=True)
            check(len(images) == 1 and images[0]["mimeType"] == "image/png", "Missing PNG")
            raw = base64.b64decode(images[0]["data"], validate=True)
            digest = hashlib.sha256(raw).hexdigest()
            check(digest == data["pngSha256"] and raw.startswith(b"\x89PNG\r\n\x1a\n"), "PNG mismatch")
            state = data["state"]
            check(state["world"].lower() == "incline.jkl" and state["levelActive"], "Wrong world")
            meta = state["droidworks"]
            check(meta["mission"].lower() == "incline", "Wrong mission")
            check(math.isclose(meta["gravity"], report["expectedGravity"], abs_tol=1e-5),
                  "Unexpected gravity. Check your loose mission override.")
            p = state["player"]
            check(0 < p["battery"] <= p["batteryMax"], "Missing battery charge")
            check(not state["heldKeys"], "An agent key remained down")
            return {"mission": meta, "position": p["position"], "sector": p["sector"],
                    "battery": p["battery"], "frame": data["renderedFrame"], "pngSha256": digest,
                    "size": [data["width"], data["height"]]}

        report["before"] = await sample()
        await mcp.tool("session_input", session_id=sid, sequence=[
            {"op": "tap", "key": "Up", "seconds": 0.42},
            {"op": "sleep", "seconds": 0.35}, {"op": "release"}])
        report["after"] = await sample()
        a, b = report["before"], report["after"]
        check(b["frame"] > a["frame"] and b["pngSha256"] != a["pngSha256"], "Frame did not change")
        check(math.dist(a["position"][:2], b["position"][:2]) > 0.01, "No horizontal displacement")
    finally:
        stop, _ = await mcp.tool("session_stop", timeout=60, session_id=sid, cleanup=True)
        check(stop["cleanExit"] and stop["exitCode"] == 0, "Engine failed to exit cleanly")
        report["engineExit"] = stop["exitCode"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--backend", choices=("sdl-offscreen", "xvfb"), default="sdl-offscreen")
    parser.add_argument("--startup", type=Path, help="Isolated RED/Prism overrides")
    parser.add_argument("--gravity", type=float, default=4.0, help="Expected Incline.jkl gravity")
    args = parser.parse_args()
    report = {"backend": args.backend, "expectedGravity": args.gravity}
    if args.startup:
        report["startup"] = str(args.startup.absolute())
    asyncio.run(run(args.config, report, exercise))
    print(json.dumps(report, allow_nan=False, indent=2))


if __name__ == "__main__":
    main()
