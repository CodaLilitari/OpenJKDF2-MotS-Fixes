"""sec.py LEVEL sector... : box, floors, portals (with size) and neighbours"""
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys,jkl,nav
L=jkl.load(sys.argv[1]); n=nav.load(sys.argv[1])
mir={S.adj:S.sec for S in L.surf if S.adj>=0}
for q in map(int,sys.argv[2:]):
    s=L.sect[q]; print(q,'box',[round(x,2) for x in s.box],'flags',hex(s.flags),'thrust',s.thrust,'nodes',int((n.N['sec']==q).sum()))
    for i in s.surf:
        S=L.surf[i]; v=[L.verts[j] for j in S.v]; r=[f'{min(a[k] for a in v):.2f}..{max(a[k] for a in v):.2f}' for k in range(3)]
        if S.adj>=0: print('   portal',i,'->',mir.get(L.adj[S.adj][1]),hex(L.adj[S.adj][0]),'x',r[0],'y',r[1],'z',r[2],'surf',hex(S.flags))
        elif S.n[2]>0.3: print('   floor',i,'n',tuple(round(x,2) for x in S.n),'x',r[0],'y',r[1],'z',r[2],'surf',hex(S.flags))
