"""items.py LEVEL [regex] : things lying about whose name matches, with place and room (default: keys, clothes, tools and odd items, no ammunition)"""
import sys,re
import jkl
L=jkl.load(sys.argv[1]); rx=sys.argv[2] if len(sys.argv)>2 else None
for i,t in enumerate(L.things):
    if t is None: continue
    n=t.tmpl; ty=L.tp(t,'type') or ''
    if rx: ok=re.search(rx,n)
    else: ok=ty=='item' and not re.search(r'health|shield|ammo|energy|power|cell|charge|bacta|det|mine|clip|rail|pack|bow|rifle|gun|repeater|carbo|scope|seek|flash|blaster|goggle',n)
    if ok: print(t.id,t.tmpl,ty,tuple(round(x,2) for x in t.pos),'room',t.sec)
