"""sheet.py RUN OUT.png : one picture of a run, a row per level: what the host and the guest saw at its start and near its end"""
import sys, os, re, glob
from PIL import Image, ImageDraw, ImageFont
run, out = sys.argv[1:3]
END = 'after the credits, back at the menu' if os.path.exists(run + '/plans/s1l1_rebelbase.plan') and any('s1l1' in p for p in glob.glob(run + '/pictures/*')) else 'credits'
P = sorted(glob.glob(run + '/pictures/*.png'))
rows = {}
for p in P:
    m = re.match(r'(\d+)-(.+?)(?:-(\d)-(start|done))?-(host|client)\.png', os.path.basename(p))
    if not m: continue
    k = (int(m[1]) + (0.5 if m[2] == 'credits' else 0), m[2]); rows.setdefault(k, {})[(m[4] or 'done', m[5])] = p
W, H, G, T = 240, 180, 4, 18
font = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 12) if os.path.exists('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf') else ImageFont.load_default()
cols = 2
keys = sorted(rows); n = len(keys); per = (n + cols - 1) // cols
cw = 2 * W + 3 * G + 10
im = Image.new('RGB', (cols * cw, per * (H + T + G) + G), (16, 16, 20)); d = ImageDraw.Draw(im)
for i, k in enumerate(keys):
    x0, y0 = (i // per) * cw + G, (i % per) * (H + T + G) + G
    r = rows[k]
    d.text((x0, y0 + 1), (END if k[1] == 'credits' else k[1]) + '   host | guest', fill=(230, 230, 230), font=font)
    for j, s in enumerate(('host', 'client')):
        p = r.get(('done', s)) or r.get(('start', s))
        if p: im.paste(Image.open(p).convert('RGB').resize((W, H), Image.LANCZOS), (x0 + j * (W + G), y0 + T))
im.save(out); print(im.size)
