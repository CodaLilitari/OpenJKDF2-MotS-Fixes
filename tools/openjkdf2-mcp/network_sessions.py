"""Two operator-pinned engines on loopback by default, with opt-in live JK Zone co-op."""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from copy import deepcopy
import re
import socket
import time
from typing import Any
import uuid

from mcp_stdio import MAX_MESSAGE_BYTES, ToolExecutionError, ToolSpec
from paths import check_bool, check_finite_number, check_whole_int, validate_game
from session_manager import (
    CUTSCENE_GUI_STATES, MAX_ACTIVE_SESSIONS, ManagedSession, SessionManager, ZoneLaunch, _normalize_input_steps,
)

DEFAULT_LEVELS = {
    ("jk", "coop"): ("JK1", "01narshadda.jkl"),
    ("mots", "coop"): ("JKM", "s1l1_rebelbase.jkl"),
    ("jk", "multiplayer"): ("JK1MP", "m2.jkl"),
    ("mots", "multiplayer"): ("JKM_MP", "mdm02_freezer.jkl"),
}
ROLES = ("host", "client")
# Leave room for both the text and structured versions of the metadata.
MAX_RUN_IMAGE_BYTES = MAX_MESSAGE_BYTES * 3 // 4
PAIR_OPTIONS = ("startup", "episode_files", "cog_prefixes", "puppet_trace")


def _only(args, allowed):
    extra = set(args) - set(allowed)
    if extra:
        raise ToolExecutionError("Unknown network parameters: " + ", ".join(sorted(extra)))


def _level(args):
    game = validate_game(args.get("game"))
    mode = args.get("mode")
    if mode not in ("coop", "multiplayer"):
        raise ToolExecutionError("mode must be coop or multiplayer")
    if ("episode" in args) != ("map" in args):
        raise ToolExecutionError("Supply both episode and map or neither")
    episode, level = DEFAULT_LEVELS[game, mode]
    episode, level = args.get("episode", episode), args.get("map", level)
    if not isinstance(episode, str) or not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_-]{0,30}", episode):
        raise ToolExecutionError("Use a simple episode basename of up to 31 characters")
    if not isinstance(level, str) or not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_-]{0,26}\.jkl", level, re.I):
        raise ToolExecutionError("Use a simple .jkl map filename of up to 31 characters")
    return game, mode, episode, level


def _parallel(items, call):
    # Submit both before waiting. Per-session locks still serialize that engine's commands.
    with ThreadPoolExecutor(max_workers=2) as pool:
        jobs = {role: pool.submit(call, role, member) for role, member in items.items()}
        return {role: job.result() for role, job in jobs.items()}


def _playing(state, role, coop):
    net = state.get("network") or {}
    return bool(state.get("multiplayer") and state.get("levelActive") and state.get("player")
                and not state.get("menuActive") and net.get("synchronizing") is False
                and net.get("role") == role and net.get("coop") is coop
                and net.get("localPlayerIndex") is not None)


def _verify_transport(state, transport, expected_room=None):
    net = state.get("network") or {}
    # Builds predating the relay option only support local GNS.
    if net.get("transport", "gns") != transport:
        raise ToolExecutionError("Engine did not confirm the requested network transport")
    if transport == "jkzone":
        room = net.get("roomId")
        if type(room) is not int or not 0 < room <= 2147483647:
            raise ToolExecutionError("JK Zone did not confirm a valid room ID")
        if expected_room is not None and room != expected_room:
            raise ToolExecutionError("JK Zone room does not match the private host")
        return room


def _ready(host, client, coop):
    if not host.get("world") or host["world"] != client.get("world"):
        return False
    slots = set()
    views = []
    for role, state in (("host", host), ("client", client)):
        if not _playing(state, role, coop):
            return False
        net = state["network"]
        if net["connectedCount"] != 2 or len(net["roster"]) != 2:
            return False
        roster = {p["index"]: p["thingId"] for p in net["roster"]}
        local = net["localPlayerIndex"]
        if (len(set(roster.values())) != 2 or None in roster.values()
                or roster.get(local) != state["player"].get("thingId")):
            return False
        slots.add(local)
        views.append((roster, net["coopDifficulty"], net["coopRules"]))
    return len(slots) == 2 and views[0] == views[1]


