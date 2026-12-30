#!/usr/bin/env python3
"""List where Indy can hang, climb or use his whip in an Infernal Machine level.

Reads one level out of the game's own GOB archives and changes nothing. A place is a
face with one of the four flags in docs/INDY_CLIMBING.md. The posts and branches for
the whip are objects, not faces, so they are missing here.

    python3 scripts/indy_climb_spots.py --data "/games/Infernal Machine/Resource" --level 00_cyn
"""
import argparse
import json
from pathlib import Path
import struct
import sys

ARCHIVES = ("jones3d.gob", "cd1.gob", "cd2.gob")
SPOTS = (("ledge", 0x1000000), ("wall", 0x2000), ("water", 0x2000000), ("whip", 0x10000000))
HEADER, SOUND, MATERIAL, FACE, CORNER, ROOM = 1568, 48, 136, 56, 24, 244


class Broken(Exception):
    """The archive or the level isn't what it should be."""


def read_archive(path, name):
    """Return the bytes of one file in a GOB archive, or None if it isn't there."""
    with path.open("rb") as gob:
        head = gob.read(12)
        if len(head) < 12 or head[:4] != b"GOB ":
            raise Broken(f"{path.name} is not a GOB archive")
        gob.seek(struct.unpack_from("<I", head, 8)[0])
        count = gob.read(4)
        rows = gob.read(136 * struct.unpack("<I", count)[0]) if len(count) == 4 else b""
        for start in range(0, len(rows) - 135, 136):
            offset, size = struct.unpack_from("<II", rows, start)
            if rows[start + 8:start + 136].split(b"\0")[0].decode("latin-1").lower() == name:
                gob.seek(offset)
                data = gob.read(size)
                if len(data) != size:
                    raise Broken(f"{path.name} ends inside {name}")
                return data
    return None


def spots(level):
    """Yield the marked faces of a level, one dictionary for each flag."""
    materials, points, uvs, openings, faces, rooms = (
        struct.unpack_from("<I", level, at)[0] for at in (1368, 1384, 1400, 1416, 1424, 1432))
    sounds, packed = struct.unpack_from("<II", level, HEADER)
    at = HEADER + 8 + SOUND * sounds + packed + 4
    pixels = struct.unpack_from("<I", level, at)[0]
    point = at + 4 + MATERIAL * materials + pixels
    face = point + 12 * points + 8 * uvs + 12 * openings
    corner = face + FACE * faces + 4
    room = corner + CORNER * struct.unpack_from("<I", level, corner - 4)[0]
    if room + ROOM * rooms > len(level):
        raise Broken("the level is cut off")
    owner = [-1] * faces
    for number in range(rooms):
        first, count = struct.unpack_from("<II", level, room + ROOM * number + 216)
        if first + count > faces:
            raise Broken(f"room {number} has faces that don't exist")
        owner[first:first + count] = [number] * count
    used = 0
    for number in range(faces):
        row = struct.unpack_from("<iIIIIi4f3fI", level, face + FACE * number)
        corners = [struct.unpack_from("<I", level, corner + CORNER * i)[0] for i in range(used, used + row[13])]
        used += row[13]
        for kind, flag in SPOTS:
            if row[1] & flag:
                places = [struct.unpack_from("<3f", level, point + 12 * i) for i in corners]
                yield {"kind": kind, "face": number, "room": owner[number], "flags": row[1], "opening": row[5] >= 0,
                       "low": [min(axis) for axis in zip(*places)], "high": [max(axis) for axis in zip(*places)],
                       "normal": list(row[10:13])}


def main():
    ask = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ask.add_argument("--data", type=Path, required=True, help="directory with Jones3D.GOB, CD1.GOB and CD2.GOB")
    ask.add_argument("--level", default="00_cyn", help="campaign level, such as 00_cyn (default)")
    ask.add_argument("--json", action="store_true", help="print one JSON list instead of lines")
    options = ask.parse_args()
    name = "ndy\\" + options.level.lower().removesuffix(".cnd") + ".cnd"
    try:
        found = {path.name.lower(): path for path in options.data.iterdir()}
        level = next(filter(None, (read_archive(found[a], name) for a in ARCHIVES if a in found)), None)
        if level is None:
            raise Broken(f"no archive in {options.data} has {name}")
        rows = list(spots(level))
    except (OSError, Broken, struct.error) as problem:
        sys.exit(f"indy_climb_spots: {problem}")
    if options.json:
        print(json.dumps(rows))
        return
    for row in sorted(rows, key=lambda r: [kind for kind, _ in SPOTS].index(r["kind"])):
        box = "  ".join(f"{axis} {low:.3f}..{high:.3f}" for axis, low, high in zip("xyz", row["low"], row["high"]))
        print(f"{row['kind']:5}  face {row['face']:<5} room {row['room']:<4} {box}{'  opening' if row['opening'] else ''}")


if __name__ == "__main__":
    main()
