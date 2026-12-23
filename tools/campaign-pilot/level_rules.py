"""What a level's own scripts say about its lifts, doors and deadly places, in
the short form the pilot reads (one file per level and kind, see
docs/CAMPAIGN_PILOT.md)."""
import math
import re

import jk_levels


def seeds(level):
    """Where the survey starts: every creature, item and start."""
    return ["%.4f %.4f %.4f" % thing.position[:3] for thing in level.things if thing.type in ("actor", "item", "player")]


# ---- lifts ----
# call MOVER FRAME [SWITCH...]          a switch brings it there; none: it comes back by itself
# go MOVER FROM TO SECONDS [SWITCH...]  a button on deck sends it off; none: it leaves once boarded
# crate GHOST X Y Z                     things a script makes at a ghost and sends along its frames

def _lift(level, script, values):
    records = []

    def given(*names):
        return [values[name] for name in names if values.get(name, -1) >= 0]

    mover = next(iter(given("elevator", "elev", "funicular", "elev0", "drawbridge")), -1)
    if script == "s5l3_secretelev.cog":
        mover = values.get("elev1", -1)
    if script == "06_thirddoor.cog":  # a door that sinks with whoever stands on it
        mover = values.get("door", -1)
    if mover < 0:
        return records
    frames = level.things[mover].frames
    speed = values.get("speed", values.get("speedeasy", values.get("elev_speed", 4))) or 4
    if script == "06_thirddoor.cog":
        speed = 2

    def call(frame, *switches):
        if frame < len(frames):
            records.append(("call", mover, frame, *switches))

    def go(start, end, *switches, wait=1.0):
        if start < len(frames) and end < len(frames):
            step = 1 if end > start else -1
            way = sum(math.dist(frames[i][:3], frames[i + step][:3]) for i in range(start, end, step))
            records.append(("go", mover, start, end, round(way / (speed * 0.1) + wait, 1), *switches))

    crossed = given("lower_adjoin0", "lower_adjoin1", "lower_adjoin2")  # it leaves when somebody steps aboard
    if script in ("00_std_elev.cog", "09_secr_elev.cog"):
        go(0, 1); go(1, 0, wait=3); call(0)
    elif script in ("00_elev_switch.cog", "00_elev_switch3.cog"):
        button = given("button")
        go(0, 1, *([] if crossed else button)); go(1, 0, wait=3); call(0)
        if button:
            call(1, *button)
    elif script == "00_elev_switch2.cog":
        calls = given("call0", "call1", "call2", "call3")
        go(0, 1, *([] if crossed else calls)); go(1, 0, *calls); call(0, *calls); call(1, *calls)
    elif script in ("00_elevcall.cog", "s4l1_elevcall.cog"):
        floor = int(values.get("floorlevel", 0))
        if given("callbutton"):
            call(floor, *given("callbutton"))
        if given("upbutton"):
            go(floor, floor + 1, *given("upbutton"))
        if given("dnbutton") and floor > 0:
            go(floor, floor - 1, *given("dnbutton"))
    elif script in ("00_elev_doors.cog", "00_elev_doors5.cog"):
        name = "doug" if script == "00_elev_doors5.cog" else "call"
        aboard = given("move0", "move1")
        call(0, *given(name + "0")); call(1, *given(name + "1")); go(0, 1, *aboard, wait=5); go(1, 0, *aboard, wait=5)
    elif script == "06_drawbridge.cog":
        call(1, *given("switch0", "switch1")); call(0)
    elif script == "06_frontdrawbridge.cog":
        call(1, *given("switch0", "switch1")); call(0, *given("switch0", "switch1"))
    elif script == "06_thirddoor.cog":
        call(0); call(1, *given("switch")); go(0, 1, *given("switch")); go(1, 0, wait=7)
    elif script == "01_funiculara.cog":
        call(0); call(1, *given("switch1")); call(2, *given("switch2")); go(1, 0, wait=4); go(2, 0, wait=4)
    elif script == "01_funicularb.cog":
        call(0); call(1, *given("switch1")); go(1, 0, wait=4)
    elif script == "01_red_elev.cog":
        call(0); call(1, *given("switch0")); go(1, 0, wait=3)
    elif script in ("02_skywaycrates.cog", "02_end_elevator.cog"):
        call(0); call(1); go(0, 1, wait=4); go(1, 0, wait=3)
    elif script == "19_elev_switch2.cog":
        calls = given("call0", "call1")
        call(0, *calls); call(1, *calls); go(0, 1, *calls); go(1, 0, *calls)
    elif script == "08_elev4.cog":
        call(0); call(1); go(0, 1, wait=3); go(1, 0, wait=3)
    elif script == "08_elev6.cog":
        call(0, *given("call0", "move1")); call(1, *given("call1", "move0")); go(0, 1, *given("move0")); go(1, 0, *given("move1"))
    elif script == "08_scelev.cog":
        call(0); call(1); call(2); go(0, 1); go(1, 0, wait=3); go(1, 2, wait=3); go(2, 1, wait=3)
    elif script == "04_dam_elev.cog":
        go(0, 1); call(0, *given("button")); go(1, 0, *given("button"))
    elif script == "08_beast_elev.cog":
        go(0, 1); go(1, 0, wait=3); call(0); call(1, *given("button"))
    elif script in ("09_util_elev2.cog", "09_util_elev3.cog"):
        call(0, *given("call0")); call(2, *given("call2")); go(0, 2, wait=6); go(2, 0, wait=6)
    elif script == "14_puzzledoor.cog":  # goes up again by itself on Easy
        call(0); call(1, *given("callbtn")); go(0, 1, *given("dnbtn")); go(1, 0, wait=3)
    elif script == "12_trooperelev.cog":
        call(0); call(1); go(0, 1, wait=1.5); go(1, 0, wait=3)
    elif script == "12_slantelev.cog":
        for stop in (1, 2, 3):
            if given(f"stop{stop}switch"):
                call(stop, *given(f"stop{stop}switch"))
        call(0)
        top = int(values.get("topstop", 3))
        for k in range(top):
            go(k, k + 1, wait=3)
        for k in range(top, 0, -1):
            go(k, k - 1, wait=3)
    # Mysteries of the Sith
    elif script == "s1l3_elev_switch.cog":  # both of its switches send it to the other end, and it comes back
        call(0); call(1, *given("button")); go(0, 1, *given("button")); go(1, 0, wait=3)
    elif script == "s1l3_auto8x8elevator.cog":
        go(0, 1); go(1, 0, wait=6); call(0); call(1, *given("switch"))
    elif script == "s1l2_elev_switch2.cog":  # the air car: a switch brings it up, and touching it sends it down
        call(2, *given("button0")); go(2, 0, wait=3)
    elif script == "s4l2_elev_2.cog":  # both of its switches send it to the other end, two seconds later
        calls = given("call0", "call1")
        call(0, *calls); call(1, *calls); go(0, 1, *calls, wait=3); go(1, 0, *calls, wait=3)
    elif script == "s4l1_bridgeelev.cog":  # one stop further each time somebody steps on
        for stop in (0, 1, 2):
            call(stop, *given(f"call{stop}")); go(stop, (stop + 1) % 3, wait=3)
    elif script == "s4l3_elev_switch.cog":  # it leaves with whoever steps in, and comes back
        call(0); call(1, *given("button")); go(0, 1); go(1, 0, wait=5)
    elif script == "s5l3_secretelev.cog":  # it takes one at a time; the game brings it back in co-op
        speed = 2
        call(0); go(0, 1, wait=6); go(1, 0, wait=8)
    elif script == "s5l4_elev_switch.cog":
        call(0); go(0, 1); go(1, 0, wait=3)
    elif script == "s5l4_elev_guard_switch.cog":  # comes down when all four switches are on, waits for two seconds
        call(0); go(1, 0, wait=3)
    elif script == "s5l4_elev_throne.cog":  # down, and that is that
        go(0, 1)
    elif script == "s5l4_elev_disc2.cog":
        go(0, 1, wait=3)
    elif script == "s4l3_nichelev.cog":
        call(0); go(0, 1, *given("switch0")); go(1, 0, wait=3)
    return records


