"""twoway.py NAV... [--write] : what can be walked one way over level ground can be walked back: ties such neighbours both ways"""
import sys
import nav,struct,numpy as np
write='--write' in sys.argv
for f in [a for a in sys.argv[1:] if a[0]!='-']:
    raw=bytearray(open(f,'rb').read()); n=struct.unpack_from('<4sii',raw)[1]
    N=np.frombuffer(raw,nav.ND,n,offset=24)
    N=N.copy(); P=N['p']; added=0
    ok=(N['mover']<0)&((N['flags']&1)==0)
    for d in range(8):
        k=N['nbr'][:,d]; i=np.where((k>=0)&ok)[0]; m=k[i]; b=(d+4)&7
        q=ok[m]&(N['nbr'][m,b]<0)&(np.abs(P[m][:,2]-P[i][:,2])<0.03)&((N['wall'][m]>>b&1)>0)
        i=i[q]; m=m[q]; N['nbr'][m,b]=i; added+=len(np.unique(m))
    print(f.split('/')[-1],n,'nodes',added,'ways back')
    if write:
        raw[24:24+n*nav.ND.itemsize]=N.tobytes(); open(f,'wb').write(raw)
