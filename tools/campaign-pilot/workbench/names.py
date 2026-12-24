"""names.py BINARY-WITH-SYMBOLS crash.log : the functions of a crash report"""
import bisect,re,subprocess,sys
S=[]
for l in subprocess.run(['nm','-n',sys.argv[1]],capture_output=True,text=True).stdout.split('\n'):
    p=l.split()
    if len(p)>2 and p[1] in 'tTwW': S.append((int(p[0],16),p[2]))
A=[s[0] for s in S]
for l in open(sys.argv[2]):
    m=re.search(r'openjkdf2\S*\(\+0x([0-9a-f]+)\)',l)
    if m: a=int(m[1],16); i=bisect.bisect_right(A,a)-1; print(hex(a),S[i][1][:70],'+',hex(a-S[i][0]))
