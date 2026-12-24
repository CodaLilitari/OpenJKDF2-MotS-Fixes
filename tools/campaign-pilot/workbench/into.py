"""into.py LEVEL SECTOR[,SECTOR..] [minz] [max] : links that end in these rooms and start elsewhere"""
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys
import nav,numpy as np
lv=sys.argv[1]; S=[int(x) for x in sys.argv[2].split(',')]; lo=float(sys.argv[3]) if len(sys.argv)>3 else -1e9; mx=int(sys.argv[4]) if len(sys.argv)>4 else 14
T='- drop jump climb dock inwater outwater ride push swim squeeze stepon stepoff'.split()
n=nav.load(lv); N,L=n.N,n.L; P=N['p']; c=0
for l in L:
    a,b=N[l['a']],N[l['b']]
    if b['sec'] in S and (a['sec'] not in S or a['p'][2]<lo) and b['p'][2]>lo:
        print(T[l['type']],a['p'].round(2),'s%d'%a['sec'],'->',b['p'].round(2),'s%d'%b['sec'],'yaw %.0f run %.2f fwd %.0f harm %.0f risk %.2f'%(l['yaw'],l['runway'],l['forward'],l['harm'],l['risk'])); c+=1
        if c>=mx: break
if not c: print('none')
