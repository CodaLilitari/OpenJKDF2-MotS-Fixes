"""Rooms under water, and the openings from them into air:  water.py LEVEL [X Y Z R]"""
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys, jkl
L = jkl.load(sys.argv[1])
near = list(map(float, sys.argv[2:6])) if len(sys.argv) > 5 else None
mir = {S.adj: S.sec for S in L.surf if S.adj >= 0}
wet = [i for i, s in enumerate(L.sect) if s.flags & 2]
print(len(wet), 'rooms under water')
for q in wet:
    s = L.sect[q]
    for i in s.surf:
        S = L.surf[i]
        if S.adj < 0: continue
        to = mir.get(L.adj[S.adj][1])
        if to is None or L.sect[to].flags & 2: continue
        v = [L.verts[j] for j in S.v]
        c = [sum(a[k] for a in v) / len(v) for k in range(3)]
        if near and max(abs(c[k] - near[k]) for k in range(3)) > near[3]: continue
        print(f'{q} -> {to} surface {i} at {c[0]:.2f} {c[1]:.2f} {c[2]:.2f} normal {S.n[2]:.1f} adjoin {hex(L.adj[S.adj][0])} height of the room above {L.sect[to].box[5]-c[2]:.2f}')
