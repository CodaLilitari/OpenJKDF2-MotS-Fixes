"""th.py LEVEL THING... : where a thing stands, its frames and its room; sN = a surface: middle, normal, room, flags; xN = a room: box and neighbours"""
import sys
import jkl
L=jkl.load(sys.argv[1]); own={}
for i,x in enumerate(L.sect):
    for q in getattr(x,'surfs',getattr(x,'surf',[])): own[q]=i
mir={S.adj:S for S in L.surf if S.adj>=0}
for a in sys.argv[2:]:
    if a[0]=='s':
        k=int(a[1:]); S=L.surf[k]; v=[L.verts[p[0] if isinstance(p,(tuple,list)) else p] for p in S.v]; n=len(v)
        print(a,'mid',tuple(round(sum(c[j] for c in v)/n,2) for j in range(3)),'normal',tuple(round(float(c),2) for c in L.norm[k]) if len(L.norm)>k else '','room',own.get(k),'flags',hex(S.flags),'face',hex(S.face),'adj',S.adj, ('to room',own.get(mir[L.adj[S.adj][1]].id)) if S.adj>=0 and L.adj[S.adj][1] in mir else '')
    elif a[0]=='x':
        k=int(a[1:]); s=L.sect[k]; print(a,'box',[round(x,2) for x in s.box],'flags',hex(s.flags),'things',[(i,t.tmpl) for i,t in enumerate(L.things) if t.sec==k][:8])
    else:
        t=L.things[int(a)]; print(a,t.tmpl,tuple(round(x,2) for x in t.pos[:3]),'pyr',tuple(round(x) for x in t.pyr[:3]),'room',t.sec,'frames',[tuple(round(float(c),2) for c in f[:3])+tuple(round(float(c)) for c in f[3:6]) for f in t.frames][:9])
