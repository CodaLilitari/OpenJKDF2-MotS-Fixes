"""Build an isolated JK test episode from an owner's unmodified JK1MP.GOB."""
import argparse
from pathlib import Path
import re
import struct

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("stock", type=Path, help="Path to the stock Episode/JK1MP.GOB")
parser.add_argument("target", type=Path, help="Path for the new CtProbe.gob")
args = parser.parse_args()
if args.target.name.lower() != "ctprobe.gob" or args.target.exists():
    parser.error("Choose an unused output path named CtProbe.gob.")

assets = {}
wanted = {r"jkl\m2.jkl", "episode.jk"}
with args.stock.open("rb") as gob:
    magic, version, offset, files = struct.unpack("<4sIII", gob.read(16))
    if (magic, version, offset) != (b"GOB ", 20, 12):
        raise ValueError("Expected a Jedi Knight GOB")
    table = [struct.unpack("<II128s", gob.read(136)) for _ in range(files)]
    for pos, size, raw_name in table:
        name = raw_name.split(b"\0", 1)[0].decode("ascii").lower()
        if name in wanted:
            gob.seek(pos)
            assets[name] = gob.read(size)
if assets.keys() != wanted:
    raise ValueError("Expected the original multiplayer episode with jkl/m2.jkl and episode.jk")

lines = assets[r"jkl\m2.jkl"].decode("latin1").splitlines()
for section in ("scripts", "cogs"):
    header = next(i for i, line in enumerate(lines)
                  if re.fullmatch(r"\s*World\s+" + section + r"\s+\d+\s*", line, re.I))
    end = next(i for i in range(header + 1, len(lines)) if lines[i].strip().lower() == "end")
    numbers = [int(m[1]) for line in lines[header + 1:end] if (m := re.match(r"\s*(\d+):", line))]
    index = max(numbers, default=-1) + 1
    capacity = max(int(lines[header].split()[-1]) + 1, index + 1)
    lines[header] = re.sub(r"\d+\s*$", str(capacity), lines[header])
    lines.insert(end, f"{index}: ctcount.cog")
assets[r"jkl\m2.jkl"] = "\r\n".join(lines + [""]).encode("latin1")
cog = Path(__file__).with_name("ctcount.cog")
assets[r"cog\ctcount.cog"] = cog.read_text(encoding="ascii").replace("\n", "\r\n").encode("ascii")
pos = 16 + 136 * len(assets)
with args.target.open("xb") as gob:
    gob.write(struct.pack("<4sIII", b"GOB ", 20, 12, len(assets)))
    for name, data in assets.items():
        gob.write(struct.pack("<II128s", pos, len(data), name.encode("ascii")))
        pos += len(data)
    for data in assets.values():
        gob.write(data)
print(f"Built {args.target}")
