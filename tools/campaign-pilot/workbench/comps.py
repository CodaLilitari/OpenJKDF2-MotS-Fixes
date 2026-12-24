"""comps.py LEVEL [minsize]: pieces of the map that walking, jumping and known lifts join, with what lies in each."""
import os, where
import sys,numpy as np,jkl,nav,info,re
from scipy.sparse import coo_matrix; from scipy.sparse.csgraph import connected_components
def load(lv):
    L=jkl.load(lv); n=nav.load(lv); N=n.N; k=len(N); nb=N['nbr']; i=np.repeat(np.arange(k),8); j=nb.ravel(); m=j>=0
    a=np.concatenate([i[m],n.L['a']]); b=np.concatenate([j[m],n.L['b']])
    # known lifts join their decks at all stops
    mv={int(l.split()[1]) for l in open(f'{where.maps()}/{lv}.lifts')}
    for t in mv:
        q=np.where(N['mover']==t)[0]
        if len(q): a=np.concatenate([a,q]); b=np.concatenate([b,np.full(len(q),q[0])]); a=np.concatenate([a,np.full(len(q),q[0])]); b=np.concatenate([b,q])
    c,l=connected_components(coo_matrix((np.ones(len(a),'i1'),(a,b)),shape=(k,k)),directed=True,connection='strong'); return L,n,l,a,b
if __name__=='__main__':
    lv=sys.argv[1]; mn=int(sys.argv[2]) if len(sys.argv)>2 else 150
    L,n,l,a,b=load(lv); N=n.N; P=N['p']; sz=np.bincount(l); big=[int(c) for c in np.argsort(-sz) if sz[c]>=mn]
    name={c:chr(65+i) if i<26 else 'Z'+str(i) for i,c in enumerate(big)}
    things={}
    def put(p,t):
        k=info.near(n,p)
        if k>=0 and l[k] in name: things.setdefault(l[k],[]).append(t)
    for t in L.things:
        ty=L.tp(t,'type')
        if ty=='player' or t.tmpl.startswith('walkplayer'): put(t.pos,f'START{t.id}')
        elif ty=='item' and re.search('key|wrench|disk|disc|goggle',t.tmpl): put(t.pos,f'{t.tmpl}{t.id}')
    seen=set()
    for i,s,ar in L.cogs:
        src=jkl.cog(s)
        if not src: continue
        for (ty,nm,_,_),v in zip([x for x in info.symbols(src) if not x[2]],ar):
            try: j=int(float(v))
            except: continue
            if ty=='surface' and j>=0 and re.search('switch|button|call|btn',nm) and j not in seen:
                seen.add(j); c=info.cen(L,j); nrm=L.surf[j].n; put((c[0]+nrm[0]*.1,c[1]+nrm[1]*.1,c[2]),f'S{j}({s[:-4]})')
    for c in big:
        q=l==c; p=P[q]; print(name[c],int(sz[c]),'x',p[:,0].min().round(1),p[:,0].max().round(1),'y',p[:,1].min().round(1),p[:,1].max().round(1),'z',p[:,2].min().round(1),p[:,2].max().round(1),'|',' '.join(things.get(c,[]))[:300])
        t=l[b[l[a]==c]]; out={name[x] for x in set(t.tolist()) if x in name and x!=c}
        if out: print('     one way to',' '.join(sorted(out)))
