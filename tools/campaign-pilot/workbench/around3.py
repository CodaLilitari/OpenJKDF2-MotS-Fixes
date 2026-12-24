"""around3.py LEVEL SECTOR [DEPTH [not,these]] : rooms connected with a room, whatever moves in between; '!' = nobody gets through as built"""
import sys
import jkl
from collections import deque
L=jkl.load(sys.argv[1]); a=int(sys.argv[2]); D=int(sys.argv[3]) if len(sys.argv)>3 else 6
no=set(map(int,sys.argv[4].split(','))) if len(sys.argv)>4 else set()
mir={S.adj:S.sec for S in L.surf if S.adj>=0}
seen={a}|no; q=deque([(a,0)]); n=0
while q and n<70:
    s,d=q.popleft(); n+=1
    b=L.sect[s].box
    nb=[(i,mir.get(L.adj[L.surf[i].adj][1]),L.adj[L.surf[i].adj][0]) for i in L.sect[s].surf if L.surf[i].adj>=0]
    print(d,s,[round(x,2) for x in b],hex(L.sect[s].flags),' '.join('%d>%s%s'%(i,t,'' if f&2 else '!') for i,t,f in nb))
    if d>=D: continue
    for i,t,f in nb:
        if t not in seen: seen.add(t); q.append((t,d+1))
