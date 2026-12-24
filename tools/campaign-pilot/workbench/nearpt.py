"""nearpt.py LEVEL X Y Z [R] : places within R of a point, an earlier map (OLDMAPS) and this one"""
import os, where
import sys,os
import numpy as np, importlib, nav
lv=sys.argv[1]; p=np.array([float(x) for x in sys.argv[2:5]]); R=float(sys.argv[5]) if len(sys.argv)>5 else .4
for d in where.pair():
    os.environ['NAVDIR']=d; importlib.reload(nav)
    try: n=nav.load(lv)
    except Exception as e: print(d,e); continue
    N=n.N; r=np.linalg.norm(N['p']-p,axis=1); k=np.where(r<R)[0]; k=k[np.argsort(r[k])]
    print(d,len(k),'places;',[(round(float(r[i]),2),tuple(round(float(x),2) for x in N['p'][i]),int(N['sec'][i]),int(N['mover'][i])) for i in k[:7]])
