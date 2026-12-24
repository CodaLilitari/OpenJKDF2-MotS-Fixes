#!/usr/bin/env python3
"""at.py LEVEL "x y [z]" ...: the places on the map nearest to these, with rooms"""
import sys
import nav,numpy as np
n=nav.load(sys.argv[1]); N=n.N; P=N['p']
for a in sys.argv[2:]:
    q=[float(x) for x in a.split()]; d=np.hypot(P[:,0]-q[0],P[:,1]-q[1])+(np.abs(P[:,2]-q[2])*(1 if len(q)>2 else 0) if len(q)>2 else 0)
    out=[]; 
    for i in np.argsort(d)[:60]:
        if d[i]>0.4: break
        z=float(P[i][2]); 
        if any(abs(z-o[0])<0.12 for o in out): continue
        out.append((z,'%.2f %.2f %.2f s%d%s%s'%(*P[i],N['sec'][i],' m%d:%d'%(N['mover'][i],N['frame'][i]) if N['mover'][i]>=0 else '',' water' if N['flags'][i]&1 else '')))
    print(a,'->','; '.join(o[1] for o in out))
