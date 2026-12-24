"""reach.py LEVEL from-point to-point... : which points can be walked to (lifts included)"""
import os, where
import sys,info,jkl,nav,numpy as np
lv=sys.argv[1]; L=jkl.load(lv); n=nav.load(lv); N=n.N; P=[tuple(map(float,a.split(','))) for a in sys.argv[2:]]
mv={}
for l in open(f'{where.maps()}/{lv}.lifts'): m=int(l.split()[1]); mv[m]=set(range(len(L.things[m].frames)))
a=info.near(n,P[0]); s=info.reach(n,a,mv); print('from',N['p'][a].round(2),'reach',int(s.sum()),'of',len(N))
for p in P[1:]:
    k=info.near(n,p); print(p,'->',N['p'][k].round(2) if k>=0 else 'no floor','sec',N['sec'][k] if k>=0 else '','YES' if k>=0 and s[k] else 'no')
