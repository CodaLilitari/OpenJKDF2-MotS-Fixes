"""info.py LEVEL [all]: scripted objects of a level with positions and reachability from the start."""
import signal; signal.signal(signal.SIGPIPE, signal.SIG_DFL)
import sys,re,jkl,nav,numpy as np
from collections import defaultdict
def symbols(src):
    m=re.search(r'(?ims)^\s*symbols\b(.*?)^\s*end\b',src); out=[]
    if not m: return out
    for l in m[1].split('\n'):
        l=l.split('#')[0].strip()
        if not l: continue
        p=re.split(r'\s+',l,maxsplit=2); ty=p[0].lower()
        if ty=='message' or len(p)<2: continue
        nm=p[1].split('=')[0].lower(); rest=l[len(p[0]):]
        dv=re.search(r'=\s*([^\s]+)',rest)
        out.append((ty,nm,'local' in rest.lower().split('=')[-1].replace(',',' ').split() or re.search(r'\blocal\b',rest.lower()) is not None,dv[1] if dv else None))
    return out
def cen(L,s):
    v=[L.verts[i] for i in L.surf[s].v]; return tuple(round(sum(a)/len(v),2) for a in zip(*v))
def reach(n,start,movers=None):
    """nodes reachable from start on static links (and platform nodes at the frames in movers)"""
    N=n.N; seen=np.zeros(len(N),bool); st=list(start) if hasattr(start,'__len__') else [start]; seen[st]=True; rode=set()
    order=np.searchsorted(n.L['a'],np.arange(len(N)+1)); nb=N['nbr']; mv=N['mover']; fr=N['frame']; b=n.L['b']
    while st:
        i=st.pop()
        if mv[i]>=0 and movers and mv[i] not in rode:
            rode.add(mv[i])
            for j in np.where((mv==mv[i])&np.isin(fr,list(movers.get(int(mv[i]),()))))[0]:
                if not seen[j]: seen[j]=True; st.append(j)
        for j in list(nb[i])+list(b[order[i]:order[i+1]]):
            if j>=0 and not seen[j]:
                if mv[j]>=0 and (movers is None or fr[j] not in movers.get(mv[j],())): continue
                seen[j]=True; st.append(j)
    return seen
def few(n,i,lim=14):
    if not hasattr(n,'order'): n.order=np.searchsorted(n.L['a'],np.arange(len(n.N)+1))
    seen=[i]; h=0
    while h<len(seen) and len(seen)<lim:
        a=seen[h]; h+=1
        for j in list(n.N['nbr'][a])+list(n.L['b'][n.order[a]:n.order[a+1]]):
            if j>=0 and j not in seen: seen.append(int(j))
    return len(seen)<lim
def near(n,p,r=0.35):
    d=n.N['p']-np.array(p,dtype='f4'); q=np.hypot(d[:,0],d[:,1])+np.abs(d[:,2])*1.5
    q[n.N['mover']>=0]=9
    for i in np.argsort(q)[:60]:
        if q[i]>r+0.4: break
        if not few(n,int(i)): return int(i)
    return -1
if __name__=='__main__':
    lv=sys.argv[1]; L=jkl.load(lv); n=nav.load(lv); full='all' in sys.argv
    st=[t for t in L.things if L.tp(t,'type')=='player' or t.tmpl.startswith('walkplayer')]
    s0=near(n,st[0].pos); seen=reach(n,s0); print('start',st[0].tmpl,st[0].pos,'sec',st[0].sec,'reach',seen.sum(),'/',len(n.N))
    secs=set(n.N['sec'][seen].tolist())
    def R(p): 
        d=n.N['p'][seen]-np.array(p,dtype='f4'); q=np.hypot(d[:,0],d[:,1])+np.abs(d[:,2]); return '*' if len(q) and q.min()<0.45 else ''
    SKIP={'00_sectorthrust.cog','00_conveyor.cog','00_surfanim.cog','00_playambient.cog','00_soundtrack.cog','00_secretareas.cog','00_deathfloor.cog','00_matanim.cog','00_randomambient.cog','00_lightanim.cog','00_sectorliteanim.cog','00_thinglight.cog','10_thinglight.cog','00_breakinglamp.cog','00_breakinglamps.cog','00_playdialog.cog','00_aiframepatrol.cog','00_aiframemove.cog','00_replaceenemy.cog'}
    for i,s,a in L.cogs:
        if s in SKIP and not full: continue
        src=jkl.cog(s); 
        if not src: print(i,s,'?'); continue
        sy=[x for x in symbols(src) if not x[2]]; o=[]
        for (ty,nm,_,_),v in zip(sy,a):
            try: k=int(float(v))
            except: k=None
            if ty=='surface' and k is not None and k>=0: c=cen(L,k); o.append(f'{nm}=S{k}@{c}s{L.surf[k].sec}{R(c)}')
            elif ty=='thing' and k is not None and k>=0 and k<len(L.things): t=L.things[k]; o.append(f'{nm}=T{k}:{t.tmpl}@{tuple(round(x,2) for x in t.pos)}s{t.sec}{R(t.pos)}'+(f'f{len(t.frames)}' if t.frames else ''))
            elif ty=='sector' and k is not None and k>=0: o.append(f'{nm}=X{k}{"*" if k in secs else ""}')
            elif ty in('sound','template','material','model','ai','keyframe','message') : continue
            elif v not in('-1',): o.append(f'{nm}={v}')
        print(i,s,' '.join(o))
    print('KEYS/ITEMS',' '.join(f'T{t.id}:{t.tmpl}@{tuple(round(x,2) for x in t.pos)}s{t.sec}{R(t.pos)}' for t in L.things if L.tp(t,'type')=='item' and re.search('key|wrench|disk|goggle|datad|map|wrch',t.tmpl)))
