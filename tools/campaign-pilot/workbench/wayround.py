#!/usr/bin/env python3
"""wayround.py LEVEL FROM TO [no,no,...] [least]: rooms from one to another through openings at least so wide and high (default 0.13), shut ones marked"""
import sys,heapq
import jkl,numpy as np
from adj import graph
lv,A,B=sys.argv[1],int(sys.argv[2]),int(sys.argv[3]); no=set(int(x) for x in sys.argv[4].split(',')) if len(sys.argv)>4 and sys.argv[4] else set(); least=float(sys.argv[5]) if len(sys.argv)>5 else 0.13
L=jkl.load(lv); g=graph(L)
C=[np.mean([L.verts[v] for v in s.v],0) for s in L.sect]; SZ=[np.ptp([L.verts[v] for v in s.v],0) for s in L.sect]
def wide(q):
    v=np.array([L.verts[i] for i in L.surf[q].v]); d=np.sort(np.ptp(v,0))[::-1]; return d[1]>=least
D={A:0};prev={};h=[(0,A)]
while h:
    d,s=heapq.heappop(h)
    if d>D[s]: continue
    if s==B: break
    for t,fl,q in g[s]:
        if t in no or not wide(q) or SZ[t].min()<0.02: continue
        c=np.linalg.norm(C[s]-C[t])+(0 if fl&2 else 60)+(20 if SZ[t][2]<least else 0)
        if t not in D or d+c<D[t]: D[t]=d+c; prev[t]=(s,q,fl); heapq.heappush(h,(d+c,t))
if B not in prev: print('none')
else:
    p=[];s=B
    while s!=A: p.append((s,prev[s][1],prev[s][2])); s=prev[s][0]
    print('%.1f'%D[B])
    for s,q,fl in p[::-1]: print('  %d %sc(%.2f,%.2f,%.2f) size %.2f %.2f %.2f flags %x via S%d'%(s,'' if fl&2 else 'SHUT ',*C[s],*SZ[s],L.sect[s].flags,q))
