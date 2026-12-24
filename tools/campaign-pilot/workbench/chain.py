#!/usr/bin/env python3
"""chain.py LEVEL FROM_SECTOR TO_SECTOR [reach] : rooms between two rooms through any opening, open or not.
Shut openings cost extra, so few of them are used. With 'reach', marks what the start of the level reaches on the map."""
import os, where
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys,os,heapq,numpy as np
import nav,info,jkl
from adj import graph
lv=sys.argv[1]; A,B=int(sys.argv[2]),int(sys.argv[3])
L=jkl.load(lv); n=nav.load(lv); N=n.N; g=graph(L)
cnt=np.bincount(np.clip(N['sec'],0,None),minlength=len(L.sect))
C=[np.mean([L.verts[v] for v in s.v],0) for s in L.sect]
SZ=[max(np.ptp([L.verts[v] for v in s.v],0)[:2]) for s in L.sect]
D={A:0}; prev={}; h=[(0,A)]
while h:
    d,s=heapq.heappop(h)
    if d>D[s]: continue
    if s==B: break
    for t,fl,q in g[s]:
        c=np.linalg.norm(C[s]-C[t])+(0 if fl&2 else 40)+(0 if cnt[t] else 3)
        if t not in D or d+c<D[t]: D[t]=d+c; prev[t]=(s,q,fl); heapq.heappush(h,(d+c,t))
path=[]; s=B
while s!=A: p=prev[s]; path.append((s,p[1],p[2])); s=p[0]
R=None
if len(sys.argv)>4:
    st=next(t for t in L.things if t.name.startswith('walkplayer')); mv={}
    for l in open(f'{where.maps()}/{lv}.lifts'):
        if not l.startswith('crate'): m=int(l.split()[1]); mv[m]=set(range(len(L.things[m].frames)))
    F=os.environ.get('FROM'); R=info.reach(n,np.where(np.isin(N['sec'],[int(x) for x in F.split(',')])&(N['mover']<0))[0].tolist() if F else info.near(n,st.pos),mv)
    rc=np.bincount(np.clip(N['sec'][R],0,None),minlength=len(L.sect))
print('start',A,C[A].round(2),'nodes',cnt[A])
for s,q,fl in reversed(path):
    print(f'{"" if fl&2 else "SHUT "}s{q} -> {s} nodes {cnt[s]}{"" if R is None else " reached %d"%rc[s]} at {C[s].round(2)} size {SZ[s]:.1f} flags {L.sect[s].flags:#x}')
