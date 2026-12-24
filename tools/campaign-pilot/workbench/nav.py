"""The map of a level (LEVEL.nav): N its places, L the moves between them. SHUT="room,room" and BRIDGE="x,y,z>x,y,z;..." change it for a what-if"""
import os, where
import numpy as np, struct, os
ND=np.dtype([('p','<f4',3),('ix','<i4'),('iy','<i4'),('sec','<i4'),('mover','<i4'),('frame','<i4'),('flags','<i4'),('nbr','<i4',8),('ledge','u1'),('wall','u1'),('pad','u1',2)])
LD=np.dtype([('a','<i4'),('b','<i4'),('type','<i4'),('cost','<f4'),('yaw','<f4'),('runway','<f4'),('forward','<f4'),('harm','<f4'),('risk','<f4'),('land','<f4',3),('touch','<f4',3),('way','<f4',(12,3))])
WATER,CROUCH,SURFACE,SHORE,NEARDEATH,PLATFORM=1,2,4,8,16,32
class Nav: pass
LV=[None]
def load(lv):
    LV[0]=lv
    b=open(where.maps()+f'/{lv}.nav','rb').read(); n=Nav(); m,nn,nl,n.h,n.r,n.run=struct.unpack_from('<4siifff',b)
    n.N=np.frombuffer(b,ND,nn,24); n.L=np.frombuffer(b,LD,nl,24+nn*ND.itemsize); return bridges(n)

def bridges(n):
    """BRIDGE="x,y,z>x,y,z;..." : moves the survey does not know (a Force jump, say), as if they were links"""
    e=os.environ.get('SHUT') # rooms nobody gets through (a locked door)
    if e:
        n.N=n.N.copy(); bad=np.isin(n.N['sec'],[int(x) for x in e.split(',')]); nb=n.N['nbr']; nb[bad]=-1; k=nb>=0; nb[k&bad[np.where(k,nb,0)]]=-1; n.N['nbr']=nb
        n.L=n.L[~bad[n.L['a']]&~bad[n.L['b']]]
        import jkl; J=jkl.load(LV[0])
        for x in e.split(','): # nor squeeze through it from one side to the other
            b=J.sect[int(x)].box; w=n.L['way']; q=((w[...,0]>b[0])&(w[...,0]<b[3])&(w[...,1]>b[1])&(w[...,1]<b[4])&(w[...,2]>b[2])&(w[...,2]<b[5])).any(1); n.L=n.L[~q]
    e=os.environ.get('BRIDGE')
    if not e: return n
    rows=[]
    for q in e.split(';'):
        a,b=[np.array([float(x) for x in w.split(',')]) for w in q.split('>')]
        i,j=[int(np.argmin(np.linalg.norm(n.N['p']-w,axis=1)+(n.N['mover']>=0)*9)) for w in (a,b)]
        r=np.zeros(1,LD); r['a']=i; r['b']=j; r['type']=2; r['cost']=2; rows.append(r)
    n.L=np.concatenate([n.L]+rows); n.L=n.L[np.argsort(n.L['a'],kind='stable')]; return n
