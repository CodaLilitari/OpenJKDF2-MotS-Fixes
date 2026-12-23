#!/usr/bin/env python3
"""Two co-op engines on this machine, each played by the pilot built into the
agent hooks. See docs/CAMPAIGN_PILOT.md.

    campaign_pilot.py prepare [LEVEL...]   map the levels (once; hours for all)
    campaign_pilot.py play LEVEL           one level with both players
    campaign_pilot.py campaign             level 1 to the credits without a break
                                           (Jedi Knight: --side dark for the other end)
    campaign_pilot.py check RUN            what a finished run proves

The game's own files are read from --game (or JKDF2_GAME) and copied only into
the private work folder (--work or OPENJKDF2_PILOT_WORK).
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess
import sys
import time
import zlib

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import agent_workspace
import jk_levels
import level_rules

GAMES = {  # by the file that holds the campaign: its name for the engine, what to copy, what to read levels and scripts from
    "JK1.gob": ("JK1", {"resource": ("Res1hi.gob", "Res2.gob", "jk_.cd"), "episode": ("JK1.gob",)}, ("Res2.gob", "JK1.gob")),
    "JKM.goo": ("JKM", {"resource": ("JKMRES.goo", "JKMsndLO.goo", "jk_.cd"), "episode": ("JKM.goo",)}, ("JKMRES.goo", "JKM.goo")),
}
FAKETIME = ("/usr/lib/x86_64-linux-gnu/faketime/libfaketimeMT.so.1", "/usr/lib/aarch64-linux-gnu/faketime/libfaketimeMT.so.1",
            "/usr/lib64/faketime/libfaketimeMT.so.1", "/usr/lib/faketime/libfaketimeMT.so.1")
CREDITS = "screen gui 13"


def find(folder, name):
    """Installed copies differ in upper and lower case."""
    for entry in folder.iterdir() if folder.is_dir() else ():
        if entry.name.lower() == name.lower():
            return entry
    return None


def which_game(game):
    episodes = find(game, "episode")
    for name, about in GAMES.items():
        if episodes and find(episodes, name):
            return about
    sys.exit(f"no Jedi Knight and no Mysteries of the Sith in {game}")


def game_file(game, folder, name):
    where = find(game, folder)
    found = find(where, name) if where else None
    if not found:
        sys.exit(f"{folder}/{name} not found in {game}; --game must be an installation of Jedi Knight or Mysteries of the Sith")
    return found


def stage(options, target):
    """A session folder of its own for one engine."""
    shutil.rmtree(target, ignore_errors=True)
    target.mkdir(parents=True, mode=0o700)
    (target / "agent").mkdir(mode=0o700)
    for folder, names in which_game(options.game)[1].items():
        (target / folder).mkdir()
        for name in names:
            source, copy = game_file(options.game, folder, name), target / folder / name
            try:
                if source.stat().st_size < 1 << 20:
                    raise OSError("small enough to copy")
                os.link(source, copy)
            except OSError:
                shutil.copyfile(source, copy)
    marker = target / ".openjkdf2-agent-session"
    marker.write_text("openjkdf2-agent-session-v1\n")
    marker.chmod(0o600)
    return target


def launch(options, session, level, network, pilot, speed=1.0, extra=None):
    env = {key: value for key, value in os.environ.items() if key not in ("DISPLAY", "WAYLAND_DISPLAY")}
    for name, folder in (("XDG_DATA_HOME", "data"), ("XDG_CONFIG_HOME", "config"), ("XDG_CACHE_HOME", "cache"),
                         ("XDG_STATE_HOME", "state"), ("XDG_RUNTIME_DIR", "runtime")):
        (session / "xdg" / folder).mkdir(parents=True, exist_ok=True, mode=0o700)
        env[name] = str(session / "xdg" / folder)
    env.update(OPENJKDF2_AGENT_DIR=str(session / "agent"), OPENJKDF2_AGENT_BACKEND="sdl-offscreen",
               OPENJKDF2_AGENT_WIDTH="640", OPENJKDF2_AGENT_HEIGHT="480", OPENJKDF2_AGENT_NETWORK=network,
               SDL_VIDEO_DRIVER="offscreen", SDL_VIDEODRIVER="offscreen", SDL_AUDIO_DRIVER="dummy", SDL_AUDIODRIVER="dummy",
               ALSOFT_DRIVERS="null", LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="1",
               MESA_SHADER_CACHE_DISABLE="true", OPENJKDF2_PILOT=pilot,
               LD_LIBRARY_PATH=os.pathsep.join(filter(None, (str(options.engine.parent), os.environ.get("LD_LIBRARY_PATH")))))
    if speed != 1:
        library = next((path for path in FAKETIME if os.path.exists(path)), None)
        if not library:
            sys.exit("a faster clock needs libfaketime (package faketime); or use --speed 1")
        env.update(LD_PRELOAD=library, FAKETIME=f"+0 x{speed:g}", FAKETIME_DONT_FAKE_MONOTONIC="0", FAKETIME_NO_CACHE="1")
    env.update(extra or {})
    episode = which_game(options.game)[0]
    command = [str(options.engine), "-agent", "-autostart", "-mp", "-episode", episode, "-map", level + ".jkl", "-windowGUI", "-debug", "log", "-verbose", "0"]
    if episode == "JKM":
        command.append("-motsCompat")
    with open(session / "engine.out", "wb") as out, open(session / "engine.err", "wb") as err:
        return subprocess.Popen(command, cwd=session, env=env, stdin=subprocess.DEVNULL, stdout=out, stderr=err, start_new_session=True)


def stop(processes):
    for process in processes:
        if process.poll() is None:
            os.killpg(process.pid, signal.SIGKILL)
        process.wait()


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


# ---- maps ----

def write_lines(path, lines):
    path.write_text("".join(line + "\n" for line in lines if line))


def notes(path):
    """The lines of a hand-written file without its comments."""
    lines = path.read_text().split("\n") if path.exists() else []
    return [line.split("#")[0].strip() for line in lines]


def prepare(options):
    maps = options.work / "maps"
    maps.mkdir(parents=True, exist_ok=True)
    episode, files, sources = which_game(options.game)
    jk_levels.files = options.work / ("files" if episode == "JK1" else "files-" + episode.lower())
    if not jk_levels.files.exists():
        archives = [game_file(options.game, folder, name) for name in sources for folder in files if name in files[folder]]
        print("unpacked", jk_levels.unpack(archives, jk_levels.files), "levels, scripts and models", flush=True)
    for name in options.level or ([*jk_levels.CAMPAIGN, *jk_levels.DARK.values()] if episode == "JK1" else jk_levels.MOTS):
        level = jk_levels.load(name)
        for kind, rules in (("seeds", level_rules.seeds), ("lifts", level_rules.lifts), ("doors", level_rules.doors), ("avoid", level_rules.avoid)):
            write_lines(maps / f"{name}.{kind}", rules(level) + notes(HERE / "maps" / f"{name}.{kind}.add"))
        # Jedi Knight's grates are listed by hand, together with what else changes.
        write_lines(maps / f"{name}.after", (level_rules.openings(level) if episode != "JK1" else []) + notes(HERE / "maps" / f"{name}.after"))
        nav = maps / f"{name}.nav"
        if nav.exists() and not options.again:
            print(name, "is mapped already", flush=True)
            continue
        session = stage(options, options.work / "survey" / name)
        partial, started = maps / f"{name}.new.nav", time.time()
        for kind in ("seeds", "after"):
            if (maps / f"{name}.{kind}").exists():
                shutil.copyfile(maps / f"{name}.{kind}", maps / f"{name}.new.{kind}")
        process = launch(options, session, name, f"coop-host:{free_port()}", f"survey:{partial}")
        try:
            code = process.wait(timeout=options.limit)
        except subprocess.TimeoutExpired:
            code = f"nothing after {options.limit} s"
        finally:
            stop([process])
            for kind in ("seeds", "after"):
                (maps / f"{name}.new.{kind}").unlink(missing_ok=True)
        told = [line for line in (session / "engine.out").read_text(errors="replace").split("\n") if line.startswith("survey:")]
        if code or not partial.exists():
            sys.exit(f"{name}: the survey failed ({code}); see {session}")
        partial.replace(nav)
        shutil.rmtree(session, ignore_errors=True)
        print(f"{name} {time.time() - started:.0f} s {told[-1].split(' -> ')[0] if told else ''}", flush=True)


# ---- a run ----

def lines_of(path):
    try:
        return path.read_text(errors="replace").split("\n")
    except OSError:
        return []


def levels_in(log):
    return [match[1] for match in map(LEVEL.match, log) if match]


LEVEL = re.compile(r"\S+ level (\S+) things")
STEP = re.compile(r"\S+ step (\d+) (\S+)")


class Log:
    """What one player's log says so far. A campaign writes megabytes, so only
    what is new is read."""

    def __init__(self, path):
        self.path, self.read_to, self.rest = path, 0, ""
        self.levels, self.step, self.done, self.credits = [], -1, False, False

    def follow(self):
        try:
            with open(self.path, "rb") as file:
                file.seek(self.read_to)
                new = file.read()
        except OSError:
            return self
        self.read_to += len(new)
        *lines, self.rest = (self.rest + new.decode(errors="replace")).split("\n")
        for line in lines:
            if match := LEVEL.match(line):
                self.levels.append(match[1])
                self.step, self.done = -1, False
            elif match := STEP.match(line):
                self.step, self.done = max(self.step, int(match[1])), match[2] == "end"
            elif CREDITS in line:
                self.credits = True
        return self


class Pictures:
    """What each player sees when a level begins, when his plan is done, and at
    the very end. Painting a frame without a graphics card takes a while, so
    only while nobody has to jump."""

    def __init__(self, folder, sessions):
        self.folder, self.sessions, self.taken = folder, sessions, set()
        folder.mkdir()

    def look(self, seat, log):
        if log.credits:
            moment = f"{len(log.levels):02d}-credits"
        elif log.levels:
            moment = f"{len(log.levels):02d}-{log.levels[-1]}-" + ("2-done" if log.done else "1-start")
        else:
            return
        if (seat, moment) in self.taken:
            return
        self.taken.add((seat, moment))
        try:
            answer = agent_workspace.Client(self.sessions[seat], timeout=6).request("capture")["result"]
            source = self.sessions[seat] / "agent" / Path(answer["file"]).name
            (self.folder / f"{moment}-{seat}.png").write_bytes(png(source.read_bytes()))
            source.unlink()
        except (agent_workspace.AgentError, KeyError, OSError, ValueError) as error:
            print(f"no picture of {seat} at {moment}: {error}", file=sys.stderr)


def png(ppm):
    match = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", ppm)
    if not match:
        raise ValueError("not a picture")
    width, height, rows = int(match[1]), int(match[2]), ppm[match.end():]
    raw = b"".join(b"\0" + rows[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(kind, data):
        return len(data).to_bytes(4, "big") + kind + data + zlib.crc32(kind + data).to_bytes(4, "big")

    header = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes((8, 2, 0, 0, 0))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")


def play(options, first, count):
    """count levels from there; None: up to the credits."""
    maps, run = options.work / "maps", (options.run or options.work / "runs" / time.strftime("%Y%m%d-%H%M%S")).resolve()
    side = options.side or next((way for way, order in jk_levels.WAYS.items() if first in order), "light")
    order = jk_levels.WAYS[side]
    wanted = order[order.index(first):] if first in order else [first]
    for name in wanted[:count]:
        if not (maps / f"{name}.nav").exists():
            sys.exit(f"no map of {name}; run: campaign_pilot.py prepare {name}")
    shutil.rmtree(run, ignore_errors=True)
    run.mkdir(parents=True)
    (run / "nav").symlink_to(maps.resolve())
    shutil.copytree(HERE / "plans", run / "plans")
    extra = {"OPENJKDF2_PILOT_LOOK": "4", "OPENJKDF2_PILOT_DRAW": str(options.draw)}
    if not options.solo:
        extra["OPENJKDF2_PILOT_PAIR"] = "1"
    if options.trace:
        extra["OPENJKDF2_PILOT_TRACE"] = str(options.trace)
    if options.lag:
        extra["OPENJKDF2_AGENT_NETWORK_LAG"] = str(options.lag)
    if side != "mots":
        extra["OPENJKDF2_PILOT_SIDE"] = side + (" light" if side == "dark" else " dark") * options.split_vote
    port, seats = free_port(), ["host"] if options.solo else ["host", "client"]
    starts = {"host": options.start, "client": options.start2 or options.start}
    sessions = {seat: stage(options, run / seat) for seat in seats}
    engine_hash = hashlib.sha256(options.engine.read_bytes()).hexdigest()
    commit, changed = git("rev-parse", "HEAD"), git("status", "--porcelain", "--untracked-files=no", "src", "tools").split("\n")
    processes, passed, why, began = [], False, "", time.time()
    logs = {seat: Log(run / f"{seat}.log") for seat in seats}
    def told_to_stop(*_):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, told_to_stop)
    try:
        for seat in seats:
            if starts[seat]:
                extra["OPENJKDF2_PILOT_START"] = starts[seat]
            processes.append(launch(options, sessions[seat], first, f"coop-{seat}:{port}", f"play:{run.resolve()}", options.speed, extra))
            while seat == "host" and not logs[seat].follow().levels:  # the client joins a level that is up
                time.sleep(0.3)
                if processes[0].poll() is not None or time.time() - began > 120:
                    why = "the host did not start"
                    break
            if why:
                break
        best, best_at = None, time.time()
        pictures = Pictures(run / "pictures", sessions) if options.pictures else None
        while not why:
            time.sleep(0.5)
            for seat in seats:
                logs[seat].follow()
                if pictures:
                    pictures.look(seat, logs[seat])
            both = list(logs.values())
            level = max(len(log.levels) for log in both)
            if any(process.poll() is not None for process in processes):
                why = f"an engine ended: {[process.poll() for process in processes]}"
            elif all(log.credits for log in both):
                passed, why = True, "both reached the credits" if not options.solo else "reached the credits"
            elif count and all(len(set(log.levels)) > count for log in both) and len({log.levels[-1] for log in both}) == 1:  # one that starts over is not the next one
                passed, why = True, f"both reached {both[0].levels[-1]}" if not options.solo else f"reached {both[0].levels[-1]}"
            elif options.until and both[0].step >= options.until:
                passed, why = True, f"reached step {options.until}"
            else:  # how far whoever is ahead has come
                state = (level, max(log.step for log in both if len(log.levels) == level))
                if best is None or state > best:
                    best, best_at = state, time.time()
                elif (time.time() - best_at) * options.speed > options.stall:
                    why = f"no progress past step {state[1]} of {max((log.levels for log in both), key=len)[-1]}"
    except KeyboardInterrupt:
        why = "told to stop"
    finally:
        stop(processes)
    result = summary(run)
    result.update(passed=passed, ending=why, wall_seconds=round(time.time() - began), speed=options.speed, lag=options.lag,
                  side=side, split_vote=options.split_vote, engine_sha256=engine_hash, commit=commit, changed_files=changed,
                  plans_sha256=folder_hash(run / "plans"), arguments=sys.argv[1:])
    (run / "result.json").write_text(json.dumps(result, indent=1) + "\n")
    print("PASS" if passed else "FAIL", first, why, f"in {result['wall_seconds']} s;", tell(result))
    print("evidence:", run)
    return 0 if passed else 1


def git(*arguments):
    answer = subprocess.run(["git", "-C", str(REPO), *arguments], capture_output=True, text=True)
    return answer.stdout.strip()


def folder_hash(folder):
    digest = hashlib.sha256()
    for path in sorted(folder.iterdir()):
        digest.update(path.name.encode() + b"\0" + path.read_bytes())
    return digest.hexdigest()


# ---- what a run proves ----

GAME_STATE = re.compile(r"^\S+ (allowance bin (\d+) |lightsaber given|TEST )")


def summary(run):
    result = {"levels": {}, "test_starts": 0, "allowance": {}, "lightsaber_given": 0, "deaths": {}, "game_seconds": {}, "events": {}}
    for seat in ("host", "client"):
        log = lines_of(run / f"{seat}.log")
        if not log:
            continue
        result["levels"][seat] = levels_in(log) + (["credits"] if any(CREDITS in line for line in log) else [])
        result["deaths"][seat] = sum(" died at " in line for line in log)
        seconds, last = 0.0, 0.0  # the clock starts again with every level
        for line in log:
            if re.match(r"\d+\.\d+ ", line):
                clock = float(line.split()[0])
                if " level " in line and re.match(r"\S+ level \S+ things", line):
                    seconds, last = seconds + last, 0.0
                last = max(last, clock)
            touched = GAME_STATE.match(line)
            if touched:
                if touched[2]:
                    result["allowance"][touched[2]] = result["allowance"].get(touched[2], 0) + 1
                elif touched[1].startswith("light"):
                    result["lightsaber_given"] += 1
                else:
                    result["test_starts"] += 1
        result["game_seconds"][seat] = round(seconds + last)
        kinds = {}
        for line in lines_of(run / f"{seat}.keys"):
            words = line.split()
            if len(words) > 1:
                kinds[words[1]] = kinds.get(words[1], 0) + 1
        result["events"][seat] = kinds
    return result


def tell(result):
    return (f"levels {[len(names) for names in result['levels'].values()]}, deaths {result['deaths']}, "
            f"game time {result['game_seconds']} s, test starts {result['test_starts']}, ammunition topped up {sum(result['allowance'].values())} times"
            + (", lightsaber given at the start" if result["lightsaber_given"] else ""))


def check(options):
    result = summary(options.run_folder)
    seen = {tuple(name.lower() for name in names) for names in result["levels"].values()}
    side = next((way for way, order in jk_levels.WAYS.items() if seen == {(*order, "credits")}), None)
    problems = []
    if set(result["levels"]) != {"host", "client"}:
        problems.append("not a run with two players")
    if not side:
        problems.append(f"they did not see every level once and in order: {result['levels']}")
    if result["test_starts"]:
        problems.append("a player was put somewhere for a test")
    if set(result["allowance"]) - {"7", "9", "11", "12", "15"}:
        problems.append(f"something else than weapons and ammunition was given: {sorted(result['allowance'])}")
    if result["lightsaber_given"]:
        problems.append("the lightsaber was given, not found")
    print(tell(result))
    print("\n".join(problems) if problems else "one unbroken two-player run from the first level to the credits, "
          + ("Mysteries of the Sith" if side == "mots" else f"Jedi Knight on the {side} side"))
    return 1 if problems else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    where = argparse.ArgumentParser(add_help=False)  # before the command or after it
    for name, kind, default, told in (
            ("--engine", Path, REPO / "build" / "openjkdf2", "a build with OPENJKDF2_AGENT_HOOKS"),
            ("--game", Path, os.environ.get("JKDF2_GAME"), "an installation of Jedi Knight or Mysteries of the Sith (or JKDF2_GAME)"),
            ("--work", Path, os.environ.get("OPENJKDF2_PILOT_WORK", Path.home() / ".cache" / "openjkdf2-campaign-pilot"), "where maps and runs are kept")):
        parser.add_argument(name, type=kind, default=default, help=told)
        where.add_argument(name, type=kind, default=argparse.SUPPRESS, help=told)
    commands = parser.add_subparsers(dest="command", required=True)
    mapping = commands.add_parser("prepare", parents=[where], help="map levels")
    mapping.add_argument("level", nargs="*")
    mapping.add_argument("--again", action="store_true", help="also those that have a map")
    mapping.add_argument("--limit", type=float, default=7200, help="seconds for one level")
    checking = commands.add_parser("check", help="what a finished run proves")
    checking.add_argument("run_folder", type=Path)
    for name in ("play", "campaign"):
        playing = commands.add_parser(name, parents=[where], help="one level, both players" if name == "play" else "level 1 to the credits")
        if name == "play":
            playing.add_argument("level")
            playing.add_argument("--levels", type=int, default=1, help="how many levels in a row")
        playing.add_argument("--side", choices=("light", "dark"), help="what they vote for after 15maw (light)")
        playing.add_argument("--split-vote", action="store_true", help="the client votes for the other side; the host's vote decides")
        playing.add_argument("--speed", type=float, default=3, help="how fast the game's clock runs")
        playing.add_argument("--lag", type=int, default=0, help="milliseconds each packet is held back, both ways")
        playing.add_argument("--stall", type=float, default=1200 if name == "campaign" else 900, help="game seconds without a new step before giving up")
        playing.add_argument("--run", type=Path, help="where to leave the evidence")
        playing.add_argument("--pictures", action=argparse.BooleanOptionalAction, default=name == "campaign", help="what each player sees at the start and the end of a level")
        playing.add_argument("--draw", type=int, default=0, help="paint every Nth frame (0: none)")
        playing.add_argument("--trace", type=int, default=0, choices=range(5))
        playing.add_argument("--solo", action="store_true", help="a test with one player only")
        playing.add_argument("--start", default="", help='a test start, "STEP X Y Z [uSWITCH] [iITEM=NUMBER] [wSECONDS]"')
        playing.add_argument("--start2", default="", help="the same for the client")
        playing.add_argument("--until", type=int, default=0, help="a test that ends at this step")
    options = parser.parse_args()
    if options.command == "check":
        return check(options)
    options.engine, options.work = options.engine.resolve(), Path(options.work).resolve()  # the engines run in folders of their own
    if not options.engine.exists():
        parser.error(f"no engine at {options.engine}")
    if not options.game:
        parser.error("--game or JKDF2_GAME must name an installation of Jedi Knight or Mysteries of the Sith")
    options.game = Path(options.game).resolve()
    if options.command == "prepare":
        return prepare(options)
    if options.command == "campaign":
        return play(options, jk_levels.WAYS["mots" if which_game(options.game)[0] == "JKM" else "light"][0], None)
    return play(options, options.level, options.levels)


if __name__ == "__main__":
    sys.exit(main())
