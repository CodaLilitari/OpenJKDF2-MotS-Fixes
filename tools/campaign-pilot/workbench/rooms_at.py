"""rooms_at.py LEVEL FROM X Y R ZLO ZHI : rooms with floor or water around a point: reached or not, height, wet, size"""
import os, where
import sys
src=open(where.HERE+'/bridge.py').read().split('for step in range(9):')[0]
argv=sys.argv; sys.argv=[argv[0],argv[1],argv[2],argv[2]]; exec(src)
c=np.array([float(argv[3]),float(argv[4])]); rad=float(argv[5]); lo,hi=float(argv[6]),float(argv[7])
from collections import defaultdict
D=defaultdict(list)
for i in np.where((np.linalg.norm(P[:,:2]-c,axis=1)<rad)&(P[:,2]>lo)&(P[:,2]<hi)&solid)[0]: D[int(N['sec'][i])].append(int(i))
for s,v in sorted(D.items(),key=lambda e:-len(e[1]))[:int(argv[8]) if len(argv)>8 else 24]:
    q=P[v]; print(s,'r' if R[v].any() else '-',len(v),'wet' if L.sect[s].flags&2 else 'dry',q.min(0).round(2).tolist(),q.max(0).round(2).tolist())
