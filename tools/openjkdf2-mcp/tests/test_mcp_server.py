#!/usr/bin/env python3
"""Pure-stdlib unittest suite for tools/openjkdf2-mcp/."""
from __future__ import annotations

import base64
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import textwrap
import threading
import time
import unittest
from unittest import mock
import zlib

MCP_DIR = Path(__file__).resolve().parents[1]
REPO_ROOT = MCP_DIR.parent.parent
if str(MCP_DIR) not in sys.path:
    sys.path.insert(0, str(MCP_DIR))

from engine_ops import (
    ProcessRegistry,
    ServerConfig,
    parse_puptrace_lines,
    parse_renderprobe_meta_txt,
    parse_renderprobe_streams,
    reap_orphaned_scenario_processes,
    scan_log_diagnostics,
    start_private_xvfb,
    stop_process_group,
)
from mcp_stdio import (
    JSONRPC_INVALID_PARAMS,
    JSONRPC_INVALID_REQUEST,
    JSONRPC_METHOD_NOT_FOUND,
    JSONRPC_PARSE_ERROR,
    StdioMCPServer,
    ToolExecutionError,
)
from paths import (
    PathValidationError,
    ensure_private_dir,
    inspect_game_root,
    stage_isolated_game_dir,
    validate_absolute_path,
    validate_cog_prefixes,
    validate_engine_name,
)
from png_util import (
    ImageError,
    encode_png,
    inspect_png_bytes,
    frame_levels,
    parse_ppm,
    parse_indy_bmp,
    ppm_to_png_bytes,
)
from server import create_mcp_server, load_config

EXPECTED_TOOLS = {
    "indy_inspect",
    "indy_run",
    "engine_doctor",
    "capture_view",
    "render_probe",
    "session_start",
    "session_state",
    "session_input",
    "session_capture",
    "session_logs",
    "session_stop",
    "run_scenario",
    "network_start", "network_state", "network_input", "network_capture", "network_graphics_run", "network_stop",
}


def make_fake_game_root(root: Path, game: str) -> dict[str, str]:
    """Create a synthetic JK or MotS data root with dummy player/controls to verify isolation."""
    (root / "resource").mkdir(parents=True)
    (root / "episode").mkdir(parents=True)
    (root / "player" / "StaleUser").mkdir(parents=True)
    (root / "controls").mkdir(parents=True)
    # Deliberately plant stale empty profile files that must NEVER be copied or mutated.
    (root / "player" / "StaleUser" / "StaleUser.plr").write_bytes(b"")
    (root / "controls" / "stale.ctl").write_bytes(b"stale")

    if game == "jk":
        files = {
            "resource/res2.gob": b"GOB fake res2",
            "resource/res1hi.gob": b"GOB fake res1hi",
            "episode/jk1.gob": b"GOB fake jk1",
            "resource/jk_.cd": struct.pack("<I", 0x699232C4),
        }
    else:
        files = {
            "resource/jkmres.goo": b"GOO fake jkmres",
            "resource/jkmsndhi.goo": b"GOO fake jkmsndhi",
            "episode/jkm.goo": b"GOO fake jkm",
            "resource/jk_.cd": struct.pack("<I", 0x3B426929),
        }
    hashes: dict[str, str] = {}
    for rel, content in files.items():
        path = root / rel
        path.write_bytes(content)
        hashes[rel] = hashlib.sha256(content).hexdigest()
    return hashes


def make_fake_engine(path: Path, *, agent_hooks: bool = True) -> Path:
    """Create an executable pure-stdlib mock openjkdf2 implementing -agent, -capture, and -renderprobe."""
    script = textwrap.dedent(f"""\
        #!{sys.executable}
        import json
        import os
        from pathlib import Path
        import struct
        import sys
        import time
        import zlib

        AGENT_HOOKS = {agent_hooks!r}

        def write_png(out_path: Path, w: int, h: int, r: int, g: int, b: int) -> None:
            def chunk(kind: bytes, payload: bytes) -> bytes:
                crc = zlib.crc32(kind + payload) & 0xFFFFFFFF
                return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", crc)
            row = bytes([0] + [r, g, b] * w)
            comp = zlib.compress(row * h)
            ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
            out_path.write_bytes(b"\\x89PNG\\r\\n\\x1a\\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", comp) + chunk(b"IEND", b""))

        def write_ppm(out_path: Path, w: int, h: int, r: int, g: int, b: int) -> None:
            header = f"P6\\n{{w}} {{h}}\\n255\\n".encode("ascii")
            out_path.write_bytes(header + bytes([r, g, b]) * (w * h))

        def handle_capture(argv):
            req_path = os.environ.get("OPENJKDF2_CAPTURE_REQUEST", "")
            backend = os.environ.get("OPENJKDF2_CAPTURE_BACKEND", "native")
            if not req_path or not Path(".openjkdf2-capture-session").is_file() or not Path("resource/jk_.cd").is_file():
                sys.stderr.write("capture: invalid request or isolated session\\n")
                return 6
            lines = Path(req_path).read_text(encoding="ascii").splitlines()
            if len(lines) != 4 or lines[0] != "sed-engine-capture-v1":
                sys.stderr.write("capture: malformed request\\n")
                return 6
            w, h, sector, frame, timeout_ms = map(int, lines[1].split())
            x, y, z, pitch, yaw, roll, fov = map(float, lines[2].split())
            out_ppm = Path(lines[3])
            write_ppm(out_ppm, w, h, 40, 120, 200)
            driver = "offscreen" if backend == "sdl-offscreen" else ("x11" if backend == "xvfb" else "x11")
            mots = "-motsCompat" in argv
            mp = "-mp" in argv
            world = argv[argv.index("-map") + 1] if "-map" in argv else "unknown.jkl"
            char_model = "ky.3do"
            if "-character" in argv:
                char_model = argv[argv.index("-character") + 1].lower() + ".3do"
            sidecar = {{
                "schemaVersion": 1,
                "mode": "hidden-rendered-inspection",
                "format": "ppm-rgb8",
                "width": w,
                "height": h,
                "renderedFrame": frame,
                "sector": sector,
                "position": [x, y, z],
                "pitchYawRoll": [pitch, yaw, roll],
                "horizontalFov": fov,
                "deterministicSimulation": False,
                "resourceHashesVerifiedByEngine": False,
                "graphics": {{
                    "schemaVersion": 1,
                    "requestedBackend": backend,
                    "sdlVideoDriver": driver,
                    "sdlVersion": "3.4.12",
                    "glVendor": "Mesa",
                    "glRenderer": "llvmpipe (mock)",
                    "glVersion": "4.5 (Core Profile) Mesa Mock",
                }},
                "engineWorldStateAvailable": True,
                "isMultiplayer": mp,
                "motsCompat": mots,
                "world": world,
                "localPlayerModel": char_model,
                "localPlayerSoundClass": "ky.snd",
                "hostRequestedModel": char_model if mp else None,
                "localPlayerHierarchyNodes": 18,
            }}
            Path(str(out_ppm) + ".json").write_text(json.dumps(sidecar, indent=2) + "\\n", encoding="utf-8")
            sys.stderr.write("capture: image and receipt written\\n")
            return 0

        def handle_renderprobe(argv):
            if not Path("resource/jk_.cd").is_file():
                sys.stderr.write("RENDERPROBE_FAILED missing resource/jk_.cd\\n")
                return 5
            def opt(name, default):
                return argv[argv.index(name) + 1] if name in argv else default
            out_dir = Path(opt("-renderout", ""))
            w = int(opt("-renderwidth", "1280"))
            h = int(opt("-renderheight", "720"))
            frames = int(opt("-renderframes", "30"))
            bloom = int(opt("-renderbloom", "0"))
            ssao = int(opt("-renderssao", "0"))
            if not out_dir.is_dir():
                sys.stderr.write("Render probe output directory must already exist.\\n")
                return 2
            upload = {{
                "status": "uploaded",
                "kind": "albedo",
                "material": "mat/test.mat",
                "cel": 0,
                "path": "materials/test.png",
                "texture_id": 42,
                "cpu_cached": False,
                "constant_albedo": False,
                "decoded_width": 64,
                "decoded_height": 64,
                "has_alpha": False,
                "gpu_width": 64,
                "gpu_height": 64,
                "gpu_internal_format": 32849,
            }}
            print("RENDERPROBE_JKGM_UPLOAD " + json.dumps(upload), flush=True)
            targets = [((i + 1) * frames + 2) // 3 for i in range(3)]
            for idx, frame in enumerate(targets):
                png = out_dir / f"frame-{{frame:06d}}.png"
                write_png(png, w, h, 20 + idx * 50, 80, 140)
                meta = (
                    "capture=post-composite-back-buffer-before-swap\\n"
                    f"frame={{frame}}\\n"
                    f"requested_width={{w}}\\nrequested_height={{h}}\\n"
                    f"drawable_width={{w}}\\ndrawable_height={{h}}\\n"
                    f"window_width={{w}}\\nwindow_height={{h}}\\n"
                    f"scene_fbo_width={{w}}\\nscene_fbo_height={{h}}\\n"
                    f"scene_fbo_extra={{(1 if bloom else 0) | (2 if ssao else 0)}}\\n"
                    f"bloom={{bloom}}\\nssao={{ssao}}\\nssaa=1\\ntexture_filter=1\\ngamma=1\\n"
                    "window_flags=8\\ngl_vendor=Mesa\\ngl_renderer=llvmpipe\\ngl_version=4.5\\n"
                    "prior_gl_error=0\\ncapture_gl_error=0\\n"
                    f"draw_bloom={{bloom}}\\ndraw_ssao={{ssao}}\\nsoftware_renderer=0\\n"
                )
                Path(str(png) + ".txt").write_text(meta, encoding="utf-8")
                print(
                    f"RENDERPROBE_CAPTURE frame={{frame}} drawable={{w}}x{{h}} scene_fbo={{w}}x{{h}} "
                    f"bloom={{bloom}} ssao={{ssao}} ssaa=1 file={{png}}",
                    flush=True,
                )
            print(f"RENDERPROBE_COMPLETE frames={{targets[-1]}} captures=3 elapsed_ms=123", flush=True)
            return 0

        def handle_agent(argv):
            if not AGENT_HOOKS:
                sys.stderr.write("agent: this build does not include OPENJKDF2_AGENT_HOOKS\\n")
                return 6
            agent_dir_raw = os.environ.get("OPENJKDF2_AGENT_DIR", "")
            if not agent_dir_raw or not Path(".openjkdf2-agent-session").is_file():
                sys.stderr.write("agent: invalid options or private staged session\\n")
                return 6
            backend = os.environ.get("OPENJKDF2_AGENT_BACKEND", "native")
            if backend not in ("native", "xvfb", "sdl-offscreen"):
                sys.stderr.write("agent: invalid backend\\n")
                return 6
            cog_prefixes = os.environ.get("OPENJKDF2_AGENT_COG_PREFIXES", "gb_")
            puppet_trace = os.environ.get("OPENJKDF2_PUPPET_TRACE", "") == "1"
            world = argv[argv.index("-map") + 1] if "-map" in argv else "01narshadda.jkl"
            w = int(os.environ.get("OPENJKDF2_AGENT_WIDTH", "320"))
            h = int(os.environ.get("OPENJKDF2_AGENT_HEIGHT", "240"))
            agent_dir = Path(agent_dir_raw)

            sys.stderr.write("agent: private local command channel enabled; normal real-time gameplay\\n")
            sys.stderr.write("warning: mock optional music track unavailable\\n")
            sys.stderr.flush()
            if puppet_trace:
                print("PUPTRACE 1050 | 0 kystand1.key st=3 w=1.000 f=1.25 p=0/0 | 1 kywalkf.key st=5b w=0.450 f=8.50 p=2/4", flush=True)

            mots_mode = "-motsCompat" in argv
            # Simulate real MotS starting in JK_GAMEMODE_MOTS_CUTSCENE (15) with menuActive=False
            # where only Escape skips the cutscene, while JK starts on briefing menu (guiState=2).
            cutscene_active = mots_mode
            droid = "-droidworks" in argv
            if droid:
                if (any(x in argv for x in ("-autostart", "-episode", "-path", "-sp", "-mp", "-debug"))
                        or any(k in os.environ for k in ("DW_AUTO_MISSION", "OPENJKDF2_DW_SOURCE_PATH", "OPENDROIDWORKS_ROOT"))
                        or not Path("Player/Agent/Agent.plr").is_file() or Path("resource/jk_.cd").exists()):
                    return 6
            menu_active = not (mots_mode or droid)
            level_active = droid
            net = os.environ.get("OPENJKDF2_AGENT_NETWORK")
            if net:
                if "-mp" not in argv or "-sp" in argv or backend != "sdl-offscreen":
                    return 7
                mode, role = net.split(":")[0].split("-")
                relay = mode == "jkzone"
                if relay:
                    mode = "coop"
                    # A mock only. Check the handoff without opening any sockets.
                    room = os.environ.get("OPENJKDF2_AGENT_ZONE_ROOM")
                    if room != (None if role == "host" else "2751"):
                        return 9
                if world == "fail.jkl" and role == "client":
                    return 8
                level_active = True
                cutscene_active = menu_active = False
            paused = False
            player_pos = [0.0, 0.0, 0.5]
            held_keys = set()
            held_buttons = set()
            pointer = [100, 100]
            rendered_frame = 1
            last_rp = ""
            driver = "offscreen" if backend == "sdl-offscreen" else "x11"

            def build_cogs():
                tokens = [t.lower() for t in cog_prefixes.split(",") if t]
                sample = [
                    {{"index": 0, "script": "gb_door.cog", "symbols": {{"open": 1, "speed": 2.5}}}},
                    {{"index": 1, "script": "01_elevator.cog", "symbols": {{"floor": 2}}}},
                ]
                if "*" in tokens:
                    return sample
                return [c for c in sample if any(c["script"].lower().startswith(t) for t in tokens)]

            def respond(req_id, cmd_verb, result=None, error=None):
                payload = {{"schemaVersion": 1, "id": req_id, "command": cmd_verb, "ok": error is None}}
                if error is not None:
                    payload["error"] = error
                else:
                    payload["result"] = result
                tmp = agent_dir / f".resp-{{req_id}}.tmp"
                tmp.write_text(json.dumps(payload), encoding="utf-8")
                os.replace(tmp, agent_dir / "response.json")

            cmd_file = agent_dir / "command.txt"
            while True:
                if not cmd_file.exists():
                    time.sleep(0.01)
                    continue
                raw = cmd_file.read_text(encoding="ascii")
                cmd_file.unlink()
                lines = raw.splitlines()
                req_id = int(lines[1])
                line = lines[2]
                parts = line.split(" ")
                verb = parts[0]
                rendered_frame += 1

                if verb == "ping":
                    respond(req_id, "ping", {{"protocol": "openjkdf2-agent-v1", "leaseMs": 2000, "maxCaptureWaitMs": 10000, "backend": backend}})
                elif verb == "state":
                    player_obj = None
                    if level_active:
                        player_obj = {{
                            "thingId": 1,
                            "signature": 100,
                            "sector": 0,
                            "position": list(player_pos),
                            "sectorLight": {{"ambient": 0.4, "extraLight": 0.0, "tint": [0.0, 0.0, 0.0]}},
                            "velocity": [0.0, 0.0, 0.0],
                            "health": 100.0,
                            "headPYR": [0.0, 0.0, 0.0],
                            "orientationPYR": [0.0, 0.0, 0.0],
                            "weapon": 1,
                            "inventory": {{"1": 1.0, "60": 50.0}},
                            "puppetTracks": [
                                {{"slot": 0, "key": "kystand1.key", "keyId": 12, "status": 3, "weight": 1.0, "frame": 1.25, "lowPriority": 0, "highPriority": 0}},
                            ],
                        }}
                    if droid:
                        player_obj.update(battery=7500, batteryMax=10000)
                    state = {{
                        **({{"droidworks": {{"mission": world[:-4], "gravity": 4}}}} if droid else {{}}),
                        "monotonicMs": int(time.monotonic() * 1000) & 0x7FFFFFFF,
                        "renderedFrame": rendered_frame,
                        "guiState": 15 if cutscene_active else (5 if level_active and not paused else (6 if paused else 2)),
                        "menuActive": menu_active,
                        "levelActive": level_active,
                        "worldLoaded": True,
                        "multiplayer": False,
                        "gameTimeMs": 1050 + rendered_frame * 16,
                        "paused": paused,
                        "windowSize": [w, h],
                        "drawableSize": [w, h],
                        "pointer": list(pointer),
                        "heldKeys": sorted(held_keys),
                        "heldButtons": sorted(held_buttons),
                        "world": world,
                        "thingCapacity": 256,
                        "sectorCount": 12,
                        "paths": [],
                        "cogs": build_cogs() if level_active else [],
                        "render": {{
                            "frames": rendered_frame,
                            "visibleSectors": 8,
                            "alphaAdjoins": 1,
                            "peakVisibleSectors": 10,
                            "peakAlphaAdjoins": 2,
                            "framesOverRetailSectors": 0,
                            "framesOverRetailAlpha": 0,
                            "framesAtEngineLimit": 0,
                            "retailLimits": {{"visibleSectors": 128, "alphaAdjoins": 32}},
                            "engineLimits": {{"visibleSectors": 1024, "alphaAdjoins": 512}},
                        }} if level_active else None,
                        "graphics": {{
                            "schemaVersion": 1,
                            "requestedBackend": backend,
                            "sdlVideoDriver": driver,
                            "sdlVersion": "3.4.12",
                            "glVendor": "Mesa",
                            "glRenderer": "llvmpipe (mock)",
                            "glVersion": "4.5 (Core Profile) Mesa Mock",
                        }},
                        "player": player_obj,
                        "roleplay": {{"pose": 0, "poseName": "none", "lastNotice": last_rp}},
                    }}
                    if net:
                        index = 0 if role == "host" else 1
                        state["multiplayer"] = True
                        state["player"]["thingId"] = index
                        state["network"] = {{
                            "role": role, "localPlayerIndex": index, "synchronizing": False,
                            "coop": mode == "coop", "coopRules": 60 if mode == "coop" else None,
                            "coopDifficulty": 1 if mode == "coop" else None, "connectedCount": 2,
                            "roster": [{{"index": i, "thingId": i}} for i in (0, 1)],
                        }}
                        if relay:
                            state["network"].update(transport="jkzone", roomId=2751)
                    respond(req_id, "state", state)
                elif verb == "key":
                    code, down = int(parts[1]), int(parts[2])
                    if down:
                        held_keys.add(code)
                        if code == 41 and cutscene_active:  # Escape skips MotS cutscene -> gameplay ready
                            cutscene_active = False
                            menu_active = False
                            level_active = True
                            paused = False
                        elif code == 40 and menu_active:  # Enter dismisses JK briefing menu
                            menu_active = False
                            level_active = True
                            paused = False
                        elif code == 82 and level_active:  # Up moves player forward
                            player_pos[1] += 0.35
                        elif code == 41 and level_active:  # Escape opens pause menu
                            menu_active = True
                            paused = True
                    else:
                        held_keys.discard(code)
                    respond(req_id, "key", {{"accepted": True}})
                elif verb == "mouse":
                    dx, dy = int(parts[1]), int(parts[2])
                    pointer[0] = max(0, min(w - 1, pointer[0] + dx))
                    pointer[1] = max(0, min(h - 1, pointer[1] + dy))
                    respond(req_id, "mouse", {{"accepted": True}})
                elif verb == "button":
                    btn, down = int(parts[1]), int(parts[2])
                    if down:
                        held_buttons.add(btn)
                    else:
                        held_buttons.discard(btn)
                    respond(req_id, "button", {{"accepted": True}})
                elif verb == "text":
                    respond(req_id, "text", {{"accepted": True}})
                elif verb == "rp_cmd":
                    last_rp = line[7:]
                    respond(req_id, "rp_cmd", {{"accepted": True, "executed": True}})
                elif verb == "release":
                    held_keys.clear()
                    held_buttons.clear()
                    respond(req_id, "release", {{"released": True}})
                elif verb == "capture":
                    fname = f"frame-{{req_id}}.ppm"
                    write_ppm(agent_dir / fname, 64, 48, 20 if net and role == "client" else 10, 180, rendered_frame % 256)
                    respond(req_id, "capture", {{"file": fname, "width": 64, "height": 48, "renderedFrame": rendered_frame, "monotonicMs": 1234}})
                elif verb == "quit":
                    held_keys.clear()
                    held_buttons.clear()
                    respond(req_id, "quit", {{"released": True}})
                    return 0
                else:
                    respond(req_id, verb, error="unsupported command")

        def main():
            argv = sys.argv[1:]
            if "-capture" in argv:
                return handle_capture(argv)
            if "-renderprobe" in argv:
                return handle_renderprobe(argv)
            if "-agent" in argv:
                return handle_agent(argv)
            return 1

        if __name__ == "__main__":
            raise SystemExit(main())
    """)
    path.write_text(script, encoding="utf-8")
    path.chmod(0o755)
    return path


