#!/usr/bin/env python3
"""from.py LEVEL SECTOR[,SECTOR] TARGET_SECTOR... : how much the map reaches from a room (all lifts running; m9 = the deck of lift 9), and whether it gets to others"""
import os, where
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys
import nav,info,jkl,numpy as np
lv=sys.argv[1]; S=[int(x) for x in sys.argv[2].split(',') if x[0]!='m']; M=[int(x[1:]) for x in sys.argv[2].split(',') if x[0]=='m']; T=[int(x) for x in sys.argv[3:]]
L=jkl.load(lv); n=nav.load(lv); N=n.N; mv={}
for l in open(f'{where.maps()}/{lv}.lifts'):
    if not l.startswith('crate'): m=int(l.split()[1]); mv[m]=set(range(len(L.things[m].frames)))
st=np.where(np.isin(N['sec'],S)&(N['mover']<0)|np.isin(N['mover'],M or [-9]))[0]; R=info.reach(n,st.tolist(),mv); print('from',S,'nodes',len(st),'reach',R.sum(),'of',len(N))
for t in T: m=N['sec']==t; print(' sector',t,'nodes',m.sum(),'reached',(R&m).sum())
