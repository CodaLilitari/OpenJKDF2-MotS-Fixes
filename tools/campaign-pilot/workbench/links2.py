#!/usr/bin/env python3
"""links2.py LEVEL FROM_ROOM TO_ROOM [n] : the most forgiving moves between two rooms"""
import sys
import nav,numpy as np
lv,a,b=sys.argv[1],int(sys.argv[2]),int(sys.argv[3]); n=nav.load(lv); N,L=n.N,n.L; S=N['sec']; m=int(sys.argv[4]) if len(sys.argv)>4 else 10
es=[e for e in np.where((S[L['a']]==a)&(S[L['b']]==b))[0]]
es.sort(key=lambda e:L['cost'][e]+24*L['risk'][e])
print(len(es))
for e in es[:m]: print(N['p'][L['a'][e]].round(3),'type',L['type'][e],'yaw',L['yaw'][e],'run',L['runway'][e].round(2),'keys',L['forward'][e],'risk',L['risk'][e].round(3),'->',N['p'][L['b'][e]].round(2),'land',np.round([L[k][e] for k in L.dtype.names if k.startswith('l') and k!='land'],2) if 0 else '','cost',L['cost'][e].round(2))
