#!/usr/bin/env python3
"""zones.py : the last MotS level: which side leads where; SHUT=rooms of doors that stay shut"""
import sys,os
import nav,info,numpy as np
n=nav.load('s5l4_lowersith'); N=n.N; P=N['p']; bad=np.isin(N['sec'],[int(x) for x in os.environ.get('SHUT','').split(',') if x])
mv={44:{0,1},9:{0,1},11:{0,1},41:{0,1},25:{0,1},23:{0,1},24:{0,1}}
Q={'start':(-0.03,-5.06,0.9),'southh':(0,6.0,-1.28),'ringS':(0,7.2,-1.28),'ringN':(0.1,14.0,-1.28),'S850':(-4.1,10.25,-1.28),'S831':(-4.1,10.85,-1.28),'S964':(4.2,10.08,-1.28),'S980':(4.2,10.84,-1.28),'S2650':(-1.41,15.05,-1.28),'S2632':(1.5,15.05,-1.28),'SEvall':(1.5,6.6,-1.8),'D':(4,8,-5.1),'arena':(9.5,10.0,-4.2),'kyleli':(8.2,9.5,-4.2),'dart':(9.5,14.2,-2.1),'coffin':(-6.5,9.5,-1.28),'guard':(-14.8,10.5,-3.3),'undead':(-8,15,-2.8),'dianog':(-4.6,12.9,-2.4),'throne':(0.1,15.6,-1.28)}
at={}
for k,q in Q.items():
    d=np.linalg.norm(P-np.array(q),axis=1); d[bad]=99
    for i in np.argsort(d)[:200]:
        if not info.few(n,int(i)): at[k]=(int(i),float(d[i])); break
print('%-7s %5s'%('from','near'),' '.join('%-6s'%k for k in Q))
for k in Q:
    r=info.reach(n,at[k][0],mv)
    print('%-7s %5.2f'%(k,at[k][1]),' '.join('%-6s'%('yes' if r[at[j][0]] else '.') for j in Q),r.sum())
