"""adj.py LEVEL SECTOR [depth] [blocked,sectors] : neighbours outward from a sector, with sizes, nodes and adjoin flags"""
import sys,jkl,nav,numpy as np,collections
def graph(L):
    side={}; 
    for s in L.surf:
        if s.adj>=0: side[s.adj]=s
    g=collections.defaultdict(list)
    for s in L.surf:
        if s.adj>=0:
            m=L.adj[s.adj][1]
            if m in side: g[s.sec].append((side[m].sec,L.adj[s.adj][0],s.id))
    return g
def box(L,i):
    v=np.array([L.verts[k] for k in L.sect[i].v]); return ' '.join('%.2f..%.2f'%(a,b) for a,b in zip(v.min(0),v.max(0)))
if __name__=='__main__':
    lv=sys.argv[1]; L=jkl.load(lv); n=nav.load(lv); N=n.N; g=graph(L); a=int(sys.argv[2]); D=int(sys.argv[3]) if len(sys.argv)>3 else 4; bl=set(map(int,sys.argv[4].split(','))) if len(sys.argv)>4 else set()
    seen={a:0}; q=collections.deque([a])
    while q:
        x=q.popleft()
        print('  '*seen[x]+str(x),'flags',hex(L.sect[x].flags),'nodes',int((N['sec']==x).sum()),'box',box(L,x),'->',' '.join(f'{b}{"" if f&2 else "(closed %x)"%f}' for b,f,s in g[x]))
        if seen[x]<D:
            for b,f,s in g[x]:
                if b not in seen and b not in bl: seen[b]=seen[x]+1; q.append(b)
