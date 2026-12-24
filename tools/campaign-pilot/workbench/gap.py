"""gap.py LEVEL from to [dried,sectors] : where does the way break? Lists the closest pairs between what the start reaches and what leads to the goal"""
import os, where
import sys,nav,info,jkl,numpy as np,collections
DRY=set(map(int,sys.argv[4].split(','))) if len(sys.argv)>4 else set()
lv=sys.argv[1]; P=[tuple(map(float,a.split(','))) for a in sys.argv[2:4]]
n=nav.load(lv); N=n.N; X=N['p']; L=jkl.load(lv)
mv={}
for l in open(f'{where.maps()}/{lv}.lifts'):
    if l.startswith('crate'): continue
    m=int(l.split()[1]); mv[m]=set(range(len(L.things[m].frames)))
wet=np.array([bool(s.flags&2) and s.id not in DRY for s in L.sect]); OK=wet[N['sec']]==((N['flags']&1)>0)
if DRY or True:
    N=n.N=N.copy(); bad=~OK
    nb=N['nbr'].copy(); nb[bad]=-1; q=nb>=0; nb[q&bad[np.where(q,nb,0)]]=-1; N['nbr']=nb
    n.L=n.L[OK[n.L['a']]&OK[n.L['b']]]; N['p'][bad]=[999,999,999]; X=N['p']
a,b=info.near(n,P[0]),info.near(n,P[1]); R=info.reach(n,a,mv); print('from',X[a].round(2),'reaches',R.sum(),'; goal',X[b].round(2),'sec',N['sec'][b],'reached' if R[b] else 'NOT reached')
if R[b]: sys.exit()
# reverse reach
src=collections.defaultdict(list)
for i in range(len(N)):
    for j in N['nbr'][i]:
        if j>=0: src[int(j)].append(i)
for l in n.L: src[int(l['b'])].append(int(l['a']))
B=np.zeros(len(N),bool); st=[b]; B[b]=True
while st:
    i=st.pop()
    for j in src[i]:
        if not B[j]: B[j]=True; st.append(j)
print('goal can be reached from',B.sum(),'places in sectors',sorted(collections.Counter(N['sec'][B].tolist()).items(),key=lambda x:-x[1])[:25]); print('box',X[B].min(0).round(2),X[B].max(0).round(2))
from scipy.spatial import cKDTree
t=cKDTree(X[R]); d,k=t.query(X[B]); o=np.argsort(d); rb=np.where(B)[0]; rr=np.where(R)[0]; seen=[]
for q in o:
    p=X[rb[q]]
    if any(np.linalg.norm(p-s)<0.5 for s in seen): continue
    seen.append(p); print('gap %.2f'%d[q],'from',X[rr[k[q]]].round(2),'sec',N['sec'][rr[k[q]]],'to',p.round(2),'sec',N['sec'][rb[q]])
    if len(seen)>=8: break
