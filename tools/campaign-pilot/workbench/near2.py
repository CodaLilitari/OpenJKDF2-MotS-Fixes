"""near2.py LEVEL FROM TO [rise [wide]] : pairs of rooms where what FROM reaches comes closest to what leads to TO, with whether the line up-over-down is clear and what stops it"""
import os, where
import sys; src=open(where.HERE+'/bridge.py').read().split('for step in range(9):')[0]
exec(src)
mend(); rise=float(sys.argv[4]) if len(sys.argv)>4 else 1.1; wide=float(sys.argv[5]) if len(sys.argv)>5 else 2.0
r=np.where(R&solid)[0]; g=np.where(G&solid&~R)[0]; t=cKDTree(P[r][:,:2]); best={}
for i in g[::max(1,len(g)//12000)]:
    c=[r[k] for k in t.query_ball_point(P[i][:2],wide)]
    if not c: continue
    c=np.array(c); up=P[i][2]-P[c][:,2]; c=c[(up<rise)&(up>-3)]
    if not len(c): continue
    d=np.linalg.norm(P[c][:,:2]-P[i][:2],axis=1)+0.6*np.abs(P[i][2]-P[c][:,2])
    for k in np.argsort(d)[:3]:
        key=(int(N['sec'][c[k]]),int(N['sec'][i]))
        if key not in best or d[k]<best[key][0]: best[key]=(float(d[k]),int(c[k]),int(i))
def stop(p,q,sp,sq):
    top=max(p[2]+0.08,q[2]+0.12); s=sp
    for u,v in ((p,(p[0],p[1],top)),((p[0],p[1],top),(q[0],q[1],top)),((q[0],q[1],top),q)):
        h,s2=see.line(W,s,tuple(map(float,u)),tuple(map(float,v)))
        if h!=-1: return h
        s=s2
    return -1
for (x,y),(d,f,i) in sorted(best.items(),key=lambda e:e[1][0])[:16]:
    h=stop(P[f],P[i],x,y); a=L.surf[h].adj if h>=0 else -1
    print(f"{x}->{y} {P[f].round(2).tolist()} -> {P[i].round(2).tolist()} {'CLEAR' if h==-1 else 'stopped by s%d'%h+(' (a portal, flags %x)'%L.adj[a][0] if a>=0 else ' (wall)')}")
if len(sys.argv)>6: # what is clear, however far
    r2=np.where(R&solid&(N['ledge']>0))[0] if False else r
    out=[]
    import random; random.seed(1)
    gg=g[::max(1,len(g)//6000)]
    for i in gg:
        c=[r[k] for k in t.query_ball_point(P[i][:2],float(sys.argv[6]))]
        if not c: continue
        c=np.array(c); up=P[i][2]-P[c][:,2]; c=c[(up<2.2)&(up>-4)]
        if not len(c): continue
        for f in c[np.argsort(np.linalg.norm(P[c]-P[i],axis=1))[:2]]:
            if stop(P[f],P[i],int(N['sec'][f]),int(N['sec'][i]))==-1: out.append((float(np.linalg.norm(P[f]-P[i])),int(f),int(i)))
    out.sort(); seen=set()
    for d,f,i in out:
        k=(int(N['sec'][f]),int(N['sec'][i]))
        if k in seen: continue
        seen.add(k); print(f"clear: {k[0]}->{k[1]} {P[f].round(2).tolist()} -> {P[i].round(2).tolist()}  {np.linalg.norm(P[f][:2]-P[i][:2]):.2f} across {P[i][2]-P[f][2]:+.2f} up")
        if len(seen)>=8: break
