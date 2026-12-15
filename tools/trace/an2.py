
import struct, json, bisect, statistics as st, sys
f=sys.argv[1]; raw=open(f,'rb').read(); meta=json.load(open(f+'.json')); names={int(k):v for k,v in meta['names'].items()}
E=sorted([e for e in (struct.unpack_from('<QIIQIHBB',raw,i) for i in range(0,len(raw),32)) if e[1]],key=lambda e:e[0])
nm=lambda p:names.get(p,str(p)); P=8333333
seqpid={e[3]:e[2] for e in E if e[1]==1}
def hv(v):
    o={}
    for x in v: k=int(round(x/P)); k=min(k,9); o[k]=o.get(k,0)+1
    return dict(sorted(o.items()))
for who in ('chrome-gpu','WindowServer'):
    ex=[e for e in E if e[1]==1 and nm(e[2])==who]; b=[]
    for e in ex:
        if b and e[0]-b[-1][1]<3e6: b[-1][1]=e[0]; b[-1][2]+=1
        else: b.append([e[0],e[0],1])
    from collections import Counter
    print(who,'bursts',len(b),'size',sorted(Counter(x[2] for x in b).items())[:8])
    for mn in (1,2,3):
        bb=[x for x in b if x[2]>=mn]; iv=[bb[i][0]-bb[i-1][0] for i in range(1,len(bb))]
        print('  size>=%d n %d interval(vblanks)'%(mn,len(bb)),hv(iv))
# chrome exec engine/queue: field a=seqno? show distinct b values for chrome execs
ex=[e for e in E if e[1]==1 and nm(e[2])=='chrome-gpu']
from collections import Counter
print('chrome exec b field', Counter(e[4] for e in ex).most_common(6), 'wb', Counter(e[6] for e in ex).most_common(4))
cb=[]; 
for l in open('/tmp/cvdl.txt'): cb.append(int(l.split()[0]))
cbs=sorted(cb)
if cbs:
    d=[]
    for e in ex:
        k=bisect.bisect_right(cbs,e[0])-1
        if k>=0 and e[0]-cbs[k]<20e6: d.append((e[0]-cbs[k])/1e6)
    o={}
    for x in d: o[int(x)]=o.get(int(x),0)+1
    print('chrome exec delay after CVDisplayLink cb (ms):',dict(sorted(o.items())))

