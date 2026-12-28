#!/usr/bin/env python3
"""Build the developer ZIP from tracked files at HEAD, outside the checkout."""
import hashlib
import io
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
FILES = (
    "skills/openjedaii-indy/SKILL.md",
    "LICENSE.md", "docs/AGENT_WORKSPACE.md", "docs/INDY.md", "docs/OPENJKDF2_MCP.md", "docs/JKZONE_COOP_PROTOCOL.md",
    "scripts/agent_workspace.py", "scripts/agent_report.py", "scripts/agent_scenario.py",
    "examples/agent/jk-smoke.json", "examples/agent/mots-smoke.json", "examples/agent/droidworks-smoke.json",
)
SERVER = (
    "README.md", "engine_ops.py", "example_config.json", "mcp_stdio.py",
    "compare_indy_links.py", "indy.py", "network_sessions.py", "paths.py", "png_util.py", "scenario_runner.py",
    "server.py", "session_manager.py", "tests/live_droidworks.py", "tests/live_indy.py",
    "tests/live_indy_player.py", "tests/live_network.py", "tests/test_mcp_server.py",
)
README = """# OpenJedaii MCP {server_version}

Use this Python 3.11+ kit on Linux or WSL to inspect a game or test both
players together. It includes 18 tools, a sample configuration, smoke tests
and live network tests. Supply your own licensed game data.

For [Indiana Jones](docs/OPENJKDF2_MCP.md#indiana-jones-and-the-infernal-machine),
build the matching [Indy game module](docs/INDY.md) and set both `binary`
and `indy_binary` to the OpenJedaii player. To check a RED or Prism edit, follow the
[rebuilt Canyonlands test](docs/OPENJKDF2_MCP.md#test-a-rebuilt-canyonlands-level).
The [Indy skill](skills/openjedaii-indy/SKILL.md) walks agents through a playtest.
For an offline comparison, [match the game links against RED](docs/OPENJKDF2_MCP.md#compare-a-whole-level-with-red).
To [verify F5 and F8](docs/OPENJKDF2_MCP.md#verify-an-indy-quicksave), run
`python3 -B tools/openjkdf2-mcp/tests/live_indy.py --config /absolute/config.json --quicksave --compare-load`.
[Continue from a save](docs/OPENJKDF2_MCP.md#continue-an-indy-run) with
`quickSave.resume`. For a rebuilt CND, repeat the exact level digest.

For [DroidWorks](docs/OPENJKDF2_MCP.md#droidworks),
add `droidworks_root` to your private config, build with agent hooks and run
`python3 -B tools/openjkdf2-mcp/tests/live_droidworks.py --config /absolute/config.json`.
For Jedi Knight and MotS, follow these steps.

1. Clone the engine repository with submodules and check out the commit
   in SOURCE_COMMIT.txt. Build the Linux engine with GameNetworkingSockets
   and OPENJKDF2_AGENT_HOOKS=ON as described in [the guide](docs/OPENJKDF2_MCP.md).
   Player builds have the control hooks disabled. This kit contains no engine binary.
2. Copy tools/openjkdf2-mcp/example_config.json to a private file. Set the
   absolute engine, game and session paths. Keep the session directory outside
   the game folders and source checkout.
3. From the extracted folder, run the following commands, substituting your
   configuration path. For regular multiplayer, use --mode multiplayer.

```sh
sha256sum -c SHA256SUMS.txt
python3 -B tools/openjkdf2-mcp/tests/test_mcp_server.py
python3 -B tools/openjkdf2-mcp/tests/live_network.py --config /absolute/config.json --game mots --mode coop --graphics
```

To create a short password-locked room on the public JK Zone relay, use
`--live-jkzone` on the co-op command above with an agent built from this
commit with `PLATFORM_JKZONE`. The room is visible to other players.
The default command uses local GNS. With GNS, network_start accepts a
shared mod directory, extra episodes, COG filters and puppet tracing.
Both players must have identical staged files before the client launches.

[Engine source](https://github.com/CodaLilitari/OpenJedaii)
"""


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, timeout=15)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def kit_readme(server):
    """The kit version follows the packaged server, independently of the engine release."""
    versions = re.findall(rb'^VERSION = "([0-9]+\.[0-9]+\.[0-9]+)"\r?$', server, re.MULTILINE)
    if len(versions) != 1:
        raise SystemExit("Expected exactly one MCP version in the packaged server")
    return README.format(server_version=versions[0].decode("ascii")).encode()


def main(version, output):
    if not re.fullmatch(r"[0-9]+(?:\.[0-9]+){3}", version):
        raise SystemExit("Expected a four-part release number")
    directory = Path(output).resolve()
    if directory.is_relative_to(ROOT):
        raise SystemExit("Choose an output directory outside the checkout")
    commit = git("rev-parse", "HEAD").decode().strip()
    names = FILES + tuple("tools/openjkdf2-mcp/" + name for name in SERVER)
    source = git("archive", "--format=tar", commit, "--", *names)
    with tarfile.open(fileobj=io.BytesIO(source)) as tree:
        files = {}
        for name in names:
            if not tree.getmember(name).isfile():
                raise SystemExit(f"Expected regular file for {name}")
            files[name] = tree.extractfile(name).read()
    files["README.md"] = kit_readme(files["tools/openjkdf2-mcp/server.py"])
    files["SOURCE_COMMIT.txt"] = (commit + "\n").encode()
    files["SHA256SUMS.txt"] = "".join(
        f"{digest(data)}  {name}\n" for name, data in sorted(files.items())
    ).encode()
    directory.mkdir(parents=True, exist_ok=True)
    archive = directory / f"OpenJedaii-{version}-mcp.zip"
    checksum = archive.with_suffix(".zip.sha256")
    if checksum.exists():
        raise SystemExit(f"Refusing to replace {checksum}")
    with zipfile.ZipFile(archive, "x") as kit:
        for name, data in sorted(files.items()):
            info = zipfile.ZipInfo(name)
            info.external_attr = 0o100644 << 16
            kit.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    with checksum.open("x", encoding="ascii", newline="\n") as out:
        out.write(f"{digest(archive.read_bytes())}  {archive.name}\n")
    print(archive, commit)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("Usage: package_release_mcp.py VERSION OUTPUT_DIRECTORY")
    main(*sys.argv[1:])
