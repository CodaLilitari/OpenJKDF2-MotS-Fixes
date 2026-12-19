"""Two real, operator-pinned engines connected over local Valve GNS."""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from copy import deepcopy
import re
import socket
import time
from typing import Any
import uuid

from mcp_stdio import ToolExecutionError, ToolSpec
from paths import check_bool, check_finite_number, validate_game
from session_manager import (
    CUTSCENE_GUI_STATES, MAX_ACTIVE_SESSIONS, ManagedSession, SessionManager, _normalize_input_steps,
)

DEFAULT_LEVELS = {
    ("jk", "coop"): ("JK1", "01narshadda.jkl"),
    ("mots", "coop"): ("JKM", "s1l1_rebelbase.jkl"),
    ("jk", "multiplayer"): ("JK1MP", "m2.jkl"),
    ("mots", "multiplayer"): ("JKM_MP", "mdm02_freezer.jkl"),
}
ROLES = ("host", "client")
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
                     "max_seconds", "startup_timeout", *PAIR_OPTIONS})
        game, mode, episode, level = _level(args)
        if len(self.manager.list_sessions()) + 2 > MAX_ACTIVE_SESSIONS:
            raise ToolExecutionError("Two free engine sessions are required")
        lifetime = check_finite_number("max_seconds", args.get("max_seconds", 300), 10, 3600)
        timeout = check_finite_number("startup_timeout", args.get("startup_timeout", 60), 5, 120)
        pair_id = "pair-" + uuid.uuid4().hex[:12]
        # The OS picks a currently unused UDP port. The host must subsequently
        # bind that exact port or fail the launch, never switch to a stub.
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        launch = dict(game=game, episode=episode, map=level, backend="sdl-offscreen",
                      width=args.get("width", 640), height=args.get("height", 480),
                      software=args.get("software", True), startup_timeout=timeout,
                      max_seconds=min(3600, lifetime + 2 * timeout + 30))
        launch.update({key: args[key] for key in PAIR_OPTIONS if key in args})
        staged = None
        try:
            for role in ROLES:
                result = self.manager._start(launch, network=f"{mode}-{role}:{port}",
                                             pair_id=pair_id, role=role, expected_stage=staged)
                staged = result["stagedAssets"]
                sid, state = result["session_id"], result["state"]
                deadline = time.monotonic() + timeout
                last_skip = 0.0
                while True:
                    if _playing(state, role, mode == "coop"):
                        if role == "host":
                            break
                        pair = self.state({"pair_id": pair_id})
                        if pair["ready"]:
                            # Start a shared play budget only after the welcome and both spawns.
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
                                                        seconds=0.1, return_state=False))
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
        host = members["host"]
        mode = host.run_record["network"].split("-", 1)[0]
        ready = _ready(results["host"]["state"], results["client"]["state"], mode == "coop")
        return dict(ok=True, pair_id=host.pair_id, game=host.game, mode=mode, episode=host.episode,
                    map=host.map_name, ready=ready, **results)

    def input(self, args):
        _only(args, {"pair_id", *ROLES})
        members = self._members(args.get("pair_id"))
        targets = {role: members[role] for role in ROLES if role in args}
        if not targets:
            raise ToolExecutionError("Provide a host or client input sequence, or both")
        # Reject a malformed second sequence before moving either player.
        for role in targets:
            steps = _normalize_input_steps({"sequence": args[role]})
            if any(step["op"] == "rp_cmd" for step in steps):
                raise ToolExecutionError("Roleplay commands are unavailable in network play")
        results = _parallel(targets, lambda role, s: self.manager.session_input(
            dict(session_id=s.session_id, sequence=args[role], return_state=False)))
        return dict(ok=True, pair_id=args["pair_id"], **results)

    def capture(self, args):
        _only(args, {"pair_id", "include_image"})
        members = self._members(args.get("pair_id"))
        include = check_bool("include_image", args.get("include_image", True))
        shots = _parallel(members, lambda role, s: self.manager.session_capture(
            dict(session_id=s.session_id, include_image=include)))
        return (dict(ok=True, pair_id=args["pair_id"], host=shots["host"][0], client=shots["client"][0]),
                shots["host"][1] + shots["client"][1])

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
        spec("network_start", "Start a private offscreen GNS host and client on loopback. Choose campaign "
             "co-op or regular multiplayer. Supply both episode and map or omit both for stock defaults. "
             "Both players use the same optional mod, extra episodes and trace settings. "
             "Returns pair_id, session IDs, synchronized state and verified staging hashes.", net.start, {
                 **{k: deepcopy(shared_options[k]) for k in PAIR_OPTIONS},
                 "game": {"type": "string", "enum": ["jk", "mots"]},
                 "mode": {"type": "string", "enum": ["coop", "multiplayer"]},
                 "episode": {"type": "string", "maxLength": 31},
                 "map": {"type": "string", "maxLength": 31},
                 "width": {"type": "integer", "minimum": 640, "maximum": 4096, "default": 640},
                 "height": {"type": "integer", "minimum": 480, "maximum": 2160, "default": 480},
                 "software": {"type": "boolean", "default": True},
                 "max_seconds": {"type": "number", "minimum": 10, "maximum": 3600, "default": 300},
                 "startup_timeout": {"type": "number", "minimum": 5, "maximum": 120, "default": 60},
             }, ("game", "mode")),
        spec("network_state", "Sample both engines and compare their rosters, mode and local player slots.",
             net.state, pair),
        spec("network_input", "Send input steps to host, client, or both concurrently. Check network_state "
             "afterwards for replication. Sequences are real time, without frame lock.", net.input,
             {**pair, "host": sequence, "client": sequence}),
        spec("network_capture", "Capture both live views concurrently. PNG order is host then client.",
             net.capture, {**pair, "include_image": {"type": "boolean", "default": True}}),
        spec("network_stop", "Stop both engines, remove both private staging directories and return exit results.",
             net.stop, pair),
    ]
