"""Subprocess runner for agent_scenario.py isolated from the MCP server's stdio/signals."""
from __future__ import annotations

import json
import os
from pathlib import Path
import sys
from types import SimpleNamespace


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print("Usage: scenario_runner.py <request.json>", file=sys.stderr)
        return 2
    request_path = Path(argv[1])
    request = json.loads(request_path.read_text(encoding="utf-8"))
    repo_root = Path(request["repo_root"])
    scripts_dir = repo_root / "scripts"
    sys.path.insert(0, str(scripts_dir))

    import agent_scenario  # type: ignore[import-not-found]

    ns = SimpleNamespace(
        scenario=request["scenario_file"],
        binary=request["binary"],
        data_root=request["data_root"],
        session=request["session"],
        startup=request.get("startup"),
        episode_file=list(request.get("episode_files", [])),
        seconds=float(request["seconds"]),
        xvfb=bool(request.get("xvfb", False)),
        backend=request.get("backend"),
        cog_prefixes=request.get("cog_prefixes"),
        puppet_trace=bool(request.get("puppet_trace", False)),
        software=bool(request.get("software", True)),
        audio=bool(request.get("audio", False)),
        width=int(request.get("width", 1024)),
        height=int(request.get("height", 768)),
        no_report=bool(request.get("no_report", False)),
    )

    result = agent_scenario.run_scenario(ns)
    out_path = Path(request["result_file"])
    tmp = out_path.with_suffix(".tmp")
    tmp.write_text(json.dumps(result, indent=2, ensure_ascii=False, allow_nan=False) + "\n", encoding="utf-8")
    os.replace(tmp, out_path)
    return 0 if result.get("status") == "passed" else 2


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
