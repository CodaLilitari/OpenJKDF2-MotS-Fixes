"""brief.py LEVEL [words] : what a level's scripts tie together, without scenery; short"""
import os, where
import subprocess,sys,re
SKIP='stormgen|soundtrack|ambient|secretareas|slidehorizon|slideceiling|aiframe|patrol|troopship|tiefighter|tiebomber|debris|desaster|surfanim|lightanim|sparks|_message|annoy|knock|static|securitycam|cameragen|singlecam|camera|neonsign|tusken_sound|pedtorment|randomamb|marasaber|playamb|doorsound|spooky|amazing|particle|lightning|voice|fly\\b|shipsfly|damsurf'
o=subprocess.run([sys.executable,where.HERE+'/info.py',sys.argv[1]],capture_output=True,text=True).stdout.split('\n')
pick=sys.argv[2] if len(sys.argv)>2 else None
for l in o:
    if l.startswith('start'): print(l[:90]); continue
    if re.search(SKIP,l.split(' ')[1] if ' ' in l else l) and not (pick and re.search(pick,l)): continue
    if pick and not re.search(pick,l): continue
    l=re.sub(r'(?:sleeptime|lightvalue|movespeed|speed|start_wait|speedeasy|speedmed|speedhard)=\S+ ?','',l)
    l=re.sub(r'(\w+)=([TSX]\d+)',r'\1=\2',l); l=re.sub(r'\((-?[\d.]+), (-?[\d.]+), (-?[\d.]+)\)',lambda m:'(%.1f %.1f %.1f)'%tuple(float(x) for x in m.groups()),l)
    print(l[:260])
