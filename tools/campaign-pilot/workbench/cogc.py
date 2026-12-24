"""cogc.py LEVEL NAME... : each placed script of that name with its values by symbol, then its code without comments"""
import sys,re,os
import jkl
lv=sys.argv[1]; L=jkl.load(lv); X=jkl.X
def symbols(src):
    m=re.search(r'(?ims)^\s*symbols\b(.*?)^\s*end\b',src); out=[]
    for l in (m[1] if m else '').split('\n'):
        l=re.split(r'#|//',l)[0].split()
        if len(l)<2: continue
        t=l[0].lower(); n=re.split('=',l[1])[0]; loc=any(a.lower()=='local' for a in l[2:])
        out.append((t,n,loc,l[1].split('=',1)[1] if '=' in l[1] else None))
    return out
for want in sys.argv[2:]:
    code=False
    for c in L.cogs:
        n=c[1].lower()
        if n[:-4]!=want.lower(): continue
        src=open(X+'cog/'+n,encoding='latin1').read().replace('\r','')
        syms=[s for s in symbols(src) if s[0] not in('message',) and not s[2]]
        vals=dict(zip([s[1] for s in syms],c[2]))
        print(f'== {c[0]} {n}',' '.join(f'{s[1]}={vals.get(s[1],s[3])}' for s in syms if s[0] in('surface','thing','sector','int','float','flex','vector','cog') and vals.get(s[1],s[3])not in('-1',None))[:900])
        if not code:
            code=True; m=re.search(r'(?ims)^\s*code\b(.*)',src); out=[]
            for l in m[1].split('\n'):
                l=re.split(r'#|//',l)[0].rstrip()
                if l.strip() and not re.search(r'(?i)playsound|print\(|loadsound|^\s*sound',l): out.append(re.sub(r'\s+',' ',l.strip()))
            print('   '+' '.join(out)[:int(os.environ.get('N','1500'))])
