"""bounce.py LIFT RUN... : how long each trip of a lift took, as the host saw it and as the client did"""
import re,sys
m0=sys.argv[1]
for run in sys.argv[2:]:
    for seat in ('host','client'):
        t=None; out=[]
        for l in open(f'{run}/{seat}.log',errors='replace'):
            m=re.match(r'([\d.]+) lift (\d+) (leaves|stops at) (\d)',l)
            if m and m[2]==m0:
                if m[3]=='leaves': t=(float(m[1]),m[4])
                elif t: out.append('%s>%s %.1f'%(t[1],m[4],float(m[1])-t[0])); t=None
        print(run,seat,' | '.join(out[:14]))
