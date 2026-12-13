"""Reject an empty player-model area even if the surrounding menu renders normally."""
import argparse
import json
import sys
from pathlib import Path

from PIL import Image, ImageChops


def measure(path, size, box, threshold):
    x0, y0, x1, y1 = box
    with Image.open(path) as image:
        if image.format != "PNG" or image.size != tuple(size):
            raise ValueError(f"Expected PNG with dimensions {size} at {path}")
        if not (0 <= x0 < x1 <= image.width and 0 <= y0 < y1 <= image.height):
            raise ValueError("The preview box must be inside the image")
        if not 0 <= threshold < 255:
            raise ValueError("The threshold must be in the range 0 to 254")
        # A hidden color in a fully transparent pixel must not count as visible.
        crop = image.crop(box).convert("RGBA")
        black = Image.new("RGBA", crop.size, (0, 0, 0, 255))
        r, g, b = Image.alpha_composite(black, crop).convert("RGB").split()
        peak = ImageChops.lighter(ImageChops.lighter(r, g), b)
        low, high = peak.getextrema()
        return {"path": str(path), "visible": sum(peak.histogram()[threshold + 1:]),
                "min": low, "max": high, "box": box, "threshold": threshold}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--size", type=int, nargs=2, required=True, metavar=("WIDTH", "HEIGHT"))
    parser.add_argument("--box", type=int, nargs=4, required=True,
                        metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"))
    parser.add_argument("--threshold", type=int, default=10)
    parser.add_argument("--min-visible", type=int, required=True)
    parser.add_argument("images", nargs="+", type=Path)
    args = parser.parse_args()
    try:
        x0, y0, x1, y1 = args.box
        if not 1 <= args.min_visible <= (x1 - x0) * (y1 - y0):
            raise ValueError("Choose a positive pixel count within the preview area")
        rows = [measure(p, args.size, args.box, args.threshold) for p in args.images]
    except (OSError, ValueError, Image.DecompressionBombError) as exc:
        print(f"Invalid preview input: {exc}", file=sys.stderr)
        return 2
    for row in rows:
        row["pass"] = row["visible"] >= args.min_visible and row["max"] > row["min"]
    print(json.dumps(rows, indent=2))
    return int(not all(row["pass"] for row in rows))


if __name__ == "__main__":
    sys.exit(main())