def _crates(level, pairs):
    ghosts, templates = [], []
    for kind, _, value in pairs:
        if kind == "template" and value.lower() not in ("none", "-1"):
            templates.append(value.lower())
        elif kind == "thing":
            try:
                k = int(float(value))
            except ValueError:
                continue
            if 0 <= k < len(level.things) and len(level.things[k].frames) > 1 and level.things[k].template == "ghost":
                ghosts.append(k)
    if not ghosts:
        return []
    for template in templates:
        model = level.templates.get(template, ("", {}))[1].get("model3d")
        box = jk_levels.model_box(model) if model else None
        if box:
            half = [round(max(abs(a), abs(b)), 3) for a, b in zip(*box)]
            return [("crate", ghost, *half) for ghost in ghosts]
    return []


def lifts(level):
    records, crates, calls, rest = [], [], {}, []
    for script, given in level.scripts:
        values, pairs = jk_levels.settings(script, given)
        if values is not None:
            records += _lift(level, script, values)
            crates += _crates(level, pairs)
    for record in records:  # one line per stop, with all its switches
        if record[0] == "call":
            calls.setdefault(record[1:3], []).extend(record[3:])
        else:
            rest.append(record)
    lines = [("call", mover, frame, *sorted(set(switches))) for (mover, frame), switches in calls.items()]
    return [" ".join(map(str, record)) for record in lines + rest + sorted(set(crates))]


# ---- doors ----
# DOOR SWITCH...       opens from wall switches
# side DOOR SECTOR     opens from that sector only, until it was opened once
# oneway DOOR SECTOR   opens from that sector only, always
# key DOOR ITEM        needs this item (its place in the inventory)
# shut DOOR            never opens by hand

