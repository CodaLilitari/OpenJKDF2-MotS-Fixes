#!/usr/bin/env python3
"""faces.py MODEL.3do ... : the flat floors and ceilings of a model (first geoset)"""
import os, where
import re,sys
def meshes(nm):
    t=open(next(p for p in (where.WORK+d+nm.lower() for d in ('/files/3do/','/files-jkm/3do/')) if os.path.exists(p)),encoding='latin1').read().replace('\r',''); g=re.search(r'(?is)GEOSET\s+0(.*?)(?:GEOSET\s+1|HIERARCHY|$)',t)[1]
    for mesh in re.split(r'(?im)^\s*MESH\s+\d+',g)[1:]:
        def rows(a,b): 
            m=re.search(r'(?is)\b'+a+r'\b[^\n]*\n(.*?)(?=\b'+b+r'\b|$)',mesh); return [l.split('#')[0] for l in m[1].split('\n') if re.match(r'\s*\d+:',l.split('#')[0])] if m else []
        V=[tuple(map(float,l.split(':')[1].split()[:3])) for l in rows(r'VERTICES\s+\d+',r'TEXTURE\s+VERTICES')]
        F=rows(r'FACES\s+\d+',r'FACE\s+NORMALS'); N=[tuple(map(float,l.split(':')[1].split()[:3])) for l in rows(r'FACE\s+NORMALS',r'ZZZ')]
        nm=re.search(r'(?i)NAME\s+(\S+)',mesh); yield nm[1] if nm else '?',V,F,N
if __name__=='__main__':
    for m in sys.argv[1:]:
        print(m)
        for nm,V,F,N in meshes(m):
            print('  mesh',nm,len(V),[round(min(v[i] for v in V),3) for i in range(3)],[round(max(v[i] for v in V),3) for i in range(3)],'faces',len(F))
            for f,n in zip(F,N):
                if abs(n[2])<0.7: continue
                k=[int(x) for x in re.findall(r'(\d+)\s*,\s*-?\d+',f)]; q=[V[i] for i in k if i<len(V)]
                if q: print('     nz %+.1f z %.3f x %.2f..%.2f y %.2f..%.2f'%(n[2],q[0][2],min(v[0] for v in q),max(v[0] for v in q),min(v[1] for v in q),max(v[1] for v in q)))
