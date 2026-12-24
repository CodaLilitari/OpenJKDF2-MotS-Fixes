"""Minimal JKL reader: vertices, adjoins, surfaces, sectors, cogs, templates, things."""
import re,os,where
from collections import namedtuple
X=None # the folder of the game the last level belongs to
class Surf: pass
class Sect: pass
class Thing: pass
class Level: pass
def load(name):
    global X; X=where.files(name)
    if not os.path.exists(name): name=X+'jkl/'+name+('' if name.endswith('.jkl') else '.jkl')
    L=Level(); L.name=os.path.basename(name).lower()
    sec=None; lines=open(name,encoding='latin1').read().replace('\r','').split('\n')
    blocks={}
    for l in lines:
        s=l.split('#',1)[0].strip() if not l.lstrip().startswith('"') else l.strip()
        if not s: continue
        if s.upper().startswith('SECTION:'): sec=s.split(':')[1].strip().upper(); blocks[sec]=[]; continue
        if sec: blocks[sec].append(s)
    L.blocks=blocks
    G=blocks['GEORESOURCE']; i=0
    L.verts=[];L.adj=[];L.surf=[];L.norm=[]
    mode=None
    it=iter(G)
    for s in it:
        u=s.upper()
        if u.startswith('WORLD VERTICES'):
            n=int(s.split()[2]); L.verts=[tuple(map(float,next(it).split(':')[1].split())) for _ in range(n)]
        elif u.startswith('WORLD TEXTURE VERTICES'):
            n=int(s.split()[3]); [next(it) for _ in range(n)]
        elif u.startswith('WORLD ADJOINS'):
            n=int(s.split()[2])
            for _ in range(n):
                p=next(it).split(':',1)[1].split(); L.adj.append((int(p[0],16),int(p[1]),float(p[2]) if len(p)>2 else 0))
        elif u.startswith('WORLD SURFACES'):
            n=int(s.split()[2])
            for k in range(n):
                p=next(it).split(':',1)[1].replace(',',' , ').split()
                q=Surf(); q.id=k; q.mat=int(p[0]); q.flags=int(p[1],16); q.face=int(p[2],16); q.geo=int(p[3]); q.light=int(p[4]); q.tex=int(p[5]); q.adj=int(p[6]); q.ext=float(p[7]); nv=int(p[8])
                r=p[9:]; q.v=[]
                j=0
                while len(q.v)<nv:
                    q.v.append(int(r[j])); j+=3
                L.surf.append(q)
            for k in range(n):
                p=next(it).split(':',1)[1].split(); L.surf[k].n=tuple(map(float,p[:3]))
    S=blocks['SECTORS']; cur=None; L.sect=[]
    it=iter(S)
    for s in it:
        u=s.upper().split()
        if u[0]=='SECTOR': cur=Sect(); cur.id=int(u[1]); cur.flags=0; cur.sound=None; cur.thrust=None; L.sect.append(cur)
        elif cur is None: continue
        elif u[0]=='FLAGS': cur.flags=int(u[1],16)
        elif u[0]=='COLLIDEBOX': cur.cbox=tuple(map(float,s.split()[1:]))
        elif u[0]=='BOUNDBOX': cur.box=tuple(map(float,s.split()[1:]))
        elif u[0]=='CENTER': cur.center=tuple(map(float,s.split()[1:]))
        elif u[0]=='SURFACES': a,b=map(int,s.split()[1:]); cur.surf=list(range(a,a+b))
        elif u[0]=='THRUST': cur.thrust=tuple(map(float,s.split()[1:]))
        elif u[0]=='SOUND': cur.sound=s.split()[1]
        elif u[0]=='VERTICES':
            n=int(u[1]); cur.v=[int(next(it).split(':')[1]) for _ in range(n)]
    for c in L.sect:
        for k in c.surf: L.surf[k].sec=c.id
    L.cogs=[]
    for s in blocks.get('COGS',[]):
        m=re.match(r'(\d+):\s+(\S+)\s*(.*)',s)
        if m: L.cogs.append((int(m[1]),m[2].lower(),m[3].split()))
    L.cogscripts=[re.match(r'(\d+):\s+(\S+)',s)[2].lower() for s in blocks.get('COGSCRIPTS',[]) if re.match(r'(\d+):\s+(\S+)',s)]
    L.tmpl={}
    for s in blocks.get('TEMPLATES',[]):
        p=s.split()
        if len(p)>=2 and '=' in s or len(p)==2:
            nm=p[0].lower(); 
            if nm=='world': continue
            d={}; 
            for t in p[2:]:
                if '=' in t:
                    k,v=t.split('=',1); d.setdefault(k.lower(),v)
            L.tmpl[nm]=(p[1].lower(),d)
    def tm(nm,k,depth=0):
        while nm in L.tmpl and depth<20:
            b,d=L.tmpl[nm]
            if k in d: return d[k]
            nm=b; depth+=1
        return None
    L.tparam=tm
    L.things=[]
    for s in blocks.get('THINGS',[]):
        m=re.match(r'(\d+):\s+(.*)',s)
        if not m: continue
        p=m[2].split(); t=Thing(); t.id=int(m[1]); t.tmpl=p[0].lower(); t.name=p[1]; t.pos=tuple(map(float,p[2:5])); t.pyr=tuple(map(float,p[5:8])); t.sec=int(p[8]); t.p={}; t.frames=[]
        for q in p[9:]:
            pass
        rest=' '.join(p[9:])
        for q in re.finditer(r'(\w+)=(\([^)]*\)|\S+)',rest):
            k,v=q[1].lower(),q[2]
            if k=='frame': t.frames.append(tuple(map(float,re.sub(r'[():]',' ',v.replace('/',' ')).split())))
            else: t.p[k]=v
        L.things.append(t)
    def tp(t,k): return t.p.get(k) if k in t.p else tm(t.tmpl,k)
    L.tp=tp
    return L
def cog(name):
    for d in ('cog/',):
        p=X+d+name.lower()
        if os.path.exists(p): return open(p,encoding='latin1').read().replace('\r','')
    return None