def _graphics_ids(pair):
    if not pair["ready"]:
        raise ToolExecutionError("Both seats must be synchronized for a graphics run")
    return (pair["pair_id"], pair["transport"], pair.get("roomId"), pair["host"]["state"]["world"],
            tuple((pair[role]["session_id"], pair[role]["state"]["network"]["localPlayerIndex"],
                   pair[role]["state"]["player"]["thingId"]) for role in ROLES))


def _graphics_sample(shot, member):
    state = shot["state"]
    graphics = state.get("graphics") or {}
    if (graphics.get("requestedBackend") != member.backend or not graphics.get("glRenderer")
            or not graphics.get("sdlVideoDriver")):
        raise ToolExecutionError(f"{member.role} did not confirm its graphics backend and renderer")
    frame, stamp = shot.get("renderedFrame"), shot.get("monotonicMs")
    if type(frame) is not int or frame < 0 or type(stamp) is not int or stamp < 0:
        raise ToolExecutionError(f"{member.role} did not return a frame number and timestamp")
    player = state["player"]
    # Agent state is sampled immediately after the capture under the same seat lock.
    return dict(session_id=shot["session_id"], renderedFrame=frame, monotonicMs=stamp,
                width=shot["width"], height=shot["height"], pngSha256=shot["pngSha256"],
                backend=member.backend, glRenderer=graphics["glRenderer"], sdlVideoDriver=graphics["sdlVideoDriver"],
                localPlayerIndex=state["network"]["localPlayerIndex"], thingId=player["thingId"],
                health=player.get("health"), sector=player.get("sector"), gameTimeMs=state.get("gameTimeMs"),
                stateFrame=state.get("renderedFrame"), levels=shot["levels"])


