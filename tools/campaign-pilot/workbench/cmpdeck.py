"""cmpdeck.py LEVEL MOVER : links in and out of a mover's decks, an earlier map (OLDMAPS) and this one"""
import os, where
import sys,os
import numpy as np, importlib, nav
lv,m=sys.argv[1],int(sys.argv[2]); T=["walk","drop","jump","climb","dock","enterw","exitw","swim","push","squeeze","stepon","stepoff","ride"]
for d in where.pair():
    os.environ['NAVDIR']=d; importlib.reload(nav); n=nav.load(lv); N,K=n.N,n.L; P=N['p']
    print(d,'nodes',len(N),'links',len(K))
    for f in sorted(set(N['frame'][N['mover']==m].tolist())):
        k=np.where((N['mover']==m)&(N['frame']==f))[0]; s=set(k.tolist())
        out=K[np.isin(K['a'],k)&~np.isin(K['b'],k)]; inn=K[np.isin(K['b'],k)&~np.isin(K['a'],k)]
        nb=[(i,j) for i in k for j in N['nbr'][i] if j>=0 and j not in s]
        c=lambda q,e:' '.join(f"{t}:{(q['type']==t).sum()}" for t in sorted(set(q['type'].tolist())))
        print(f'  stop {f}: {len(k)} places x {P[k][:,0].min():.2f}..{P[k][:,0].max():.2f} y {P[k][:,1].min():.2f}..{P[k][:,1].max():.2f} z {P[k][:,2].min():.2f}..{P[k][:,2].max():.2f}; out {c(out,"b")}; in {c(inn,"a")}; walked {len(nb)}', [int(x) for x in sorted(set(N['sec'][out['b']].tolist()))][:8])
