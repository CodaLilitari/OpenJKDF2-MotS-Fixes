#!/usr/bin/env python3
"""near.py LEVEL SECTOR [n] : the closest pairs between what the start reaches and one room, with links and geometry of both sides"""
import os, where
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys,os
import nav,info,jkl,numpy as np
from scipy.spatial import cKDTree
lv,sec=sys.argv[1],[int(x) for x in sys.argv[2].split(',')]; k=int(sys.argv[3]) if len(sys.argv)>3 else 6
L=jkl.load(lv); n=nav.load(lv); N=n.N; P=N['p']; mv={}
for l in open(f'{where.maps()}/{lv}.lifts'):
    if not l.startswith('crate'): m=int(l.split()[1]); mv[m]=set(range(len(L.things[m].frames)))
st=next(t for t in L.things if t.name.startswith('walkplayer')); F=os.environ.get('FROM'); R=info.reach(n,np.where(np.isin(N['sec'],[int(x) for x in F.split(',')])&(N['mover']<0))[0].tolist() if F else info.near(n,st.pos),mv)
g=np.where(np.isin(N['sec'],sec)&~R)[0]; r=np.where(R)[0]
print(len(r),'reached;',len(g),'not reached there'); 
if len(g):
    d,j=cKDTree(P[r]).query(P[g]); seen=0
    for q in np.argsort(d):
        a,b=r[j[q]],g[q]; print('%.2f'%d[q],P[a].round(2),'sec',N['sec'][a],'fl',N['flags'][a],'->',P[b].round(2),'sec',N['sec'][b],'fl',N['flags'][b]); seen+=1
        if seen>=k: break
