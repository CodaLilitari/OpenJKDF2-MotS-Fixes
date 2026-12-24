#!/usr/bin/env python3
"""rr.py LEVEL x,y,z SECTOR... : how many nodes of these rooms are reached from a place (SHUT=, BRIDGE=)"""
import os, where
import sys,os
import nav,info,numpy as np
n=nav.load(sys.argv[1]); N=n.N; P=N['p']; q=np.array([float(x) for x in sys.argv[2].split(',')])
d=np.linalg.norm(P-q,axis=1); d[N['mover']>=0]=99
for i in np.argsort(d)[:200]:
    if not info.few(n,int(i)): break
mv={}
for l in open(where.maps()+'/'+sys.argv[1]+'.lifts'):
    if not l.startswith('crate'): mv[int(l.split()[1])]=set(range(9))
R=info.reach(n,int(i),mv); print('from',P[i].round(2).tolist(),'reach',int(R.sum()))
for s in sys.argv[3:]:
    k=N['sec']==int(s); print(s,'nodes',int(k.sum()),'reached',int((k&R).sum()))
