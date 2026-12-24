#!/usr/bin/env python3
"""stages.py LEVEL SECTOR SECTOR ... : for each room, which of the later ones the map reaches from it with doors open and lifts running"""
import os, where
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys
import nav,info,jkl,numpy as np
lv=sys.argv[1]; S=[int(x) for x in sys.argv[2:]]
L=jkl.load(lv); n=nav.load(lv); N=n.N; mv={}
for l in open(f'{where.maps()}/{lv}.lifts'):
    if not l.startswith('crate'): m=int(l.split()[1]); mv[m]=set(range(len(L.things[m].frames)))
for i,s in enumerate(S[:-1]):
    st=np.where((N['sec']==s)&(N['mover']<0))[0]
    if not len(st): print(s,'no floor'); continue
    R=info.reach(n,st.tolist(),mv)
    print(s,'->',' '.join('%d:%s'%(t,'yes' if (R&(N['sec']==t)).any() else 'NO') for t in S[i+1:]))