class TestProtocolAndFraming(unittest.TestCase):
    def _dummy_server(self) -> StdioMCPServer:
        srv = StdioMCPServer("test-srv", "0.1.0", "instructions")
        return srv

    def test_ndjson_initialize_ping_notifications_and_errors(self) -> None:
        srv = self._dummy_server()
        messages = [
            {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2024-11-05"}},
            {"jsonrpc": "2.0", "method": "notifications/initialized"},
            {"jsonrpc": "2.0", "method": "notifications/cancelled", "params": {"requestId": 99}},
            {"jsonrpc": "2.0", "id": 2, "method": "ping"},
            {"jsonrpc": "2.0", "id": 3, "method": "unknown/method"},
            {"jsonrpc": "2.0", "id": 4, "method": "tools/call", "params": {"name": "no_such_tool"}},
            {"jsonrpc": "2.0", "id": True, "method": "ping"},
        ]
        raw_in = b"\n".join(json.dumps(m).encode("utf-8") for m in messages) + b"\n{not-json\n"
        in_buf = io.BytesIO(raw_in)
        out_buf = io.BytesIO()
        srv.serve(in_buf, out_buf)

        lines = [json.loads(line.decode("utf-8")) for line in out_buf.getvalue().splitlines() if line.strip()]
        # 2 notifications emit nothing -> 6 responses total.
        self.assertEqual(len(lines), 6)
        self.assertEqual(lines[0]["id"], 1)
        self.assertEqual(lines[0]["result"]["protocolVersion"], "2024-11-05")
        self.assertEqual(lines[1], {"jsonrpc": "2.0", "id": 2, "result": {}})
        self.assertEqual(lines[2]["error"]["code"], JSONRPC_METHOD_NOT_FOUND)
        self.assertEqual(lines[3]["error"]["code"], JSONRPC_INVALID_PARAMS)
        self.assertEqual(lines[4]["error"]["code"], JSONRPC_INVALID_REQUEST)
        self.assertEqual(lines[5]["error"]["code"], JSONRPC_PARSE_ERROR)

    def test_content_length_framing(self) -> None:
        srv = self._dummy_server()
        body = json.dumps({"jsonrpc": "2.0", "id": "cl-1", "method": "initialize", "params": {"protocolVersion": "2025-03-26"}}).encode("utf-8")
        frame = f"Content-Length: {len(body)}\r\nContent-Type: application/vscode-jsonrpc; charset=utf-8\r\n\r\n".encode("ascii") + body
        out_buf = io.BytesIO()
        srv.serve(io.BytesIO(frame), out_buf)

        raw = out_buf.getvalue()
        header, sep, resp_body = raw.partition(b"\r\n\r\n")
        self.assertEqual(sep, b"\r\n\r\n")
        self.assertTrue(header.startswith(b"Content-Length: "))
        declared = int(header.split(b":", 1)[1].strip())
        self.assertEqual(declared, len(resp_body))
        parsed = json.loads(resp_body.decode("utf-8"))
        self.assertEqual(parsed["id"], "cl-1")
        self.assertEqual(parsed["result"]["protocolVersion"], "2025-03-26")


class TestPathAndImageUtilities(unittest.TestCase):
    def test_path_validation_rejects_traversal_nul_and_symlinks(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            real_dir = root / "real"
            real_dir.mkdir()
            link_dir = root / "link"
            link_dir.symlink_to(real_dir)

            with self.assertRaises(PathValidationError):
                validate_absolute_path("relative/path", must_exist=False)
            with self.assertRaises(PathValidationError):
                validate_absolute_path(str(real_dir) + "/../escape", must_exist=False)
            with self.assertRaises(PathValidationError):
                validate_absolute_path(str(real_dir) + "\x00bad", must_exist=False)
            with self.assertRaises(PathValidationError):
                validate_absolute_path(str(link_dir), must_exist=True, expect_dir=True, reject_symlinks=True)
            with self.assertRaises(PathValidationError):
                validate_absolute_path(str(link_dir / "child"), must_exist=False, reject_ancestor_symlinks=True)

            # Mode 0755 must be rejected by ensure_private_dir
            pub_dir = root / "public"
            pub_dir.mkdir(mode=0o755)
            os.chmod(pub_dir, 0o755)
            with self.assertRaises(PathValidationError):
                ensure_private_dir(pub_dir)

            # Valid engine names & cog prefixes
            self.assertEqual(validate_engine_name("01narshadda.jkl", "map"), "01narshadda.jkl")
            with self.assertRaises(PathValidationError):
                validate_engine_name("../evil.jkl", "map")
            self.assertEqual(validate_cog_prefixes(["gb_", "01_"]), "gb_,01_")
            self.assertEqual(validate_cog_prefixes("*"), "*")
            with self.assertRaises(PathValidationError):
                validate_cog_prefixes(["bad prefix"])
            with self.assertRaises(PathValidationError):
                validate_cog_prefixes([])

    def test_ppm_to_png_roundtrip_and_crlf_lf_pixel(self) -> None:
        # 2x2 image where first pixel byte is 0x0a (LF) after a CR header terminator
        pixels = bytes([
            10, 20, 30, 40, 50, 60,
            70, 80, 90, 255, 0, 128,
        ])
        ppm = b"P6\n# synthetic test comment\n2 2 255\r" + pixels
        w, h, raw = parse_ppm(ppm)
        self.assertEqual((w, h), (2, 2))
        self.assertEqual(raw, pixels)

        w2, h2, png_bytes = ppm_to_png_bytes(ppm)
        self.assertEqual((w2, h2), (2, 2))
        meta = inspect_png_bytes(png_bytes)
        self.assertEqual((meta["width"], meta["height"], meta["colorType"]), (2, 2, 2))

        # Decode IDAT and verify lossless RGB match
        pos = 8
        idat = bytearray()
        while pos < len(png_bytes):
            clen, ctype = struct.unpack(">I4s", png_bytes[pos:pos + 8])
            cdata = png_bytes[pos + 8:pos + 8 + clen]
            if ctype == b"IDAT":
                idat.extend(cdata)
            pos += 12 + clen
        raw_rows = zlib.decompress(bytes(idat))
        reconstructed = b"".join(raw_rows[i * 7 + 1:(i + 1) * 7] for i in range(2))
        self.assertEqual(reconstructed, pixels)

        with self.assertRaises(ImageError):
            parse_ppm(b"P5\n2 2\n255\n" + b"\x00" * 4)
        with self.assertRaises(ImageError):
            inspect_png_bytes(b"not-a-png")

    def test_parsers_puptrace_renderprobe_and_diagnostics(self) -> None:
        sample_stdout = "\n".join([
            "PUPTRACE 29861 | 0 rlwkd2a.key st=5b w=0.973 f=52.00 p=2/4 | 1 rlwkstn2.key st=7 w=0.067 f=0.20 p=2/4",
            "PUPTRACE 29877",
            "PUPTRACE 29900 | 0 kf12 st=3 w=nan f=1.00 p=0/0",
            "normal log line",
            "rdModel3_LoadEntry: fallback dflt.3do",
        ])
        pt = parse_puptrace_lines(sample_stdout)
        self.assertEqual(pt["totalLines"], 3)
        self.assertFalse(pt["truncated"])
        self.assertEqual(pt["records"][0]["gameTimeMs"], 29861)
        self.assertEqual(len(pt["records"][0]["tracks"]), 2)
        self.assertEqual(pt["records"][0]["tracks"][0]["key"], "rlwkd2a.key")
        self.assertEqual(pt["records"][0]["tracks"][0]["status"], 0x5B)
        self.assertEqual(pt["records"][0]["tracks"][0]["highPriority"], 4)
        self.assertEqual(pt["records"][1]["tracks"], [])
        self.assertIsNone(pt["records"][2]["tracks"][0]["weight"])

        diag = scan_log_diagnostics(sample_stdout, source="engine.stdout.log")
        self.assertEqual(diag["matchedLineCount"], 1)
        self.assertIn("model", diag["matches"][0]["categories"])

        rp_out = "\n".join([
            'RENDERPROBE_JKGM_UPLOAD {"status":"uploaded","kind":"albedo","material":"a.mat","cel":0}',
            "RENDERPROBE_CAPTURE frame=10 drawable=1280x720 scene_fbo=1280x720 bloom=1 ssao=0 ssaa=1 file=/tmp/frame-000010.png",
            "RENDERPROBE_COMPLETE frames=30 captures=3 elapsed_ms=420",
        ])
        parsed_rp = parse_renderprobe_streams(rp_out, "")
        self.assertEqual(len(parsed_rp["jkgmUploads"]), 1)
        self.assertEqual(parsed_rp["jkgmUploads"][0]["status"], "uploaded")
        self.assertEqual(parsed_rp["captures"][0]["bloom"], True)
        self.assertEqual(parsed_rp["complete"]["elapsedMs"], 420)

        meta = parse_renderprobe_meta_txt("capture=post-composite-back-buffer-before-swap\nframe=10\nbloom=1\nssaa=1.5\ngl_vendor=Mesa\n")
        self.assertEqual(meta["frame"], 10)
        self.assertEqual(meta["bloom"], 1)
        self.assertEqual(meta["ssaa"], 1.5)
        self.assertEqual(meta["gl_vendor"], "Mesa")



class TestIndy(unittest.TestCase):
    """No game files or engine dependencies required."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="openjedaii-indy-")
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.root = self.base / "Game Data"
        self.data = self.root / "Resource"
        self.data.mkdir(parents=True)
        for name in ("Jones3D.GOB", "cd1.gob", "CD2.Gob"):
            (self.data / name).write_bytes(struct.pack("<4sIII", b"GOB ", 20, 12, 1) + bytes(136))
        self.binary = self.base / "Jones3D-headless"
        self.fake()
        self.settings = {"sessions_dir": str(self.base / "sessions"), "indy_root": str(self.root),
                         "indy_binary": str(self.binary)}
        self.config_file = self.base / "config.json"
        self.config_file.write_text(json.dumps(self.settings))
        self.server, manager, registry = create_mcp_server(load_config(["--config", str(self.config_file)]))
        self.addCleanup(registry.cleanup_all)
        self.addCleanup(manager.shutdown_all)

    def fake(self, mode="normal"):
        self.binary.write_text("#!/usr/bin/env python3\nmode = " + repr(mode) + "\n" + textwrap.dedent(r"""
            import sys, json, os, time
            from pathlib import Path
            def option(key):
                return sys.argv[sys.argv.index("--" + key) + 1]
            integrated = sys.argv[1:2] == ["-indy"]
            if integrated and "--list" in sys.argv:
                print(json.dumps({"game": "indy", "count": 1, "levels": [{"level": "01_bab.cnd"}]}))
                sys.exit(0)
            if integrated and "--inspect" in sys.argv:
                if "--shared" in sys.argv:
                    assert option("material") == "324" and "--level" not in sys.argv
                    print(json.dumps({"game": "indy", "level": "jones3dstatic.cnd", "version": 3}))
                    sys.exit(0)
                if "--file" in sys.argv:
                    candidate = Path(option("file"))
                    assert candidate == Path.cwd() / "candidate" / "01_bab.cnd"
                    assert candidate.read_bytes()[-8:] == b"from RED"
                else:
                    assert option("level") == "01_bab.cnd" and Path(option("data")).name == "Resource"
                route = sys.argv.index("--route")
                assert sys.argv[route+1:route+3] == ["72", "70"]
                assert option("surface") == "626" and option("material") == "111"
                print(json.dumps({"game": "indy", "level": "01_bab.cnd", "version": 3}))
                sys.exit(0)
            data = Path(option("data"))
            assert data.name == "Resource" and (data / "cd1.gob").is_file()
            user = Path(option("user-dir"))
            assert user.parent == Path.cwd() and user.is_dir()
            assert json.loads((user / "Jones.cfg").read_text())["startMode"] == 0
            assert "DISPLAY" not in os.environ and "PRIV_TEST" not in os.environ
            assert Path(os.environ["HOME"]) == Path.cwd()
            if mode == "timeout":
                Path("pid").write_text(str(os.getpid()))
                time.sleep(10)
            if mode == "exit":
                sys.exit(8)
            if mode == "large":
                print("!" * 3000000)
            test_map = Path("ndy/00_cyn.cnd")
            if mode in ("edited", "rewrite", "exit-edited", "next-level"):
                assert test_map.is_file() and test_map.read_bytes()[-8:] == b"from RED"
                assert not (test_map.stat().st_mode & 0o222)
                if mode == "rewrite":
                    test_map.chmod(0o600)
                    test_map.write_bytes(b"changed")
                if mode == "exit-edited":
                    sys.exit(8)
            if mode == "stock":
                assert not test_map.exists()
            count = int(option("frames"))
            print("Game data: using '%s' (found by the --data option)." % ("/elsewhere" if mode == "wrong-root" else data))
            print("Game data: 'CD1.GOB' does not match a known release.")
            if not integrated:
                print("sithWorld.c(1): 0.300000 seconds to load 00_cyn.cnd.")
            if integrated:
                assert "--headless" in sys.argv
                if "--file" in sys.argv:
                    assert "--level" not in sys.argv and not test_map.exists()
                    candidate = Path(option("file"))
                    name = candidate.name
                    assert candidate.parent == Path.cwd() / "candidate"
                    if mode != "no-file-access":
                        assert candidate.read_bytes()[-8:] == b"from RED"
                    if mode != "preflight-only":
                        print("OpenJedaii file read level=%s" % name)
                elif "--load" in sys.argv:
                    name = "00_cyn.cnd"
                else:
                    name = option("level")
                if "--load" in sys.argv:
                    path = Path(option("load"))
                    assert "--level" not in sys.argv and path == Path.cwd() / "checkpoint" / "QUICKSAVE.nds"
                    assert not (path.stat().st_mode & 0o222)
                    if mode != "resume-no-read":
                        loaded = path.read_bytes()[68:196].split(b"\0", 1)[0].decode()
                        if "--file" in sys.argv:
                            assert loaded == name
                        name = loaded
                    if mode == "resume-changed":
                        path.chmod(0o600)
                        path.write_bytes(b"changed")
                    if mode == "resume-exit":
                        sys.exit(7)
                    print("ojIndySave.inc(169): RESTORE: simulation frame=956 actors=18 sounds=0 attacks=1 projectiles=0 cart=0")
                    if mode in ("queued-save", "resume-bad-clock"):
                        print("sithGamesave.c(659): RESTORE: next task in %d ms" %
                              (31 if mode == "resume-bad-clock" else 129))
                    if mode == "resume-damaged":
                        print("sithGamesaveExtra.c(292): RESTORE: ignoring damaged savegame extra data.")
                    if mode != "resume-ignored":
                        print("sithGamesave.c(656): RESTORE: returning SUCCESS!")
                    if mode == "resume-duplicate":
                        print("sithGamesave.c(656): RESTORE: returning SUCCESS!")
                if "--oj-shot" in sys.argv:
                    import struct
                    assert option("render") == "gpu" and os.environ["SDL_VIDEODRIVER"] == "offscreen"
                    frame = int(option("oj-shot"))
                    bmp = struct.pack("<2sIIIIiiHHII16x", b"BM", 70, 0, 54, 40, 2, 2, 1, 24, 0, 16) + bytes(range(16))
                    file = Path("frame-%d.bmp" % frame)
                    if mode == "linked-bmp":
                        file.symlink_to(data / "cd1.gob")
                    else:
                        file.write_bytes(bmp[:-1] if mode == "damaged-bmp" else bmp)
                    if mode != "missed":
                        print("OpenJedaii capture frame=%d file=%s" % (frame, file))
                else:
                    frame = 1
                if "--oj-probe" in sys.argv:
                    idx = 0 if mode == "wrong-probe" else int(option("oj-probe"))
                    print("OpenJedaii probe frame=%d surface=%d material=111 width=128 height=128 cels=1 cel=-1 nameHex=612e6d6174" % (frame, idx))
                if "--oj-cog" in sys.argv and mode == "old-module":
                    print("ERROR: Jones3D-headless: unknown option '--oj-cog'!")
                    sys.exit(1)
                if "--oj-cog-links" in sys.argv:
                    if mode == "old-module":
                        print("ERROR: Jones3D-headless: unknown option '--oj-cog-links'!")
                        sys.exit(1)
                    row = "OpenJedaii cog slot=%d worldSlots=%d nameHex=676174652e636f67 parameters=1 references=%d"
                    if mode != "empty-map":
                        print("OpenJedaii cog-ref slot=0 parameter=0 kind=thing value=17 linkId=3 mask=1025 registered=1")
                        print(row % (0, 2, 1))
                        if mode != "missing-end":
                            print(row % (0 if mode == "dup-slot" else 1, 3 if mode == "world-size" else 2, 0))
                    if "--oj-cog" in sys.argv:
                        print("OpenJedaii handlers slot=%d total=0" % int(option("oj-cog")))
                    if mode != "missing-map":
                        slots = 0 if mode == "empty-map" else 2
                        summary = "OpenJedaii links worldSlots=%d references=%d" % (
                            slots, 7 if mode == "wrong-count" else int(slots > 0))
                        print(summary)
                        if mode == "dup-map":
                            print(summary)
                        if mode == "after-map":
                            print(row % (2, 3, 0))
                elif "--oj-cog" in sys.argv and mode != "no-cog":
                    slot = int(option("oj-cog"))
                    if mode == "wrong-cog":
                        slot += 1
                    ref = "OpenJedaii cog-ref slot=%d " % slot
                    header = "OpenJedaii cog slot=%d worldSlots=12 nameHex=676174652e636f67 " % slot
                    if mode == "no-refs":
                        print(header + "parameters=2 references=0")
                    else:
                        first = ref + "parameter=0 kind=thing value=559 linkId=0 mask=1025 registered=1"
                        second = ref + "parameter=2 kind=surface value=28 linkId=7 mask=0 registered=1"
                        third = ref + "parameter=3 kind=cog value=-1 linkId=-1 mask=4294967295 registered=0"
                        print(first)
                        print({"repeated-ref": first, "bad-param": second.replace("parameter=2", "parameter=4"),
                               "bad-mask": second.replace("mask=0", "mask=4294967296"),
                               "wrong-ref": second.replace("slot=%d" % slot, "slot=11"),
                               "bad-ref": second + " extra"}.get(mode, second))
                        if mode != "partial-refs":
                            print(third.replace("registered=0", "registered=1") if mode == "bad-link" else third)
                        full = header + "parameters=4 references=3"
                        print(full.replace("676174652e636f67", "123") if mode == "bad-name" else full)
                        if mode == "repeated-cog":
                            print(full)
                    total = 0 if mode == "no-refs" else (35 if mode == "many-handlers" else 1)
                    for _ in range(min(total, 32)):
                        idx = 8 if mode == "wrong-handler" else slot
                        receipt = ("OpenJedaii handler slot=%d timeMs=30907 message=6 address=0 sender=6:668 "
                                   "source=3:0 linkId=0" % idx)
                        print({"bad-time": receipt.replace("30907", "4294967296"),
                               "bad-sender": receipt.replace(":668", ":-2147483649"),
                               "bad-event": receipt + " extra"}.get(mode, receipt))
                    if mode != "no-summary":
                        reported = 3 if mode == "wrong-total" else total
                        print("OpenJedaii handlers slot=%d total=%d" % (slot, reported))
                observed = 99 if mode == "bad-camera" else int(option("oj-view"))
                camera = {"off-map": -1, "bad-camera-sector": 716}.get(mode, 72)
                player = {"moving": 71, "bad-view-sector": 716}.get(mode, 70)
                print("OpenJedaii view frame=%d camera=1 sector=%d playerSector=%d controlsDisabled=0 invisible=0 thingDisabled=1 visited=1 pos=0.5,0.5,3.25 forward=0,1,0" % (observed, camera, player))
                world = "00_cyn.cnd" if mode == "wrong-world" else name
                print("OpenJedaii world frame=1 level=%s sectors=716 surfaces=7956" % world)
                print("sithWorld.c(1): 0.300000 seconds to load %s." % name)
            if mode == "next-level":
                print("sithWorld.c(2): 0.100000 seconds to load 01_bab.cnd.")
            if mode == "joined-diagnostics":
                print("sithCog.c(2): Cog Example.COG: Bad mesh.", end="")
            print("sithCogExec.c(1): Cog example.cog: Bad thing index 2 on stack.")
            if "--input" in sys.argv and mode != "dropped":
                for line in Path(option("input")).read_text().splitlines():
                    print("input frame=" + line.split()[1][:-1], line)
                    if line.endswith("key 63 down") and mode != "ignored-save":
                        import struct
                        assert not (Path.cwd().parent / "SaveGames").exists()
                        save = user / "SaveGames" / "QUICKSAVE.nds"
                        save.parent.mkdir()
                        buf = bytearray(1188 + 64)
                        struct.pack_into("<i", buf, 0, 10 if mode == "old-save" else 13)
                        level = "01_bab.cnd" if mode == "wrong-save" else name
                        struct.pack_into("<128s", buf, 68, level.encode())
                        struct.pack_into("<I", buf, 324, 32471)
                        if mode in ("short-thumbnail", "bad-thumbnail"):
                            struct.pack_into("<i", buf, 920, 1 if mode == "short-thumbnail" else -1)
                        start = 1188
                        if mode == "good-thumbnail":
                            struct.pack_into("<i", buf, 920, 1)
                            start += 128 * 96 * 3
                        stream = struct.pack("<HIi", 1, 4, 0)
                        if mode in ("queued-save", "wrong-delay", "missing-delay", "bad-timer", "good-thumbnail", "resume-bad-clock"):
                            for delay in (129, 129, 333):
                                stream += struct.pack("<HIiiiiiH", 23, 21 if mode == "bad-timer" else 22,
                                                      delay, 47, 1, 0, 0, 1)
                        if mode == "big-block":
                            stream += struct.pack("<HI", 15, 3073) + bytes(3073)
                        if mode != "no-end":
                            stream += struct.pack("<HI", 44, 0) + bytes(16)
                        buf = buf[:1188] + bytearray(start - 1188) + stream
                        if mode.startswith("source-"):
                            import hashlib
                            digest = (hashlib.sha256(candidate.read_bytes()).hexdigest().encode()
                                      if "--file" in sys.argv else bytes(64))
                            if mode == "source-wrong":
                                digest = b"1" * 64
                            elif mode == "source-bad":
                                digest = b"!" * 64
                            buf += struct.pack("<4sI64s", b"OJLV", 65 if mode == "source-size" else 64, digest)
                        if mode == "save-link":
                            save.symlink_to(data / "cd1.gob")
                        else:
                            save.write_bytes(buf[:1188] if mode == "short-save" else buf)
                        if mode != "uncommitted-save":
                            last = str(user) + r"\SaveGames\QUICKSAVE.nds"
                            if mode == "foreign-save":
                                last = "/elsewhere/SaveGames/QUICKSAVE.nds"
                            (user / "Jones.cfg").write_text(json.dumps({"gameplay": {"lastSaveGame": last}}))
                    if line.endswith("key 66 down") and mode != "ignored-load":
                        if mode != "no-reload":
                            print("sithWorld.c(2): 0.020000 seconds to load %s." % name)
                        if mode.startswith("simulation-"):
                            count_actors = 258 if mode == "simulation-large" else 23
                            receipt = ("ojIndySave.inc(169): RESTORE: simulation frame=956 actors=%d "
                                       "sounds=2 attacks=1 projectiles=3 cart=0") % count_actors
                            print(receipt)
                            if mode == "simulation-twice":
                                print(receipt)
                        if mode == "wrong-delay":
                            print("sithGamesave.c(659): RESTORE: next task in -59550 ms")
                        if mode in ("queued-save", "double-queue", "good-thumbnail"):
                            print("sithGamesave.c(659): RESTORE: next task in 129 ms")
                        if mode == "double-queue":
                            print("sithGamesave.c(659): RESTORE: next task in 333 ms")
                        if mode == "damaged-extra":
                            print("sithGamesaveExtra.c(292): RESTORE: ignoring damaged savegame extra data.")
                        if mode != "failed-load":
                            print("sithGamesave.c(656): RESTORE: returning SUCCESS!")
                        if mode == "double-load":
                            print("sithGamesave.c(657): RESTORE: returning SUCCESS!")
            if mode == "undelivered":
                print("WARNING: Jones3D-headless: input frame=900: key 200 can't be delivered on this platform")
            if mode.startswith("finish-") or mode == "short":
                count -= 1
            state = ("cvar game.profile enhanced\nframe %d\ngameTime 31.81\n"
                     "playerPos 1.25 2 -3\nplayerSector 70\nplayerHealth 1000\n"
                     "things 2\nactiveThings 1\nthing 0 10 1.25 2 -3\n") % count
            if mode.startswith("finish-"):
                state = state.replace("playerHealth 1000", "playerHealth 0")
            if mode in ("nan", "finish-invalid"):
                state = state.replace("1.25", "nan")
            if mode == "empty":
                state = state.replace("playerSector 70", "playerSector -1")
            if mode == "bad-final-sector":
                state = state.replace("playerSector 70", "playerSector 716")
            if mode == "truncated":
                state = state.split("\nthing ")[0]
            if mode == "duplicate":
                state += "playerSector 99\n"
            if mode == "link":
                Path(option("state")).symlink_to(data / "cd1.gob")
            else:
                Path(option("state")).write_text(state)
            if mode.startswith("finish-"):
                stopped = "stopped: JonesMain_Process() returned 1 (finish requested) (frames=%d)"
                print(stopped % (count - 1 if mode == "finish-stale" else count))
                if mode == "finish-twice":
                    print(stopped % count)
                sys.exit(2 if mode == "finish-status" else 1)
            print("stopped: frame limit reached (frames=%d)" % count)
        """))
        self.binary.chmod(0o700)

    def invoke(self, args, failure=False, name="indy_run"):
        reply = self.server.handle_message({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                                            "params": {"name": name, "arguments": args}})
        self.assertIn("result", reply)
        result = reply["result"]
        self.assertEqual(result["isError"], failure, result)
        return json.loads(result["content"][0]["text"])

    move = {"frame": 900, "key": "Up", "duration": 20}

    def test_live_opening_cog_entered_requires_complete_controls(self):
        with mock.patch.object(sys, "path", [str(MCP_DIR / "tests"), *sys.path]):
            from live_indy import verify_entered

        surface = {"kind": "surface", "value": 668, "linkId": 0, "eventCandidate": True}
        event = {"messageId": 6, "senderType": 6, "senderIndex": 668, "sourceType": 3,
                 "sourceIndex": 0, "linkId": 0, "timeMs": 30907, "address": 0}
        quiet = {"references": [surface], "messages": {"items": [], "truncated": False}}
        moved = dict(quiet, messages={"items": [event], "truncated": False})
        self.assertEqual(verify_entered(quiet, moved, 668), event)
        for why, before, after in (
                ("no input effect", quiet, quiet), ("unprompted", moved, moved),
                ("incomplete control", dict(quiet, messages={"items": [], "truncated": True}), moved),
                ("incomplete step", quiet, dict(moved, messages={"items": [event], "truncated": True})),
                ("duplicate", quiet, dict(moved, messages={"items": [event, event], "truncated": False})),
                ("changed reference", quiet, dict(moved, references=[]))):
            with self.subTest(why=why), self.assertRaises(AssertionError):
                verify_entered(before, after, 668)
        for field in ("senderType", "senderIndex", "sourceType", "sourceIndex", "linkId", "messageId"):
            bad = dict(event, **{field: 2})
            with self.subTest(field=field), self.assertRaises(AssertionError):
                verify_entered(quiet, dict(moved, messages={"items": [bad], "truncated": False}), 668)
        for change in ({"kind": "thing"}, {"value": 626}, {"linkId": 42}, {"eventCandidate": False}):
            ref = [dict(surface, **change)]
            with self.subTest(change=change), self.assertRaises(AssertionError):
                verify_entered(dict(quiet, references=ref), dict(moved, references=ref), 668)

    def test_live_opening_cog_player_requires_gameplay_and_valid_indices(self):
        script = MCP_DIR / "tests" / "live_indy_player.py"
        cases = [
            (["--cog-index", "0"], "--gameplay"),
            (["--cog-links", "unused.json"], "--gameplay"),
            (["--expect-entered", "668"], "--cog-index"),
            (["--cog-index", "0", "--expect-entered", "-1"], "32-bit"),
        ]
        for options, reason in cases:
            with self.subTest(options=options):
                run = subprocess.run([sys.executable, "-B", str(script), "--player", "unused",
                                      *options], capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 2, run.stderr)
                self.assertIn("error: ", run.stderr)
                self.assertIn(reason, run.stderr.split("error: ", 1)[-1])

    def test_live_campaign_arguments(self):
        script = MCP_DIR / "tests" / "live_indy.py"
        for options in (["--compare-load"], ["--mission", "12"], ["--campaign", "--mission", "18"],
                        ["--expect-entered", "668"], ["--cog-index", "-1"], ["--cog-index", "2147483648"],
                        ["--cog-index", "15", "--expect-entered", "-1"], ["--campaign", "--cog-index", "0"],
                        ["--quicksave", "--cog-index", "15"],
                        ["--campaign", "--resume-frames", "100"],
                        ["--campaign", "--quicksave", "--resume-frames", "2"],
                        ["--campaign", "--quicksave", "--resume-frames", "17000"],
                        ["--campaign", "--quicksave", "--campaign-frames", "100", "--resume-frames", "41"]):
            with self.subTest(options=options):
                run = subprocess.run([sys.executable, "-B", str(script), "--config", str(self.config_file),
                                      *options], capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 2, run.stderr)
                self.assertIn("error:", run.stderr)

    def test_early_finish_remains_an_error_with_only_verified_state(self):
        self.fake("finish-health")
        message = self.invoke({}, failure=True)["error"]
        self.assertIn("status 1: game requested finish at frame 934 before requested frame 935", message)
        self.assertIn("health 0, player sector 70", message)
        for mode in ("finish-stale", "finish-twice", "finish-invalid", "finish-status"):
            with self.subTest(mode=mode):
                self.fake(mode)
                error = self.invoke({}, failure=True)["error"]
                self.assertIn("process exited with status", error)
                self.assertNotIn("health", error)
                self.assertNotIn("player sector", error)

    def test_run_and_diagnostics(self):
        before = {x.name: x.read_bytes() for x in self.data.iterdir()}
        doctor = self.invoke({}, name="engine_doctor")["gameRoots"]["indy"]
        self.assertTrue(doctor["valid"])
        with mock.patch.dict(os.environ, {"PRIV_TEST": "do not inherit", "DISPLAY": ":32"}):
            result = self.invoke({"keys": [self.move]})
        self.assertEqual(result["state"]["frame"], 935)
        self.assertEqual(result["state"]["playerPos"], [1.25, 2, -3])
        self.assertEqual(result["state"]["playerSector"], 70)
        self.assertEqual(result["level"], "00_cyn.cnd")
        self.assertEqual(result["eventsConfirmed"], 2)
        self.assertEqual(result["dataWarnings"], ["CD1.GOB"])
        self.assertEqual(result["cogWarnings"], 1)
        folder = Path(result["sessionDir"])
        self.assertEqual(folder.stat().st_mode & 0o777, 0o700)
        self.assertEqual((folder / "input.txt").read_text(), "frame 900: key Up down\nframe 920: key Up up\n")
        self.assertEqual(hashlib.sha256((folder / "state.txt").read_bytes()).hexdigest(), result["stateSha256"])
        self.assertEqual(hashlib.sha256(self.binary.read_bytes()).hexdigest(), result["binarySha256"])
        self.assertEqual(json.loads((folder / "result.json").read_text()), result)
        self.assertEqual({x.name: x.read_bytes() for x in self.data.iterdir()}, before)
        self.assertEqual(list(self.root.iterdir()), [self.data])

    def test_flat_root_and_cli(self):
        proc = subprocess.run([sys.executable, "-B", str(MCP_DIR / "server.py"), "--config", str(self.config_file),
                               "--indy-root", str(self.data), "--call", "indy_run", "--args", '{"frames":18}'],
                              capture_output=True, timeout=8)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        obj = json.loads(proc.stdout)
        self.assertEqual(obj["state"]["frame"], 18)
        self.assertEqual(obj["eventsConfirmed"], 0)

    def configure_test_level(self):
        path = self.base / "RED export" / "00_cyn.cnd"
        path.parent.mkdir()
        content = bytearray(1620)
        struct.pack_into("<I", content, 0, len(content))
        content[1220:1230] = b"00_cyn.cnd"
        struct.pack_into("<I", content, 1288, 3)
        content[-8:] = b"from RED"
        path.write_bytes(content)
        self.settings["indy_test_level"] = str(path)
        self.config_file.write_text(json.dumps(self.settings))
        self.server, manager, registry = create_mcp_server(load_config(["--config", str(self.config_file)]))
        self.addCleanup(registry.cleanup_all)
        self.addCleanup(manager.shutdown_all)
        return path, hashlib.sha256(content).hexdigest()

    def test_indy_level_is_explicit_and_ephemeral(self):
        path, digest = self.configure_test_level()
        self.fake("stock")
        info = self.invoke({}, name="engine_doctor")["gameRoots"]["indy"]["testLevel"]
        self.assertTrue(info["valid"])
        self.assertEqual((info["sha256"], info["bytes"]), (digest, path.stat().st_size))
        self.assertNotIn("testLevel", self.invoke({}))
        self.fake("edited")
        receipt = self.invoke({"level_sha256": digest, "keys": [self.move]})
        self.assertEqual(receipt["testLevel"], {"sha256": digest, "bytes": path.stat().st_size,
                                               "readObserved": True, "level": "00_cyn.cnd"})
        self.assertEqual(receipt["eventsConfirmed"], 2)
        folder = Path(receipt["sessionDir"])
        self.assertFalse((folder / "ndy" / "00_cyn.cnd").exists())
        self.assertEqual(json.loads((folder / "result.json").read_text()), receipt)
        self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), digest)

    def test_indy_test_level_rejects_changed_wrong_or_unconfigured_input(self):
        with mock.patch("subprocess.Popen") as launch:
            self.invoke({"level_sha256": "1" * 64}, failure=True)
            p, digest = self.configure_test_level()
            for value in (None, False, 1, "a", digest + "\n", "0" * 64, digest.upper()):
                self.invoke({"level_sha256": value}, failure=True)
            self.invoke({"indy_test_level": str(p)}, failure=True)
            raw = p.read_bytes()
            p.write_bytes(raw[:-1] + b"!")
            self.invoke({"level_sha256": digest}, failure=True)
            for off in (0, 1220, 1288):
                bad = bytearray(raw)
                bad[off] ^= 1
                p.write_bytes(bad)
                self.invoke({"level_sha256": hashlib.sha256(bad).hexdigest()}, failure=True)
            p.write_bytes(b"not a level")
            self.invoke({"level_sha256": hashlib.sha256(p.read_bytes()).hexdigest()}, failure=True)
            p.unlink()
            p.symlink_to(self.data / "cd1.gob")
            self.invoke({"level_sha256": digest}, failure=True)
            launch.assert_not_called()
        self.assertFalse(self.invoke({}, name="engine_doctor")["gameRoots"]["indy"]["testLevel"]["valid"])
        self.assertFalse(list((self.base / "sessions").glob("indy-*")))

    def test_indy_test_level_stays_outside_the_install_and_sessions(self):
        source, digest = self.configure_test_level()
        for parent in (self.data, self.base / "sessions"):
            parent.mkdir(exist_ok=True, mode=0o700)
            copy = parent / "00_cyn.cnd"
            copy.write_bytes(source.read_bytes())
            config = load_config(["--config", str(self.config_file), "--indy-test-level", str(copy)])
            self.server, manager, registry = create_mcp_server(config)
            self.addCleanup(registry.cleanup_all)
            self.addCleanup(manager.shutdown_all)
            with self.subTest(parent=parent):
                info = self.invoke({}, name="engine_doctor")["gameRoots"]["indy"]["testLevel"]
                self.assertFalse(info["valid"])
                self.assertIn("outside the game and session", info["error"])
                with mock.patch("subprocess.Popen") as launch:
                    self.invoke({"level_sha256": digest}, failure=True)
                    launch.assert_not_called()
                self.assertEqual(hashlib.sha256(copy.read_bytes()).hexdigest(), digest)

    def test_indy_test_level_does_not_confuse_a_stock_fallback_with_a_read(self):
        path, digest = self.configure_test_level()
        for mode in ("normal", "next-level", "exit-edited", "rewrite"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.invoke({"level_sha256": digest}, failure=True)
                sessions = self.base / "sessions"
                self.assertFalse(list(sessions.glob("indy-*/ndy/00_cyn.cnd")))
                self.assertFalse(list(sessions.glob("indy-*/result.json")))
                self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), digest)

    def test_indy_test_level_cli(self):
        path, digest = self.configure_test_level()
        self.fake("edited")
        proc = subprocess.run([sys.executable, "-B", str(MCP_DIR / "server.py"),
                               "--indy-test-level", str(path), "--config", str(self.config_file),
                               "--call", "indy_run", "--args", json.dumps({"level_sha256": digest})],
                              capture_output=True, timeout=8)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(json.loads(proc.stdout)["testLevel"]["sha256"], digest)

    def test_bad_requests_do_not_launch(self):
        move = self.move
        with mock.patch("subprocess.Popen") as launch:
            for args in ({"binary": "other"}, {"indy_root": str(self.root)}, {"cmd": "exit"},
                         {"frames": True}, {"frames": 100000}, {"step_ms": 0}, {"timeout_seconds": 999},
                         {"keys": None}, {"keys": [move] * 65}, {"keys": ["Up"]}, {"keys": [dict(move, key="Up\n")]},
                         {"keys": [dict(move, frame=-1)]}, {"keys": [dict(move, duration=0)]},
                         {"keys": [dict(move, key="42")]}, {"keys": [dict(move, cmd=True)]},
                         {"keys": [move, dict(move, frame=910)]}, {"keys": [move], "frames": 920}):
                with self.subTest(args=str(args)[:65]):
                    self.invoke(args, failure=True)
            launch.assert_not_called()

    def test_ambiguous_and_symlinked_installations(self):
        with mock.patch("subprocess.Popen") as launch:
            alias = self.data / "Cd1.GOB"
            alias.write_bytes(b"ambiguous")
            if not alias.samefile(self.data / "cd1.gob"):
                self.invoke({}, failure=True)
                alias.unlink()
            cd = self.data / "cd1.gob"
            cd.unlink()
            self.invoke({}, failure=True)
            cd.symlink_to(self.data / "Jones3D.GOB")
            self.invoke({}, failure=True)
            cd.unlink()
            cd.write_bytes(bytes(40))
            self.invoke({}, failure=True)
            launch.assert_not_called()
        self.assertFalse(self.invoke({}, name="engine_doctor")["gameRoots"]["indy"]["valid"])
        with self.assertRaisesRegex(ValueError, "sessions_dir"):
            load_config(["--config", str(self.config_file), "--sessions-dir", str(self.root / "sessions")])
        self.assertFalse((self.root / "sessions").exists())

    def test_refuse_unreliable_runs(self):
        for mode in ("dropped", "undelivered", "exit", "nan", "short", "empty", "truncated", "link",
                     "duplicate", "wrong-root", "large"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.invoke({"keys": [self.move]}, failure=True)

    def integrated(self, mode="normal", *, module=True):
        self.fake(mode)
        self.settings["binary"] = str(self.binary)
        if module:
            path = self.base / "indy" / "OpenJedaii-Indy-headless"
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(b"simulated module")
            path.chmod(0o700)
        self.config_file.write_text(json.dumps(self.settings))
        self.server, manager, registry = create_mcp_server(load_config(["--config", str(self.config_file)]))
        self.addCleanup(registry.cleanup_all)
        self.addCleanup(manager.shutdown_all)

    def test_integrated_inspection_without_game_module(self):
        self.integrated(module=False)
        doctor = self.invoke({}, name="engine_doctor")["gameRoots"]["indy"]
        self.assertFalse(doctor["valid"])
        self.assertTrue(doctor["nativeInspection"])
        self.invoke({}, failure=True)
        stock = self.invoke({"list_levels": True}, name="indy_inspect")
        self.assertEqual(stock["levels"], [{"level": "01_bab.cnd"}])
        bank = self.invoke({"shared": True, "material": 324}, name="indy_inspect")
        self.assertEqual(bank["level"], "jones3dstatic.cnd")
        selection = {"level": "01_BAB.CND", "surface": 626, "material": 111, "route": [72, 70]}
        result = self.invoke(selection, name="indy_inspect")
        self.assertEqual(result["level"], "01_bab.cnd")
        path, first = self.configure_test_level()
        self.invoke(dict(selection, level_sha256=first), failure=True, name="indy_inspect")
        data = path.read_bytes().replace(b"00_cyn.cnd", b"01_BAB.cnd")
        path.write_bytes(data)
        sha = hashlib.sha256(data).hexdigest()
        result = self.invoke(dict(selection, level_sha256=sha), name="indy_inspect")
        self.assertTrue(result["testLevel"]["readObserved"])
        self.assertEqual(result["testLevel"]["sha256"], sha)
        self.assertFalse((Path(result["sessionDir"]) / "candidate" / "01_bab.cnd").exists())
        self.assertEqual(path.read_bytes(), data)

    def test_joined_cog_diagnostics(self):
        self.integrated(mode="joined-diagnostics")
        report = self.invoke({})
        self.assertEqual(report["cogWarnings"], 2)
        self.assertEqual(report["cogWarningsByScript"], {"example.cog": 2})

    def test_integrated_file_requires_game_read_after_preflight(self):
        path, sha = self.configure_test_level()
        self.integrated()
        report = self.invoke({"level_sha256": sha, "surface": 626})
        self.assertTrue(report["testLevel"]["gameRead"])
        self.assertTrue(report["testLevel"]["readObserved"])
        for mode in ("preflight-only", "no-file-access"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.invoke({"level_sha256": sha}, failure=True)
        self.assertFalse(list((self.base / "sessions").glob("indy-*/candidate/*.cnd")))
        self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), sha)

    def test_capture_and_live_binding(self):
        self.integrated()
        args = {"level": "01_bab.cnd", "surface": 626, "capture_frame": 5, "frames": 6}
        reply = self.server.handle_message({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                                            "params": {"name": "indy_run", "arguments": args}})["result"]
        self.assertFalse(reply["isError"], reply)
        text, image = reply["content"]
        result = json.loads(text["text"])
        self.assertEqual(result["backend"], "integrated-headless")
        self.assertEqual(result["moduleSha256"], hashlib.sha256(b"simulated module").hexdigest())
        self.assertEqual(result["world"]["level"], args["level"])
        self.assertEqual(result["world"]["surface"], {"frame": 5, "index": 626, "material": 111,
                                                      "width": 128, "height": 128, "cels": 1, "cel": -1,
                                                      "name": "a.mat"})
        self.assertEqual(image["mimeType"], "image/png")
        png = base64.b64decode(image["data"], validate=True)
        self.assertEqual(png, Path(result["capture"]["pngPath"]).read_bytes())
        self.assertEqual(hashlib.sha256(png).hexdigest(), result["capture"]["pngSha256"])
        self.assertEqual(result["view"]["camera"], 1)
        self.assertEqual(result["view"]["frame"], 5)
        self.assertTrue(result["view"]["surfaceVisited"])
        self.assertTrue(result["view"]["thingDisabled"])
        self.assertFalse(result["view"]["invisible"])
        self.assertEqual(result["cogWarningsByScript"], {"example.cog": 1})
        self.assertEqual(result["otherCogWarnings"], 0)
        self.assertEqual(result["capture"]["frame"], 5)
        self.assertEqual(result["state"]["frame"], 6)
        folder = Path(result["sessionDir"])
        self.assertEqual(json.loads((folder / "result.json").read_text()), result)
        self.assertEqual(self.invoke({"surface": 0})["world"]["surface"]["frame"], 1)

    def test_look_key_is_named_and_confirmed(self):
        self.integrated()
        tools = self.server.handle_message({"jsonrpc": "2.0", "id": 1, "method": "tools/list"})["result"]["tools"]
        spec = next(t for t in tools if t["name"] == "indy_run")
        names = spec["inputSchema"]["properties"]["keys"]["items"]["properties"]["key"]["enum"]
        self.assertIn("Insert", names)
        self.assertNotIn("210", names)
        keys = [{"frame": 900, "key": "Down", "duration": 3},
                {"frame": 914, "key": "Insert", "duration": 2}]
        result = self.invoke({"frames": 965, "keys": keys})
        self.assertEqual(result["eventsConfirmed"], 4)
        self.assertEqual((Path(result["sessionDir"]) / "input.txt").read_text().splitlines(), [
            "frame 900: key Down down", "frame 903: key Down up",
            "frame 914: key 210 down", "frame 916: key 210 up"])
        self.fake("dropped")
        self.invoke({"keys": keys}, failure=True)

    def test_look_does_not_accept_arbitrary_key_numbers(self):
        self.integrated()
        with mock.patch("subprocess.Popen") as launch:
            for key in (210, "210", "0xd2", "Insert 1", "Insert\n", "Insert "):
                with self.subTest(key=key):
                    self.invoke({"keys": [{"frame": 0, "key": key, "duration": 2}]}, failure=True)
            launch.assert_not_called()

    save = {"frame": 955, "key": "F5", "duration": 2}
    restore = {"frame": 1010, "key": "F8", "duration": 2}

    def test_quicksave_receipt_and_quickload(self):
        self.integrated()
        # The runtime migrates ../SaveGames. Keep even a matching old file out.
        legacy = self.base / "sessions" / "SaveGames" / "QUICKSAVE.nds"
        legacy.parent.mkdir(parents=True, exist_ok=True)
        legacy.write_bytes(b"existing player's save")
        for actions in ([self.save], [self.save, self.restore]):
            with self.subTest(keys=actions):
                result = self.invoke({"frames": 1040, "keys": actions})
                folder = Path(result["sessionDir"])
                self.assertEqual(result["eventsConfirmed"], len(actions) * 2)
                self.assertEqual((folder / "input.txt").read_text().splitlines(), [
                    "frame 955: key 63 down", "frame 957: key 63 up",
                    "frame 1010: key 66 down", "frame 1012: key 66 up"][:2 * len(actions)])
                name = "user/SaveGames/QUICKSAVE.nds"
                save = (folder / name).read_bytes()
                self.assertEqual(result["quickSave"], {
                    "file": name, "level": "00_cyn.cnd", "version": 13, "gameTimeMs": 32471,
                    "resume": {"session": folder.parent.name, "sha256": hashlib.sha256(save).hexdigest()},
                    "bytes": len(save), "sha256": hashlib.sha256(save).hexdigest(),
                    "saveKeyFrame": 955, "loadKeyFrame": 1010 if len(actions) == 2 else None,
                    "restored": len(actions) == 2, "savedTaskDelaysMs": [], "nextTaskDelayMs": None})
                self.assertEqual(json.loads((folder / "result.json").read_text()), result)
        self.assertEqual(legacy.read_bytes(), b"existing player's save")
        self.assertNotIn("quickSave", self.invoke({}))

    def test_resume_from_verified_save_can_make_an_independent_save(self):
        self.integrated("queued-save")
        first = self.invoke({"level": "01_bab.cnd", "frames": 1040, "keys": [self.save]})
        info = first["quickSave"]
        source = Path(first["sessionDir"]) / info["file"]
        before = source.read_bytes()
        args = {"level": "01_bab.cnd", "resume": info["resume"], "frames": 1040}
        again = self.invoke(args)
        self.assertNotIn("quickSave", again)
        self.assertEqual(again["eventsConfirmed"], 0)
        self.assertNotEqual(again["sessionDir"], first["sessionDir"])
        receipt = again["loadedSave"]
        self.assertTrue(receipt["restored"] and receipt["readObserved"])
        self.assertEqual(receipt["session"], info["resume"]["session"])
        self.assertEqual(receipt["sha256"], info["sha256"])
        self.assertEqual(receipt["nextTaskDelayMs"], 129)
        self.assertEqual(receipt["restoredSimulation"]["frame"], 956)
        for actions in ([self.save], [self.save, self.restore]):
            branch = self.invoke({**args, "keys": actions})
            self.assertEqual(branch["loadedSave"], receipt)
            self.assertNotEqual(branch["quickSave"]["resume"]["session"], info["resume"]["session"])
            self.assertEqual(branch["quickSave"]["restored"], len(actions) == 2)
            self.assertEqual(branch["quickSave"]["nextTaskDelayMs"], 129 if len(actions) == 2 else None)
            chained = self.invoke({**args, "resume": branch["quickSave"]["resume"]})
            self.assertEqual(chained["loadedSave"]["session"], branch["quickSave"]["resume"]["session"])
        self.assertEqual(source.read_bytes(), before)
        self.assertFalse(list((self.base / "sessions").glob("indy-*/play/checkpoint/*.nds")))

    def test_resume_checks_read_and_game_confirmation_even_without_keys(self):
        for mode in ("resume-no-read", "resume-changed", "resume-ignored", "resume-bad-clock",
                     "resume-damaged", "resume-duplicate", "resume-exit"):
            with self.subTest(mode=mode):
                self.integrated(mode)
                first = self.invoke({"frames": 1040, "keys": [self.save]})
                source = Path(first["sessionDir"]) / first["quickSave"]["file"]
                before = source.read_bytes()
                self.invoke({"resume": first["quickSave"]["resume"]}, failure=True)
                self.assertEqual(source.read_bytes(), before)
                self.assertFalse(list((self.base / "sessions").glob("indy-*/play/checkpoint/*.nds")))

    def test_quicksave_records_and_checks_cnd_identity(self):
        path, digest = self.configure_test_level()
        request = {"frames": 1040, "keys": [self.save]}
        self.integrated("source-present")
        for fields, source in (({}, {"kind": "stock"}),
                               ({"level_sha256": digest}, {"kind": "file", "sha256": digest})):
            with self.subTest(source=source):
                save = self.invoke({**request, **fields})["quickSave"]
                self.assertEqual(save["levelSource"], source)
                again = self.invoke({"resume": save["resume"], **fields})
                self.assertEqual(again["loadedSave"]["levelSource"], source)
        for mode in ("source-wrong", "source-bad", "source-size"):
            with self.subTest(mode=mode):
                self.integrated(mode)
                self.invoke(request, failure=True)
                self.invoke({**request, "level_sha256": digest}, failure=True)
        self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), digest)

    def test_resume_requires_original_stock_or_identical_approved_edit(self):
        self.integrated()
        path, digest = self.configure_test_level()
        opts = {"frames": 1040, "keys": [self.save]}
        stock = self.invoke(opts)["quickSave"]["resume"]
        edited = self.invoke({**opts, "level_sha256": digest})["quickSave"]["resume"]
        again = self.invoke({"resume": edited, "level_sha256": digest, "surface": 626})
        self.assertEqual(again["loadedSave"]["sha256"], edited["sha256"])
        self.assertTrue(again["testLevel"]["readObserved"] and again["testLevel"]["gameRead"])
        self.assertEqual(again["world"]["surface"]["material"], 111)
        with mock.patch("subprocess.Popen") as launch:
            self.invoke({"resume": stock, "level_sha256": digest}, failure=True)
            self.invoke({"resume": edited}, failure=True)
            other = bytearray(path.read_bytes())
            other[1389] ^= 1
            path.write_bytes(other)
            self.invoke({"resume": edited, "level_sha256": digest}, failure=True)
            self.invoke({"resume": edited, "level_sha256": hashlib.sha256(other).hexdigest()}, failure=True)
            launch.assert_not_called()

    def test_resume_rejects_unverified_selection_before_launch(self):
        self.integrated()
        first = self.invoke({"frames": 1040, "keys": [self.save]})
        folder = Path(first["sessionDir"])
        token = first["quickSave"]["resume"]
        source = folder / first["quickSave"]["file"]
        with mock.patch("subprocess.Popen") as launch:
            for value in (None, False, 1, [], {}, str(source), {**token, "path": str(source)},
                          {**token, "session": "../" + token["session"]}, {**token, "session": "indy-________"},
                          {**token, "session": None}, {**token, "sha256": "a" * 64}, {**token, "sha256": 7}):
                with self.subTest(value=value):
                    self.invoke({"resume": value}, failure=True)
            self.invoke({"resume": token, "level": "01_bab.cnd"}, failure=True)
            receipt = folder / "result.json"
            for key, value in (("level", None), ("testLevel", None), ("ok", False),
                               ("moduleSha256", "1" * 64), ("binarySha256", "2" * 64),
                               ("archiveBytes", {}), ("sessionDir", str(self.base))):
                receipt.write_text(json.dumps({**first, key: value}))
                self.invoke({"resume": token}, failure=True)
            receipt.write_text(json.dumps(first))
            data = source.read_bytes()
            source.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
            self.invoke({"resume": token}, failure=True)
            source.unlink()
            self.invoke({"resume": token}, failure=True)
            replacement = self.base / "outside.nds"
            replacement.write_bytes(data)
            source.symlink_to(replacement)
            self.invoke({"resume": token}, failure=True)
            source.unlink()
            source.write_bytes(data)
            folder.rename(folder.with_name("previous"))
            folder.symlink_to(folder.with_name("previous"), target_is_directory=True)
            self.invoke({"resume": token}, failure=True)
            launch.assert_not_called()

    def test_quicksave_reports_applied_simulation_records(self):
        self.integrated()
        args = {"frames": 1040, "keys": [self.save, self.restore]}
        self.fake("simulation-good")
        result = self.invoke(args)
        self.assertEqual(result["quickSave"]["restoredSimulation"], {
            "frame": 956, "actors": 23, "sounds": 2, "delayedAttacks": 1,
            "projectileOwners": 3, "minecart": False})
        for mode in ("simulation-large", "simulation-twice"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.assertIn("simulation restore", self.invoke(args, failure=True)["error"])

    def test_quicksave_includes_restored_queue_delay_when_available(self):
        self.integrated()
        for mode in ("queued-save", "good-thumbnail"):
            self.fake(mode)
            for actions in ([self.save], [self.save, self.restore]):
                with self.subTest(mode=mode, keys=actions):
                    receipt = self.invoke({"frames": 1040, "keys": actions})["quickSave"]
                    self.assertEqual(receipt["savedTaskDelaysMs"], [129, 129, 333])
                    self.assertEqual(receipt["nextTaskDelayMs"], 129 if len(actions) == 2 else None)

    def test_quicksave_uses_the_staged_level_and_reports_named_keys(self):
        self.integrated()
        tools = self.server.handle_message({"jsonrpc": "2.0", "id": 1, "method": "tools/list"})["result"]["tools"]
        spec = next(t for t in tools if t["name"] == "indy_run")
        names = spec["inputSchema"]["properties"]["keys"]["items"]["properties"]["key"]["enum"]
        self.assertTrue({"F5", "F8"} <= set(names))
        self.assertFalse({"63", "66"} & set(names))
        path, digest = self.configure_test_level()
        result = self.invoke({"level_sha256": digest, "frames": 1040, "keys": [self.save, self.restore]})
        self.assertTrue(result["quickSave"]["restored"])
        self.assertTrue(result["testLevel"]["gameRead"] and result["testLevel"]["readObserved"])
        self.assertFalse((Path(result["sessionDir"]) / "candidate" / "00_cyn.cnd").exists())
        self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), digest)

    def test_quicksave_requires_a_completed_save_and_requested_restore(self):
        self.integrated()
        for mode in ("ignored-save", "old-save", "wrong-save", "short-save", "save-link",
                     "short-thumbnail", "bad-thumbnail",
                     "uncommitted-save", "foreign-save", "ignored-load", "failed-load",
                     "no-reload", "double-load", "dropped", "double-queue", "damaged-extra",
                     "wrong-delay", "missing-delay", "bad-timer", "big-block", "no-end"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.invoke({"frames": 1040, "keys": [self.save, self.restore]}, failure=True)

    def test_quicksave_fails_before_launch_for_invalid_sequences_or_legacy_engine(self):
        with mock.patch("subprocess.Popen") as launch:
            self.invoke({"frames": 1040, "keys": [self.save]}, failure=True)
            self.integrated()
            for actions in ([self.restore], [self.save, dict(self.restore, frame=957)],
                            [self.save, dict(self.save, frame=970)],
                            [self.save, self.restore, dict(self.restore, frame=1020)],
                            [dict(self.save, key="63")], [dict(self.save, key="66")]):
                with self.subTest(keys=actions):
                    self.invoke({"frames": 1040, "keys": actions}, failure=True)
            launch.assert_not_called()

    def test_opening_cog_reports_the_observed_slot_and_event_masks(self):
        self.integrated()
        self.assertNotIn("openingCog", self.invoke({}))
        run = self.invoke({"level": "09_olv.cnd", "cog_index": 0, "surface": 626})
        self.assertEqual(run["openingCog"], {
            "slot": 0, "worldSlots": 12, "script": "gate.cog", "parameterCount": 4,
            "messages": {"total": 1, "truncated": False, "items": [
                {"timeMs": 30907, "messageId": 6, "address": 0, "senderType": 6,
                 "senderIndex": 668, "sourceType": 3, "sourceIndex": 0, "linkId": 0},
            ]},
            "references": [
                {"parameter": 0, "kind": "thing", "value": 559, "linkId": 0, "mask": 1025,
                 "registered": True, "eventCandidate": True},
                {"parameter": 2, "kind": "surface", "value": 28, "linkId": 7, "mask": 0,
                 "registered": True, "eventCandidate": False},
                {"parameter": 3, "kind": "cog", "value": -1, "linkId": -1, "mask": 4294967295,
                 "registered": False, "eventCandidate": False},
            ],
        })
        self.assertEqual(run["world"]["surface"]["index"], 626)
        self.fake("no-refs")
        empty = self.invoke({"cog_index": 11})["openingCog"]
        self.assertEqual(empty["references"], [])
        self.assertEqual(empty["messages"], {"total": 0, "truncated": False, "items": []})
        self.invoke({"cog_index": 12}, failure=True)

    def test_opening_cog_bounds_the_handler_trace_and_checks_totals(self):
        self.integrated("many-handlers")
        events = self.invoke({"cog_index": 2})["openingCog"]["messages"]
        self.assertEqual(events["total"], 35)
        self.assertEqual(len(events["items"]), 32)
        self.assertTrue(events["truncated"])
        for mode in ("no-summary", "wrong-total", "wrong-handler", "bad-time", "bad-sender", "bad-event"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.invoke({"cog_index": 2}, failure=True)

    def test_opening_cog_links_write_a_checked_session_file(self):
        self.integrated()
        run = self.invoke({"cog_links": True, "cog_index": 1, "level": "09_olv.cnd"})
        receipt = run["cogLinks"]
        path = Path(run["sessionDir"]) / "cog-links.json"
        raw = path.read_bytes()
        self.assertEqual(receipt, {"file": path.name, "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest(),
                                   "worldSlots": 2, "references": 1, "registered": 1, "eventCandidates": 1})
        graph = json.loads(raw)
        self.assertEqual(graph["version"], 1)
        self.assertEqual(graph["level"], "09_olv.cnd")
        self.assertEqual(graph["moduleSha256"], run["moduleSha256"])
        self.assertEqual(graph["binarySha256"], run["binarySha256"])
        self.assertIsNone(graph["levelSha256"])
        self.assertEqual([s["slot"] for s in graph["instances"]], [0, 1])
        self.assertEqual(graph["instances"][0]["references"][0]["value"], 17)
        self.assertEqual(graph["instances"][1], {k: v for k, v in run["openingCog"].items() if k != "messages"})
        self.assertEqual(run["openingCog"]["messages"]["total"], 0)
        self.assertNotIn("cogLinks", self.invoke({"cog_links": False}))
        self.fake("empty-map")
        empty = self.invoke({"cog_links": True})
        self.assertNotIn("openingCog", empty)
        self.assertEqual(empty["cogLinks"]["worldSlots"], 0)
        self.assertEqual(empty["cogLinks"]["references"], 0)
        self.invoke({"cog_links": True, "cog_index": 0}, failure=True)

    def test_opening_cog_links_compare_with_red_pages(self):
        self.integrated()
        run = self.invoke({"cog_links": True})
        session = Path(run["sessionDir"])
        digest = run["cogLinks"]["sha256"]
        instance = {"record": "instance", "status": "typed", "cog": 0, "script": "GATE.cog",
                    "actualParameters": 1, "expectedParameters": 1}
        binding = {"record": "binding", "cog": 0, "parameter": 0, "kind": "thing", "index": 17,
                   "status": "level", "effectiveLinkId": 3, "effectiveMask": 1025, "eventLinkCandidate": True}
        common = {"ok": True, "command": "cog-links", "schemaVersion": 1, "textEncoding": "ascii-byte-escape-v1",
                  "inputSha256": "a" * 64, "archiveSha256": ["b" * 64], "bindingResourceRevision": "c" * 64,
                  "placedCogs": 1, "typedInstances": 1, "resolvedReferences": 1, "nullReferences": 0,
                  "invalidReferences": 0, "uncheckedReferences": 0, "candidateEventLinks": 1, "total": 2}
        first = dict(common, offset=0, nextOffset=1, items=[instance])
        end = dict(common, offset=1, nextOffset=None, items=[binding])

        def compare(pages, expected, sha=digest):
            red = session / "red.json"
            red.write_text(json.dumps(pages), encoding="utf-8")
            run = subprocess.run([sys.executable, "-B", str(MCP_DIR / "compare_indy_links.py"),
                                  "--game", str(session / "cog-links.json"), "--sha256", sha,
                                  "--red", str(red)], capture_output=True, text=True, timeout=8)
            self.assertEqual(run.returncode, expected, (run.stdout, run.stderr))
            result = json.loads(run.stdout)
            self.assertEqual(result["ok"], expected == 0)
            return result

        good = compare([first, end], 0)
        self.assertEqual((good["matchedReferences"], good["extraWorldSlots"]), (1, 1))
        self.assertEqual(good["status"], "match")
        self.assertFalse(good["handlerDeliveryVerified"])
        mismatch = compare([first, dict(end, items=[dict(binding, index=18)])], 1)
        self.assertEqual(mismatch["status"], "mismatch")
        self.assertEqual(mismatch["differences"][0]["parameter"], 0)
        self.assertEqual(mismatch["differences"][0]["cog"], 0)
        compare([first, dict(end, items=[dict(binding, effectiveMask=3)])], 1)
        compare([dict(first, items=[dict(instance, script="wrong.cog")]), end], 1)
        unknown = dict(instance, status="incomplete", expectedParameters=None)
        skipped = dict(common, total=1, offset=0, nextOffset=None, items=[unknown], typedInstances=0,
                       resolvedReferences=0, candidateEventLinks=0)
        partial = compare(skipped, 3)
        self.assertEqual(partial["status"], "partial")
        self.assertEqual((partial["untypedInstances"], partial["untypedReferences"]), (1, 1))
        self.assertEqual(partial["untyped"][0], {"cog": 0, "script": "GATE.cog", "status": "incomplete",
                                                 "references": 1})
        issue = {"code": "duplicateSymbol", "line": 37, "total": 2}
        precise = compare(dict(skipped, items=[dict(unknown, schemaIssue=issue)]), 3)
        self.assertEqual(precise["untyped"][0]["schemaIssue"], issue)
        self.assertEqual((good["positionalOnlyInstances"], good["positionalOnlyReferences"]), (0, 0))
        read_only = dict(instance, positionalOnly=True, schemaIssue=issue)
        positional = dict(first, items=[read_only], positionalOnlyInstances=1)
        tail = dict(end, positionalOnlyInstances=1)
        checked = compare([positional, tail], 0)
        self.assertEqual((checked["positionalOnlyInstances"], checked["positionalOnlyReferences"]), (1, 1))
        self.assertEqual(checked["positionalOnly"], [
            {"cog": 0, "script": "GATE.cog", "references": 1, "schemaIssue": issue}])
        self.assertEqual(checked["untypedInstances"], 0)
        self.assertFalse(checked["handlerDeliveryVerified"])
        mismatch = compare([positional, dict(tail, items=[dict(binding, index=18)])], 1)
        self.assertEqual(mismatch["differences"][0]["parameter"], 0)
        for bad in (dict(positional, positionalOnlyInstances=0),
                    dict(positional, items=[dict(instance, positionalOnly=True)]),
                    dict(positional, items=[dict(read_only, positionalOnly=1)]),
                    dict(positional, items=[dict(read_only, schemaIssue=dict(issue, line=0))]),
                    dict(positional, items=[dict(read_only, status="incomplete")]),
                    dict(positional, items=[dict(instance, schemaIssue=issue)])):
            compare([bad, tail], 2)
        compare([positional, end], 2)
        compare([positional, dict(tail, positionalOnlyInstances=True)], 2)
        for pages in ([first], [end, first], [first, first], [first, dict(end, inputSha256="d" * 64)],
                      [first, dict(end, archiveSha256=["e" * 64])], [first, dict(end, items=[])],
                      [first, dict(end, items=[dict(binding, eventLinkCandidate=1)])], []):
            with self.subTest(rows=len(pages)):
                compare(pages, 2)
        compare([first, end], 2, sha="0" * 64)
        wrong = json.loads((session / "cog-links.json").read_text(encoding="utf-8"))
        wrong["instances"][1]["slot"] = 0
        raw = json.dumps(wrong).encode()
        (session / "cog-links.json").write_bytes(raw)
        compare([first, end], 2, sha=hashlib.sha256(raw).hexdigest())

    def test_indy_comparison_distinguishes_repeated_slots_and_zero_mask_registration(self):
        import compare_indy_links as links

        common = {"record": "binding", "cog": 0, "kind": "thing", "symbol": "latch", "status": "level",
                  "effectiveLinkId": 4, "effectiveMask": 1025, "eventLinkCandidate": True}
        first = dict(common, parameter=0, index=17, line=2)
        second = dict(common, parameter=1, index=21, line=3)
        masked = dict(common, parameter=2, index=32, line=4, effectiveMask=0, eventLinkCandidate=False)
        placement = {"record": "instance", "status": "typed", "cog": 0, "script": "gate.cog",
                     "actualParameters": 3, "expectedParameters": 3, "positionalOnly": True,
                     "schemaIssue": {"code": "duplicateSymbol", "line": 3, "total": 2}}
        red = {"ok": True, "command": "cog-links", "schemaVersion": 1, "textEncoding": "ascii-byte-escape-v1",
               "inputSha256": "a" * 64, "archiveSha256": ["b" * 64], "bindingResourceRevision": "c" * 64,
               "placedCogs": 1, "typedInstances": 1, "positionalOnlyInstances": 1, "resolvedReferences": 3,
               "nullReferences": 0, "invalidReferences": 0, "uncheckedReferences": 0, "candidateEventLinks": 2,
               "offset": 0, "nextOffset": None, "total": 4, "items": [placement, first, second, masked]}
        ref = {"kind": "thing", "linkId": 4, "mask": 1025, "registered": True, "eventCandidate": True}
        refs = [dict(ref, parameter=0, value=17), dict(ref, parameter=1, value=21),
                dict(ref, parameter=2, value=32, mask=0, eventCandidate=False)]
        game = {"version": 1, "level": "test.cnd", "binarySha256": "d" * 64, "moduleSha256": "e" * 64,
                "levelSha256": None, "registered": 3, "eventCandidates": 2, "worldSlots": 1, "references": 3,
                "instances": [{"slot": 0, "worldSlots": 1, "script": "gate.cog", "parameterCount": 3,
                               "references": refs}]}
        good = links.compare(red, game)
        self.assertTrue(good["ok"])
        self.assertEqual(good["positionalOnlyReferences"], 3)
        self.assertEqual((good["matchedRegistrations"], good["matchedEventCandidates"]), (3, 2))

        # Identical names, values and flags as a set. Only the two positions changed.
        swap = dict(red, items=[placement, dict(first, index=21), dict(second, index=17), masked])
        mismatch = links.compare(swap, game)
        self.assertEqual(mismatch["status"], "mismatch")
        self.assertEqual([r["parameter"] for r in mismatch["differences"]], [0, 1])
        self.assertEqual(mismatch["matchedRegistrations"], 1)
        with self.assertRaises(ValueError):
            links.compare(dict(red, items=[placement, first, first, masked]), game)

        # The zero mask suppresses candidacy but does not suppress insertion.
        refs[2]["registered"] = False
        mismatch = links.compare(red, dict(game, registered=2))
        self.assertEqual(mismatch["differenceCount"], 1)
        delta = mismatch["differences"][0]
        self.assertEqual(delta["parameter"], 2)
        self.assertTrue(delta["red"]["registered"])
        self.assertFalse(delta["game"]["registered"])
        self.assertFalse(delta["game"]["eventCandidate"])

    def test_opening_cog_links_reject_partial_and_inconsistent_maps(self):
        self.integrated()
        for mode in ("missing-end", "dup-slot", "world-size", "missing-map", "wrong-count", "dup-map", "after-map"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.invoke({"cog_links": True}, failure=True)
        self.fake("old-module")
        self.assertIn("--oj-cog-links", self.invoke({"cog_links": True}, failure=True)["error"])

    def test_opening_cog_explains_an_older_module(self):
        self.integrated("old-module")
        self.assertIn("--oj-cog", self.invoke({"cog_index": 0}, failure=True)["error"])
        self.assertNotIn("openingCog", self.invoke({}))

    def test_opening_cog_requires_a_complete_unambiguous_sample(self):
        self.integrated()
        for mode in ("no-cog", "wrong-cog", "partial-refs", "repeated-ref", "wrong-ref",
                     "bad-name", "bad-param", "bad-mask", "bad-link", "bad-ref", "repeated-cog"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.invoke({"cog_index": 2}, failure=True)

    def test_opening_cog_requires_fresh_integrated_gameplay(self):
        with mock.patch("subprocess.Popen") as launch:
            self.invoke({"cog_index": 0}, failure=True)
            self.invoke({"cog_links": True}, failure=True)
            self.integrated()
            for flag in (1, None, "true", [], {}):
                self.invoke({"cog_links": flag}, failure=True)
            self.invoke({"cog_index": 0}, name="indy_inspect", failure=True)
            for index in (True, None, -1, 1.25, "2", 2**31):
                self.invoke({"cog_index": index}, failure=True)
            token = {"session": "indy-12345678", "sha256": "a" * 64}
            self.invoke({"cog_links": True, "resume": token}, failure=True)
            error = self.invoke({"cog_index": 0, "resume": token}, failure=True)
            self.assertIn("fresh level", error["error"])
            launch.assert_not_called()
        tools = self.server.handle_message({"jsonrpc": "2.0", "id": 1, "method": "tools/list"})["result"]["tools"]
        fields = {t["name"]: t["inputSchema"]["properties"] for t in tools if t["name"].startswith("indy_")}
        self.assertEqual(fields["indy_run"]["cog_links"]["type"], "boolean")
        self.assertNotIn("cog_links", fields["indy_inspect"])
        self.assertNotIn("cog_index", fields["indy_inspect"])
        self.assertEqual(fields["indy_run"]["cog_index"]["minimum"], 0)
        self.assertEqual(fields["indy_run"]["cog_index"]["maximum"], 2**31 - 1)

    def test_camera_and_player_can_occupy_different_sectors(self):
        self.integrated()
        result = self.invoke({})
        self.assertEqual(result["view"]["sector"], 72)
        self.assertEqual(result["view"]["playerSector"], result["state"]["playerSector"])
        self.fake("off-map")
        self.assertEqual(self.invoke({})["view"]["sector"], -1)

    def test_player_sector_consistency_depends_on_sample_time(self):
        self.integrated("moving")
        earlier = self.invoke({"capture_frame": 5, "frames": 6})
        self.assertEqual(earlier["view"]["playerSector"], 71)
        self.assertEqual(earlier["state"]["playerSector"], 70)
        for args in ({"frames": 6}, {"frames": 6, "capture_frame": 6}):
            with self.subTest(args=args):
                self.invoke(args, failure=True)

    def test_integrated_rejects_sectors_outside_the_live_world(self):
        self.integrated()
        for mode in ("bad-camera-sector", "bad-view-sector", "bad-final-sector"):
            with self.subTest(mode=mode):
                self.fake(mode)
                self.invoke({"capture_frame": 5, "frames": 6}, failure=True)

    def test_integrated_rejects_unreliable_observations(self):
        for mode in ("missed", "wrong-probe", "wrong-world", "bad-camera", "damaged-bmp", "linked-bmp"):
            with self.subTest(mode=mode):
                self.integrated(mode)
                self.invoke({"capture_frame": 3, "surface": 626, "level": "01_bab.cnd"}, failure=True)

    def test_indy_operator_boundary(self):
        with mock.patch("subprocess.Popen") as launch:
            self.invoke({"list_levels": True}, failure=True, name="indy_inspect")
            for args in ({"level": "01_bab.cnd"}, {"surface": 0}, {"capture_frame": 1}):
                self.invoke(args, failure=True)
            self.integrated()
            for args in ({"level": "../00_cyn.cnd"}, {"level": None}, {"surface": True}, {"surface": -1},
                         {"capture_frame": 0}, {"capture_frame": 4, "frames": 3}, {"capture_frame": 1.5},
                         {"capture_frame": True}, {"path": str(self.binary)}, {"level": "04_bad.cnd"}):
                self.invoke(args, failure=True)
            for args in ({"list_levels": True, "surface": 0}, {"list_levels": 1}, {"route": "1 2"},
                         {"shared": 42}, {"shared": True, "surface": 1}, {"shared": True, "level": "00_cyn.cnd"},
                         {"level": None}, {"material": -1}, {"surface": 2**32}, {"route": [None, 0]},
                         {"route": [0]}, {"route": [1, 2, 3]}, {"--file": "/tmp/level"}):
                self.invoke(args, failure=True, name="indy_inspect")
            launch.assert_not_called()

    def test_bmp_bottom_up_bgr_padded(self):
        bmp = struct.pack("<2sIIIIiiHHII16x", b"BM", 70, 0, 54, 40, 2, 2, 1, 24, 0, 16) + bytes(range(16))
        self.assertEqual(parse_indy_bmp(bmp), (2, 2, bytes([10, 9, 8, 13, 12, 11, 2, 1, 0, 5, 4, 3])))
        for offset in (0, 2, 6, 10, 14, 18, 22, 26, 28, 30, 34):
            with self.subTest(offset=offset), self.assertRaises(ImageError):
                bad = bytearray(bmp)
                bad[offset] ^= 8
                parse_indy_bmp(bad)
        with self.assertRaises(ImageError):
            parse_indy_bmp(bmp[:-1])

    def test_timeout_reaps_process(self):
        self.fake("timeout")
        err = self.invoke({"timeout_seconds": 1}, failure=True)
        self.assertIn("timed out", err["error"])
        pid = next((self.base / "sessions").glob("*/pid"))
        with self.assertRaises(ProcessLookupError):
            os.kill(int(pid.read_text()), 0)


class TestToolsEndToEnd(unittest.TestCase):
    def setUp(self) -> None:
        self.tmpdir = Path(tempfile.mkdtemp(prefix="openjkdf2-mcp-test-"))
        self.jk_root = self.tmpdir / "jk"
        self.mots_root = self.tmpdir / "mots"
        self.jk_hashes = make_fake_game_root(self.jk_root, "jk")
        self.mots_hashes = make_fake_game_root(self.mots_root, "mots")
        self.fake_bin = make_fake_engine(self.tmpdir / "fake_openjkdf2", agent_hooks=True)
        self.fake_nohooks_bin = make_fake_engine(self.tmpdir / "fake_nohooks", agent_hooks=False)
        self.sessions_dir = self.tmpdir / "sessions"
        self.sessions_dir.mkdir(mode=0o700)
        os.chmod(self.sessions_dir, 0o700)

        self.config = ServerConfig(
            binary=self.fake_bin,
            jk_root=self.jk_root,
            mots_root=self.mots_root,
            sessions_dir=self.sessions_dir,
            repo_root=REPO_ROOT,
        )
        self.server, self.manager, self.registry = create_mcp_server(self.config)

    def tearDown(self) -> None:
        self.manager.shutdown_all()
        self.registry.cleanup_all()
        shutil.rmtree(self.tmpdir, ignore_errors=True)

    def _call(self, name: str, arguments: dict) -> tuple[dict, list[dict], bool]:
        resp = self.server.handle_message({
            "jsonrpc": "2.0",
            "id": 1,
            "method": "tools/call",
            "params": {"name": name, "arguments": arguments},
        })
        assert resp is not None
        self.assertIn("result", resp, f"Unexpected JSON-RPC error: {resp}")
        result = resp["result"]
        content = result["content"]
        payload = json.loads(content[0]["text"])
        return payload, content, bool(result.get("isError", False))

    def _verify_source_unmodified(self) -> None:
        for rel, expected in self.jk_hashes.items():
            actual = hashlib.sha256((self.jk_root / rel).read_bytes()).hexdigest()
            self.assertEqual(actual, expected)
        for rel, expected in self.mots_hashes.items():
            actual = hashlib.sha256((self.mots_root / rel).read_bytes()).hexdigest()
            self.assertEqual(actual, expected)

    def _pair(self, game="jk", mode="multiplayer"):
        pair, _, error = self._call("network_start", {"game": game, "mode": mode})
        self.assertFalse(error, pair)
        self.assertTrue(pair["ready"])
        self.assertNotEqual(pair["host"]["session_id"], pair["client"]["session_id"])
        return pair

    def test_pair_follows_campaign_map(self):
        pair = self._pair("jk", "coop")
        ref = {"pair_id": pair["pair_id"]}
        original = self.manager.session_state
        worlds = {"host": "02narshadda.jkl", "client": pair["map"]}

        def moving(args):
            result = original(args)
            state = result["state"]
            state["world"] = worlds[state["network"]["role"]]
            return result

        with mock.patch.object(self.manager, "session_state", moving):
            for world in (pair["map"], None, "02narshadda.jkl"):
                worlds["client"] = world
                reply, _, error = self._call("network_state", ref)
                self.assertFalse(error, reply)
                self.assertEqual(reply["startMap"], pair["map"])
                agreed = world == worlds["host"]
                self.assertEqual(reply["ready"], agreed)
                self.assertEqual(reply["map"], world if agreed else None)
        self._call("network_stop", ref)

    def test_paired_input_and_capture(self):
        pair = self._pair("mots", "coop")
        ref = {"pair_id": pair["pair_id"]}
        peers = self.manager.list_sessions()
        self.assertEqual({s["role"] for s in peers}, {"host", "client"})
        self.assertEqual(len({s["session_dir"] for s in peers}), 2)
        held = [{"op": "button", "button": 1, "down": True}]
        invalid = [{"op": "mouse", "dx": 9000, "dy": 0}]
        self.assertTrue(self._call("network_input", dict(ref, host=held, client=invalid))[2])
        state = self._call("network_state", ref)[0]
        self.assertEqual(state["host"]["state"]["heldButtons"], [])
        result, _, error = self._call("network_input", dict(ref, host=held, client=[{"op": "release"}]))
        self.assertFalse(error, result)
        state = self._call("network_state", ref)[0]
        self.assertEqual(state["host"]["state"]["heldButtons"], [1])
        self.assertEqual(state["client"]["state"]["heldButtons"], [])
        self.assertEqual(len(self._call("network_capture", ref)[1]), 3)
        self.assertEqual(len(self._call("network_capture", dict(ref, include_image=False))[1]), 1)
        stopped = self._call("network_stop", ref)[0]
        self.assertTrue(all(stopped[r]["cleanExit"] and stopped[r]["cleanedUp"] for r in ("host", "client")))
        self.assertTrue(self._call("network_state", ref)[2])
        self.assertFalse(list(self.sessions_dir.iterdir()))
        self._verify_source_unmodified()

    def test_frame_levels(self):
        self.assertEqual(frame_levels(bytes(3)), {"meanLuma8": 0.0, "allBlack": True})
        self.assertEqual(frame_levels(bytes([255, 255, 255])), {"meanLuma8": 255.0, "allBlack": False})
        self.assertEqual(frame_levels(bytes([0, 255, 0]))["meanLuma8"], 182.376)
        self.assertEqual(frame_levels(bytes(3002) + bytes([1])), {"meanLuma8": 0.0, "allBlack": False})

    def test_network_graphics_run(self):
        pair = self._pair("mots", "coop")
        ref = {"pair_id": pair["pair_id"]}
        result, content, error = self._call("network_graphics_run", ref)
        self.assertFalse(error, result)
        self.assertEqual(len(content), 1)
        self.assertEqual((result["count"], result["interval_ms"]), (3, 250))
        self.assertEqual(len(result["samples"]), 3)
        self.assertEqual(result["world"], pair["map"])
        self.assertEqual(result["transport"], "gns")
        for sample in result["samples"]:
            for index, role in enumerate(("host", "client")):
                seat = sample[role]
                self.assertEqual(seat["session_id"], pair[role]["session_id"])
                self.assertEqual((seat["thingId"], seat["localPlayerIndex"]), (index, index))
                self.assertEqual((seat["width"], seat["height"], seat["health"]), (64, 48, 100))
                self.assertEqual(seat["backend"], "sdl-offscreen")
                self.assertEqual(seat["glRenderer"], "llvmpipe (mock)")
                self.assertFalse(seat["levels"]["allBlack"])
                self.assertGreater(seat["levels"]["meanLuma8"], 0)
                self.assertGreaterEqual(sample["startOffsetMs"], 0)
                self.assertEqual(seat["sdlVideoDriver"], "offscreen")
                self.assertGreaterEqual(seat["stateFrame"], seat["renderedFrame"])
                self.assertNotIn("state", seat)
                self.assertNotIn("pngPath", seat)
        # Both calls must be in flight together, even when the seats finish in a different order.
        barrier = threading.Barrier(2, timeout=3)
        capture = self.manager.session_capture

        def concurrent(args):
            barrier.wait()
            return capture(args)

        with mock.patch.object(self.manager, "session_capture", side_effect=concurrent):
            result, content, error = self._call("network_graphics_run", dict(
                ref, count=2, interval_ms=50, include_image=True))
        self.assertFalse(error, result)
        self.assertEqual(len(content), 5)
        hashes = [hashlib.sha256(base64.b64decode(image["data"])).hexdigest() for image in content[1:]]
        self.assertEqual(len(set(hashes)), 4)
        self.assertEqual(hashes, [sample[role]["pngSha256"] for sample in result["samples"]
                                  for role in ("host", "client")])
        self.assertFalse(self._call("network_stop", ref)[2])
        self.assertTrue(self._call("network_graphics_run", ref)[2])

    def test_network_graphics_run_validates_and_bounds_images(self):
        pair = self._pair()
        ref = {"pair_id": pair["pair_id"]}
        with mock.patch.object(self.manager, "session_capture") as capture:
            for bad in ({"count": 1}, {"count": 9}, {"count": 2.0}, {"count": True},
                        {"interval_ms": 49}, {"interval_ms": 1501}, {"interval_ms": 50.0},
                        {"include_image": 1}, {"pair_id": None}, {"pair_id": "other"}, {"key": "W"},
                        {"allow_live_relay": True}, {"output_dir": "/tmp"}):
                self.assertTrue(self._call("network_graphics_run", {**ref, **bad})[2], bad)
            capture.assert_not_called()
        with mock.patch("network_sessions.MAX_RUN_IMAGE_BYTES", 1):
            result, content, error = self._call("network_graphics_run", dict(ref, include_image=True))
            self.assertTrue(error)
            self.assertIn("image limit", result["error"])
            self.assertEqual(len(content), 1)
        self.assertTrue(self._call("network_state", ref)[0]["ready"])

    def test_network_graphics_run_rechecks_seats_and_frames(self):
        pair = self._pair()
        capture = self.manager.session_capture
        args = dict(pair_id=pair["pair_id"], count=2, interval_ms=50, include_image=True)

        def changed(args):
            shot, images = capture(args)
            state = shot["state"]
            net = state["network"]
            role = net["role"]
            seen[role] += 1
            if seen[role] == 2:
                if change == "world":
                    state["world"] = "different.jkl"
                elif change == "thing":
                    # Both seats still agree on the roster, but it is no longer the original pair.
                    net["roster"][1]["thingId"] = 10
                    if role == "client":
                        state["player"]["thingId"] = 10
                elif role == "client":
                    if change == "synchronizing":
                        net["synchronizing"] = True
                    elif change == "session":
                        shot["session_id"] = pair["host"]["session_id"]
                    elif change == "stale":
                        shot["renderedFrame"] = 1
                    elif change == "renderer":
                        state["graphics"]["glRenderer"] = None
            return shot, images

        with mock.patch.object(self.manager, "session_capture", side_effect=changed):
            for change, message in (("synchronizing", "synchronized"), ("world", "identity"),
                                    ("thing", "identity"), ("session", "identity"),
                                    ("stale", "fresh frame"), ("renderer", "renderer")):
                seen = {"host": 0, "client": 0}
                result, content, error = self._call("network_graphics_run", args)
                self.assertTrue(error, change)
                self.assertIn(message, result["error"])
                self.assertEqual(len(content), 1)
                self.assertEqual(seen, {"host": 2, "client": 2})
        self.assertTrue(self._call("network_state", {"pair_id": pair["pair_id"]})[0]["ready"])

    def test_pair_rejects_matching_but_unrequested_world(self):
        state = self.manager.session_state

        def wrong_world(args):
            result = state(args)
            result["state"]["world"] = "different.jkl"
            return result

        with mock.patch.object(self.manager, "session_state", side_effect=wrong_world):
            result, _, error = self._call("network_start", {"game": "jk", "mode": "coop"})
            self.assertTrue(error)
            self.assertIn("loaded world differs", str(result))
        self.assertFalse(self.manager.list_sessions())
        self.assertFalse(list(self.sessions_dir.iterdir()))

    def test_mod_pair_stages_and_reports_identical_files(self):
        startup = self.tmpdir / "mod"
        startup.mkdir()
        mod = startup / "test.gob"
        mod.write_bytes(b"fixture mod")
        extra = self.tmpdir / "practice.gob"
        extra.write_bytes(b"fixture level")
        result, _, error = self._call("network_start", {
            "game": "jk", "mode": "multiplayer", "startup": str(startup),
            "episode_files": [str(extra)], "puppet_trace": True, "cog_prefixes": ["test_"],
        })
        self.assertFalse(error, result)
        self.assertTrue(result["ready"])
        receipt = result["stagedAssets"]
        self.assertEqual(receipt["startupFileCount"], 1)
        self.assertEqual(receipt["episodeFileCount"], 1)
        self.assertEqual(receipt["archiveCount"], 2)
        self.assertFalse(receipt["archivesTruncated"])
        self.assertEqual(receipt["archives"], [
            {"path": "episode/practice.gob", "sha256": hashlib.sha256(extra.read_bytes()).hexdigest()},
            {"path": "startup/test.gob", "sha256": hashlib.sha256(mod.read_bytes()).hexdigest()},
        ])
        self.assertNotIn(str(self.tmpdir), json.dumps(receipt))
        for seat in self.manager.list_sessions():
            root = Path(seat["session_dir"])
            run = json.loads((root / "run.json").read_text())
            self.assertEqual(run["stagedAssets"], receipt)
            self.assertTrue(run["puppetTrace"])
            self.assertEqual(run["cogPrefixes"], ["test_"])
            self.assertEqual(run["command"][-2:], ["-path", "startup"])
            for row in receipt["archives"]:
                self.assertEqual(hashlib.sha256((root / row["path"]).read_bytes()).hexdigest(), row["sha256"])
        self.assertFalse(self._call("network_stop", {"pair_id": result["pair_id"]})[2])
        self.assertFalse(list(self.sessions_dir.iterdir()))
        self._verify_source_unmodified()

    def test_stage_hash_includes_archives_beyond_preview(self):
        from session_manager import _stage_receipt
        rows = [{"path": f"startup/{i:03d}.gob", "size": 1, "sha256": "0" * 64} for i in range(65)]
        manifest = {"game": "jk", "files": rows, "installMarkerSha256": "1" * 64}
        first = _stage_receipt(manifest, "2" * 64, self.tmpdir, [])
        self.assertTrue(first["archivesTruncated"])
        self.assertEqual(first["archiveCount"], 65)
        self.assertEqual(len(first["archives"]), 64)
        rows[-1]["sha256"] = "a" * 64
        second = _stage_receipt(manifest, "2" * 64, self.tmpdir, [])
        self.assertEqual(first["archives"], second["archives"])
        self.assertNotEqual(first["sha256"], second["sha256"])

    def test_pair_rejects_changed_mod_before_client_launch(self):
        startup = self.tmpdir / "mod"
        startup.mkdir()
        mod = startup / "test.goo"
        mod.write_bytes(b"first")
        start = self.manager._start

        def change_between_seats(args, **kwargs):
            if kwargs["role"] == "client":
                mod.write_bytes(b"other")
            return start(args, **kwargs)

        with mock.patch.object(self.manager, "_start", side_effect=change_between_seats):
            result, _, error = self._call("network_start", {
                "game": "mots", "mode": "coop", "startup": str(startup),
            })
        self.assertTrue(error)
        self.assertIn("differ between host and client", result["error"])
        self.assertFalse(self.manager.list_sessions())
        self.assertFalse(list(self.sessions_dir.iterdir()))
        self._verify_source_unmodified()

    def test_pair_rejects_invalid_mod_and_trace_settings(self):
        empty = self.tmpdir / "empty"
        empty.mkdir()
        for bad in ({"startup": "relative"}, {"startup": str(empty)}, {"puppet_trace": "yes"},
                    {"episode_files": [str(self.fake_bin)]}, {"cog_prefixes": []}):
            result, _, error = self._call("network_start", {"game": "jk", "mode": "coop", **bad})
            self.assertTrue(error, (bad, result))
            self.assertFalse(self.manager.list_sessions())
            self.assertFalse(list(self.sessions_dir.iterdir()))

    def test_pair_refuses_arbitrary_targets_and_role_injection(self):
        for bad in ({"address": "192.0.2.1"}, {"port": 3000}, {"mode": "other"},
                    {"map": "a.jkl"}, {"episode": "jk1", "map": "../a.jkl"},
                    {"binary": str(self.fake_bin)}, {"backend": "native"}):
            args = {"game": "jk", "mode": "coop", **bad}
            self.assertTrue(self._call("network_start", args)[2], bad)
        self.assertTrue(self._call("session_start", {"game": "jk", "episode": "JK1", "map": "a.jkl",
                                                     "network": "coop-host:4096"})[2])
        self.assertFalse(list(self.sessions_dir.iterdir()))

    def test_zone_requires_explicit_opt_in_and_stock_coop(self):
        args = dict(game="jk", mode="coop", transport="jkzone", allow_live_relay=True)
        missing = dict(args)
        del missing["allow_live_relay"]
        with mock.patch("session_manager.subprocess.Popen") as launch:
            for invalid in (missing, dict(args, allow_live_relay=False), dict(args, allow_live_relay=1),
                            dict(args, allow_live_relay="true"), dict(args, transport="gns"),
                            dict(args, transport="other"), dict(args, mode="multiplayer"),
                            dict(args, episode="CUSTOM", map="01narshadda.jkl"),
                            dict(args, episode="JK1", map="custom.jkl"), dict(args, max_seconds=121),
                            dict(args, url="wss://example.invalid"), dict(args, roomId=2751),
                            dict(args, password="ignored")):
                self.assertTrue(self._call("network_start", invalid)[2], invalid)
            launch.assert_not_called()
        self.assertFalse(list(self.sessions_dir.iterdir()))

    def test_zone_rejects_mod_and_trace_options_before_launch(self):
        args = dict(game="mots", mode="coop", transport="jkzone", allow_live_relay=True)
        with mock.patch("session_manager.subprocess.Popen") as launch:
            for option in ({"startup": str(self.tmpdir)}, {"episode_files": ["added.goo"]},
                           {"cog_prefixes": ["weap_"]}, {"puppet_trace": True}):
                result, _, error = self._call("network_start", {**args, **option})
                self.assertTrue(error, option)
                self.assertIn("require local GNS", str(result))
            launch.assert_not_called()
        self.assertFalse(self.manager.list_sessions())
        self.assertFalse(list(self.sessions_dir.iterdir()))

    def test_zone_handoff_input_and_cleanup(self):
        args = dict(game="mots", mode="coop", transport="jkzone", allow_live_relay=True)
        args["puppet_trace"] = False
        inherited = dict(OPENJKDF2_PUPPET_TRACE="1", OPENJKDF2_AGENT_COG_PREFIXES="weap_",
                         OPENJKDF2_AGENT_ZONE_ROOM="123", OPENJKDF2_AGENT_ZONE_NAME="stale",
                         OPENJKDF2_AGENT_ZONE_PASSWORD="stale", OPENJKDF2_JKZONE_DIRECT="1",
                         OPENJKDF2_JKZONE="wss://example.invalid", OPENJKDF2_COOP_RELAY="stale")
        with mock.patch.dict(os.environ, inherited), mock.patch(
                "session_manager.subprocess.Popen", wraps=subprocess.Popen) as launch:
            pair, _, error = self._call("network_start", args)
            self.assertFalse(error, pair)
            self.assertTrue(pair["ready"])
            self.assertEqual(pair["maxSeconds"], 60)
            self.assertRegex(pair["roomName"], r"^Coop test [0-9a-f]{8}$")
            self.assertEqual((pair["mode"], pair["transport"], pair["roomId"]), ("coop", "jkzone", 2751))
            self.assertTrue(self._call("network_start", args)[2])
            self.assertEqual(launch.call_count, 2)
            ref = {"pair_id": pair["pair_id"]}
            members = self.manager.pair_members(pair["pair_id"])
            self.assertEqual(members["host"].deadline_mono, members["client"].deadline_mono)
            self.assertLessEqual(members["host"].deadline_mono - time.monotonic(), 60)
            password = launch.call_args_list[0].kwargs["env"]["OPENJKDF2_AGENT_ZONE_PASSWORD"]
            self.assertRegex(password, r"^[0-9a-f]{16}$")
            for role, call in zip(("host", "client"), launch.call_args_list):
                env = call.kwargs["env"]
                self.assertEqual(env["OPENJKDF2_AGENT_NETWORK"], f"jkzone-{role}")
                self.assertEqual(env["OPENJKDF2_AGENT_ZONE_NAME"], pair["roomName"])
                self.assertEqual(env["OPENJKDF2_AGENT_ZONE_PASSWORD"], password)
                self.assertEqual(env["OPENJKDF2_JKZONE_DIRECT"], "0")
                self.assertNotIn("OPENJKDF2_PUPPET_TRACE", env)
                self.assertNotIn("OPENJKDF2_AGENT_COG_PREFIXES", env)
                self.assertFalse(pair["puppetTrace"])
                self.assertIsNone(pair["cogPrefixes"])
                self.assertEqual(pair["stagedAssets"], members[role].run_record["stagedAssets"])
                for key in ("OPENJKDF2_JKZONE", "OPENJKDF2_COOP_RELAY"):
                    self.assertEqual(env[key], "wss://jediknight.zone/relay")
                folder = members[role].session_dir
                self.assertNotIn(password, (folder / "run.json").read_text())
                self.assertFalse(list(folder.glob("*.log")))
            state = self._call("network_state", ref)[0]
            for key in ("transport", "roomName", "roomId", "mode"):
                self.assertEqual(pair[key], state[key])
            run, _, error = self._call("network_graphics_run", dict(ref, count=2, interval_ms=50))
            self.assertFalse(error, run)
            self.assertEqual(run["transport"], "jkzone")
            self.assertNotIn(password, json.dumps(run))
            motion = [{"op": "mouse", "dx": 15, "dy": 0}]
            self.assertTrue(self._call("session_input", dict(session_id=pair["host"]["session_id"],
                                                             sequence=motion))[2])
            self.assertTrue(self._call("network_input", dict(ref, host=[{"op": "text", "text": "x"}]))[2])
            self.assertFalse(self._call("network_input", dict(ref, host=motion, client=motion))[2])
            stopped = self._call("network_stop", ref)[0]
            self.assertTrue(all(stopped[r]["cleanExit"] and stopped[r]["cleanedUp"] for r in ("host", "client")))
            self.assertNotIn(password, json.dumps([pair, state, stopped]))
            self.assertFalse(list(self.sessions_dir.iterdir()))
            local = self._pair()
            self.assertEqual(local["transport"], "gns")
            self.assertEqual(local["maxSeconds"], 300)
            self.assertNotIn("roomId", local)
            for call in launch.call_args_list[2:]:
                self.assertFalse(set(inherited).intersection(call.kwargs["env"]))

    def test_zone_rejects_fallback_and_room_changes(self):
        args = dict(game="jk", mode="coop", transport="jkzone", allow_live_relay=True, max_seconds=120)
        real_state = self.manager.session_state

        def changed_state(query):
            result = real_state(query)
            net = result["state"]["network"]
            if net["role"] == "client":
                net.update(change)
            return result

        with mock.patch.object(self.manager, "session_state", side_effect=changed_state):
            for change in (dict(roomId=2752), dict(roomId=True), dict(roomId=0), dict(transport="gns")):
                result, _, error = self._call("network_start", args)
                self.assertTrue(error, result)
                self.assertFalse(self.manager.list_sessions())
                self.assertFalse(list(self.sessions_dir.iterdir()))
            change = {}
            pair, _, error = self._call("network_start", args)
            self.assertFalse(error, pair)
            change = {"roomId": 2753}
            with mock.patch.object(self.manager, "session_capture") as capture:
                self.assertTrue(self._call("network_graphics_run", {"pair_id": pair["pair_id"]})[2])
                capture.assert_not_called()
            with mock.patch.object(self.manager, "session_input") as send:
                self.assertTrue(self._call("network_input", dict(pair_id=pair["pair_id"],
                                                                 host=[{"op": "release"}]))[2])
                send.assert_not_called()
            self.assertFalse(self._call("network_stop", {"pair_id": pair["pair_id"]})[2])

    def test_failed_network_client_removes_both_stages(self):
        result, _, error = self._call("network_start", {"game": "jk", "mode": "coop",
                                                        "episode": "JK1", "map": "fail.jkl"})
        self.assertTrue(error)
        self.assertIn("code 8", result["error"])
        self.assertFalse(self.manager.list_sessions())
        self.assertFalse(list(self.sessions_dir.iterdir()))

    def test_member_stop_preserves_unrelated_session(self):
        with mock.patch.dict(os.environ, OPENJKDF2_AGENT_NETWORK="coop-host:22222"):
            sp, _, error = self._call("session_start", {"game": "jk", "episode": "JK1", "map": "a.jkl"})
        self.assertFalse(error)
        pair = self._pair()
        client = pair["client"]["session_id"]
        self.assertTrue(self._call("session_input", {"session_id": client,
                                                      "op": "rp_cmd", "command": "wave"})[2])
        self.assertFalse(self._call("session_stop", {"session_id": client})[2])
        self.assertEqual([s["session_id"] for s in self.manager.list_sessions()], [sp["session_id"]])
        self.assertFalse(self._call("session_state", {"session_id": sp["session_id"]})[2])

    def _wait_for_pair_cleanup(self, members):
        deadline = time.monotonic() + 12
        while time.monotonic() < deadline:
            if all(s.child.poll() is not None and not s.session_dir.exists() for s in members):
                break
            time.sleep(0.05)
        self.assertFalse(self.manager.list_sessions())
        self.assertFalse(list(self.sessions_dir.iterdir()))
        self.assertTrue(all(s.child.poll() is not None for s in members))

    def test_pair_watchdog_reaps_disconnected_peer(self):
        pair = self._pair()
        members = self.manager.pair_members(pair["pair_id"])
        members["client"].child.terminate()
        self._wait_for_pair_cleanup(members.values())

    def test_pair_watchdog_expires_both_players(self):
        pair = self._pair("mots", "multiplayer")
        members = self.manager.pair_members(pair["pair_id"])
        self.assertEqual(members["host"].deadline_mono, members["client"].deadline_mono)
        members["host"].deadline_mono = time.monotonic() - 1
        self._wait_for_pair_cleanup(members.values())

    def test_pair_shutdown_cleanup(self):
        self._pair()
        self.manager.shutdown_all()
        self.assertFalse(self.manager.list_sessions())
        self.assertFalse(list(self.sessions_dir.iterdir()))

    def test_indy_disabled_without_operator_paths(self) -> None:
        with mock.patch("subprocess.Popen") as launch:
            error, _, failed = self._call("indy_run", {})
            self.assertTrue(failed)
            self.assertIn("indy_binary", error["error"])
            launch.assert_not_called()

    def test_tools_list_has_expected_tools(self) -> None:
        resp = self.server.handle_message({"jsonrpc": "2.0", "id": 1, "method": "tools/list"})
        assert resp is not None
        names = {t["name"] for t in resp["result"]["tools"]}
        self.assertEqual(names, EXPECTED_TOOLS)

    def test_paths_are_selected_by_the_operator(self) -> None:
        launch = {"game": "jk", "episode": "jk1", "map": "01narshadda.jkl"}
        requests = {
            "engine_doctor": {},
            "capture_view": {**launch, "pos": [0, 0, 0], "pyr": [0, 0, 0], "sector": 0},
            "session_start": launch,
            "render_probe": launch,
            "run_scenario": {"scenario": {"launch": launch}},
        }
        # A valid, executable alternate engine is still not the configured engine.
        with mock.patch("subprocess.Popen") as spawn:
            for tool, args in requests.items():
                paths = {"binary": str(self.fake_nohooks_bin)}
                if tool == "engine_doctor":
                    paths.update(jk_root=str(self.mots_root), mots_root=str(self.jk_root))
                else:
                    paths["data_root"] = str(self.mots_root)
                for key, value in paths.items():
                    with self.subTest(tool=tool, key=key):
                        error, _, failed = self._call(tool, {**args, key: value})
                        self.assertTrue(failed)
                        self.assertIn("server-configured", error["error"])
            self.config.binary = self.config.jk_root = None
            for key, path in (("binary", self.fake_bin), ("jk_root", self.jk_root)):
                error, _, failed = self._call("engine_doctor", {key: str(path)})
                self.assertTrue(failed)
                self.assertIn("server-configured", error["error"])
            spawn.assert_not_called()
        report, _, failed = self._call("engine_doctor", {})
        self.assertFalse(failed)
        self.assertIsNone(report["binary"])
        self.assertNotIn("jk", report["gameRoots"])
        self.assertFalse(any(self.sessions_dir.iterdir()))

    def test_offscreen_defaults_and_native_policy(self) -> None:
        launch = {"game": "jk", "episode": "jk1", "map": "01narshadda.jkl"}
        requests = {
            "capture_view": {**launch, "pos": [0, 0, 0], "pyr": [0, 0, 0], "sector": 0},
            "session_start": launch,
            "run_scenario": {"scenario": {"launch": launch}},
            "render_probe": launch,
        }
        listing = self.server.handle_message({"jsonrpc": "2.0", "id": 1, "method": "tools/list"})
        schemas = {tool["name"]: tool["inputSchema"]["properties"] for tool in listing["result"]["tools"]}
        with mock.patch("subprocess.Popen") as spawn:
            for name, args in requests.items():
                with self.subTest(tool=name):
                    if name == "render_probe":
                        self.assertIs(schemas[name]["xvfb"]["default"], True)
                        self.assertEqual(schemas[name]["xvfb"]["enum"], [True])
                        display = {"xvfb": False}
                    else:
                        self.assertEqual(schemas[name]["backend"]["default"], "sdl-offscreen")
                        self.assertNotIn("native", schemas[name]["backend"]["enum"])
                        display = {"backend": "native"}
                    error, _, failed = self._call(name, {**args, **display})
                    self.assertTrue(failed)
                    self.assertIn("--allow-native", error["error"])
            spawn.assert_not_called()
        self.assertFalse(any(self.sessions_dir.iterdir()))

    def test_native_opt_in_requires_an_operator_boolean(self) -> None:
        cli = ["--sessions-dir", str(self.sessions_dir)]
        self.assertFalse(load_config(cli).allow_native)
        self.assertTrue(load_config(cli + ["--allow-native"]).allow_native)
        cfg = self.tmpdir / "config.json"
        cfg.write_text('{"allow_native": true}', encoding="utf-8")
        self.assertTrue(load_config(cli + ["--config", str(cfg)]).allow_native)
        cfg.write_text('{"allow_native": "false"}', encoding="utf-8")
        with self.assertRaises(PathValidationError):
            load_config(cli + ["--config", str(cfg)])
        alias = self.tmpdir / "alias"
        alias.symlink_to(self.tmpdir, target_is_directory=True)
        with self.assertRaises(PathValidationError):
            load_config(cli + ["--binary", str(alias / self.fake_bin.name)])

    def test_droidworks_lifecycle(self):
        root = self.tmpdir / "droid"
        root.mkdir()
        for name in ("dwCD", "dwHD", "dwMin", "dwStream"):
            (root / (name + ".gob")).write_bytes(struct.pack("<4sIII", b"GOB ", 20, 12, 1) + bytes(136))
        self.config.droidworks_root = root
        parsed = load_config(["--droidworks-root", str(root), "--sessions-dir", str(self.sessions_dir)])
        self.assertEqual(parsed.droidworks_root, root)
        doctor, _, bad = self._call("engine_doctor", {})
        self.assertFalse(bad)
        self.assertTrue(doctor["gameRoots"]["droidworks"]["valid"])
        request = {"game": "droidworks", "map": "Incline.jkl"}
        for extra in ({"episode": "jk1"}, {"episode_files": [str(root / "dwHD.gob")]},
                      {"dismiss_briefing": True}, {"map": "../Mine.jkl"}, {"data_root": str(self.jk_root)}):
            with self.subTest(extra=extra):
                self.assertTrue(self._call("session_start", {**request, **extra})[-1])
        self.assertFalse(list(self.sessions_dir.iterdir()))
        override = self.tmpdir / "prism"
        override.mkdir()
        (override / "cliff.mat").write_bytes(b"MAT ")
        misplaced = override / "edited.jkl"
        misplaced.write_text("test")
        self.assertTrue(self._call("session_start", {**request, "startup": str(override)})[-1])
        self.assertFalse(list(self.sessions_dir.iterdir()))
        misplaced.unlink()
        with mock.patch.dict(os.environ, {"DW_AUTO_MISSION": "private", "OPENJKDF2_DW_SOURCE_PATH": str(root),
                                         "OPENDROIDWORKS_ROOT": str(root)}):
            start, _, bad = self._call("session_start", {**request, "startup": str(override)})
        self.assertFalse(bad, start)
        sid = start["session_id"]
        self.assertTrue(start["levelReady"])
        self.assertEqual(start["state"]["droidworks"]["mission"], "Incline")
        self.assertEqual(start["stagedAssets"]["startupFileCount"], 1)
        for step in ({"op": "text", "text": "xyz"}, {"op": "rp_cmd", "command": "sit"}):
            _, _, invalid = self._call("session_input", {"session_id": sid,
                "sequence": [{"op": "key", "key": "Up", "down": True}, step]})
            self.assertTrue(invalid)
        state, _, _ = self._call("session_state", {"session_id": sid})
        self.assertEqual(state["state"]["heldKeys"], [])
        stop, _, bad = self._call("session_stop", {"session_id": sid, "build_report": True})
        self.assertFalse(bad, stop)
        self.assertTrue(stop["cleanExit"])
        report = json.loads(Path(stop["summaryPath"]).read_text())
        self.assertEqual(report["assets"]["game"], "droidworks")
        self.assertNotIn("Agent.plr", json.dumps(report["assets"]))
        scenario = {"schemaVersion": 1, "name": "DroidWorks", "launch": request, "steps": [
            {"op": "assert", "expect": {"player.battery": 7500, "droidworks.gravity": 4}},
            {"op": "checkpoint", "capture": True}]}
        reply, _, bad = self._call("run_scenario", {"scenario": scenario, "timeout_seconds": 12})
        self.assertFalse(bad, reply)
        self.assertEqual(reply["status"], "passed", reply)
        (root / "dwCD.gob").write_bytes(b"bad")
        self.assertFalse(self._call("engine_doctor", {})[0]["gameRoots"]["droidworks"]["valid"])

    def test_01_engine_doctor(self) -> None:
        payload, _, is_err = self._call("engine_doctor", {})
        self.assertFalse(is_err)
        self.assertTrue(payload["ok"])
        self.assertTrue(payload["binary"]["agentHooks"])
        self.assertTrue(payload["gameRoots"]["jk"]["valid"])
        self.assertTrue(payload["gameRoots"]["mots"]["valid"])
        self.assertEqual(payload["activeSessions"], [])

        # Check the operator's hooks=OFF build, including an exact path assertion.
        self.config.binary = self.fake_nohooks_bin
        payload_off, _, is_err = self._call("engine_doctor", {"binary": str(self.fake_nohooks_bin)})
        self.assertFalse(is_err)
        self.assertFalse(payload_off["binary"]["agentHooks"])
        self.assertTrue(any("OPENJKDF2_AGENT_HOOKS" in w for w in payload_off["warnings"]))

    def test_02_capture_view_batch_and_single(self) -> None:
        out_dir = self.tmpdir / "exported-shots"
        payload, content, is_err = self._call(
            "capture_view",
            {
                "game": "mots",
                "episode": "JKM",
                "map": "s1l1_rebelbase.jkl",
                "backend": "sdl-offscreen",
                "shots": [
                    {"name": "corridor", "width": 160, "height": 120, "sector": 80, "pos": [-5.2, 5.1, 3.0], "pyr": [0, 180, 0], "fov": 98.0},
                    {"name": "alt", "width": 128, "height": 96, "sector": 80, "pos": [0, 0, 1], "pyr": [0, 0, 0]},
                ],
                "output_dir": str(out_dir),
                "include_image": True,
                "keep_session": False,
            },
        )
        self.assertFalse(is_err)
        self.assertTrue(payload["ok"])
        self.assertTrue(payload["stagingCleaned"])
        self.assertFalse(Path(payload["stagingDir"]).exists())
        self.assertEqual(len(payload["shots"]), 2)
        self.assertEqual(payload["shots"][0]["sidecar"]["graphics"]["sdlVideoDriver"], "offscreen")
        self.assertTrue(Path(payload["shots"][0]["pngPath"]).is_file())
        self.assertTrue((out_dir / "corridor.png").is_file())
        self.assertTrue((out_dir / "corridor.ppm.json").is_file())
        # 1 text block + 2 inline PNG image blocks
        self.assertEqual(len(content), 3)
        self.assertEqual(content[1]["type"], "image")
        self.assertEqual(content[1]["mimeType"], "image/png")
        decoded_png = base64.b64decode(content[1]["data"])
        self.assertEqual(inspect_png_bytes(decoded_png)["width"], 160)

        # Single-shot MP character inspection + keep_session=True to verify player/ was NOT copied from source
        payload_mp, _, is_err = self._call(
            "capture_view",
            {
                "game": "jk",
                "episode": "JK1MP",
                "map": "m4.jkl",
                "sector": 0,
                "pos": [0, 0, 0],
                "pyr": [0, 0, 0],
                "width": 128,
                "height": 96,
                "multiplayer": True,
                "character": "Reviewed",
                "keep_session": True,
            },
        )
        self.assertFalse(is_err)
        self.assertTrue(payload_mp["ok"])
        self.assertTrue(payload_mp["shots"][0]["sidecar"]["isMultiplayer"])
        self.assertEqual(payload_mp["shots"][0]["sidecar"]["localPlayerModel"], "reviewed.3do")
        staged = Path(payload_mp["stagingDir"])
        self.assertFalse((staged / "player" / "StaleUser").exists())
        self.assertFalse((staged / "controls").exists())
        self._verify_source_unmodified()

    @mock.patch.dict(os.environ, {"DISPLAY": ":77", "WAYLAND_DISPLAY": "wayland-1"})
    @mock.patch("engine_ops.start_private_xvfb", return_value=(None, ":88"))
    def test_03_render_probe(self, start_xvfb) -> None:
        out_dir = self.tmpdir / "probe-out"
        payload, content, is_err = self._call(
            "render_probe",
            {
                "game": "jk",
                "episode": "jk1",
                "map": "01narshadda.jkl",
                "width": 640,
                "height": 480,
                "frames": 15,
                "delay_ms": 0,
                "bloom": True,
                "ssao": True,
                "output_dir": str(out_dir),
                "include_image": True,
            },
        )
        self.assertFalse(is_err)
        self.assertTrue(payload["ok"])
        start_xvfb.assert_called_once()
        self.assertTrue(payload["xvfb"])
        self.assertEqual(len(payload["files"]), 3)
        self.assertEqual(payload["complete"]["captures"], 3)
        self.assertEqual(len(payload["jkgmUploads"]), 1)
        self.assertEqual(payload["files"][0]["metadata"]["bloom"], 1)
        self.assertEqual(payload["files"][0]["metadata"]["ssao"], 1)
        self.assertFalse(Path(payload["stagingDir"]).exists())
        self.assertEqual(len(content), 4)  # 1 text + 3 PNGs
        self._verify_source_unmodified()

    def test_04_through_09_live_session_lifecycle(self) -> None:
        # 4. session_start
        start, _, is_err = self._call(
            "session_start",
            {
                "game": "jk",
                "episode": "jk1",
                "map": "01narshadda.jkl",
                "backend": "sdl-offscreen",
                "cog_prefixes": ["gb_", "01_"],
                "puppet_trace": True,
                "dismiss_briefing": True,
            },
        )
        self.assertFalse(is_err)
        self.assertTrue(start["ok"])
        sid = start["session_id"]
        self.assertEqual(start["ping"]["backend"], "sdl-offscreen")
        self.assertTrue(start["state"]["levelActive"])
        self.assertFalse(start["state"]["menuActive"])
        self.assertEqual(start["state"]["graphics"]["sdlVideoDriver"], "offscreen")
        self.assertEqual(len(start["state"]["cogs"]), 2)
        self.assertEqual(start["state"]["player"]["puppetTracks"][0]["key"], "kystand1.key")

        # 5. session_state
        st, _, is_err = self._call("session_state", {"session_id": sid})
        self.assertFalse(is_err)
        self.assertEqual(st["state"]["player"]["position"], [0.0, 0.0, 0.5])

        # 6. session_input (sequence covering all supported actions)
        inp, _, is_err = self._call(
            "session_input",
            {
                "session_id": sid,
                "sequence": [
                    {"op": "tap", "key": "Up", "seconds": 0.05},
                    {"op": "mouse", "dx": 15, "dy": -5},
                    {"op": "button", "button": 1, "down": True},
                    {"op": "button", "button": 1, "down": False},
                    {"op": "text", "text": "hello"},
                    {"op": "rp_cmd", "command": "sit"},
                    {"op": "sleep", "seconds": 0.02},
                    {"op": "release"},
                ],
                "return_state": True,
            },
        )
        self.assertFalse(is_err)
        self.assertEqual(inp["stepsExecuted"], 8)
        self.assertGreater(inp["state"]["player"]["position"][1], 0.1)
        self.assertEqual(inp["state"]["roleplay"]["lastNotice"], "sit")

        # 7. session_capture
        cap, content, is_err = self._call(
            "session_capture",
            {"session_id": sid, "include_image": True, "include_state": True},
        )
        self.assertFalse(is_err)
        self.assertEqual((cap["width"], cap["height"]), (64, 48))
        self.assertTrue(Path(cap["pngPath"]).is_file())
        self.assertEqual(len(content), 2)
        self.assertEqual(content[1]["type"], "image")

        # 8. session_logs
        logs, _, is_err = self._call("session_logs", {"session_id": sid})
        self.assertFalse(is_err)
        self.assertTrue(logs["active"])
        self.assertEqual(logs["puppetTrace"]["totalLines"], 1)
        self.assertEqual(logs["puppetTrace"]["records"][0]["tracks"][0]["key"], "kystand1.key")
        stderr_log = next(item for item in logs["logs"] if item["source"] == "engine.stderr.log")
        self.assertGreaterEqual(stderr_log["matchedLineCount"], 1)

        # 9. session_stop with report generation
        stop, _, is_err = self._call("session_stop", {"session_id": sid, "build_report": True, "cleanup": False})
        self.assertFalse(is_err)
        self.assertTrue(stop["cleanExit"])
        self.assertEqual(stop["exitCode"], 0)
        self.assertTrue(Path(stop["reportPath"]).is_file())
        self.assertTrue(Path(stop["summaryPath"]).is_file())

        # Logs still inspectable after stop when cleanup=False
        logs_after, _, is_err = self._call("session_logs", {"session_id": sid})
        self.assertFalse(is_err)
        self.assertFalse(logs_after["active"])

        # Second session: MotS cutscene (guiState=15, menuActive=False) dismissed via Escape -> levelReady=True
        start2, _, is_err = self._call(
            "session_start",
            {
                "game": "mots",
                "episode": "JKM",
                "map": "s1l1_rebelbase.jkl",
                "backend": "sdl-offscreen",
                "dismiss_briefing": True,
            },
        )
        self.assertFalse(is_err)
        self.assertTrue(start2["levelReady"], f"MotS cutscene was not dismissed: {start2}")
        self.assertTrue(start2["state"]["levelActive"])
        self.assertFalse(start2["state"]["menuActive"])
        self.assertEqual(start2["state"]["guiState"], 5)
        stop2, _, is_err = self._call("session_stop", {"session_id": start2["session_id"], "cleanup": True})
        self.assertFalse(is_err)
        self.assertTrue(stop2["cleanedUp"])
        self.assertFalse(Path(start2["session_dir"]).exists())
        self._verify_source_unmodified()

    def test_10_run_scenario_end_to_end(self) -> None:
        scenario = json.loads((REPO_ROOT / "examples" / "agent" / "jk-smoke.json").read_text(encoding="utf-8"))
        # Speed up waits for unit test
        for step in scenario["steps"]:
            if step["op"] == "wait":
                step["stableFor"] = 0.05
                if "retryTap" in step:
                    step["retryTap"]["every"] = 0.2
            elif step["op"] == "tap":
                step["seconds"] = 0.05
            elif step["op"] == "sleep":
                step["seconds"] = 0.05

        payload, _, is_err = self._call(
            "run_scenario",
            {
                "scenario": scenario,
                "backend": "sdl-offscreen",
                "timeout_seconds": 30,
                "build_report": True,
            },
        )
        self.assertFalse(is_err)
        self.assertTrue(payload["ok"], f"Scenario failed: {payload}")
        self.assertEqual(payload["status"], "passed")
        self.assertEqual(payload["failedSteps"], [])
        self.assertTrue(Path(payload["reportPath"]).is_file())
        self.assertTrue(Path(payload["summaryPath"]).is_file())
        self._verify_source_unmodified()

    def test_subprocess_stdio_wire_cleanliness_and_eof_cleanup(self) -> None:
        cfg_path = self.tmpdir / "mcp-config.json"
        cfg_path.write_text(
            json.dumps({
                "binary": str(self.fake_bin),
                "jk_root": str(self.jk_root),
                "mots_root": str(self.mots_root),
                "sessions_dir": str(self.sessions_dir),
            }),
            encoding="utf-8",
        )
        proc = subprocess.Popen(
            [sys.executable, "-B", str(MCP_DIR / "server.py"), "--config", str(cfg_path)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        assert proc.stdin is not None and proc.stdout is not None
        engine_pid: int | None = None
        try:
            def send(obj: dict) -> None:
                proc.stdin.write((json.dumps(obj) + "\n").encode("utf-8"))
                proc.stdin.flush()

            def recv() -> dict:
                line = proc.stdout.readline()
                self.assertTrue(line, "Unexpected EOF from MCP server")
                return json.loads(line.decode("utf-8"))

            send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-03-26"}})
            init_resp = recv()
            self.assertEqual(init_resp["result"]["serverInfo"]["name"], "openjkdf2-mcp")

            send({"jsonrpc": "2.0", "method": "notifications/initialized"})
            send({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})
            list_resp = recv()
            self.assertEqual({t["name"] for t in list_resp["result"]["tools"]}, EXPECTED_TOOLS)

            send({
                "jsonrpc": "2.0",
                "id": 3,
                "method": "tools/call",
                "params": {
                    "name": "session_start",
                    "arguments": {
                        "game": "jk",
                        "episode": "jk1",
                        "map": "01narshadda.jkl",
                        "backend": "sdl-offscreen",
                    },
                },
            })
            start_resp = recv()
            start_payload = json.loads(start_resp["result"]["content"][0]["text"])
            self.assertTrue(start_payload["ok"])
            engine_pid = start_payload["pid"]
            # Confirm fake engine is alive before closing MCP stdin
            os.kill(engine_pid, 0)

            # Close stdin (EOF) WITHOUT calling session_stop -> server MUST kill engine cleanly!
            proc.stdin.close()
            rc = proc.wait(timeout=10)
            self.assertEqual(rc, 0)

            # Verify engine process is terminated (no orphan/zombie)
            deadline = time.monotonic() + 3.0
            alive = True
            while time.monotonic() < deadline:
                try:
                    os.kill(engine_pid, 0)
                except ProcessLookupError:
                    alive = False
                    break
                time.sleep(0.05)
            self.assertFalse(alive, f"Engine PID {engine_pid} survived MCP server EOF!")
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)
            if proc.stderr is not None:
                proc.stderr.close()
            if proc.stdout is not None:
                proc.stdout.close()
            if engine_pid is not None:
                try:
                    os.kill(engine_pid, 9)
                except ProcessLookupError:
                    pass

    def test_validation_errors_and_case_insensitive_roots(self) -> None:
        # Uppercase JK container names & Resource/Episode dirs must validate and stage with lowercase jk_.cd
        upper_root = self.tmpdir / "jk-upper"
        (upper_root / "Resource").mkdir(parents=True)
        (upper_root / "Episode").mkdir(parents=True)
        (upper_root / "Resource" / "Res2.gob").write_bytes(b"res2")
        (upper_root / "Resource" / "Res1hi.gob").write_bytes(b"res1hi")
        (upper_root / "Episode" / "JK1.GOB").write_bytes(b"jk1")
        (upper_root / "Resource" / "JK_.CD").write_bytes(struct.pack("<I", 0x699232C4))
        inspected = inspect_game_root(upper_root, "jk")
        self.assertTrue(inspected["valid"], f"Uppercase root failed: {inspected}")
        staged_upper = self.tmpdir / "staged-upper"
        stage_isolated_game_dir(upper_root, staged_upper, game="jk")
        self.assertTrue((staged_upper / "resource" / "jk_.cd").is_file())

        # capture_view rejects both shots and top-level pos
        _, _, is_err = self._call(
            "capture_view",
            {
                "game": "jk", "episode": "jk1", "map": "01narshadda.jkl",
                "shots": [{"sector": 0, "pos": [0, 0, 0], "pyr": [0, 0, 0]}],
                "sector": 0, "pos": [0, 0, 0], "pyr": [0, 0, 0],
            },
        )
        self.assertTrue(is_err)

        # capture_view rejects character without multiplayer=True
        _, _, is_err = self._call(
            "capture_view",
            {
                "game": "jk", "episode": "jk1", "map": "01narshadda.jkl",
                "sector": 0, "pos": [0, 0, 0], "pyr": [0, 0, 0],
                "character": "Reviewed",
            },
        )
        self.assertTrue(is_err)

        # run_scenario rejects providing both scenario and scenario_path
        _, _, is_err = self._call(
            "run_scenario",
            {"scenario": {}, "scenario_path": str(REPO_ROOT / "examples" / "agent" / "jk-smoke.json")},
        )
        self.assertTrue(is_err)

        # session_start fails cleanly when binary lacks OPENJKDF2_AGENT_HOOKS
        self.config.binary = self.fake_nohooks_bin
        err_payload, _, is_err = self._call(
            "session_start",
            {
                "game": "jk", "episode": "jk1", "map": "01narshadda.jkl",
                "backend": "sdl-offscreen",
            },
        )
        self.assertTrue(is_err)
        self.assertIn("OPENJKDF2_AGENT_HOOKS", err_payload["error"])
        self.config.binary = self.fake_bin

        # session_input rejects excessive sleep, conflicting op/action, unknown step keys
        start, _, is_err = self._call(
            "session_start",
            {"game": "jk", "episode": "jk1", "map": "01narshadda.jkl", "backend": "sdl-offscreen"},
        )
        self.assertFalse(is_err)
        sid = start["session_id"]
        _, _, is_err = self._call(
            "session_input",
            {"session_id": sid, "sequence": [{"op": "sleep", "seconds": 10.0}] * 4},
        )
        self.assertTrue(is_err)
        _, _, is_err = self._call(
            "session_input",
            {"session_id": sid, "sequence": [{"op": "tap", "action": "release", "key": "Up"}]},
        )
        self.assertTrue(is_err)
        _, _, is_err = self._call(
            "session_input",
            {"session_id": sid, "sequence": [{"op": "release", "bogus": 1}]},
        )
        self.assertTrue(is_err)

        # session_stop rejects build_report=True + cleanup=True
        _, _, is_err = self._call(
            "session_stop",
            {"session_id": sid, "build_report": True, "cleanup": True},
        )
        self.assertTrue(is_err)
        _, _, is_err = self._call("session_stop", {"session_id": sid, "cleanup": True})
        self.assertFalse(is_err)

    def test_subprocess_sigterm_cleanup(self) -> None:
        proc = subprocess.Popen(
            [
                sys.executable, "-B", str(MCP_DIR / "server.py"),
                "--binary", str(self.fake_bin),
                "--jk-root", str(self.jk_root),
                "--sessions-dir", str(self.sessions_dir),
            ],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        assert proc.stdin is not None and proc.stdout is not None
        engine_pid: int | None = None
        try:
            proc.stdin.write((json.dumps({
                "jsonrpc": "2.0",
                "id": 1,
                "method": "tools/call",
                "params": {
                    "name": "session_start",
                    "arguments": {"game": "jk", "episode": "jk1", "map": "01narshadda.jkl", "backend": "sdl-offscreen"},
                },
            }) + "\n").encode("utf-8"))
            proc.stdin.flush()
            resp = json.loads(proc.stdout.readline().decode("utf-8"))
            payload = json.loads(resp["result"]["content"][0]["text"])
            self.assertTrue(payload["ok"])
            engine_pid = payload["pid"]
            os.kill(engine_pid, 0)

            proc.send_signal(signal.SIGTERM)
            rc = proc.wait(timeout=10)
            self.assertEqual(rc, 0)

            deadline = time.monotonic() + 3.0
            alive = True
            while time.monotonic() < deadline:
                try:
                    os.kill(engine_pid, 0)
                except ProcessLookupError:
                    alive = False
                    break
                time.sleep(0.05)
            self.assertFalse(alive, f"Engine PID {engine_pid} survived SIGTERM!")
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)
            if proc.stdin:
                proc.stdin.close()
            if proc.stdout:
                proc.stdout.close()
            if proc.stderr:
                proc.stderr.close()
            if engine_pid is not None:
                try:
                    os.kill(engine_pid, 9)
                except ProcessLookupError:
                    pass

    def test_hung_scenario_engine_timeout_leaves_zero_orphans(self) -> None:
        # Build a mock engine that answers ping, records its PID, ignores SIGTERM, and hangs forever.
        pid_file = self.tmpdir / "hung_engine.pid"
        hung_bin = self.tmpdir / "hung_openjkdf2"
        hung_bin.write_text(
            textwrap.dedent(f"""\
                #!{sys.executable}
                import json, os, signal, time
                from pathlib import Path

                signal.signal(signal.SIGTERM, signal.SIG_IGN)
                agent_dir = Path(os.environ["OPENJKDF2_AGENT_DIR"])
                Path({str(pid_file)!r}).write_text(str(os.getpid()), encoding="ascii")
                cmd_file = agent_dir / "command.txt"
                answered_ping = False
                while True:
                    if not answered_ping and cmd_file.exists():
                        lines = cmd_file.read_text(encoding="ascii").splitlines()
                        cmd_file.unlink()
                        req_id = int(lines[1])
                        resp = {{"schemaVersion": 1, "id": req_id, "command": "ping", "ok": True,
                                 "result": {{"protocol": "openjkdf2-agent-v1", "leaseMs": 2000,
                                            "maxCaptureWaitMs": 10000, "backend": "sdl-offscreen"}}}}
                        tmp = agent_dir / ".resp.tmp"
                        tmp.write_text(json.dumps(resp), encoding="utf-8")
                        os.replace(tmp, agent_dir / "response.json")
                        answered_ping = True
                    time.sleep(0.05)
            """),
            encoding="utf-8",
        )
        hung_bin.chmod(0o755)

        # Case A: run_scenario hits timeout on hung engine -> zero surviving engine processes
        scenario = {
            "schemaVersion": 1,
            "name": "Hung engine timeout check",
            "launch": {"game": "jk", "episode": "jk1", "map": "01narshadda.jkl"},
            "steps": [{"op": "sleep", "name": "wait-short", "seconds": 0.5}],
        }
        self.config.binary = hung_bin
        payload, _, is_err = self._call(
            "run_scenario",
            {
                "scenario": scenario,
                "backend": "sdl-offscreen",
                "timeout_seconds": 1.5,
                "build_report": False,
            },
        )
        self.assertFalse(is_err)
        self.assertFalse(payload["ok"])
        self.assertTrue(pid_file.is_file(), "Hung mock engine never started")
        hung_pid = int(pid_file.read_text(encoding="ascii").strip())
        deadline = time.monotonic() + 3.0
        alive = True
        while time.monotonic() < deadline:
            try:
                os.kill(hung_pid, 0)
            except ProcessLookupError:
                alive = False
                break
            time.sleep(0.05)
        self.assertFalse(alive, f"Hung scenario engine PID {hung_pid} survived timeout!")

        # Case B: belt-and-suspenders reap_orphaned_scenario_processes kills a surviving orphan
        # even if scenario_runner itself was abruptly SIGKILLed before its finally block ran.
        orphan_session = self.sessions_dir / "orphan-sim"
        (orphan_session / "agent").mkdir(parents=True, mode=0o700)
        env = os.environ.copy()
        env["OPENJKDF2_AGENT_DIR"] = str(orphan_session / "agent")
        orphan = subprocess.Popen(
            [sys.executable, "-c", "import signal, time; signal.signal(signal.SIGTERM, signal.SIG_IGN); time.sleep(60)"],
            env=env,
            start_new_session=True,
        )
        try:
            (orphan_session / "run.json").write_text(json.dumps({"pid": orphan.pid}), encoding="utf-8")
            reaped = reap_orphaned_scenario_processes(orphan_session)
            self.assertIn(orphan.pid, reaped)
            orphan.wait(timeout=3)
        finally:
            if orphan.poll() is None:
                orphan.kill()
                orphan.wait(timeout=3)

    def test_no_leaked_stage_dir_on_invalid_output_dir(self) -> None:
        existing_file = self.tmpdir / "not-a-dir.txt"
        existing_file.write_text("file", encoding="utf-8")
        real_out = self.tmpdir / "real-out"
        real_out.mkdir()
        link_out = self.tmpdir / "link-out"
        link_out.symlink_to(real_out)

        before_entries = set(os.listdir(self.sessions_dir))
        for bad_out in (str(self.tmpdir) + "/../escape", str(link_out), str(existing_file)):
            _, _, is_err = self._call(
                "render_probe",
                {
                    "game": "jk", "episode": "jk1", "map": "01narshadda.jkl",
                    "output_dir": bad_out,
                },
            )
            self.assertTrue(is_err)
            _, _, is_err = self._call(
                "capture_view",
                {
                    "game": "jk", "episode": "jk1", "map": "01narshadda.jkl",
                    "sector": 0, "pos": [0, 0, 0], "pyr": [0, 0, 0],
                    "output_dir": bad_out,
                },
            )
            self.assertTrue(is_err)
        after_entries = set(os.listdir(self.sessions_dir))
        self.assertEqual(before_entries, after_entries, f"Leaked staging entries: {after_entries - before_entries}")

    def test_native_xvfb_fallback_unsets_wayland_and_forces_x11(self) -> None:
        env_dump_file = self.tmpdir / "captured_env.json"
        env_bin = self.tmpdir / "env_checker_openjkdf2"
        env_bin.write_text(
            textwrap.dedent(f"""\
                #!{sys.executable}
                import json, os, sys
                from pathlib import Path
                Path({str(env_dump_file)!r}).write_text(json.dumps({{
                    "DISPLAY": os.environ.get("DISPLAY"),
                    "WAYLAND_DISPLAY": os.environ.get("WAYLAND_DISPLAY"),
                    "SDL_VIDEO_DRIVER": os.environ.get("SDL_VIDEO_DRIVER"),
                    "SDL_VIDEODRIVER": os.environ.get("SDL_VIDEODRIVER"),
                }}), encoding="utf-8")
                if "-capture" in sys.argv:
                    # Delegate to normal fake capture output
                    os.execv({str(self.fake_bin)!r}, [{str(self.fake_bin)!r}] + sys.argv[1:])
                os.execv({str(self.fake_bin)!r}, [{str(self.fake_bin)!r}] + sys.argv[1:])
            """),
            encoding="utf-8",
        )
        env_bin.chmod(0o755)
        self.config.binary = env_bin
        self.config.allow_native = True

        fake_xvfb_proc = mock.MagicMock()
        fake_xvfb_proc.pid = 999999
        fake_xvfb_proc.poll.return_value = 0

        patched_env = os.environ.copy()
        patched_env.pop("DISPLAY", None)
        patched_env["WAYLAND_DISPLAY"] = "wayland-0"

        import engine_ops as _engine_ops
        real_stop = _engine_ops.stop_process_group
        guarded_stop = lambda child, **kw: None if child is fake_xvfb_proc else real_stop(child, **kw)

        with (
            mock.patch.dict(os.environ, patched_env, clear=True),
            mock.patch("engine_ops.start_private_xvfb", return_value=(fake_xvfb_proc, ":88")),
            mock.patch("session_manager.start_private_xvfb", return_value=(fake_xvfb_proc, ":88")),
            mock.patch("engine_ops.stop_process_group", side_effect=guarded_stop),
            mock.patch("session_manager.stop_process_group", side_effect=guarded_stop),
        ):
            cap, _, is_err = self._call(
                "capture_view",
                {
                    "game": "jk", "episode": "jk1", "map": "01narshadda.jkl",
                    "backend": "native",
                    "sector": 0, "pos": [0, 0, 0], "pyr": [0, 0, 0],
                    "width": 128, "height": 96,
                },
            )
            self.assertFalse(is_err, f"capture_view failed: {cap}")
            self.assertTrue(cap["ok"])
            cap_env = json.loads(env_dump_file.read_text(encoding="utf-8"))
            self.assertEqual(cap_env["DISPLAY"], ":88")
            self.assertIsNone(cap_env["WAYLAND_DISPLAY"])
            self.assertEqual(cap_env["SDL_VIDEO_DRIVER"], "x11")
            self.assertEqual(cap_env["SDL_VIDEODRIVER"], "x11")

            env_dump_file.unlink()
            start, _, is_err = self._call(
                "session_start",
                {
                    "game": "jk", "episode": "jk1", "map": "01narshadda.jkl",
                    "backend": "native",
                },
            )
            self.assertFalse(is_err, f"session_start failed: {start}")
            sess_env = json.loads(env_dump_file.read_text(encoding="utf-8"))
            self.assertEqual(sess_env["DISPLAY"], ":88")
            self.assertIsNone(sess_env["WAYLAND_DISPLAY"])
            self.assertEqual(sess_env["SDL_VIDEO_DRIVER"], "x11")
            self.assertEqual(sess_env["SDL_VIDEODRIVER"], "x11")
            _, _, is_err = self._call("session_stop", {"session_id": start["session_id"], "cleanup": True})
            self.assertFalse(is_err)

    def test_xvfb_readonly_x11_fallback_and_collision_retry(self) -> None:
        invocations_log = self.tmpdir / "xvfb_invocations.jsonl"
        fake_xvfb = self.tmpdir / "fake_xvfb"
        fake_xvfb.write_text(
            textwrap.dedent(f"""\
                #!{sys.executable}
                import json, os, sys, time
                from pathlib import Path

                argv = sys.argv[1:]
                log_path = Path({str(invocations_log)!r})
                with log_path.open("a", encoding="utf-8") as f:
                    f.write(json.dumps(argv) + "\\n")

                assert argv[0] == "-displayfd", f"Unexpected argv[0]: {{argv}}"
                fd = int(argv[1])
                explicit = argv[-1] if argv[-1].startswith(":") else None
                mode = os.environ.get("FAKE_XVFB_MODE", "ok")

                if mode == "malformed":
                    os.write(fd, b"bad")
                    sys.exit(1)

                if explicit == ":201":
                    # Simulate collision on first candidate: exit 1 with empty displayfd
                    sys.stderr.write("Fatal server error: Server is already active for display 201\\n")
                    sys.exit(1)

                disp = explicit[1:] if explicit else "77"
                os.write(fd, (disp + "\\n").encode("ascii"))
                time.sleep(30)
            """),
            encoding="utf-8",
        )
        fake_xvfb.chmod(0o755)

        reg = ProcessRegistry()
        try:
            # 1. Writable /tmp/.X11-unix -> standard dynamic -displayfd (no :<N> arg)
            log_dir_1 = self.tmpdir / "xvfb-dyn"
            log_dir_1.mkdir()
            with (
                mock.patch("engine_ops.shutil.which", return_value=str(fake_xvfb)),
                mock.patch("engine_ops._x11_socket_dir_readonly", return_value=False),
            ):
                child1, disp1 = start_private_xvfb(log_dir_1, 800, 600, registry=reg)
                try:
                    self.assertEqual(disp1, ":77")
                finally:
                    stop_process_group(child1)
                    reg.unregister(child1)
            calls1 = [json.loads(line) for line in invocations_log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(calls1), 1)
            self.assertFalse(calls1[0][-1].startswith(":"))
            self.assertEqual(calls1[0][0], "-displayfd")

            # 2. Read-only /tmp/.X11-unix -> explicit :<N> at end, collides on :201, succeeds on :202
            invocations_log.unlink()
            log_dir_2 = self.tmpdir / "xvfb-ro"
            log_dir_2.mkdir()
            with (
                mock.patch("engine_ops.shutil.which", return_value=str(fake_xvfb)),
                mock.patch("engine_ops._x11_socket_dir_readonly", return_value=True),
                mock.patch("engine_ops._candidate_x11_displays", return_value=[201, 202, 203]),
            ):
                child2, disp2 = start_private_xvfb(log_dir_2, 1024, 768, registry=reg)
                try:
                    self.assertEqual(disp2, ":202")
                finally:
                    stop_process_group(child2)
                    reg.unregister(child2)
            calls2 = [json.loads(line) for line in invocations_log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(calls2), 2)
            self.assertEqual(calls2[0][-1], ":201")
            self.assertEqual(calls2[1][-1], ":202")
            self.assertEqual(calls2[1][0], "-displayfd")
            # Retry truncated xvfb.log cleanly instead of leaking collision spam
            self.assertEqual((log_dir_2 / "xvfb.log").read_bytes(), b"")

            # 3. Non-empty malformed displayfd output must NOT retry
            invocations_log.unlink()
            log_dir_3 = self.tmpdir / "xvfb-bad"
            log_dir_3.mkdir()
            with (
                mock.patch.dict(os.environ, {"FAKE_XVFB_MODE": "malformed"}),
                mock.patch("engine_ops.shutil.which", return_value=str(fake_xvfb)),
                mock.patch("engine_ops._x11_socket_dir_readonly", return_value=True),
                mock.patch("engine_ops._candidate_x11_displays", return_value=[205, 206]),
            ):
                with self.assertRaises(ToolExecutionError):
                    start_private_xvfb(log_dir_3, 1024, 768, registry=reg)
            calls3 = [json.loads(line) for line in invocations_log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(calls3), 1)
        finally:
            reg.cleanup_all()

    def test_stage_omits_resource_video_and_music_when_include_media_false(self) -> None:
        mots_media_root = self.tmpdir / "mots-with-media"
        make_fake_game_root(mots_media_root, "mots")
        (mots_media_root / "resource" / "VIDEO").mkdir(parents=True)
        (mots_media_root / "resource" / "VIDEO" / "S1L1OCS.SAN").write_bytes(b"SAN-fake-movie")
        (mots_media_root / "resource" / "MUSIC").mkdir(parents=True)
        (mots_media_root / "resource" / "MUSIC" / "track01.ogg").write_bytes(b"OGG-fake-music")

        stage_no_media = self.tmpdir / "stage-no-media"
        stage_isolated_game_dir(mots_media_root, stage_no_media, game="mots", include_media=False)
        self.assertTrue((stage_no_media / "resource" / "jkmres.goo").is_file())
        self.assertTrue((stage_no_media / "resource" / "jk_.cd").is_file())
        self.assertFalse((stage_no_media / "resource" / "VIDEO").exists())
        self.assertFalse((stage_no_media / "resource" / "MUSIC").exists())

        stage_with_media = self.tmpdir / "stage-with-media"
        stage_isolated_game_dir(mots_media_root, stage_with_media, game="mots", include_media=True)
        self.assertTrue((stage_with_media / "resource" / "VIDEO" / "S1L1OCS.SAN").is_file())
        self.assertTrue((stage_with_media / "resource" / "MUSIC" / "track01.ogg").is_file())


if __name__ == "__main__":
    unittest.main(verbosity=2)
