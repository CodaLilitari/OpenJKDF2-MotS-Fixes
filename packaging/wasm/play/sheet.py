# sheet.py <out.jpg> <columns> <width of each> <files...>: tiles screenshots with their names
import sys, os
from PIL import Image, ImageDraw
out, cols, w = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]); files = sys.argv[4:]
ims = []
for f in files:
    im = Image.open(f).convert('RGB'); h = round(im.height * w / im.width); ims.append((os.path.basename(f), im.resize((w, h), Image.LANCZOS)))
h = max(i.height for _, i in ims) + 14; rows = (len(ims) + cols - 1) // cols
s = Image.new('RGB', (cols * w, rows * h), (30, 30, 30)); d = ImageDraw.Draw(s)
for n, (name, im) in enumerate(ims):
    x, y = (n % cols) * w, (n // cols) * h; d.text((x + 3, y + 1), name, fill=(255, 255, 0)); s.paste(im, (x, y + 14))
s.save(out, quality=72)
