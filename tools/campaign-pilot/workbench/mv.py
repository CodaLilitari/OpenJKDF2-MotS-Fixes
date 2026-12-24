"""mv.py LEVEL MOVER ... : a lift at each of its stops: how much of its deck the map has, and what leads off it and onto it"""
import sys,jkl,nav,numpy as np
lv=sys.argv[1]; L=jkl.load(lv); n=nav.load(lv); N=n.N
for m in map(int,sys.argv[2:]):
    t=L.things[m]; print('T',m,t.tmpl,t.pos,'sec',t.sec,'frames',[tuple(round(x,3) for x in f) for f in t.frames],'flags',L.tp(t,'thingflags'),'move',L.tp(t,'move'),'collide',L.tp(t,'collide'),'model',L.tp(t,'model3d'))
    for f in range(len(t.frames)):
        k=np.where((N['mover']==m)&(N['frame']==f))[0]
        if not len(k): print('  frame',f,'no deck nodes'); continue
        p=N['p'][k]; ks=set(k.tolist())
        out=[l for l in n.L if l['a'] in ks and l['b'] not in ks]; inn=[l for l in n.L if l['b'] in ks and l['a'] not in ks]
        def sm(ls,e):
            d={}
            for l in ls: d.setdefault((int(l['type']),int(N['sec'][l[e]])),[]).append(l)
            return ' '.join(f'{["","drop","jump","climb","dock","enterw","exitw"][a]}:{b}x{len(v)}@{tuple(np.round(N["p"][v[0][e]],2).tolist())}' for (a,b),v in d.items())
        print('  frame',f,len(k),'nodes x',p[:,0].min().round(2),p[:,0].max().round(2),'y',p[:,1].min().round(2),p[:,1].max().round(2),'z',p[:,2].min().round(3),p[:,2].max().round(3)); print('    out',sm(out,'b')); print('    in ',sm(inn,'a'))
