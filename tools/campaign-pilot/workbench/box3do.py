"""box3do.py MODEL.3do ... : the smallest and the largest corner of a model"""
import re,sys,os,jkl
def box(m):
    p=jkl.X+'3do/'+m.lower()
    if not os.path.exists(p): return None
    t=open(p,errors='replace').read(); v=[]
    g=re.search(r'(?is)GEOSET\s+0(.*?)(?:GEOSET\s+1|HIERARCHY|$)',t); 
    for mm in re.finditer(r'(?is)\bVERTICES\s+(\d+)\s+(.*?)(?=\n\s*TEXTURE)',g[1]):
        for l in mm[2].split('\n'):
            q=re.match(r'\s*\d+:\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(-?[\d.]+)',l)
            if q: v.append(tuple(map(float,q.groups())))
    return [round(min(a),3) for a in zip(*v)],[round(max(a),3) for a in zip(*v)]
if __name__=='__main__':
    for m in sys.argv[1:]: print(m,box(m))