class NetworkSessions:
    def __init__(self, manager: SessionManager):
        self.manager = manager

    def _members(self, pair_id: str) -> dict[str, ManagedSession]:
        members = self.manager.pair_members(pair_id)
        if set(members) != set(ROLES):
            raise ToolExecutionError("Unknown or stopped pair_id")
        return {role: members[role] for role in ROLES}

    def start(self, args: dict[str, Any]) -> dict[str, Any]:
        _only(args, {"game", "mode", "episode", "map", "width", "height", "software",
                     "max_seconds", "startup_timeout", "transport", "allow_live_relay", *PAIR_OPTIONS})
        game, mode, episode, level = _level(args)
        transport = args.get("transport", "gns")
        if transport not in ("gns", "jkzone"):
            raise ToolExecutionError("transport must be gns or jkzone")
        live = transport == "jkzone"
        if check_bool("allow_live_relay", args.get("allow_live_relay", False)) != live:
            raise ToolExecutionError("Only transport=jkzone requires allow_live_relay=true on each start")
        if live and (mode != "coop" or (episode, level) != DEFAULT_LEVELS[game, "coop"]):
            raise ToolExecutionError("JK Zone requires co-op on the stock opening mission")
        if live and (any(key in args for key in ("startup", "episode_files", "cog_prefixes"))
                     or args.get("puppet_trace", False) is not False):
            raise ToolExecutionError("Shared mods, added episodes and tracing require local GNS")
        active = self.manager.list_sessions()
        if len(active) + 2 > MAX_ACTIVE_SESSIONS:
            raise ToolExecutionError("Two free engine sessions are required")
        if live and any(s.get("transport") == "jkzone" for s in active):
            raise ToolExecutionError("Stop the existing JK Zone pair before starting another")
        lifetime = check_finite_number("max_seconds", args.get("max_seconds", 60 if live else 300),
                                       10, 120 if live else 3600)
        timeout = check_finite_number("startup_timeout", args.get("startup_timeout", 60), 5, 120)
        pair_id = "pair-" + uuid.uuid4().hex[:12]
        zone = ZoneLaunch(time.monotonic() + lifetime) if live else None
        if not live:
            # GNS must bind this exact loopback port or fail the launch.
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
                sock.bind(("127.0.0.1", 0))
                port = sock.getsockname()[1]
        launch = dict(game=game, episode=episode, map=level, backend="sdl-offscreen",
                      width=args.get("width", 640), height=args.get("height", 480),
                      software=args.get("software", True), startup_timeout=timeout,
                      max_seconds=lifetime if live else min(3600, lifetime + 2 * timeout + 30))
        launch.update({key: args[key] for key in PAIR_OPTIONS if key in args})
        staged = None
        try:
            for role in ROLES:
                token = f"jkzone-{role}" if live else f"{mode}-{role}:{port}"
                result = self.manager._start(launch, network=token,
                                             pair_id=pair_id, role=role, zone=zone,
                                             expected_stage=staged)
                staged = result["stagedAssets"]
                sid, state = result["session_id"], result["state"]
                deadline = time.monotonic() + timeout
                last_skip = 0.0
                while True:
                    if zone and time.monotonic() >= zone.deadline:
                        raise ToolExecutionError("JK Zone lifetime expired during startup")
                    if _playing(state, role, mode == "coop"):
                        if role == "host":
                            room = _verify_transport(state, transport)
                            if zone:
                                zone.room_id = room
                            break
                        pair = self.state({"pair_id": pair_id})
                        if pair["ready"]:
                            if any(pair[seat]["state"]["world"].casefold() != level.casefold() for seat in ROLES):
                                raise ToolExecutionError("The loaded world differs from the requested map")
                            # Only local pairs get a fresh play budget after synchronization.
                            if not live:
                                end = time.monotonic() + lifetime
                                for member in self._members(pair_id).values():
                                    member.deadline_mono = end
                            return dict(pair, maxSeconds=lifetime, stagedAssets=staged,
                                        puppetTrace=result["puppetTrace"], cogPrefixes=result["cogPrefixes"])
                    now = time.monotonic()
                    if now >= deadline:
                        raise ToolExecutionError(f"{role} did not synchronize on {episode}/{level} "
                                                 f"within {timeout:g}s (GUI {state.get('guiState')})")
                    # MotS can run the opening SAN even with cinematics disabled.
                    # Never send a key to the synchronizing client or a gameplay screen.
                    if (state.get("guiState") in CUTSCENE_GUI_STATES and not state.get("menuActive")
                            and not (state.get("network") or {}).get("synchronizing")
                            and now - last_skip >= 1.0):
                        self.manager.session_input(dict(session_id=sid, action="tap", key="Escape",
                                                        seconds=0.1, return_state=False), pair_id=pair_id)
                        last_skip = now
                    time.sleep(0.15)
                    state = self.manager.session_state({"session_id": sid})["state"]
        except BaseException:
            members = self.manager.pair_members(pair_id)
            if members:
                self.manager._stop_session_internal(next(iter(members.values())).session_id,
                                                    reason="pair-start-failed", grace_seconds=3)
            raise
        raise ToolExecutionError("No connected pair")

    def state(self, args):
        _only(args, {"pair_id"})
        members = self._members(args.get("pair_id"))
        results = _parallel(members, lambda role, s: self.manager.session_state({"session_id": s.session_id}))
        return self._pair_state(members, results)

    @staticmethod
    def _pair_state(members, results):
        host = members["host"]
        transport = host.run_record["transport"]
        room = {}
        if transport == "jkzone":
            mode = "coop"
            room = dict(roomName=host.run_record["roomName"], roomId=members["client"].run_record["roomId"])
        else:
            mode = host.run_record["network"].split("-", 1)[0]
        for result in results.values():
            _verify_transport(result["state"], transport, room.get("roomId"))
        host_state, client_state = results["host"]["state"], results["client"]["state"]
        ready = _ready(host_state, client_state, mode == "coop")
        world = host_state.get("world")
        current_map = world if world and world == client_state.get("world") else None
        return dict(ok=True, pair_id=host.pair_id, game=host.game, mode=mode, episode=host.episode,
                    transport=transport, map=current_map, startMap=host.map_name, ready=ready, **room, **results)

    def input(self, args):
        _only(args, {"pair_id", *ROLES})
        members = self._members(args.get("pair_id"))
        targets = {role: members[role] for role in ROLES if role in args}
        if not targets:
            raise ToolExecutionError("Provide a host or client input sequence, or both")
        live = members["host"].run_record["transport"] == "jkzone"
        # Reject a malformed second sequence before moving either player.
        for role in targets:
            steps = _normalize_input_steps({"sequence": args[role]})
            if any(step["op"] == "rp_cmd" for step in steps):
                raise ToolExecutionError("Roleplay commands are unavailable in network play")
            if live and any(step["op"] not in ("mouse", "release") for step in steps):
                raise ToolExecutionError("JK Zone tests allow only mouse motion and release")
        if live and not self.state({"pair_id": args["pair_id"]})["ready"]:
            raise ToolExecutionError("JK Zone pair is no longer synchronized")
        results = _parallel(targets, lambda role, s: self.manager.session_input(
            dict(session_id=s.session_id, sequence=args[role], return_state=False), pair_id=args["pair_id"]))
        return dict(ok=True, pair_id=args["pair_id"], **results)

    def capture(self, args):
        _only(args, {"pair_id", "include_image"})
        members = self._members(args.get("pair_id"))
        include = check_bool("include_image", args.get("include_image", True))
        shots = _parallel(members, lambda role, s: self.manager.session_capture(
            dict(session_id=s.session_id, include_image=include)))
        return (dict(ok=True, pair_id=args["pair_id"], host=shots["host"][0], client=shots["client"][0]),
                shots["host"][1] + shots["client"][1])

    def graphics_run(self, args):
        _only(args, {"pair_id", "count", "interval_ms", "include_image"})
        count = check_whole_int("count", args.get("count", 3), 2, 8)
        interval = check_whole_int("interval_ms", args.get("interval_ms", 250), 50, 1500)
        include = check_bool("include_image", args.get("include_image", False))
        pair_id = args.get("pair_id")
        initial = self.state({"pair_id": pair_id})
        expected = _graphics_ids(initial)
        samples, images = [], []
        remaining = MAX_RUN_IMAGE_BYTES
        started = next_start = time.monotonic()
        for index in range(count):
            if index:
                time.sleep(max(0, next_start - time.monotonic()))
            members = self._members(pair_id)
            if any(members[r].session_id != initial[r]["session_id"] for r in ROLES):
                raise ToolExecutionError("Pair members changed during graphics run")
            captured_at = time.monotonic()
            next_start = captured_at + interval / 1000
            shots = _parallel(members, lambda role, s: self.manager.session_capture(
                dict(session_id=s.session_id, include_image=include, include_state=True)))
            pair = self._pair_state(members, {r: shots[r][0] for r in ROLES})
            if _graphics_ids(pair) != expected:
                raise ToolExecutionError("World or player identity changed during graphics run")
            sample = {"startOffsetMs": round(1000 * (captured_at - started), 2)}
            for role in ROLES:
                shot, pngs = shots[role]
                seat = _graphics_sample(shot, members[role])
                if samples and (seat["renderedFrame"] <= samples[-1][role]["renderedFrame"]
                                or seat["monotonicMs"] < samples[-1][role]["monotonicMs"]):
                    raise ToolExecutionError(f"{role} did not return a fresh frame")
                remaining -= sum(len(image) for image in pngs)
                if remaining < 0:
                    raise ToolExecutionError("Graphics run image limit exceeded. Use fewer samples or include_image=false")
                images.extend(pngs)
                sample[role] = seat
            samples.append(sample)
        return (dict(ok=True, pair_id=pair_id, game=initial["game"], mode=initial["mode"],
                     transport=initial["transport"], world=initial["host"]["state"]["world"],
                     count=count, interval_ms=interval, samples=samples), images)

    def stop(self, args):
        _only(args, {"pair_id"})
        members = self._members(args.get("pair_id"))
        return self.manager.session_stop({"session_id": members["host"].session_id})


