#!/usr/bin/env python3
"""route.py LEVEL FROM TO : cheapest way between two places on the map (a room number, mN = deck of mover N, or x,y,z), all lifts running; prints every hop"""
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys,heapq
import nav,jkl,os,numpy as np
FR={int(a.split(':')[0]):int(a.split(':')[1]) for a in os.environ.get('FR','').split(',') if ':' in a} # FR=18:4,23:0 : where movers stand
T='- drop jump climb dock inwater outwater ride push swim squeeze stepon stepoff'.split()
def main():
    lv,A,B=sys.argv[1:4]; n=nav.load(lv); N,L=n.N,n.L; P=N['p']; AV=[int(x) for x in os.environ.get('AV','').split(',') if x]; bad=np.isin(N['sec'],AV) if AV else np.zeros(len(N),bool)
    def pick(a):
        if ',' in a:
            q=np.array([float(x) for x in a.split(',')]); d=np.linalg.norm(P-q,axis=1); return np.where(d<d.min()+1e-4)[0]
        if a[0]=='m': return np.where(N['mover']==int(a[1:]))[0]
        return np.where((N['sec']==int(a))&(N['mover']<0))[0]
    src,dst=pick(A),set(pick(B).tolist())
    order=np.argsort(L['a'],kind='stable'); st=np.searchsorted(L['a'][order],np.arange(len(N)+1))
    cost={int(s):0.0 for s in src}; prev={}; h=[(0.0,int(s)) for s in src]; heapq.heapify(h); done=set(); nb=N['nbr']; fl=N['flags']; goal=None
    while h:
        c,i=heapq.heappop(h)
        if i in done: continue
        done.add(i)
        if i in dst: goal=i; break
        p=P[i]
        for k in range(8):
            j=int(nb[i][k])
            if j<0 or j in done or bad[j]: continue
            d=float(np.linalg.norm(P[j]-p))/(0.35 if fl[j]&2 else 1.15)
            if c+d<cost.get(j,1e9): cost[j]=c+d; prev[j]=(i,-1); heapq.heappush(h,(c+d,j))
        for e in order[st[i]:st[i+1]]:
            j=int(L['b'][e])
            if j in done or bad[j] or (int(N['mover'][j]) in FR and FR[int(N['mover'][j])]!=int(N['frame'][j])): continue
            d=float(L['cost'][e])+float(L['risk'][e])*24+(1 if L['type'][e] in (2,3) else 0)
            if c+d<cost.get(j,1e9): cost[j]=c+d; prev[j]=(i,int(e)); heapq.heappush(h,(c+d,j))
    if goal is None: print('no way'); return
    way=[]; i=goal
    while i in prev: way.append((i,prev[i][1])); i=prev[i][0]
    way.append((i,-1)); way.reverse(); print('cost %.1f nodes %d'%(cost[goal],len(way)))
    last=None
    for q,(i,e) in enumerate(way):
        s=(int(N['sec'][i]),int(N['mover'][i]),int(N['frame'][i]) if N['mover'][i]>=0 else 0)
        if e>=0: print('   %s yaw %.0f run %.2f keys %.0f risk %.2f'%(T[L['type'][e]],L['yaw'][e],L['runway'][e],L['forward'][e],L['risk'][e]))
        if e>=0 or s!=last or q==len(way)-1: print('%.2f %.2f %.2f s%d%s'%(*P[i],s[0],' T%d f%d'%s[1:] if s[1]>=0 else ''))
        last=s
main()
