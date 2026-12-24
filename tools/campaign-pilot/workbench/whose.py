"""whose.py DIR : level scripts that keep the local player in a variable and do something to him when somebody crosses, enters, touches or uses something"""
import re,sys,glob,os
for f in sorted(glob.glob(sys.argv[1]+'/*.cog')):
    s=open(f,encoding='latin1').read().replace('\r','\n').lower()
    s=re.sub(r'(//|#)[^\n]*','',s)
    if re.search(r'flags\s*=\s*0x[0-9a-f]*[2367abef][0-9a-f]\b',s[:400]) : pass
    i=s.find('\ncode'); 
    if i<0: continue
    code=s[i:]
    var=set(re.findall(r'(\w+)\s*=\s*(?:jk)?getlocalplayer(?:thing)?\s*\(',code))
    if not var: continue
    parts=re.split(r'\n\s*(\w+)\s*:',code); out=[]
    for name,body in zip(parts[1::2],parts[2::2]):
        if name not in ('crossed','entered','exited','touched','activated','activate','pulse','timer','damaged'): continue
        if re.search(r'getsourceref',body): src=1
        else: src=0
        for v in var:
            for m in re.finditer(r'(\w+)\s*\(\s*'+v+r'\s*[,)]',body):
                fn=m.group(1)
                if fn in ('setphysicsflags','clearphysicsflags','damagething','teleportthing','setthingpos','setinv','changeinv','healthing','applyforce','setthingvel','addthingvel','attachthingtothing','stopthing','setthinghealth','setthingflags','clearthingflags','setmaxthrust','capturething','setactorextraspeed','setthingthrust','setcurinvweapon'): out.append(f'{name}:{fn}'+('' if not src else '(src)'))
    if out: print(os.path.basename(f),' '.join(sorted(set(out)))[:170])
