#!/usr/bin/env python3
"""frontier.py LEVEL [min] : rooms next to what the start reaches that hold floor or water it does not reach, biggest first"""
import os, where
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys,os
import nav,info,jkl,collections,numpy as np
from adj import graph
lv=sys.argv[1]; mn=int(sys.argv[2]) if len(sys.argv)>2 else 5
L=jkl.load(lv); n=nav.load(lv); N=n.N; P=N['p']; mv={}
for l in open(f'{where.maps()}/{lv}.lifts'):
    if not l.startswith('crate'): m=int(l.split()[1]); mv[m]=set(range(len(L.things[m].frames)))
st=next(t for t in L.things if 'walkplayer' in t.name); F=os.environ.get('FROM'); R=info.reach(n,np.where(np.isin(N['sec'],[int(x) for x in F.split(',')])&(N['mover']<0))[0].tolist() if F else info.near(n,st.pos),mv)
# pieces of the rest, by plain links
lab=-np.ones(len(N),int); order=np.searchsorted(n.L['a'],np.arange(len(N)+1)); b=n.L['b']; c=0; size=[]
for i in range(len(N)):
    if R[i] or lab[i]>=0: continue
    q=[i]; lab[i]=c; k=0
    while q:
        x=q.pop(); k+=1
        for j in list(N['nbr'][x])+list(b[order[x]:order[x+1]]):
            if j>=0 and not R[j] and lab[j]<0: lab[j]=c; q.append(j)
    size.append(k); c+=1
rs=set(np.unique(N['sec'][R]).tolist()); g=graph(L); cnt=np.bincount(np.clip(N['sec'],0,None),minlength=len(L.sect)); out=[]
seen=set(rs); q=collections.deque((s,s) for s in rs)
while q:
    s,src=q.popleft()
    for t,fl,surf in g[s]:
        if t in seen: continue
        seen.add(t)
        if cnt[t]==0: q.append((t,src)); continue
        l=np.unique(lab[N['sec']==t]); l=l[l>=0]
        if len(l): out.append((max(size[x] for x in l),t,src,surf,fl))
print(R.sum(),'reached')
for z,t,src,surf,fl in sorted(out,reverse=True):
    if z<mn: break
    m=P[N['sec']==t].mean(0).round(2); print(f'piece of {z:6d} at sec {t} {m} from sec {src} via s{surf} {"" if fl&2 else "SHUT"}')
