"""links.py LEVEL x y z [r] [types]: links that start within r of a point ."""
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys,numpy as np,nav
lv=sys.argv[1]; x,y,z=map(float,sys.argv[2:5]); r=float(sys.argv[5]) if len(sys.argv)>5 else .15
ty=[int(t) for t in sys.argv[6].split(',')] if len(sys.argv)>6 else None
T='- drop jump climb dock inwater outwater ride push swim squeeze stepon stepoff'.split()
n=nav.load(lv); N,L=n.N,n.L
P=N['p'][L['a']]; k=np.where((np.hypot(P[:,0]-x,P[:,1]-y)<r)&(abs(P[:,2]-z)<max(.12,r/2)))[0]
for i in k:
    l=L[i]
    if ty and l['type'] not in ty: continue
    a,b=N[l['a']],N[l['b']]
    print(i,T[l['type']],l['a'],a['p'].round(2),'s%d m%d f%d'%(a['sec'],a['mover'],a['frame']),'->',l['b'],b['p'].round(2),'s%d m%d f%d'%(b['sec'],b['mover'],b['frame']),'cost %.2f yaw %.0f run %.2f fwd %.1f harm %.0f risk %.2f'%(l['cost'],l['yaw'],l['runway'],l['forward'],l['harm'],l['risk']))
