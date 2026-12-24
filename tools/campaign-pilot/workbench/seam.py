"""seam.py LEVEL FROM TO : portals between rooms that FROM reaches and rooms that lead to TO: where they are, how big, what stands in them"""
import os, where
src=open(where.HERE+'/bridge.py').read().split('for step in range(9):')[0]
exec(src)
mend()
Rr=set(N['sec'][R&solid].tolist()); Gr=set(N['sec'][G&solid&~R].tolist())
byadj={q.adj:q.id for q in L.surf if q.adj>=0}; seen=0
# grow each side through rooms without floor
nbrs=collections.defaultdict(list)
for q in L.surf:
    if q.adj>=0 and L.adj[q.adj][1] in byadj: nbrs[q.sec].append((L.surf[byadj[L.adj[q.adj][1]]].sec,q.id))
nof=set(range(len(L.sect)))-set(N['sec'][solid].tolist())
from collections import deque
dist={x:(0,None,None) for x in Rr}; dq=deque(Rr); out=[]
while dq:
    x=dq.popleft()
    if x in Gr and x not in Rr: 
        path=[]; y=x
        while y is not None and dist[y][1] is not None: path.append((dist[y][1],dist[y][2],y)); y=dist[y][1]
        out.append(path[::-1]); continue
    for y,s_ in nbrs[x]:
        if y not in dist and dist[x][0]<6: dist[y]=(dist[x][0]+1,x,s_); dq.append(y)
def desc(s):
    q=L.surf[s]; v=[L.verts[k] for k in q.v]; c=[round(sum(p[i] for p in v)/len(v),2) for i in range(3)]; e=[round(max(p[i] for p in v)-min(p[i] for p in v),2) for i in range(3)]
    return f"s{s}@{c} size {e} {hex(L.adj[q.adj][0])}"
for path in sorted(out,key=len)[:14]:
    th=[f"T{t.id}:{t.tmpl[:14]}" for x,s_,y in path for t in L.things if t.sec==y and t.frames]
    print(len(path),' | '.join(f"{x}->{y} {desc(s_)}" for x,s_,y in path)[:260],th[:3])
