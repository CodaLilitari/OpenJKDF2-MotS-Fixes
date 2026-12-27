#!/usr/bin/env python3
"""Behavioral tests of the real workspace tool; no licensed assets needed."""
import importlib.util
import io
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from contextlib import redirect_stdout
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts/agent_workspace.py"


def load_tool():
    spec = importlib.util.spec_from_file_location("agent_workspace", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class WorkspaceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not SCRIPT.exists():
            raise AssertionError("the agent workspace tool is not implemented")
        cls.tool = load_tool()

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="openjk-agent-test-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.data = self.root / "game"
        (self.data / "resource").mkdir(parents=True)
        (self.data / "episode").mkdir()
        (self.data / "resource/res2.gob").write_bytes(b"synthetic common resources")
        (self.data / "resource/res1hi.gob").write_bytes(b"synthetic audio")
        (self.data / "episode/jk1.gob").write_bytes(b"synthetic episode")
        (self.data / "player").mkdir()
        (self.data / "player/private.plr").write_bytes(b"never import this profile")
        (self.data / "config.json").write_text('{"private":true}')
        self.session = self.root / "session"

    def prepare(self):
        return self.tool.prepare_session(self.data, self.session)

    def peer(self, responder):
        errors = []
        def run():
            try:
                mailbox = self.session / "agent/command.txt"
                deadline = time.monotonic() + 2
                while not mailbox.exists():
                    if time.monotonic() >= deadline:
                        raise AssertionError("no command reached the peer")
                    time.sleep(.002)
                wire = mailbox.read_bytes()
                mailbox.unlink()
                responder(wire)
            except BaseException as exc:
                errors.append(exc)
        thread = threading.Thread(target=run, daemon=True)
        thread.start()
        def join():
            thread.join(3)
            self.assertFalse(thread.is_alive(), "protocol peer did not finish")
            if errors:
                raise errors[0]
        self.addCleanup(join)

    def reply(self, value):
        path = self.session / "agent/reply.tmp"
        path.write_text(json.dumps(value))
        path.replace(self.session / "agent/response.json")

    def test_prepare_copies_assets_without_profile_or_shared_writes(self):
        manifest = self.prepare()
        self.assertEqual(manifest["schemaVersion"], 1)
        self.assertTrue((self.session / ".openjkdf2-agent-session").is_file())
        self.assertEqual(stat.S_IMODE((self.session / ".openjkdf2-agent-session").stat().st_mode), 0o600)
        self.assertEqual(stat.S_IMODE(self.session.stat().st_mode), 0o700)
        self.assertEqual(stat.S_IMODE((self.session / "agent").stat().st_mode), 0o700)
        self.assertEqual((self.session / "resource/res2.gob").read_bytes(), b"synthetic common resources")
        self.assertFalse((self.session / "player").exists())
        self.assertFalse((self.session / "config.json").exists())
        (self.session / "resource/res2.gob").write_bytes(b"session only")
        self.assertEqual((self.data / "resource/res2.gob").read_bytes(), b"synthetic common resources")
        self.assertEqual((self.session / "resource/jk_.cd").read_bytes(), b"\xc4\x32\x92\x69")
        self.assertFalse((self.data / "resource/jk_.cd").exists())

    def droid_data(self):
        import struct
        for name in ("dwCD", "dwMin", "DWhD", "dwStream"):
            (self.data / (name + ".gob")).write_bytes(
                struct.pack("<4sIII", b"GOB ", 20, 12, 1) + b"\0" * 136)

    def test_droidworks_stages_only_gobs_and_the_selected_overrides(self):
        self.droid_data()
        source = self.root / "red"
        (source / "mission").mkdir(parents=True)
        (source / "mission/Incline.jkl").write_text("SECTION: JK\n")
        (source / "wall.mat").write_bytes(b"MAT ")
        (source / "mission.cmp").write_bytes(b"CMP ")
        stage = self.tool.prepare_session(self.data, self.session, game="droidworks", startup=source)
        self.assertFalse((self.session / "resource").exists())
        self.assertFalse((self.session / "player/private.plr").exists())
        self.assertEqual({row["path"] for row in stage["files"]},
                         {"dwCD.GOB", "dwMin.GOB", "dwHD.GOB", "dwStream.GOB",
                          "mission/Incline.jkl", "wall.mat", "mission.cmp"})
        profile = self.session / "Player/Agent/Agent.plr"
        self.assertEqual(stat.S_IMODE(profile.stat().st_mode), 0o600)
        self.assertIn("NAME Agent", profile.read_text())
        self.assertIn("4wheel01", profile.read_text())
        self.assertFalse(stage["generatedInstallMarker"])
        self.assertIsNone(stage["installMarkerSha256"])
        self.assertNotEqual((self.data / "dwCD.gob").stat().st_ino, (self.session / "dwCD.GOB").stat().st_ino)
        self.assertEqual(self.tool.droid_command("engine", "Incline.jkl"),
                         ["engine", "-agent", "-droidworks", "-map", "Incline.jkl", "-windowGUI"])
        self.assertTrue(self.tool.droid_ready({"droidworks": {"mission": "Incline"},
                        "world": "incline.jkl", "levelActive": True, "player": {"battery": 42}}, "Incline.jkl"))
        with self.assertRaises(self.tool.AgentError):
            self.tool.droid_ready({"levelActive": True, "player": {}, "world": "wrong.jkl"}, "Incline.jkl")

    def test_droidworks_rejects_missing_ambiguous_linked_and_truncated_media(self):
        def reject():
            with self.assertRaises(self.tool.AgentError):
                self.tool.prepare_session(self.data, self.session, game="droidworks")
            self.assertFalse(self.session.exists())
        reject()
        self.droid_data()
        file = self.data / "dwMin.gob"
        alias = self.data / "DWMIN.GOB"
        alias.write_bytes(file.read_bytes())
        reject()
        alias.unlink()
        file.write_bytes(b"GOB not a table")
        reject()
        file.unlink()
        file.symlink_to(self.data / "dwCD.gob")
        reject()

    def test_droidworks_checks_edited_mission_before_staging(self):
        self.droid_data()
        source = self.root / "overrides"
        source.mkdir()
        (source / "edited.jkl").write_bytes(b"example")
        with self.assertRaisesRegex(self.tool.AgentError, "Incline.jkl"):
            self.tool.prepare_session(self.data, self.session, game="droidworks", startup=source,
                                      droid_mission="Incline.jkl")
        self.assertFalse(self.session.exists())
        (source / "edited.jkl").rename(source / "INCLINE.JKL")
        self.tool.prepare_session(self.data, self.session, game="droidworks", startup=source,
                                  droid_mission="Incline.jkl")
        self.assertEqual((self.session / "mission/INCLINE.JKL").read_bytes(), b"example")

    def test_droidworks_rejects_conflicting_overlays_and_episode(self):
        self.droid_data()
        source = self.root / "mod"
        source.mkdir()
        for name in ("dwHD.GOB", "Agent.plr", "payload.exe", "old..mat", "unknown.cog"):
            bad = source / name
            bad.write_bytes(b"x")
            with self.subTest(name=name), self.assertRaises(self.tool.AgentError):
                self.tool.prepare_session(self.data, self.session, game="droidworks", startup=source)
            bad.unlink()
        with self.assertRaises(self.tool.AgentError):
            self.tool.prepare_session(self.data, self.session, game="droidworks",
                                      episode_files=[self.data / "episode/jk1.gob"])
        for bad in ("../Mine.jkl", "a b.jkl", "Mine.ndy", "-debug.jkl", "a" * 28 + ".jkl"):
            with self.subTest(bad=bad), self.assertRaises(self.tool.AgentError):
                self.tool.droid_command("engine", bad)
        self.assertFalse(self.session.exists())

    def test_existing_session_is_never_overwritten(self):
        self.session.mkdir()
        (self.session / "keep").write_text("untouched")
        with self.assertRaises((self.tool.AgentError, FileExistsError)):
            self.prepare()
        self.assertEqual((self.session / "keep").read_text(), "untouched")

    def test_missing_resources_fail_before_creating_session(self):
        (self.data / "resource/res2.gob").unlink()
        with self.assertRaises(self.tool.AgentError):
            self.prepare()
        self.assertFalse(self.session.exists())

    def test_wrong_game_install_marker_is_rejected(self):
        (self.data / "resource/jk_.cd").write_bytes(b"\x29\x69\x42\x3b")
        with self.assertRaises(self.tool.AgentError):
            self.prepare()
        self.assertFalse(self.session.exists())

    def test_symlink_escape_in_assets_is_rejected(self):
        outside = self.root / "outside.txt"
        outside.write_text("not game data")
        (self.data / "resource/escape").symlink_to(outside)
        with self.assertRaises(self.tool.AgentError):
            self.prepare()
        self.assertFalse(self.session.exists())

    def test_session_inside_data_is_rejected(self):
        with self.assertRaises(self.tool.AgentError):
            self.tool.prepare_session(self.data, self.data / "resource/session")
        self.assertFalse((self.data / "resource/session").exists())

    def test_commands_reject_protocol_injection_and_bad_ranges(self):
        for command in ["key 26 1\nquit", "key 0 1", "key 256 1", "key 26 2",
                        "mouse 2049 0", "button 6 1", "quit extra", "state\x00",
                        "text ", "text " + "x" * 128, "rp_cmd ", "rp_cmd " + "x" * 128,
                        "rp_cmd /sit\tfoo", "console godmode"]:
            with self.subTest(command=command):
                with self.assertRaises(self.tool.AgentError):
                    self.tool.validate_command(command)
        for command in ["ping", "state", "key 26 1", "mouse -20 15",
                        "button 1 0", "release", "capture", "quit", "text Agent 1",
                        "rp_cmd /sit", "rp_cmd /rpname Dash"]:
            self.assertEqual(self.tool.validate_command(command), command)

    def test_named_keys_follow_sdl_scancodes(self):
        self.assertEqual(self.tool.keycode("W"), 26)
        self.assertEqual(self.tool.keycode("Up"), 82)
        self.assertEqual(self.tool.keycode("F9"), 66)
        self.assertEqual(self.tool.keycode("Escape"), 41)
        self.assertEqual(self.tool.keycode("4"), 4)
        self.assertEqual(self.tool.keycode("Digit4"), 33)
        with self.assertRaises(self.tool.AgentError):
            self.tool.keycode("not-a-key")

    def test_request_uses_exact_wire_and_matched_receipt(self):
        self.prepare()
        def respond(wire):
            self.assertEqual(wire, b"openjkdf2-agent-v1\n1\nstate\n")
            self.reply({"schemaVersion": 1, "id": 1, "command": "state", "ok": True,
                        "result": {"world": "fixture.jkl"}})
        self.peer(respond)
        response = self.tool.Client(self.session, timeout=1).request("state")
        self.assertEqual(response["result"]["world"], "fixture.jkl")
        history = (self.session / "agent/commands.jsonl").read_text().splitlines()
        self.assertEqual(json.loads(history[-1])["response"]["id"], 1)

    def test_stale_receipt_does_not_acknowledge_new_command(self):
        self.prepare()
        self.reply({"schemaVersion": 1, "id": 7, "command": "ping", "ok": True,
                    "result": {"stale": True}})
        def respond(wire):
            self.assertEqual(wire, b"openjkdf2-agent-v1\n8\nping\n")
            time.sleep(.02)
            self.reply({"schemaVersion": 1, "id": 8, "command": "ping", "ok": True,
                        "result": {"fresh": True}})
        self.peer(respond)
        response = self.tool.Client(self.session, timeout=1).request("ping")
        self.assertEqual(response["result"], {"fresh": True})

    def test_timeout_preserves_unconsumed_command(self):
        self.prepare()
        client = self.tool.Client(self.session, timeout=.04)
        with self.assertRaises(self.tool.AgentTimeout):
            client.request("key 26 1")
        self.assertEqual((self.session / "agent/command.txt").read_bytes(),
                         b"openjkdf2-agent-v1\n1\nkey 26 1\n")
        with self.assertRaises(self.tool.AgentError):
            client.request("quit")

    def test_engine_rejection_is_not_reported_as_success(self):
        self.prepare()
        self.peer(lambda wire: self.reply({"schemaVersion": 1, "id": 1, "command": "capture",
                                           "ok": False, "error": "no rendered frame"}))
        with self.assertRaisesRegex(self.tool.AgentError, "no rendered frame"):
            self.tool.Client(self.session, timeout=1).request("capture")

    def test_reply_symlink_is_never_followed(self):
        self.prepare()
        external = self.root / "external.json"
        external.write_text('{"id":100}')
        (self.session / "agent/response.json").symlink_to(external)
        with self.assertRaises(self.tool.AgentError):
            self.tool.Client(self.session, timeout=.04).request("ping")
        self.assertFalse((self.session / "agent/command.txt").exists())

    def test_boolean_receipt_cannot_acknowledge_integer_command(self):
        self.prepare()
        self.peer(lambda wire: self.reply({"schemaVersion": True, "id": True, "command": "state",
                                           "ok": True, "result": {}}))
        with self.assertRaises(self.tool.AgentError):
            self.tool.Client(self.session, timeout=.1).request("state")

    def test_history_fifo_cannot_block_request_timeout(self):
        self.prepare()
        os.mkfifo(self.session / "agent/commands.jsonl", 0o600)
        try:
            completed = subprocess.run([sys.executable, str(SCRIPT), "command", "--session",
                                        str(self.session), "--timeout", ".05", "ping"],
                                       capture_output=True, text=True, timeout=1)
        except subprocess.TimeoutExpired:
            self.fail("history FIFO bypassed the request timeout")
        self.assertEqual(completed.returncode, 2)
        self.assertFalse((self.session / "agent/command.txt").exists())

    def test_history_failure_preserves_original_command_timeout(self):
        self.prepare()
        def respond(wire):
            history = self.session / "agent/commands.jsonl"
            history.unlink(missing_ok=True)
            history.mkdir()
        self.peer(respond)
        with self.assertRaises(self.tool.AgentTimeout):
            self.tool.Client(self.session, timeout=.1).request("state")

    def test_history_failure_after_receipt_reports_already_completed_command(self):
        self.prepare()
        def respond(wire):
            history = self.session / "agent/commands.jsonl"
            history.unlink(missing_ok=True)
            history.mkdir()
            self.reply({"schemaVersion": 1, "id": 1, "command": "ping", "ok": True, "result": {}})
        self.peer(respond)
        with self.assertRaisesRegex(self.tool.AgentError, "completed"):
            self.tool.Client(self.session, timeout=1).request("ping")

    def test_second_writer_cannot_enter_locked_exchange(self):
        import fcntl
        self.prepare()
        lock = open(self.session / "agent/client.lock", "w")
        self.addCleanup(lock.close)
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        with self.assertRaises(self.tool.AgentTimeout):
            self.tool.Client(self.session, timeout=.04).request("ping")
        self.assertFalse((self.session / "agent/command.txt").exists())

    def test_stop_child_reaps_owned_process(self):
        child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(30)"],
                                 start_new_session=True)
        self.addCleanup(lambda: child.poll() is None and child.kill())
        self.tool.stop_child(child, grace=.1)
        self.assertIsNotNone(child.poll())

    def test_crashed_engine_has_failed_durable_receipt(self):
        self.prepare()
        engine = self.root / "engine"
        engine.write_text(f"#!{sys.executable}\nimport json,pathlib,time,os\n"
                          "pathlib.Path('observed-env.json').write_text(json.dumps({'runtime':os.environ.get('XDG_RUNTIME_DIR')}))\n"
                          "p=pathlib.Path('agent/command.txt')\n"
                          "while not p.exists(): time.sleep(.005)\n"
                          "request_id=int(p.read_text().splitlines()[1]); p.unlink()\n"
                          "reply={'schemaVersion':1,'id':request_id,'command':'ping','ok':True,'result':{}}\n"
                          "tmp=pathlib.Path('agent/response.tmp'); tmp.write_text(json.dumps(reply))\n"
                          "tmp.replace('agent/response.json')\n"
                          "time.sleep(.15)\nraise SystemExit(17)\n")
        engine.chmod(0o700)
        args = SimpleNamespace(session=self.session, binary=engine, seconds=1,
                               episode="jk1", map="01narshadda.jkl", software=False,
                               audio=False, xvfb=False, width=1024, height=768)
        old_display = os.environ.get("DISPLAY")
        os.environ["DISPLAY"] = ":unused-for-test"
        try:
            with redirect_stdout(io.StringIO()), self.assertRaises(self.tool.AgentError):
                self.tool.run_session(args)
        finally:
            if old_display is None:
                os.environ.pop("DISPLAY", None)
            else:
                os.environ["DISPLAY"] = old_display
        record = json.loads((self.session / "run.json").read_text())
        self.assertEqual(record["status"], "failed")
        self.assertEqual(record["exitCode"], 17)
        self.assertIn("17", record["error"])
        observed = json.loads((self.session / "observed-env.json").read_text())
        self.assertEqual(observed["runtime"], str(self.session / "xdg/runtime"))
        self.assertEqual(stat.S_IMODE((self.session / "xdg/runtime").stat().st_mode), 0o700)

    def test_stop_child_terminates_descendants_after_leader_exits(self):
        import signal
        pidfile = self.root / "descendant.pid"
        code = ("import os,signal,time,pathlib\n"
                "if os.fork()==0:\n"
                " signal.signal(signal.SIGTERM,signal.SIG_IGN)\n"
                f" tmp = pathlib.Path({str(pidfile.with_suffix('.tmp'))!r})\n"
                " tmp.write_text(str(os.getpid()))\n"
                f" tmp.replace({str(pidfile)!r})\n"
                " time.sleep(30)\n"
                "else:\n time.sleep(30)\n")
        child = subprocess.Popen([sys.executable, "-c", code], start_new_session=True)
        def cleanup():
            try:
                os.killpg(child.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            child.wait(timeout=3)
        self.addCleanup(cleanup)
        deadline = time.monotonic() + 2
        while not pidfile.exists() and time.monotonic() < deadline:
            time.sleep(.01)
        self.assertTrue(pidfile.exists())
        descendant = int(pidfile.read_text())
        self.tool.stop_child(child, grace=.05)
        status = Path(f"/proc/{descendant}/stat")
        deadline = time.monotonic() + 1
        while status.exists() and status.read_text().split(")", 1)[1].strip().split()[0] != "Z":
            if time.monotonic() >= deadline:
                self.fail("owned descendant survived cleanup")
            time.sleep(.01)

    def test_xvfb_requires_a_complete_display_line(self):
        for label, writes, succeeds in (
            ("split", [b"71", b"\n"], True),
            ("truncated", [b"71"], False),
            ("overlong", [b"1" * 33, b"\n"], False),
        ):
            with self.subTest(label=label):
                directory = self.root / label
                directory.mkdir()
                fake = directory / "Xvfb"
                fake.write_text(f"#!{sys.executable}\nimport os, sys, time\n"
                                "fd = int(sys.argv[2])\n"
                                f"for part in {writes!r}:\n"
                                "    os.write(fd, part)\n"
                                "    time.sleep(.05)\n"
                                "os.close(fd)\n"
                                "time.sleep(30)\n")
                fake.chmod(0o700)
                with patch.object(self.tool.shutil, "which", return_value=str(fake)):
                    if succeeds:
                        child, display = self.tool.start_xvfb(directory)
                        self.addCleanup(self.tool.stop_child, child)
                        self.assertEqual(display, ":71")
                    else:
                        with self.assertRaises(self.tool.AgentError):
                            child, _ = self.tool.start_xvfb(directory)
                            self.addCleanup(self.tool.stop_child, child)

    def test_signal_during_display_startup_stops_owned_child(self):
        import signal
        self.prepare()
        fakebin = self.root / "bin"
        fakebin.mkdir()
        pidfile = self.root / "xvfb.pid"
        fake = fakebin / "Xvfb"
        fake.write_text(f"#!{sys.executable}\nimport os,time,pathlib\n"
                        f"tmp = pathlib.Path({str(pidfile.with_suffix('.tmp'))!r})\n"
                        "tmp.write_text(str(os.getpid()))\n"
                        f"tmp.replace({str(pidfile)!r})\n"
                        "time.sleep(30)\n")
        fake.chmod(0o700)
        env = dict(os.environ, PATH=str(fakebin) + os.pathsep + os.environ["PATH"])
        log = open(self.root / "launcher.log", "w")
        self.addCleanup(log.close)
        launcher = subprocess.Popen([sys.executable, str(SCRIPT), "run", "--binary", "/bin/true",
                                     "--session", str(self.session), "--xvfb"], env=env,
                                    stdout=log, stderr=log, start_new_session=True)
        def cleanup():
            if launcher.poll() is None:
                launcher.kill()
            launcher.wait(timeout=3)
            if pidfile.exists():
                try:
                    os.killpg(int(pidfile.read_text()), signal.SIGKILL)
                except ProcessLookupError:
                    pass
        self.addCleanup(cleanup)
        deadline = time.monotonic() + 3
        while not pidfile.exists() and time.monotonic() < deadline:
            time.sleep(.01)
        self.assertTrue(pidfile.exists())
        launcher.terminate()
        launcher.wait(timeout=3)
        pid = int(pidfile.read_text())
        with self.assertRaises(ProcessLookupError):
            os.kill(pid, 0)
        record = json.loads((self.session / "run.json").read_text())
        self.assertEqual(record["status"], "failed")
        self.assertIn("finishedAt", record)

    def test_resolve_backend_and_cog_prefix_validation(self):
        self.assertEqual(self.tool.resolve_backend(None, xvfb=False, has_display=True), ("native", False))
        self.assertEqual(self.tool.resolve_backend(None, xvfb=False, has_display=False), ("xvfb", True))
        self.assertEqual(self.tool.resolve_backend(None, xvfb=True, has_display=True), ("xvfb", True))
        self.assertEqual(self.tool.resolve_backend("xvfb", xvfb=False, has_display=True), ("xvfb", True))
        self.assertEqual(self.tool.resolve_backend("xvfb", xvfb=True, has_display=True), ("xvfb", True))
        self.assertEqual(self.tool.resolve_backend("native", xvfb=False, has_display=False), ("native", False))
        self.assertEqual(self.tool.resolve_backend("sdl-offscreen", xvfb=False, has_display=True), ("sdl-offscreen", False))
        for bad_kwargs in (
            {"backend": "sdl-offscreen", "xvfb": True},
            {"backend": "native", "xvfb": True},
            {"backend": "wayland", "xvfb": False},
        ):
            with self.subTest(bad_kwargs=bad_kwargs), self.assertRaises(self.tool.AgentError):
                self.tool.resolve_backend(bad_kwargs["backend"], xvfb=bad_kwargs["xvfb"], has_display=True)

        self.assertIsNone(self.tool.validate_cog_prefixes(None))
        self.assertIsNone(self.tool.validate_cog_prefixes(""))
        self.assertIsNone(self.tool.validate_cog_prefixes([]))
        self.assertEqual(self.tool.validate_cog_prefixes("*"), "*")
        self.assertEqual(self.tool.validate_cog_prefixes("01_,gb_,my-mod.v2"), "01_,gb_,my-mod.v2")
        self.assertEqual(self.tool.validate_cog_prefixes(["01_", "gb_"]), "01_,gb_")
        self.assertEqual(self.tool.validate_cog_prefixes(",".join(f"p{i}" for i in range(16))),
                         ",".join(f"p{i}" for i in range(16)))
        self.assertEqual(self.tool.validate_cog_prefixes("a" * 32), "a" * 32)
        for bad in (",", "gb_,", ",gb_", "gb_,,01_", " gb_", "gb_ ", "a*", "**",
                    "sub/gb_", "sub\\gb_", "gb_!", "a" * 33,
                    ",".join(f"p{i}" for i in range(17)), ["a,b"], [123]):
            with self.subTest(bad=bad), self.assertRaises(self.tool.AgentError):
                self.tool.validate_cog_prefixes(bad)

    def test_sdl_offscreen_backend_env_without_xvfb(self):
        self.prepare()
        engine = self.root / "offscreen-engine"
        engine.write_text(
            f"#!{sys.executable}\n"
            "import json, os, pathlib, time\n"
            "keys = ['OPENJKDF2_AGENT_BACKEND', 'SDL_VIDEO_DRIVER', 'SDL_VIDEODRIVER',\n"
            "        'DISPLAY', 'WAYLAND_DISPLAY', 'OPENJKDF2_AGENT_WIDTH', 'OPENJKDF2_AGENT_HEIGHT',\n"
            "        'LIBGL_ALWAYS_SOFTWARE', 'GALLIUM_DRIVER', 'LP_NUM_THREADS',\n"
            "        'MESA_SHADER_CACHE_DISABLE', 'OPENJKDF2_AGENT_COG_PREFIXES',\n"
            "        'OPENJKDF2_PUPPET_TRACE', 'SDL_AUDIO_DRIVER', 'SDL_AUDIODRIVER',\n"
            "        'OPENJKDF2_CAPTURE_REQUEST']\n"
            "pathlib.Path('observed-env.json').write_text(json.dumps({k: os.environ.get(k) for k in keys}))\n"
            "p = pathlib.Path('agent/command.txt')\n"
            "while True:\n"
            "    if not p.exists():\n"
            "        time.sleep(.005)\n"
            "        continue\n"
            "    lines = p.read_text().splitlines()\n"
            "    p.unlink()\n"
            "    rid = int(lines[1]); verb = lines[2].split(' ', 1)[0]\n"
            "    result = {'protocol': 'openjkdf2-agent-v1', 'backend': os.environ.get('OPENJKDF2_AGENT_BACKEND')} if verb == 'ping' else {'released': True}\n"
            "    tmp = pathlib.Path('agent/response.tmp')\n"
            "    tmp.write_text(json.dumps({'schemaVersion': 1, 'id': rid, 'command': verb, 'ok': True, 'result': result}))\n"
            "    tmp.replace('agent/response.json')\n"
            "    if verb == 'quit':\n"
            "        raise SystemExit(0)\n"
        )
        engine.chmod(0o700)
        args = SimpleNamespace(session=self.session, binary=engine, seconds=1,
                               episode="jk1", map="01narshadda.jkl", software=True,
                               audio=False, xvfb=False, backend="sdl-offscreen",
                               cog_prefixes="01_,gb_", puppet_trace=True,
                               width=800, height=600)
        env_patch = {"DISPLAY": ":99", "WAYLAND_DISPLAY": "wayland-0", "OPENJKDF2_CAPTURE_REQUEST": "/bad"}
        with patch.dict(os.environ, env_patch), \
                patch.object(self.tool, "start_xvfb", side_effect=AssertionError("Xvfb must not start for sdl-offscreen")), \
                redirect_stdout(io.StringIO()):
            record = self.tool.run_session(args, controller=lambda s, d, i: None)
        self.assertEqual(record["status"], "completed")
        self.assertEqual(record["backend"], "sdl-offscreen")
        self.assertEqual(record["cogPrefixes"], ["01_", "gb_"])
        self.assertTrue(record["puppetTrace"])
        self.assertNotIn("display", record)
        observed = json.loads((self.session / "observed-env.json").read_text())
        self.assertEqual(observed["OPENJKDF2_AGENT_BACKEND"], "sdl-offscreen")
        self.assertEqual(observed["SDL_VIDEO_DRIVER"], "offscreen")
        self.assertEqual(observed["SDL_VIDEODRIVER"], "offscreen")
        self.assertIsNone(observed["DISPLAY"])
        self.assertIsNone(observed["WAYLAND_DISPLAY"])
        self.assertIsNone(observed["OPENJKDF2_CAPTURE_REQUEST"])
        self.assertEqual(observed["OPENJKDF2_AGENT_WIDTH"], "800")
        self.assertEqual(observed["OPENJKDF2_AGENT_HEIGHT"], "600")
        self.assertEqual(observed["LIBGL_ALWAYS_SOFTWARE"], "1")
        self.assertEqual(observed["GALLIUM_DRIVER"], "llvmpipe")
        self.assertEqual(observed["LP_NUM_THREADS"], "1")
        self.assertEqual(observed["MESA_SHADER_CACHE_DISABLE"], "true")
        self.assertEqual(observed["OPENJKDF2_AGENT_COG_PREFIXES"], "01_,gb_")
        self.assertEqual(observed["OPENJKDF2_PUPPET_TRACE"], "1")
        self.assertEqual(observed["SDL_AUDIO_DRIVER"], "dummy")
        self.assertEqual(observed["SDL_AUDIODRIVER"], "dummy")

    def test_invalid_backend_or_cog_prefixes_fail_before_creating_run_json(self):
        self.prepare()
        engine = self.root / "dummy-engine"
        engine.write_text("#!/bin/sh\nexit 0\n")
        engine.chmod(0o700)
        for overrides in ({"backend": "sdl-offscreen", "xvfb": True}, {"cog_prefixes": "../bad"}):
            with self.subTest(overrides=overrides):
                params = dict(session=self.session, binary=engine, seconds=1,
                              episode="jk1", map="01narshadda.jkl", software=False,
                              audio=False, xvfb=False, backend=None, cog_prefixes=None,
                              puppet_trace=False, width=1024, height=768)
                params.update(overrides)
                args = SimpleNamespace(**params)
                with self.assertRaises(self.tool.AgentError):
                    self.tool.run_session(args)
                self.assertFalse((self.session / "run.json").exists())

    def test_cli_run_accepts_backend_cog_prefixes_and_puppet_trace(self):
        self.prepare()
        engine = self.root / "cli-engine"
        engine.write_text(
            f"#!{sys.executable}\n"
            "import json, os, pathlib, time\n"
            "p = pathlib.Path('agent/command.txt')\n"
            "while True:\n"
            "    if not p.exists(): time.sleep(.005); continue\n"
            "    lines = p.read_text().splitlines(); p.unlink()\n"
            "    rid = int(lines[1]); verb = lines[2].split(' ', 1)[0]\n"
            "    tmp = pathlib.Path('agent/response.tmp')\n"
            "    tmp.write_text(json.dumps({'schemaVersion': 1, 'id': rid, 'command': verb, 'ok': True, 'result': {}}))\n"
            "    tmp.replace('agent/response.json')\n"
            "    if verb == 'quit': raise SystemExit(0)\n"
        )
        engine.chmod(0o700)
        with patch.object(self.tool, "start_xvfb", side_effect=AssertionError("Xvfb must not start")), \
                redirect_stdout(io.StringIO()):
            code = self.tool.main([
                "run", "--binary", str(engine), "--session", str(self.session),
                "--backend", "sdl-offscreen", "--software", "--cog-prefixes", "*",
                "--puppet-trace", "--seconds", "1",
            ])
        self.assertEqual(code, 0)
        record = json.loads((self.session / "run.json").read_text())
        self.assertEqual(record["status"], "completed")
        self.assertEqual(record["backend"], "sdl-offscreen")
        self.assertEqual(record["cogPrefixes"], ["*"])
        self.assertTrue(record["puppetTrace"])

    def test_xvfb_readonly_x11_fallback_and_collision_retry(self):
        sockdir = self.root / "x11-unix"
        sockdir.mkdir()
        (sockdir / "X0").write_text("")
        (sockdir / "X120").write_text("")
        proc_unix = self.root / "proc-unix"
        proc_unix.write_text(
            "Num RefCount Protocol Flags Type St Inode Path\n"
            "0000: 0002 0000 0001 0001 01 100 /tmp/.X11-unix/X0\n"
            "0001: 0002 0000 0001 0001 01 101 @/tmp/.X11-unix/X250\n"
        )
        used = self.tool._used_x11_displays(socket_dir=sockdir, proc_unix=proc_unix)
        self.assertEqual(used, {0, 120, 250})
        candidates = self.tool._candidate_x11_displays(16, socket_dir=sockdir, proc_unix=proc_unix)
        self.assertEqual(len(candidates), 16)
        self.assertTrue(all(99 <= d <= 899 and d not in used for d in candidates))

        # Writable /tmp/.X11-unix keeps standard dynamic -displayfd with no explicit :<disp>.
        writable_dir = self.root / "xvfb-writable"
        writable_dir.mkdir()
        args_file = writable_dir / "seen-args.json"
        fake_writable = writable_dir / "Xvfb"
        fake_writable.write_text(
            f"#!{sys.executable}\nimport json, os, pathlib, sys, time\n"
            f"pathlib.Path({str(args_file)!r}).write_text(json.dumps(sys.argv[1:]))\n"
            "fd = int(sys.argv[2])\n"
            "os.write(fd, b'88\\n'); os.close(fd)\n"
            "time.sleep(30)\n"
        )
        fake_writable.chmod(0o700)
        with patch.object(self.tool.shutil, "which", return_value=str(fake_writable)), \
                patch.object(self.tool, "_x11_socket_dir_readonly", return_value=False):
            child, display = self.tool.start_xvfb(writable_dir)
            self.addCleanup(self.tool.stop_child, child)
            self.assertEqual(display, ":88")
        seen = json.loads(args_file.read_text())
        self.assertEqual(seen[0], "-displayfd")
        self.assertFalse(seen[-1].startswith(":"))

        # Read-only /tmp/.X11-unix appends :<disp>, retries on rc=1 empty-fd collision,
        # and truncates xvfb.log on retry.
        ro_dir = self.root / "xvfb-ro"
        ro_dir.mkdir()
        attempts_file = ro_dir / "attempts.json"
        fake_ro = ro_dir / "Xvfb"
        fake_ro.write_text(
            f"#!{sys.executable}\nimport json, os, pathlib, sys, time\n"
            f"p = pathlib.Path({str(attempts_file)!r})\n"
            "seen = json.loads(p.read_text()) if p.exists() else []\n"
            "seen.append(sys.argv[1:])\n"
            "p.write_text(json.dumps(seen))\n"
            "disp = sys.argv[-1]\n"
            "if disp == ':201':\n"
            "    sys.stderr.write('collision on :201\\n'); sys.stderr.flush()\n"
            "    raise SystemExit(1)\n"
            "sys.stderr.write(f'bound {disp}\\n'); sys.stderr.flush()\n"
            "fd = int(sys.argv[2])\n"
            "os.write(fd, (disp[1:] + '\\n').encode('ascii')); os.close(fd)\n"
            "time.sleep(30)\n"
        )
        fake_ro.chmod(0o700)
        with patch.object(self.tool.shutil, "which", return_value=str(fake_ro)), \
                patch.object(self.tool, "_x11_socket_dir_readonly", return_value=True), \
                patch.object(self.tool, "_candidate_x11_displays", return_value=[201, 202]):
            child, display = self.tool.start_xvfb(ro_dir)
            self.addCleanup(self.tool.stop_child, child)
            self.assertEqual(display, ":202")
        attempts = json.loads(attempts_file.read_text())
        self.assertEqual(len(attempts), 2)
        self.assertEqual(attempts[0][0], "-displayfd")
        self.assertEqual(attempts[0][-1], ":201")
        self.assertEqual(attempts[1][-1], ":202")
        log_text = (ro_dir / "xvfb.log").read_text()
        self.assertNotIn("collision on :201", log_text)
        self.assertIn("bound :202", log_text)

        # Truncated non-empty output must NOT retry even under read-only /tmp/.X11-unix.
        trunc_dir = self.root / "xvfb-ro-trunc"
        trunc_dir.mkdir()
        trunc_count = trunc_dir / "count.txt"
        fake_trunc = trunc_dir / "Xvfb"
        fake_trunc.write_text(
            f"#!{sys.executable}\nimport os, pathlib, sys\n"
            f"p = pathlib.Path({str(trunc_count)!r})\n"
            "p.write_text(str(int(p.read_text()) + 1 if p.exists() else 1))\n"
            "fd = int(sys.argv[2])\n"
            "os.write(fd, b'201'); os.close(fd)\n"
            "raise SystemExit(1)\n"
        )
        fake_trunc.chmod(0o700)
        with patch.object(self.tool.shutil, "which", return_value=str(fake_trunc)), \
                patch.object(self.tool, "_x11_socket_dir_readonly", return_value=True), \
                patch.object(self.tool, "_candidate_x11_displays", return_value=[201, 202]):
            with self.assertRaises(self.tool.AgentError):
                self.tool.start_xvfb(trunc_dir)
        self.assertEqual(trunc_count.read_text(), "1")

    def test_slow_fsync_does_not_skip_polling_for_receipt(self):
        self.prepare()
        real_fsync = os.fsync
        fsync_calls = []

        def slow_fsync(fd):
            fsync_calls.append(fd)
            time.sleep(.06)
            return real_fsync(fd)

        def respond(wire):
            self.assertEqual(wire, b"openjkdf2-agent-v1\n1\nstate\n")
            time.sleep(.02)
            self.reply({"schemaVersion": 1, "id": 1, "command": "state", "ok": True,
                        "result": {"world": "after-fsync.jkl"}})

        self.peer(respond)
        with patch.object(self.tool.os, "fsync", side_effect=slow_fsync):
            response = self.tool.Client(self.session, timeout=.08).request("state")
        self.assertGreaterEqual(len(fsync_calls), 2)
        self.assertEqual(response["result"]["world"], "after-fsync.jkl")


if __name__ == "__main__":
    unittest.main()
