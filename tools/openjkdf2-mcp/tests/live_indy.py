#!/usr/bin/env python3
"""Exercise the real Canyonlands opening three times through local MCP stdio."""
import argparse
import asyncio
import hashlib
import json
from pathlib import Path
import sys

from live_network import check, run


async def exercise(mcp, report, *, level_sha256=None):
    init = await mcp.request("initialize", {"protocolVersion": "2025-03-26"})
    report["server"] = init["serverInfo"]
    await mcp.send(method="notifications/initialized")
    listed = await mcp.request("tools/list", {})
    check(any(t["name"] == "indy_run" for t in listed["tools"]), "Missing indy_run")
    override = {} if level_sha256 is None else {"level_sha256": level_sha256}
    for name in ("control", "forward", "repeat"):
        keys = [] if name == "control" else [{"frame": 900, "key": "Up", "duration": 20}]
        result, images = await mcp.tool("indy_run", timeout=140, timeout_seconds=120,
                                        frames=935, step_ms=33, keys=keys, **override)
        if override:
            test_level = result.get("testLevel", {})
            check(test_level.get("readObserved") and test_level.get("sha256") == level_sha256,
                  "Missing read confirmation for the requested test level")
            check(not (Path(result["sessionDir"]) / "ndy" / "00_cyn.cnd").exists(), "Test level left in session")
        else:
            check("testLevel" not in result, "Unexpected loose level")
        check(not images and result["backend"] == "external-headless", "Unexpected backend")
        check(result["level"].lower() == "00_cyn.cnd", "Unexpected opening map")
        check(result["eventsConfirmed"] == 2 * len(keys), "Input receipt mismatch")
        check(result["state"]["frame"] == 935, "Incomplete run")
        with (Path(result["sessionDir"]) / "state.txt").open("rb") as trace:
            check(hashlib.file_digest(trace, "sha256").hexdigest() == result["stateSha256"],
                  "Saved trace differs from the receipt")
        report[name] = result

    control, forward, repeat = (report[name] for name in ("control", "forward", "repeat"))
    check(len({r["binarySha256"] for r in (control, forward, repeat)}) == 1, "Runtime changed")
    check(control["state"]["playerPos"] != forward["state"]["playerPos"], "Player did not move")
    check(forward["stateSha256"] == repeat["stateSha256"], "Repeat trace changed")
    check(len({r["sessionDir"] for r in (control, forward, repeat)}) == 3, "Session reused")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--level-sha256", help="Use the configured rebuilt 00_cyn.cnd with this SHA-256")
    args = parser.parse_args()
    report = {"ok": False}
    try:
        async def exercise_selected(mcp, result):
            await exercise(mcp, result, level_sha256=args.level_sha256)

        asyncio.run(run(args.config, report, exercise_selected))
        report["ok"] = True
    except (AssertionError, RuntimeError, ValueError, EOFError, OSError) as exc:
        report["error"] = str(exc) or type(exc).__name__
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
