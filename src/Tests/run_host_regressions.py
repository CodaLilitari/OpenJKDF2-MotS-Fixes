#!/usr/bin/env python3
"""Run the asset-free Linux host gate, or collect its allowlisted CI evidence."""

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shlex
import signal
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
GROUPS = (
    ("fork-helpers", "Fork helper regressions", []),
    ("cog-locality", "COG locality", ["undefined"]),
    ("surface-adjoin", "GetSurfaceAdjoin on solid walls", ["address", "undefined"]),
    ("backpack", "Backpacks", ["undefined"]),
    ("team-model", "Team models", ["undefined"]),
    ("bitmap", "Bitmap conversion", ["undefined"]),
    ("mots-lighting", "MotS lighting, JK four-channel levels and placed-thing loader", ["address", "undefined"]),
    ("level-fog", "Optional level fog profiles and transitions", []),
    ("saber-glow", "Saber emission colors and weapon model rebinding", ["address", "undefined"]),
    ("projectile-glow", "Projectile colors and light collection limits", ["address", "undefined"]),
    ("pov-lighting", "POV lighting", ["address", "undefined"]),
    ("takeitem", "Item take behavior", ["address", "undefined"]),
    ("fire-template", "Multiplayer projectile template lookup", ["undefined"]),
    ("capture-contract", "Capture contract and UI stubs", ["address", "undefined"]),
    ("render-probe-options", "Render-probe options", ["address", "undefined"]),
    ("render-preload", "Model texture preloading", ["address", "undefined"]),
    ("replacement-signatures", "Replacement material registration and matching", ["address", "undefined"]),
    ("indy-resume", "Indy optional save records and field validation", ["address", "undefined"]),
    ("indy-level", "Indy GOB v20, CND v3, material and directed sector checks", ["address", "undefined"]),
    ("indy-objects", "Indy models, animations, templates and objects in a level's file", ["address", "undefined"]),
    ("indy-sounds", "Indy sounds, which come packed in a level's file", ["address", "undefined"]),
    ("indy-walk", "Indy's pace, jump and camera against the game's own numbers", ["address", "undefined"]),
    ("indy-world", "Indy levels, objects and scenes as worlds of this engine, skies and options", ["address", "undefined"]),
    ("material-rows", "Packed material rows", ["address", "undefined"]),
    ("mip-span", "Large pictures cover the same area at every stored size", ["address", "undefined"]),
    ("droidworks-missions", "DroidWorks mission start, goals, paint tool and beam commands", ["address", "undefined"]),
    ("droidworks-music", "DroidWorks mission music from four CD tracks", ["address", "undefined"]),
    ("version-overrides", "Release version overrides", []),
    ("model-tools", "Model-workaround tools (four suites)", []),
    ("pixel-unpack-gl", "Surfaceless EGL pixel-unpack readback", []),
    ("modern-fog", "Level fog in the modern world pass, read back on surfaceless EGL", []),
    ("droidworks-view", "DroidWorks text, windows and copies over an OpenGL mission", ["address", "undefined"]),
    ("agent-workspace", "Linux agent protocol, sessions and mod workflows", ["address", "undefined"]),
    ("graphics-profile", "Graphics profile isolation, console edits and launch overrides", ["address", "undefined"]),
    ("openjkdf2-mcp", "Local stdio MCP server and engine automation", []),
    ("native-controls", "Native MotS control and profile behavior", ["address", "undefined"]),
    ("camera-controls", "Centering, zoom and pending mouse turns", []),
    ("standing-turn", "Standing turn pose selection in floating and fixed point", []),
    ("player-yaw", "Player yaw direction and compatibility", ["address", "undefined"]),
    ("roleplay-mod", "Roleplay mod pure host tests", ["address", "undefined"]),
    ("dual-saber", "Dual-saber helper and keyretarget.dat key swap", ["address", "undefined"]),
    ("saber-pose", "Saber blade posed for every step of a cut", ["address", "undefined"]),
    ("gui-focus", "Menu focus when a focused element hides", ["address", "undefined"]),
    ("jkzone-text", "JK Zone console lines and lobby list fitting", ["address", "undefined"]),
    ("console-wrap", "In-game console wrapping long lines", ["address", "undefined"]),
    ("jkzone-mesh", "JK Zone held models follow remote animation", ["address", "undefined"]),
    ("jkzone-host-tick", "JK Zone host tick rate kept apart", ["address", "undefined"]),
    ("jkzone-lobby-title", "JK Zone lobby title kept on hover", ["address", "undefined"]),
    ("release-check", "The fork's release check reading GitHub's answers", ["address", "undefined"]),
    ("coop-menu", "Co-op lobby checks and campaign story choices", []),
    ("coop-core", "Online SP Co-op core metadata, rules, scaling, scoring, respawn, vote and DSS fixes", ["address", "undefined"]),
    ("collision-stack", "Bounded collision search stack depth and recursion guards", ["address", "undefined"]),
    ("coop-world", "A Co-op guest's level is its host's", ["address", "undefined"]),
    ("mots-play", "Things that turn and the end of a match, in both games", ["address", "undefined"]),
    ("late-join-looks", "Player appearances on join and in spectator feeds", ["address", "undefined"]),
    ("ctf-spawn-slot", "CTF spawn masks and multiplayer room limits", ["address", "undefined"]),
    ("gns-connections", "Who comes and goes from one GNS game to the next", ["address", "undefined"]),
    ("jkweb-ports", "Numbers from other players' games, and shared starting places", ["address", "undefined"]),
    ("gob-handles", "A file replaced by a loose one does not keep its GOB handle", ["address", "undefined"]),
    ("face-clip", "A wall is cut the same wherever it lies in memory", ["address", "undefined"]),
)
SOURCE_RECORDS = (
    "SOURCE_COMMIT.txt", "SOURCE_STATUS_BEFORE_BUILD.txt", "SUBMODULES.txt",
    "host-orchestration.stdout.txt", "host-orchestration.stderr.txt",
)
PACKAGE_RECORDS = (
    "SOURCE_COMMIT.txt", "SOURCE_STATUS_BEFORE_BUILD.txt", "SOURCE_STATUS_AFTER_BUILD.txt",
    "SUBMODULES.txt", "SOURCE_URL.txt", "BUILD_TOOLCHAIN.txt", "PE_ARCHITECTURE.txt",
    "PE_IMPORTS.txt", "SHA256SUMS.txt",
)


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def provenance():
    def git(*args):
        result = subprocess.run(["git", *args], cwd=ROOT, capture_output=True,
                                text=True, check=True, timeout=30)
        return result.stdout.strip()

    result = {"commit": git("rev-parse", "HEAD"),
              "worktree_status": git("status", "--porcelain=v1"),
              "runner_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest()}
    for name in ("GITHUB_EVENT_NAME", "GITHUB_SHA", "GITHUB_RUN_ID", "GITHUB_RUN_ATTEMPT",
                 "GITHUB_REPOSITORY", "GITHUB_SERVER_URL"):
        if name in os.environ:
            result[name.lower()] = os.environ[name]
    event_path = os.environ.get("GITHUB_EVENT_PATH")
    if event_path:
        event = json.loads(Path(event_path).read_text(encoding="utf-8"))
        result["pull_request_head_sha"] = event.get("pull_request", {}).get("head", {}).get("sha")
    return result


def command_plan(work, cc, cxx):
    python = [sys.executable, "-B"]
    cpp_flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Isrc"]
    c_flags = ["-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-Isrc"]

    def compiled(compiler, flags, source, name, libraries=()):
        binary = str(work / name)
        return [[compiler, *flags, source, *libraries, "-o", binary], [binary]]

    commands = {
        "level-fog": [python + ["src/Tests/run_fog_test.py", "--cxx", cxx]],
        "fork-helpers": compiled(cxx, [*cpp_flags, "-DQOL_IMPROVEMENTS"],
                                 "src/Tests/fork_regression_test.cpp", "fork-helpers"),
        "capture-contract": [python + ["src/Tests/run_capture_test.py", "--output",
                                       str(work / "capture-contract")],
                             python + ["src/Tests/test_compare_captures.py"]],
        "render-probe-options": compiled(cc, ["-std=c99", *c_flags],
                                         "tests/render_probe_options.c", "render-probe-options"),
        "graphics-profile": [python + ["src/Tests/run_modern_profile_test.py", "--cc", cc,
                                       "--cxx", cxx, "--sanitize"]],
        "replacement-signatures": [python + ["src/Tests/run_replacement_signatures_test.py",
                                              "--cxx", cxx, "--sanitize"]],
        "jkzone-text": [python + ["src/Tests/run_jkzone_text_test.py", "--cxx", cxx, "--sanitize"]],
        "release-check": [python + ["src/Tests/run_release_check_test.py", "--cxx", cxx, "--sanitize"]],
        "gns-connections": [python + ["src/Tests/run_gns_connections_test.py", "--cxx", cxx, "--sanitize"]],
        "droidworks-missions": [python + ["src/Tests/run_droidworks_missions_test.py", "--cxx", cxx, "--sanitize"]],
        "droidworks-music": [python + ["src/Tests/run_droidworks_music_test.py", "--cxx", cxx, "--sanitize"]],
        "indy-resume": compiled(cc, ["-std=c11", "-pedantic", *c_flags],
                                "tests/test_indy_resume.c", "indy-resume", ("tools/indy/ojIndyRandom.c",)),
        "indy-level": compiled(cc, ["-std=c11", "-pedantic", *c_flags],
                               "src/Tests/indy_level_test.c", "indy-level", ("src/Indy/indyLevel.c",)),
        "indy-objects": compiled(cc, ["-std=c11", "-pedantic", *c_flags], "src/Tests/indy_objects_test.c",
                                 "indy-objects", ("src/Indy/indyObjects.c", "src/Indy/indyLevel.c")),
        "indy-sounds": compiled(cc, ["-std=c11", "-pedantic", *c_flags], "src/Tests/indy_sounds_test.c",
                                "indy-sounds", ("src/Indy/indySounds.c", "src/Indy/indyLevel.c")),
        "indy-walk": compiled(cc, ["-std=c11", "-pedantic", *c_flags], "src/Tests/indy_walk_test.c",
                              "indy-walk", ("src/Indy/indyWalk.c", "-lm")),
        "material-rows": compiled(cc, ["-std=c11", *c_flags],
                                  "tests/test_rdMaterialIO.c", "material-rows"),
        "version-overrides": [python + ["src/Tests/test_version_override.py"]],
        "model-tools": [python + ["scripts/model-workarounds/run_tests.py"]],
        "pixel-unpack-gl": compiled(cxx, [*cpp_flags, "-DOPENJKDF2_GL_HOST_TEST"],
                                    "src/Tests/jkgm_pixel_unpack_gl_test.cpp", "pixel-unpack-gl",
                                    ["src/Platform/GL/jkgm_texture_upload.cpp", "-lEGL", "-lGL"]),
        "modern-fog": [python + ["src/Tests/run_modern_fog_test.py", "--cc", cc, "--cxx", cxx]],
        "droidworks-view": [python + ["src/Tests/run_droidworks_view_test.py", "--cxx", cxx, "--sanitize"]],
        "agent-workspace": [python + ["src/Tests/run_agent_tests.py", "--cc", cc,
                                       "--output", str(work / "agent-workspace")],
                            python + ["src/Tests/test_agent_workspace.py"],
                            python + ["src/Tests/test_agent_scenario.py"],
                            python + ["src/Tests/test_agent_report.py"]],
        "openjkdf2-mcp": [python + ["tools/openjkdf2-mcp/tests/test_mcp_server.py"]],
        "camera-controls": [python + ["src/Tests/check_camera_controls.py", ".", "--cc", cc],
                            python + ["src/Tests/check_mots_turn.py", ".", "--cc", cc],
                            python + ["src/Tests/check_camera_yaw.py", ".", "--cc", cc],
                            python + ["src/Tests/check_cutscene_controls.py", ".", "--cc", cc]],
        "standing-turn": [python + ["src/Tests/standing_turn_check.py", "--compiler", cc],
                          python + ["src/Tests/standing_turn_check.py", "--compiler", cxx, "--fixed-point"]],
        "roleplay-mod": [python + ["src/Tests/run_roleplay_tests.py", "--cc", cc],
                         python + ["src/Tests/test_roleplay_aim.py", "--cc", cc]],
    }
    for group, stem, extra in (
        ("cog-locality", "cog_locality", ["--ubsan"]),
        ("surface-adjoin", "surface_adjoin", ["--sanitize"]),
        ("backpack", "backpack", ["--ubsan"]),
        ("team-model", "team_model", ["--ubsan"]),
        ("bitmap", "bitmap", []),
        ("native-controls", "native_controls", ["--sanitize"]),
        ("player-yaw", "player_yaw", ["--sanitize"]),
        ("render-preload", "render_preload", ["--sanitize"]),
        ("mip-span", "mip_span", ["--sanitize"]),
        ("indy-world", "indy_world", ["--sanitize"]),
        ("mots-lighting", "mots_lighting", ["--sanitize"]),
        ("saber-glow", "saber_glow", ["--sanitize"]),
        ("projectile-glow", "projectile_glow", ["--sanitize"]),
        ("pov-lighting", "pov_lighting", ["--sanitize"]),
        ("takeitem", "takeitem", ["--sanitize"]),
        ("fire-template", "fire_template", ["--ubsan"]),
        ("dual-saber", "dual_saber", ["--sanitize"]),
        ("saber-pose", "saber_pose", ["--sanitize"]),
        ("gui-focus", "gui_focus", ["--sanitize"]),
        ("console-wrap", "console_wrap", ["--sanitize"]),
        ("jkzone-mesh", "jkzone_mesh", ["--sanitize"]),
        ("jkzone-host-tick", "jkzone_host_tick", ["--sanitize"]),
        ("jkzone-lobby-title", "jkzone_lobby_title", ["--sanitize"]),
        ("coop-menu", "coop_menu", []),
        ("late-join-looks", "late_join_looks", ["--sanitize"]),
        ("ctf-spawn-slot", "ctf_spawn_slot", ["--sanitize"]),
        ("coop-core", "coop", ["--sanitize"]),
        ("collision-stack", "collision_stack", ["--sanitize"]),
        ("coop-world", "coop_world", ["--sanitize"]),
        ("mots-play", "mots_play", ["--sanitize"]),
        ("jkweb-ports", "jkweb_ports", ["--sanitize"]),
        ("gob-handles", "gob_handles", ["--sanitize"]),
        ("face-clip", "face_clip", ["--sanitize"]),
    ):
        commands[group] = [python + [f"src/Tests/run_{stem}_test.py", "--cc", cc, *extra]]
    commands["coop-menu"].append(python + ["src/Tests/run_shared_lobby_test.py", "--cxx", cxx])
    commands["coop-world"].append(python + ["src/Tests/test_coop_comparison.py"])
    return [{"id": name, "name": label, "sanitizers": sanitizers,
             "commands": commands[name]} for name, label, sanitizers in GROUPS]


def check_tools(cc, cxx):
    versions = {"python": sys.version.splitlines()[0]}
    for name, executable in (("cc", cc), ("cxx", cxx), ("cmake", "cmake"), ("git", "git")):
        result = subprocess.run([executable, "--version"], capture_output=True,
                                text=True, check=True, timeout=30)
        versions[name] = result.stdout.splitlines()[0]
    # The existing PNG tool tests require Pillow; a missing dependency must not
    # turn unittest's optional skips into a successful complete gate.
    import PIL
    versions["pillow"] = PIL.__version__
    return versions


def execute_command(command, cwd, environment, stdout, stderr, timeout):
    started = time.monotonic()
    result = {"argv": command, "status": "error", "exit_code": None}
    with stdout.open("a", encoding="utf-8") as out, stderr.open("a", encoding="utf-8") as err:
        out.write("$ " + shlex.join(command) + "\n")
        out.flush()
        try:
            child = subprocess.Popen(command, cwd=cwd, env=environment, stdin=subprocess.DEVNULL,
                                     stdout=out, stderr=err, start_new_session=True)
            try:
                result["exit_code"] = child.wait(timeout=timeout)
                result["status"] = "passed" if child.returncode == 0 else "failed"
            except (subprocess.TimeoutExpired, KeyboardInterrupt) as error:
                # Terminate only the new command's process group, including any
                # compiler/test children belonging to that command.
                try:
                    os.killpg(child.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                child.wait()
                result["exit_code"] = child.returncode
                result["status"] = "timeout" if isinstance(error, subprocess.TimeoutExpired) else "interrupted"
                err.write(result["status"] + "\n")
        except OSError as error:
            result["error"] = str(error)
            err.write(str(error) + "\n")
    result["duration_seconds"] = round(time.monotonic() - started, 3)
    return result


def execute_groups(groups, output, environment, cwd, setup, source, timeout=900):
    """Fail fast, keeping a checkpoint and explicit not-run rows for every group."""
    output.mkdir(parents=True, exist_ok=False)
    (output / "logs").mkdir()
    started = time.monotonic()
    receipt = {"schema_version": 1, "started_utc": datetime.now(timezone.utc).isoformat(),
               "source": source, "scope": "asset-free native Linux host regressions",
               "game_launched": False, "status": "running", "timeout_seconds": timeout,
               "groups": [{"id": group["id"], "name": group["name"],
                           "sanitizers": group["sanitizers"], "status": "not_run", "commands": []}
                          for group in groups]}

    def checkpoint():
        receipt["duration_seconds"] = round(time.monotonic() - started, 3)
        write_json(output / "summary.json", receipt)

    checkpoint()
    try:
        receipt["tools"] = setup()
    except (OSError, ImportError, subprocess.SubprocessError) as error:
        receipt.update(status="setup_failed", error=str(error))
        checkpoint()
        return receipt
    for group, row in zip(groups, receipt["groups"]):
        row["status"] = "running"
        row["stdout"] = f"logs/{group['id']}.stdout.txt"
        row["stderr"] = f"logs/{group['id']}.stderr.txt"
        checkpoint()
        print(f"RUN {group['name']}", flush=True)
        child_environment = environment.copy()
        if group["id"] == "pixel-unpack-gl":
            child_environment["LIBGL_ALWAYS_SOFTWARE"] = "1"
        for command in group["commands"]:
            remaining = timeout - (time.monotonic() - started)
            if remaining <= 0:
                row["status"] = "timeout"
                break
            result = execute_command(command, cwd, child_environment, output / row["stdout"],
                                     output / row["stderr"], min(300, remaining))
            row["commands"].append(result)
            checkpoint()
            if result["status"] != "passed":
                row["status"] = result["status"]
                break
        else:
            row["status"] = "passed"
        print(f"{row['status'].upper()} {group['name']}", flush=True)
        checkpoint()
        if row["status"] != "passed":
            receipt["status"] = row["status"]
            break
    else:
        receipt["status"] = "passed"
    checkpoint()
    return receipt


def copy_text(source, root, destination):
    """Copy only named regular UTF-8 text/JSON; reject links and binary contents."""
    if source.is_symlink():
        raise ValueError(f"Evidence is a symlink: {source}")
    if not source.exists():
        return None
    for parent in source.relative_to(root).parents:
        if (root / parent).is_symlink():
            raise ValueError(f"Evidence has a symlink parent: {source}")
    if not source.is_file() or source.stat().st_size > 16 * 1024 * 1024:
        raise ValueError(f"Evidence is not a regular text file of at most 16 MiB: {source}")
    data = source.read_bytes()
    text = data.decode("utf-8")
    if "\0" in text or data.startswith((b"MZ", b"\x7fELF", b"PK\x03\x04", b"\x89PNG")):
        raise ValueError(f"Binary contents in evidence: {source}")
    if source.suffix == ".json":
        json.loads(text)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(data)
    return {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def collect_evidence(host_results, output, source_records=None, package=None, job_status="local"):
    output.mkdir(parents=True, exist_ok=False)
    candidates = [(host_results, "summary.json", "host/summary.json"),
                  (host_results, "capture-contract.json", "host/capture-contract.json")]
    for name, _, _ in GROUPS:
        for stream in ("stdout", "stderr"):
            relative = f"logs/{name}.{stream}.txt"
            candidates.append((host_results, relative, f"host/{relative}"))
    for root, prefix, names in ((source_records, "source", SOURCE_RECORDS),
                                (package, "build", PACKAGE_RECORDS)):
        if root is not None:
            candidates.extend((root, name, f"{prefix}/{name}") for name in names)
    manifest = {"schema_version": 1, "job_status_before_collection": job_status,
                "source": provenance(), "files": {}, "missing": [],
                "policy": "Explicit text/JSON allowlist; no binaries, images, assets, or evaluation archives."}
    for root, relative, name in candidates:
        record = copy_text(root / relative, root, output / name)
        if record is None:
            manifest["missing"].append(name)
        else:
            manifest["files"][name] = record
    summary_path = output / "host/summary.json"
    summary = json.loads(summary_path.read_text()) if summary_path.exists() else {}
    manifest["host_status"] = summary.get("status", "not_run")
    rows = summary.get("groups", [{"name": label, "status": "not_run"} for _, label, _ in GROUPS])
    lines = ["## Fork host regression evidence", "", f"Host status: **{manifest['host_status']}**",
             f"Job status before collection: **{job_status}**", "",
             "| Group | Status |", "| --- | --- |"]
    lines += [f"| {row['name']} | {row['status']} |" for row in rows]
    lines += ["", "The artifact contains allowlisted text/JSON only. Missing files are recorded in manifest.json.",
              "These checks do not launch the game or establish retail gameplay parity.", ""]
    (output / "summary.txt").write_text("\n".join(lines), encoding="utf-8")
    write_json(output / "manifest.json", manifest)
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    run = sub.add_parser("run", help="run all required groups in a new output directory")
    run.add_argument("--output", type=Path, required=True)
    run.add_argument("--cc", default="gcc", help="native C compiler, not a cross compiler")
    run.add_argument("--cxx", default="g++", help="native C++ compiler, not a cross compiler")
    collect = sub.add_parser("collect", help="stage only approved text/JSON for artifact upload")
    collect.add_argument("--host-results", type=Path, required=True)
    collect.add_argument("--output", type=Path, required=True)
    collect.add_argument("--source-records", type=Path)
    collect.add_argument("--package", type=Path)
    collect.add_argument("--job-status", choices=("local", "success", "failure", "cancelled"), default="local")
    args = parser.parse_args()
    if args.command == "collect":
        text = collect_evidence(args.host_results, args.output, args.source_records, args.package, args.job_status)
        if os.environ.get("GITHUB_STEP_SUMMARY"):
            with Path(os.environ["GITHUB_STEP_SUMMARY"]).open("a", encoding="utf-8") as stream:
                stream.write(text)
        print(text)
        return 0
    if os.name != "posix":
        parser.error("The complete gate requires a native Linux host with surfaceless EGL.")
    import resource
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    environment = os.environ.copy()
    environment.update(CC=args.cc, CXX=args.cxx, PYTHONDONTWRITEBYTECODE="1")
    for name in ("DISPLAY", "WAYLAND_DISPLAY"):
        environment.pop(name, None)
    with tempfile.TemporaryDirectory(prefix="openjk-host-gate-") as temporary:
        work = Path(temporary)
        receipt = execute_groups(command_plan(work, args.cc, args.cxx), args.output, environment,
                                 ROOT, lambda: check_tools(args.cc, args.cxx), provenance())
        capture = work / "capture-contract/receipt.json"
        if capture.exists():
            copy_text(capture, work, args.output / "capture-contract.json")
    print(f"Receipt: {args.output / 'summary.json'}")
    return 0 if receipt["status"] == "passed" else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