_SWITCHED = {
    "00_doorswitch.cog": ("door", "switch"), "03_doorkey.cog": ("door", "switch"), "04_oldstdoor.cog": ("door", "switch"),
    "06_controldoor.cog": ("door", "switch"), "06_drawbridge.cog": ("drawbridge", "switch"), "06_thirddoor.cog": ("door", "switch"),
    "09_accessdoor.cog": ("door", "doorswitch"), "19_doortoggle.cog": ("door", "switch"), "19_keydoor.cog": ("door", "switch"),
    "s1l1_bluedoor.cog": ("door", "switch"), "s1l2_doortoggle.cog": ("door", "switch"), "s2l1_doorswitch.cog": ("door", "switch"),
    "s2l1_doorswitch2.cog": ("door", "switch"), "s2l1_doorkey.cog": ("door", "switch"), "s4l3_forcebridgedoor.cog": ("door", "switch"),
    "s4l3_doorsound.cog": ("door", "switch"),
}


def doors(level):
    switched, rules = [], []
    placed = [(script, *jk_levels.settings(script, given)) for script, given in level.scripts]
    placed = [(script, values, pairs) for script, values, pairs in placed if values is not None]
    for script, values, _ in placed:
        found = [values[name] for name in ("door", "door0", "door1", "door2", "door3") if values.get(name, -1) >= 0]
        if script in ("00_doorlocked1side.cog", "s1l2_doorlocked1side.cog", "s2l2_locked1side.cog", "s2l2_doorlocked1side.cog"):
            rules += [("side", door, values["correctside"]) for door in found]
        elif script == "00_1waydoor.cog":
            rules += [("oneway", door, values["inside"]) for door in found]
        elif script in ("00_doorkey.cog", "s2l2_doorkey.cog", "s2l1_doorkey.cog", "s2l1_doorkeyns.cog", "s2l1_doorkeygoal.cog", "s1l1_bluedoor.cog"):
            rules += [("key", door, 46 + int(values.get("key", 0))) for door in found]
            if script == "s2l1_doorkeygoal.cog":  # the door does not listen to a Use, the switch beside it does
                switched += [(door, values["switch0"]) for door in found]
        elif script == "03_doorkey.cog":
            rules += [("key", door, 46) for door in found]
        elif script == "19_keydoor.cog":
            rules += [("key", door, 43) for door in found]
        elif script in ("03_frontdoor.cog", "s5l4_doorswitch.cog"):  # the latter has its switch on the far side
            rules += [("shut", door) for door in found]
    for script, values, _ in placed:  # the shaft doors of a lift open for whoever calls it
        if script in ("00_elev_doors.cog", "00_elev_doors5.cog"):
            for k in (0, 1):
                switch, door = values.get(f"call{k}", values.get(f"doug{k}", -1)), values.get(f"door{k}", -1)
                if switch >= 0 and door >= 0:
                    switched.append((door, switch))
    for script, values, pairs in placed:
        if script in _SWITCHED:
            door_name, switch_name = _SWITCHED[script]
            kept = [(kind, name, values[name]) for kind, name, _ in pairs if values.get(name, -1) >= 0]
            its_doors = [k for kind, name, k in kept if kind == "thing" and name.startswith(door_name)]
            switches = [k for kind, name, k in kept if kind == "surface" and name.startswith(switch_name)]
            if switches:
                switched += [(door, *switches) for door in its_doors]
    return [" ".join(map(str, line)) for line in switched + list(dict.fromkeys(rules))]


# ---- what will be broken on the way ----

def openings(level):
    """Every grate for the lightsaber and every pane, for the survey's notes."""
    lines = []
    for script, given in level.scripts:
        if re.search(r"slashgrate|breakingglass", script):
            values, pairs = jk_levels.settings(script, given)
            lines += [f"pass {values[name]}" for kind, name, _ in pairs if kind == "surface" and values.get(name, -1) >= 0] if values else []
    return list(dict.fromkeys(lines))


# ---- places to keep out of ----
# SECTOR deadly, hSECTOR hurts a little, sSURFACE a floor that kills

def avoid(level):
    bad = set()
    for script, given in level.scripts:
        if script not in ("00_deathfloor.cog", "00_sectordamage.cog", "12_sectordamage.cog"):
            continue
        values, pairs = jk_levels.settings(script, given)
        if values is None:
            continue
        harm = values.get("damage", 100) / max(values.get("damageinterval", 1), 0.05) if "sectordamage" in script else 1000
        if script == "12_sectordamage.cog":
            harm = 0.5
        for kind, name, _ in pairs:
            k = values.get(name, -1)
            if k < 0:
                continue
            if kind == "surface" and level.surfaces[k].normal[2] > 0.5:
                bad.add(f"s{k}")
            elif kind == "sector":
                bad.add(str(k) if harm >= 15 else f"h{k}")
    return [" ".join(sorted(bad))]
