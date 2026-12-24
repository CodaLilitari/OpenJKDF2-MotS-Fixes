"""quad.py LEVEL SURF... or sN : the corners of surfaces, or of every surface of a room"""
import sys; import jkl
L=jkl.load(sys.argv[1])
def show(i):
    s=L.surf[i]; v=s.v
    print(i,'adj',s.adj,'flags',hex(getattr(s,'flags',0)),[tuple(round(c,3) for c in L.verts[k]) for k in v])
for a in sys.argv[2:]:
    if a[0]=='s':
        S=L.sect[int(a[1:])]; r=S.surf
        for i in r: show(i)
    else: show(int(a))
