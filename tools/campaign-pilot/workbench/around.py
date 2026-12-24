"""around.py LEVEL FROM TO X Y Z R [UP] : floors within R of a point, room by room: r = reached from FROM, g = leads to TO, height, whether its nearest place is in a clear line from the nearest reached one"""
import os, where
import sys
src=open(where.HERE+'/bridge.py').read().split('for step in range(9):')[0]
argv=sys.argv; sys.argv=argv[:4]; exec(src); mend()
C=np.array([float(x) for x in argv[4:7]]); rad=float(argv[7])
from collections import defaultdict
D=defaultdict(list)
for i in np.where(solid&(np.linalg.norm(P[:,:2]-C[:2],axis=1)<rad)&(np.abs(P[:,2]-C[2])<2.6))[0]: D[int(N['sec'][i])].append(int(i))
r=np.where(R&solid)[0]; t=cKDTree(P[r])
rows=[]
for s,v in D.items():
    if R[v].any(): continue
    d,k=t.query(P[v]); j=int(np.argmin(d)); f=r[k[j]]; rows.append((float(d[j]),s,'g' if G[v].any() else '-',len(v),P[v[j]].round(2).tolist(),int(N['sec'][f]),P[f].round(2).tolist()))
for x in sorted(rows)[:14]: print('%.2f away: room %d %s %d places, %s from %d %s'%x)
