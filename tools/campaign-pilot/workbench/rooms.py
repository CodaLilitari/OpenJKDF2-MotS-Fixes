"""rooms.py LEVEL FROM TO : the rooms of the cheapest way, with the links between and the doors (movers with two stops standing in those rooms)"""
import os, where
import subprocess,sys,re,collections
import jkl
lv,a,b=sys.argv[1:4]; L=jkl.load(lv)
o=subprocess.run([sys.executable,where.HERE+'/route.py',lv,a,b],capture_output=True,text=True).stdout.split('\n')
door=collections.defaultdict(list)
for t in L.things:
    if t.frames and L.tp(t,'move')=='path': door[t.sec].append(f"T{t.id}:{t.tmpl[:12]}")
last=None; out=[]
for l in o:
    m=re.match(r'\s*(-?[\d.]+) (-?[\d.]+) (-?[\d.]+) s(\d+)(.*)',l)
    if m:
        s=int(m[4])
        if s!=last: out.append(f"{s}"+(f"[{','.join(door[s])}]" if door.get(s) else '')); last=s; pos=(m[1],m[2],m[3])
    else:
        k=l.split()
        if k and k[0] in('jump','drop','climb','ride','stepon','stepoff','dock','inwater','outwater','squeeze'): out.append('~'+k[0]+'@'+','.join(pos))
print(o[0][:60] if o else ''); print(' '.join(out)[:int(sys.argv[4]) if len(sys.argv)>4 else 1500])
