"""map.py LEVEL [x0 x1 y0 y1 [z0 z1]] [-l lift,lift..] [-o out.png] [-s x,y,z start]: floor map. Bright = reachable, grey = not; colour = height; labels = scripted things."""
import os, where
import sys,argparse,numpy as np,jkl,nav,info
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
a=argparse.ArgumentParser(); a.add_argument('level'); a.add_argument('box',nargs='*',type=float); a.add_argument('-o',default='map.png'); a.add_argument('-s'); a.add_argument('--no-lifts',action='store_true'); a.add_argument('--links',action='store_true'); a.add_argument('-e',action='store_true',help='label enemies')
import re
argv=sys.argv[1:]; o=a.parse_args([x for x in argv]) if not any(re.match(r'^-\d',x) for x in argv) else None
if o is None:
    lv=argv[0]; rest=argv[1:]; opts=[];box=[];i=0
    while i<len(rest):
        x=rest[i]
        if re.match(r'^-?\d',x): box.append(float(x))
        else:
            opts.append(x)
            if x in('-o','-s'): i+=1; opts.append(rest[i]) if x!='-s' else opts.append(rest[i])
        i+=1
    o=argparse.Namespace(level=lv,box=box,o='map.png',s=None,no_lifts='--no-lifts' in opts,links='--links' in opts,e='-e' in opts)
    if '-o' in opts: o.o=opts[opts.index('-o')+1]
    if '-s' in opts: o.s=opts[opts.index('-s')+1]
L=jkl.load(o.level); n=nav.load(o.level); N=n.N
mv={}
if not o.no_lifts:
    for l in open(f'{where.maps()}/{o.level}.lifts'):
        t=l.split(); m=int(t[1]); mv[m]=set(range(len(L.things[m].frames)))
if o.s: st=tuple(map(float,o.s.split(',')))
else: st=[t for t in L.things if L.tp(t,'type')=='player' or t.tmpl.startswith('walkplayer')][0].pos
s=info.near(n,st); R=info.reach(n,s,mv); P=N['p']
b=(o.box+[P[:,0].min(),P[:,0].max(),P[:,1].min(),P[:,1].max(),-1e9,1e9][len(o.box):]) if len(o.box)<6 else o.box
m=(P[:,0]>=b[0])&(P[:,0]<=b[1])&(P[:,1]>=b[2])&(P[:,1]<=b[3])&(P[:,2]>=b[4])&(P[:,2]<=b[5])
w,h=b[1]-b[0],b[3]-b[2]; k=16/max(w,h); fig,ax=plt.subplots(figsize=(max(w*k,5)+1.6,max(h*k,4)+0.6),dpi=80)
z=P[m][:,2]; od=np.argsort(z); sz=max(1.2,(72*k*0.05)**2*0.9)
q=P[m][od]; r=R[m][od]; wt=(N['flags'][m][od]&1)>0; mo=N['mover'][m][od]>=0
ax.scatter(q[~r][:,0],q[~r][:,1],c='0.78',s=sz,marker='s',linewidths=0)
sc=ax.scatter(q[r][:,0],q[r][:,1],c=q[r][:,2],s=sz,marker='s',cmap='turbo',linewidths=0); plt.colorbar(sc,ax=ax,fraction=0.03,pad=0.01)
ax.scatter(q[mo][:,0],q[mo][:,1],c='k',s=sz*0.1,marker='.')
for i,sg,ar in L.cogs:
    src=jkl.cog(sg)
    if not src: continue
    for (ty,nm,_,_),v in zip([x for x in info.symbols(src) if not x[2]],ar):
        try: j=int(float(v))
        except: continue
        if j<0: continue
        if ty=='surface' and ('switch' in nm or 'button' in nm or 'call' in nm or 'btn' in nm): c=info.cen(L,j); t=f'S{j}'
        elif ty=='thing' and j<len(L.things): c=L.things[j].pos; t=f'T{j}'
        else: continue
        if b[0]<=c[0]<=b[1] and b[2]<=c[1]<=b[3] and b[4]-0.4<=c[2]<=b[5]+0.4: ax.plot(c[0],c[1],'r+' if t[0]=='S' else 'bx',ms=7); ax.text(c[0],c[1],f'{t}\n{c[2]:.1f}',fontsize=7,color='r' if t[0]=='S' else 'b')
for t in L.things:
    ty=L.tp(t,'type')
    if ty=='item' and re.search('key|wrench|disk|disc|goggle',t.tmpl) or (o.e and ty=='actor'):
        c=t.pos
        if b[0]<=c[0]<=b[1] and b[2]<=c[1]<=b[3] and b[4]-0.4<=c[2]<=b[5]+0.4: ax.plot(c[0],c[1],'m*',ms=9 if ty=='item' else 4); ax.text(c[0],c[1],f'{t.tmpl}{t.id}',fontsize=6,color='m')
ax.set_aspect('equal'); ax.set_xlim(b[0],b[1]); ax.set_ylim(b[2],b[3]); ax.grid(alpha=.3); ax.set_title(f'{o.level} z {q[:,2].min():.1f}..{q[:,2].max():.1f}  reachable {int(r.sum())}/{len(r)}',fontsize=9); plt.tight_layout(); plt.savefig(o.o); print(o.o)
