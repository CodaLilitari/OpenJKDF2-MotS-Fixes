"""bridge.py LEVEL FROM TO [rise [across]] : from what FROM reaches to whatever leads to TO, by Force jumps with a clear line (up, over, down); several if need be. FROM and TO: a room or x,y,z. Env SHUT, BRIDGE as for nav"""
import os, where
import sys,os,collections
import nav,info,jkl,see,numpy as np
from scipy.spatial import cKDTree
lv,a,b=sys.argv[1:4]; rise=float(sys.argv[4]) if len(sys.argv)>4 else 0.95; wide=float(sys.argv[5]) if len(sys.argv)>5 else 2.0
L=jkl.load(lv); W=see.world(L,True); n=nav.load(lv); N=n.N; P=N['p']; solid=N['mover']<0
mv={int(l.split()[1]):set(range(len(L.things[int(l.split()[1])].frames))) for l in open(f"{where.maps()}/{lv}.lifts") if not l.startswith('crate')}
def at(w):
    if ',' in w: d=np.linalg.norm(P-np.array([float(x) for x in w.split(',')]),axis=1)+(~solid)*9; return [int(np.argmin(d))]
    return np.where((N['sec']==int(w))&solid)[0].tolist()
src=collections.defaultdict(list); nb=N['nbr']
for d in range(8):
    i=np.where(nb[:,d]>=0)[0]
    for x,y in zip(i.tolist(),nb[i,d].tolist()): src[y].append(x)
for x,y in zip(n.L['a'].tolist(),n.L['b'].tolist()): src[y].append(x)
def back(st):
    B=np.zeros(len(N),bool); B[st]=True; st=list(st); rode=set()
    while st:
        i=st.pop(); m=int(N['mover'][i])
        if m in mv and m not in rode:
            rode.add(m)
            for j in np.where(N['mover']==m)[0]:
                if not B[j]: B[j]=True; st.append(int(j))
        for j in src[i]:
            if not B[j]: B[j]=True; st.append(j)
    return B
R=info.reach(n,at(a),mv); goal=at(b); G=back(goal)
def clear(p,q,sp,sq):
    top=max(p[2]+0.08,q[2]+0.12)
    x=(p[0],p[1],top); y=(q[0],q[1],top)
    h,s=see.line(W,sp,tuple(map(float,p)),tuple(map(float,x)))
    if h!=-1: return False
    h,s=see.line(W,s,tuple(map(float,x)),tuple(map(float,y)))
    if h!=-1: return False
    h,s=see.line(W,s,tuple(map(float,y)),tuple(map(float,q)))
    return h==-1
def mend():
    """places right beside each other on level ground belong together"""
    global R
    for _ in range(40):
        r=np.where(R&solid)[0]; g=np.where(G&solid&~R)[0]
        if not len(g): return
        d,k=cKDTree(P[r]*[1,1,2]).query(P[g]*[1,1,2]); q=d<0.075
        if not q.any(): return
        R|=info.reach(n,g[q].tolist(),mv)
for step in range(9):
    mend()
    if R[goal].any(): print('goal reached'); break
    r=np.where(R&solid)[0]; g=np.where(G&solid&~R)[0]
    if not len(g): print('nothing leads to the goal but itself'); break
    t=cKDTree(P[r][:,:2]); best=[]; sub=g if len(g)<9000 else g[::max(1,len(g)//9000)]
    for i in sub:
        c=[r[k] for k in t.query_ball_point(P[i][:2],wide)]
        if not c: continue
        c=np.array(c); up=P[i][2]-P[c][:,2]; c=c[(up<rise)&(up>-1.2)]
        if not len(c): continue
        d=np.linalg.norm(P[c][:,:2]-P[i][:2],axis=1)+0.6*np.abs(P[i][2]-P[c][:,2]); k=int(np.argmin(d)); best.append((float(d[k]),int(c[k]),int(i)))
    best.sort(); done=False; tried=0; dud=collections.Counter()
    for d,f,i in best:
        pair=(int(N['sec'][f]),int(N['sec'][i]))
        if dud[pair]>=10: continue
        tried+=1; dud[pair]+=1
        if tried>4000: break
        if clear(P[f],P[i],int(N['sec'][f]),int(N['sec'][i])):
            print(f"jump {P[f].round(2).tolist()} in {N['sec'][f]} -> {P[i].round(2).tolist()} in {N['sec'][i]}: {np.linalg.norm(P[f][:2]-P[i][:2]):.2f} across, {P[i][2]-P[f][2]:+.2f} up"); R|=info.reach(n,[i],mv); done=True; break
    if not done:
        print('no jump found; reaches',int(R.sum()),'- leads there',int(G.sum())); 
        for d,f,i in best[:4]: print('  close but not clear',P[f].round(2).tolist(),N['sec'][f],'->',P[i].round(2).tolist(),N['sec'][i])
        break
