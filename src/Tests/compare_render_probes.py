"""Check matching trees of OpenJKDF2 render-probe PNGs and their native sidecars."""
import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

from PIL import Image, ImageChops

FRAME = re.compile(r"frame-([0-9]+)\.png")
SETTINGS = ("frame", "bloom", "ssao", "ssaa", "texture_filter", "gamma",
            "software_renderer", "scene_fbo_width", "scene_fbo_height",
            "drawable_width", "drawable_height")
DEVICE = ("gl_vendor", "gl_renderer", "gl_version")


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def inventory(root):
    paths = {p.relative_to(root) for p in root.rglob("frame-*.png") if p.is_file()}
    require(paths, f"No render-probe PNGs under {root}")
    sidecars = {p.relative_to(root).with_suffix("") for p in root.rglob("frame-*.png.txt")}
    require(paths == sidecars, f"Missing PNG or sidecar under {root}")
    return paths


def read_meta(p):
    match = FRAME.fullmatch(p.name)
    require(match, f"Bad frame name {p}")
    meta = {}
    for line in p.with_suffix(".png.txt").read_text(encoding="utf-8").splitlines():
        key, sep, value = line.partition("=")
        require(sep and key and key not in meta, f"Malformed metadata in {p}")
        meta[key] = value
    require(meta["capture"] == "post-composite-back-buffer-before-swap", f"Wrong source in {p}")
    require(int(meta["frame"]) == int(match[1]), f"Frame mismatch in {p}")
    require(all(meta[k].strip() for k in DEVICE), f"Missing GL identity in {p}")
    for key in ("prior_gl_error", "capture_gl_error"):
        require(meta[key] == "0", f"{key} in {p}")
    for effect in ("bloom", "ssao"):
        require(meta[effect] in ("0", "1") and meta["draw_" + effect] == meta[effect],
                f"Inactive or unexpected {effect} in {p}")
    for axis in ("width", "height"):
        require(int(meta["drawable_" + axis]) == int(meta["requested_" + axis]) > 0,
                f"Unexpected drawable {axis} in {p}")
        require(int(meta["scene_fbo_" + axis]) > 0, f"Missing scene {axis} in {p}")
    return meta


def rgb(p, meta):
    with Image.open(p) as image:
        require(image.format == "PNG" and image.mode == "RGB", f"Expected RGB PNG at {p}")
        size = tuple(int(meta["drawable_" + a]) for a in ("width", "height"))
        require(image.size == size, f"PNG does not match the drawable at {p}")
        require(any(lo != hi for lo, hi in image.getextrema()), f"Solid frame at {p}")
        return image.copy()


def compare(before, after, same_device=True):
    require(before.resolve() != after.resolve(), "Choose two distinct capture folders")
    paths = inventory(before)
    other = inventory(after)
    require(paths == other, f"Unpaired frames: {sorted(map(str, paths ^ other))[:5]}")
    result = []
    for rel in sorted(paths):
        a, b = before / rel, after / rel
        require(not a.samefile(b), f"Same input file twice at {rel}")
        left, right = read_meta(a), read_meta(b)
        for key in SETTINGS + (DEVICE if same_device else ()):
            require(left[key] == right[key], f"Different {key} at {rel}")
        old, new = rgb(a, left), rgb(b, right)
        delta = ImageChops.difference(old, new)
        red, green, blue = delta.split()
        maximum = ImageChops.lighter(ImageChops.lighter(red, green), blue)
        result.append({
            "frame": rel.as_posix(), "size": old.size,
            "effects": {k: int(left[k]) for k in ("bloom", "ssao")},
            "devices": [[m[k] for k in DEVICE] for m in (left, right)],
            "rgb_sha256": [hashlib.sha256(im.tobytes()).hexdigest() for im in (old, new)],
            "changed_pixels": old.width * old.height - maximum.histogram()[0],
            "peak_channel_delta": maximum.getextrema()[1],
            "bounds": maximum.getbbox(),
        })
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("--cross-device", action="store_true",
                        help="Keep comparing pixels when GL identity differs")
    args = parser.parse_args()
    try:
        rows = compare(args.before, args.after, not args.cross_device)
    except (OSError, ValueError, KeyError, Image.DecompressionBombError) as exc:
        print(f"Invalid render comparison: {exc}", file=sys.stderr)
        return 2
    print(json.dumps({"pairs": len(rows), "results": rows}, indent=2))
    return int(any(row["changed_pixels"] for row in rows))


if __name__ == "__main__":
    sys.exit(main())

