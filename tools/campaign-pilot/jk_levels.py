"""Read what the campaign pilot needs from the game's own files: archives (GOB),
levels (JKL), scripts (COG) and the outlines of models (3DO).

Everything is unpacked into a private work folder. Nothing read here belongs in
the repository."""
import os
import re
import struct
from pathlib import Path

CAMPAIGN = """01narshadda 02narshadda 03katarn 04escapehouse 06abarons 06bbarons 07yun
08escape88 09fuelstation 10cargo 11gorc 12escape 14tower 15maw 16aescapeship 17asarris
18ascend 19a 19b 20aboc 21ajerec""".split()
DARK = {"16aescapeship": "16bescapeship", "17asarris": "17bsarris", "20aboc": "20bboc", "21ajerec": "21bjerec"}
MOTS = """s1l1_rebelbase s1l2_astcrust s1l3_astcore s1l4_astdestruct s2l1_palace s2l2a_katraasii
s2l2b_katraasii s2l4_stronghold s4l1_escortship s4l2_shipyards s4l3_kaerobanibase s5l2_darkswamp
s5l3_uppersith s5l4_lowersith""".split()
# The two sides of Jedi Knight part after 15maw. Mysteries of the Sith has one way through.
WAYS = {"light": CAMPAIGN, "dark": [DARK.get(name, name) for name in CAMPAIGN], "mots": MOTS}

files = None  # the folder with the unpacked jkl, cog and 3do files


def unpack(archives, folder):
    """Levels, scripts and models only. Later archives go before earlier ones."""
    count = 0
    for archive in archives:
        data = Path(archive).read_bytes()
        if data[:4] != b"GOB ":
            raise ValueError(f"{archive} is not a GOB archive")
        number = struct.unpack_from("<I", data, 12)[0]
        for i in range(number):
            at = 16 + 136 * i
            offset, length = struct.unpack_from("<II", data, at)
            name = data[at + 8:at + 136].split(b"\0")[0].decode("latin1").replace("\\", "/").lower()
            kind, _, base = name.rpartition("/")
            if kind not in ("jkl", "cog", "3do") or not re.fullmatch(r"[\w .+&'()#~!$@^-]+", base):
                continue
            target = Path(folder) / kind / base
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data[offset:offset + length])
            count += 1
    return count


def read(kind, name):
    try:
        return (Path(files) / kind / name.lower()).read_text("latin1").replace("\r", "")
    except OSError:
        return None


class Record:
    pass


def load(name):
    """A level's surfaces, sectors, placed scripts, templates and things."""
    text = read("jkl", name + ".jkl")
    if text is None:
        raise FileNotFoundError(f"level {name}")
    blocks, block = {}, None
    for line in text.split("\n"):
        line = line.split("#", 1)[0].strip()
        if line.upper().startswith("SECTION:"):
            block = blocks.setdefault(line.split(":")[1].strip().upper(), [])
        elif line and block is not None:
            block.append(line)

    level = Record()
    level.blocks, level.vertices, level.surfaces, level.sectors = blocks, [], [], []
    lines = iter(blocks["GEORESOURCE"])
    for line in lines:
        words = line.upper().split()
        if words[:2] == ["WORLD", "VERTICES"]:
            level.vertices = [tuple(map(float, next(lines).split(":")[1].split())) for _ in range(int(words[2]))]
        elif words[:2] == ["WORLD", "SURFACES"]:
            number = int(words[2])
            for _ in range(number):
                part = next(lines).split(":", 1)[1].replace(",", " , ").split()
                surface = Record()
                surface.adjoin, corners = int(part[6]), int(part[8])
                surface.vertices = [int(part[9 + 3 * k]) for k in range(corners)]
                level.surfaces.append(surface)
            for k in range(number):
                level.surfaces[k].normal = tuple(map(float, next(lines).split(":", 1)[1].split()[:3]))
    sector = None
    for line in blocks["SECTORS"]:
        words = line.split()
        if words[0].upper() == "SECTOR":
            sector = Record()
            sector.id = int(words[1])
            level.sectors.append(sector)
        elif words[0].upper() == "SURFACES" and sector:
            first, number = int(words[1]), int(words[2])
            for k in range(first, first + number):
                level.surfaces[k].sector = sector.id

    level.scripts = []
    for line in blocks.get("COGS", []):
        match = re.match(r"(\d+):\s+(\S+)\s*(.*)", line)
        if match:
            level.scripts.append((match[2].lower(), match[3].split()))

    level.templates = {}
    for line in blocks.get("TEMPLATES", []):
        words = line.split()
        if len(words) >= 2 and words[0].lower() != "world":
            values = {}
            for word in words[2:]:
                key, equals, value = word.partition("=")
                if equals:
                    values.setdefault(key.lower(), value)
            level.templates[words[0].lower()] = (words[1].lower(), values)

    def inherited(template, key):
        for _ in range(20):
            if template not in level.templates:
                return None
            base, values = level.templates[template]
            if key in values:
                return values[key]
            template = base
        return None

    level.things = []
    for line in blocks.get("THINGS", []):
        match = re.match(r"(\d+):\s+(.*)", line)
        if not match:
            continue
        words = match[2].split()
        thing = Record()
        thing.template = words[0].lower()
        thing.position = tuple(map(float, words[2:5]))
        thing.frames = []
        thing.type = inherited(thing.template, "type")
        for item in re.finditer(r"(\w+)=(\([^)]*\)|\S+)", " ".join(words[9:])):
            if item[1].lower() == "frame":
                thing.frames.append(tuple(map(float, re.sub(r"[():/]", " ", item[2]).split())))
            elif item[1].lower() == "type":
                thing.type = item[2]
        level.things.append(thing)
    return level


def symbols(source):
    """The settings a level gives a script: (type, name) in their order."""
    match = re.search(r"(?ims)^\s*symbols\b(.*?)^\s*end\b", source)
    result = []
    for line in match[1].split("\n") if match else []:
        line = line.split("#")[0].strip()
        words = line.split(None, 2)
        if len(words) < 2 or words[0].lower() == "message":
            continue
        if re.search(r"\blocal\b", line[len(words[0]):].lower()):
            continue
        result.append((words[0].lower(), words[1].split("=")[0].lower()))
    return result


def settings(name, values):
    """name -> number for one placed script, and the raw list."""
    source = read("cog", name)
    if not source:
        return None, []
    pairs = [(kind, key, value) for (kind, key), value in zip(symbols(source), values)]
    result = {}
    for kind, key, value in pairs:
        try:
            result[key] = int(float(value)) if kind in ("surface", "thing", "sector") else float(value)
        except ValueError:
            pass
    return result, pairs


def model_box(name):
    """Lowest and highest corner of a model's first set of meshes."""
    text = read("3do", name)
    match = re.search(r"(?is)GEOSET\s+0(.*?)(?:GEOSET\s+1|HIERARCHY|$)", text or "")
    points = []
    for mesh in re.finditer(r"(?is)\bVERTICES\s+\d+\s+(.*?)(?=\n\s*TEXTURE)", match[1] if match else ""):
        for line in mesh[1].split("\n"):
            numbers = re.match(r"\s*\d+:\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(-?[\d.]+)", line)
            if numbers:
                points.append(tuple(map(float, numbers.groups())))
    if not points:
        return None
    return [min(axis) for axis in zip(*points)], [max(axis) for axis in zip(*points)]
