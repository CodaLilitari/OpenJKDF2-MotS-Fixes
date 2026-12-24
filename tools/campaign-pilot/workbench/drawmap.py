"""LV=LEVEL [SW=surface,surface] drawmap.py Z0 Z1 X0 X1 Y0 Y1 OUT.png : one floor with its walls, places in the colour of their height, doors and lifts, and these switches"""
import sys,os
LV=os.environ['LV']
import jkl,nav,numpy as np
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
from matplotlib.patches import Polygon
L=jkl.load(LV); n=nav.load(LV); N=n.N; P=N['p']
SW=[int(x) for x in os.environ.get('SW','').split(',') if x]
def draw(ax,z0,z1,x0,x1,y0,y1,label=1):
    k=(P[:,2]>z0)&(P[:,2]<z1)&(P[:,0]>x0)&(P[:,0]<x1)&(P[:,1]>y0)&(P[:,1]<y1)&(N['mover']<0)
    c=ax.scatter(P[k,0],P[k,1],c=P[k,2],s=2,cmap='viridis',vmin=z0,vmax=z1)
    for s in L.surf:
        if s.adj<0 and abs(s.n[2])<0.3:
            v=[L.verts[i] for i in s.v]; zz=[p[2] for p in v]
            if max(zz)>z0+0.02 and min(zz)<z1 and min(p[0] for p in v)<x1 and max(p[0] for p in v)>x0 and min(p[1] for p in v)<y1 and max(p[1] for p in v)>y0:
                q=sorted(v,key=lambda p:(p[0],p[1])); ax.plot([q[0][0],q[-1][0]],[q[0][1],q[-1][1]],'k-',lw=0.5)
    if label:
        for i,t in enumerate(L.things):
            if z0-0.3<t.pos[2]<z1+0.5 and x0<t.pos[0]<x1 and y0<t.pos[1]<y1 and ('door' in t.tmpl or 'elev' in t.tmpl or 'statue' in t.tmpl or 'vornskr' in t.tmpl or 'disc' in t.tmpl or 'catwalk' in t.tmpl or 'dianoga' in t.tmpl or 'manaboost' in t.tmpl or 'bacta' in t.tmpl):
                ax.text(t.pos[0],t.pos[1],'%d %s'%(i,t.tmpl[:9]),fontsize=5,color='r')
        for s in SW:
            v=[L.verts[i] for i in L.surf[s].v]; c=[sum(p[i] for p in v)/len(v) for i in range(3)]
            if z0-0.2<c[2]<z1+0.3 and x0<c[0]<x1 and y0<c[1]<y1: ax.text(c[0],c[1],'S%d'%s,fontsize=6,color='b')
    ax.set_aspect('equal'); ax.set_xlim(x0,x1); ax.set_ylim(y0,y1); ax.grid(lw=0.2)
z0,z1,x0,x1,y0,y1=map(float,sys.argv[1:7]); f,ax=plt.subplots(figsize=(13,13*(y1-y0)/(x1-x0)+0.6)); draw(ax,z0,z1,x0,x1,y0,y1); plt.tight_layout(); plt.savefig(sys.argv[7],dpi=105)
