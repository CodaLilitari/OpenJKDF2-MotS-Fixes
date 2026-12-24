#!/usr/bin/env python3
"""hops.py LOG... : every hop out of water in a --trace 2 log: where it began, how high it got, how it ended"""
import sys,re
for f in sys.argv[1:]:
    rows=[]
    for ln in open(f,errors='replace'):
        m=re.match(r'([\d.]+) ~ (\S+) (\S+) (\S+) v (\S+) (\S+) (\S+) yaw (\S+) (.*?) keys (\S*) path .*?(surface)?$',ln)
        if m: rows.append((float(m[1]),*[float(m[i]) for i in range(2,8)],float(m[8]),m[9],m[10],bool(m[11])))
    i=0
    while i<len(rows):
        r=rows[i]
        if r[8]=='climb out' and r[6]>0.8 and (i==0 or rows[i-1][6]<0.6):
            p=rows[i-1]; top=r[3]; j=i
            while j<len(rows) and rows[j][0]-rows[i][0]<1.5 and (rows[j][8]=='climb out'): top=max(top,rows[j][3]); j+=1
            e=rows[min(j,len(rows)-1)]
            print(f'{f.split("/")[-2]} {r[0]:7.2f} from {p[1]:.3f} {p[2]:.3f} {p[3]:.3f} v {p[4]:.2f} {p[5]:.2f} {p[6]:.2f} -> after {r[4]:.2f} {r[5]:.2f} {r[6]:.2f} top {top:.3f} then {e[8]} at {e[1]:.2f} {e[2]:.2f} {e[3]:.2f}')
            i=j
        i+=1
