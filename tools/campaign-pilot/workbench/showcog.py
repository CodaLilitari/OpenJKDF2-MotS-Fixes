"""showcog.py NAME... : scripts without comments and blank lines"""
import os, where
import re,sys,glob
for f in sys.argv[1:]:
    p=[p for p in (f'{where.WORK}/files-jkm/cog/{f}.cog',f'{where.WORK}/files/cog/{f}.cog') if os.path.exists(p)]
    t=open(p[0],'rb').read().decode('latin1').replace('\r\n','\n').replace('\r','\n')
    t=re.sub(r'(?m)^\s*#.*$','',t); t=re.sub(r'//.*','',t); t=re.sub(r'#.*','',t); print('=====',f); print('\n'.join(l.rstrip()[:130] for l in t.split('\n') if l.strip()))
