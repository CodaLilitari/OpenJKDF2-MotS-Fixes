"""along.py LEVEL FROM TO : the chain of rooms between them: r = reached from FROM, g = leads to TO, floor height and box"""
import os, where
import re,subprocess
src=open(where.HERE+'/bridge.py').read().split('for step in range(9):')[0]
exec(src)
mend()
o=subprocess.run([sys.executable,where.HERE+'/chain.py',lv,a if ',' not in a else str(N['sec'][at(a)[0]]),b if ',' not in b else str(N['sec'][at(b)[0]])],capture_output=True,text=True).stdout
for x in re.findall(r'(?:start |-> )(\d+)',o):
    x=int(x); q=np.where((N['sec']==x)&solid)[0]; bx=L.sect[x].box
    print(x,'r' if R[q].any() else '-','g' if G[q].any() else '-',f"{len(q)} places",f"z {P[q][:,2].min():.2f}..{P[q][:,2].max():.2f}" if len(q) else 'no floor',[round(v,1) for v in bx],[f"T{t.id}:{t.tmpl[:12]}" for t in L.things if t.sec==x and t.frames][:3] or '')
