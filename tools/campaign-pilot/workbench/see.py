#!/usr/bin/env python3
"""see.py LEVEL X,Y,Z|sSURF|TTHING [far] [not=ROOM,ROOM] [room=N,N] : floor places with a clear line (through open portals) to a point, nearest first; one per room and half unit"""
import os, where
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys,math
import jkl,nav,numpy as np
def world(L,only_open=False):
    import os
    passes=set()
    f=f"{where.maps()}/{L.name[:-4]}.after"
    if os.path.exists(f): passes={int(l.split()[1]) for l in open(f) if l.startswith('pass')}
    of={}
    for c in L.sect:
        for s in c.surf: of[s]=c.id
    byadj={q.adj:q.id for q in L.surf if q.adj>=0}
    W=[]
    for c in L.sect:
        P=[]
        for s in c.surf:
            q=L.surf[s]; to=-1
            if q.adj>=0:
                f,m,_=L.adj[q.adj]
                if m in byadj: to=of[byadj[m]]
                if only_open and not f&2 and s not in passes and byadj.get(m) not in passes: to=-1
            P.append((q.n,L.verts[q.v[0]],to,[L.verts[k] for k in q.v],s))
        W.append(P)
    return W
def inside(n,vs,p):
    for i in range(len(vs)):
        a=vs[i]; b=vs[(i+1)%len(vs)]
        e=(b[0]-a[0],b[1]-a[1],b[2]-a[2]); r=(p[0]-a[0],p[1]-a[1],p[2]-a[2])
        x=(e[1]*r[2]-e[2]*r[1],e[2]*r[0]-e[0]*r[2],e[0]*r[1]-e[1]*r[0])
        if x[0]*n[0]+x[1]*n[1]+x[2]*n[2]<-1e-5: return False
    return True
def line(W,s,P,Q,shut=()):
    """the surface that stops the line from P in sector s to Q, or -1 when nothing does; and the last sector"""
    d=(Q[0]-P[0],Q[1]-P[1],Q[2]-P[2]); t0=0
    for _ in range(80):
        best=2; hit=[]
        for n,v,to,vs,sid in W[s]:
            dn=n[0]*d[0]+n[1]*d[1]+n[2]*d[2]
            if dn>=-1e-9: continue
            t=-((P[0]-v[0])*n[0]+(P[1]-v[1])*n[1]+(P[2]-v[2])*n[2])/dn
            if t<t0-1e-4: t=t0
            if t<best-1e-5: best=t; hit=[(n,to,vs,sid)]
            elif t<best+1e-5: hit.append((n,to,vs,sid))
        if best>=0.9995: return -1,s
        x=(P[0]+d[0]*best,P[1]+d[1]*best,P[2]+d[2]*best)
        pick=None
        for n,to,vs,sid in hit:
            if inside(n,vs,x): pick=(to,sid); 
            if pick and pick[0]>=0: break
        if pick is None: return (hit[0][3] if hit else -2),s
        if pick[0]<0 or pick[1] in shut: return pick[1],s
        s=pick[0]; t0=best
    return -3,s
if __name__=='__main__':
    lv,to=sys.argv[1:3]; far=9.0; no=set(); only=None; shut=()
    for a in sys.argv[3:]:
        if a.startswith('not='): no=set(map(int,a[4:].split(',')))
        elif a.startswith('room='): only=set(map(int,a[5:].split(',')))
        elif a.startswith('shut='): shut=set(map(int,a[5:].split(',')))
        else: far=float(a)
    L=jkl.load(lv); W=world(L); n=nav.load(lv); N=n.N
    if to[0]=='s':
        q=L.surf[int(to[1:])]; vs=[L.verts[k] for k in q.v]; Q=[sum(v[i] for v in vs)/len(vs)+q.n[i]*0.01 for i in range(3)]
    elif to[0]=='T': t=L.things[int(to[1:])]; Q=list(t.pos)
    else: Q=[float(x) for x in to.split(',')]
    p=N['p']; D=np.linalg.norm(p-np.array(Q),axis=1); order=np.argsort(D); seen={}; k=0
    for i in order:
        if D[i]>far: break
        s=int(N['sec'][i])
        if N['mover'][i]>=0 or s in no or (only and s not in only): continue
        key=(s,round(float(p[i][0])*2),round(float(p[i][1])*2))
        if key in seen: continue
        eye=(float(p[i][0]),float(p[i][1]),float(p[i][2])+0.037)
        h,_=line(W,s,eye,Q,shut)
        if h==-1:
            seen[key]=1; k+=1
            print('%.2f %.2f %.2f room %d  %.2f away'%(*p[i],s,D[i]))
            if k>=25: break
    if not k: print('nowhere within',far)
