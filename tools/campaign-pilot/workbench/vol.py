"""vol.py LEVEL x,y,z x,y,z : shortest chain of sectors (open portals only) between two points, ignoring gravity."""
import sys,jkl,collections,numpy as np
L=jkl.load(sys.argv[1]); P=[tuple(map(float,a.split(','))) for a in sys.argv[2:4]]
mir={S.adj:S.sec for S in L.surf if S.adj>=0}
def inside(q,p):
    for i in L.sect[q].surf:
        S=L.surf[i]; v=L.verts[S.v[0]]
        if sum((p[k]-v[k])*S.n[k] for k in range(3))<-0.002: return False
    return True
def find(p):
    for q in range(len(L.sect)):
        b=L.sect[q].box
        if all(b[k]-0.01<=p[k]<=b[k+3]+0.01 for k in range(3)) and inside(q,p): return q
    return -1
def cen(i): v=[L.verts[k] for k in L.surf[i].v]; return tuple(round(sum(a)/len(v),2) for a in zip(*v)),tuple(round(max(a)-min(a),2) for a in zip(*v))
a,b=find(P[0]),find(P[1]); print('sectors',a,b)
from heapq import *
D={a:0}; F={}; h=[(0,a,P[0])]
while h:
    d,q,c=heappop(h)
    if d>D.get(q,1e9): continue
    if q==b: break
    for i in L.sect[q].surf:
        S=L.surf[i]
        if S.adj<0: continue
        A=L.adj[S.adj]; r=mir.get(A[1]); 
        if r is None or not (A[0]&2): continue
        m=cen(i)[0]; e=d+sum((m[k]-c[k])**2 for k in range(3))**.5
        if e<D.get(r,1e9): D[r]=e; F[r]=(q,i); heappush(h,(e,r,m))
if b not in F: print('no open way')
else:
    o=[]; q=b
    while q!=a: p,i=F[q]; o.append((p,i,q)); q=p
    for p,i,q in o[::-1]: c,s=cen(i); bx=L.sect[q].box; print(f'{p}->{q} through S{i} at {c} size {s} | sector {q} floor {bx[2]:.2f} top {bx[5]:.2f}',('THRUST' if L.sect[q].flags&0x400 or L.sect[q].thrust else '')+(' WATER' if L.sect[q].flags&2 else ''))