def network_specs(manager, input_step_schema, shared_options):
    net = NetworkSessions(manager)
    step = deepcopy(input_step_schema)
    for field in ("action", "op"):
        step["properties"][field]["enum"].remove("rp_cmd")
    step["properties"].pop("command")
    sequence = {"type": "array", "minItems": 1, "maxItems": 32, "items": step}
    pair = {"pair_id": {"type": "string"}}

    def spec(name, description, handler, properties, required=("pair_id",)):
        return ToolSpec(name=name, description=description, handler=handler, input_schema={
            "type": "object", "additionalProperties": False, "required": list(required),
            "properties": properties,
        })

    return [
        spec("network_start", "Start two offscreen engines. Local GNS supports co-op and multiplayer with shared mods, "
             "extra episodes and tracing. Supply both episode and map or omit both for stock defaults. JK Zone requires explicit "
             "allow_live_relay=true and stock opening co-op. It advertises a temporary password-protected "
             "room on the public relay. Returns staging hashes, pair_id, transport, synchronized state and, for JK Zone, "
             "roomName and roomId.", net.start, {
                 "transport": {"type": "string", "enum": ["gns", "jkzone"], "default": "gns"},
                 "allow_live_relay": {"type": "boolean", "default": False},
                 **{k: deepcopy(shared_options[k]) for k in PAIR_OPTIONS},
                 "game": {"type": "string", "enum": ["jk", "mots"]},
                 "mode": {"type": "string", "enum": ["coop", "multiplayer"]},
                 "episode": {"type": "string", "maxLength": 31},
                 "map": {"type": "string", "maxLength": 31},
                 "width": {"type": "integer", "minimum": 640, "maximum": 4096, "default": 640},
                 "height": {"type": "integer", "minimum": 480, "maximum": 2160, "default": 480},
                 "software": {"type": "boolean", "default": True},
                 "max_seconds": {"type": "number", "minimum": 10, "maximum": 3600,
                                 "description": "GNS defaults to 300s. JK Zone includes startup, default 60s, maximum 120s."},
                 "startup_timeout": {"type": "number", "minimum": 5, "maximum": 120, "default": 60},
             }, ("game", "mode")),
        spec("network_state", "Sample both engines and compare their rosters, mode and local player slots.",
             net.state, pair),
        spec("network_input", "Send input steps to host, client, or both concurrently. Check network_state "
             "afterwards for replication. JK Zone allows only mouse motion and release.", net.input,
             {**pair, "host": sequence, "client": sequence}),
        spec("network_capture", "Capture both live views concurrently. PNG order is host then client.",
             net.capture, {**pair, "include_image": {"type": "boolean", "default": True}}),
        spec("network_graphics_run", "Sample a running synchronized pair without input. Each sample captures both "
             "views concurrently, measures mean luma and black frames, then reads each seat's state. Frame numbers and clocks are per engine. "
             "Optional PNGs are ordered host then client per sample, up to 12 MiB encoded.", net.graphics_run,
             {**pair, "count": {"type": "integer", "minimum": 2, "maximum": 8, "default": 3},
              "interval_ms": {"type": "integer", "minimum": 50, "maximum": 1500, "default": 250,
                              "description": "Minimum interval between sample starts, in milliseconds."},
              "include_image": {"type": "boolean", "default": False}}),
        spec("network_stop", "Stop both engines, remove both private staging directories and return exit results.",
             net.stop, pair),
    ]
