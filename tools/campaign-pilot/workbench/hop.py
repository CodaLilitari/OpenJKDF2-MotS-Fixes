"""hop.py LEVEL FROM TO [maxrise] : follows the chain of rooms; wherever the map breaks it takes the closest pair of places as a Force jump and goes on. Env SHUT, BRIDGE as for nav"""
import os, where
import sys,re,subprocess,os
import nav,info,jkl,numpy as np
from scipy.spatial import cKDTree
lv,a,b=sys.argv[1:4]; rise=float(sys.argv[4]) if len(sys.argv)>4 else 1.1
o=subprocess.run([sys.executable,where.HERE+'/chain.py',lv,a,b],capture_output=True,text=True).stdout
rooms=[int(a)]+[int(x) for x in re.findall(r'-> (\d+) nodes',o)]
shut=set(int(x) for x in os.environ.get('SHUT','').split(',') if x)
L=jkl.load(lv); mv={int(l.split()[1]):set(range(len(L.things[int(l.split()[1])].frames))) for l in open(f"{where.maps()}/{lv}.lifts") if not l.startswith('crate')}
n=nav.load(lv); N=n.N; P=N['p']; solid=N['mover']<0; dry=(N['flags']&1)==0
R=info.reach(n,np.where((N['sec']==rooms[0])&solid)[0].tolist(),mv)
if shut&set(rooms): print('the chain goes through shut rooms',shut&set(rooms))
goal=np.where((N['sec']==int(b))&solid)[0]
for r in rooms[1:]:
    q=np.where((N['sec']==r)&solid)[0]
    if not len(q) or R[q].any(): continue
    if R[goal].any(): break
    s=np.where(R&solid)[0]; d,k=cKDTree(P[s]*[1,1,0.7]).query(P[q]*[1,1,0.7]); 
    ok=(P[q][:,2]-P[s[k]][:,2])<rise
    if not ok.any(): print('room',r,'is out of reach: too high'); break
    i=np.where(ok)[0][np.argmin(d[ok])]; f,t=s[k[i]],q[i]
    print(f"jump {P[f].round(2).tolist()} in {N['sec'][f]} -> {P[t].round(2).tolist()} in {r}: {np.linalg.norm(P[f][:2]-P[t][:2]):.2f} across, {P[t][2]-P[f][2]:+.2f} up")
    if np.linalg.norm(P[f][:2]-P[t][:2])>3: print('too far'); break
    R|=info.reach(n,[int(t)],mv)
print('goal reached' if R[goal].any() else 'goal NOT reached')
