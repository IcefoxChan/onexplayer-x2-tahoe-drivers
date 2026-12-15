
import struct, json, bisect, statistics as st, sys, math
f=sys.argv[1]; raw=open(f,'rb').read()
E=sorted([e for e in (struct.unpack_from('<QIIQIHBB',raw,i) for i in range(0,len(raw),32)) if e[1]],key=lambda e:e[0])
P=8333333
cb=sorted(int(l.split()[0]) for l in open('/tmp/cvdl.txt'))
lo,hi=cb[0],cb[-1]
vb=[e[0] for e in E if e[1]==5 and e[4]==0]
fr=[];cur=None
for e in E:
    t,ty=e[0],e[1]
    if ty==20: cur={'txn':t}; fr.append(cur)
    elif cur is not None and ty==8 and 'aq' not in cur: cur['aq']=t
    elif cur is not None and ty==6 and e[4]==0 and 'aq' in cur and 'flip' not in cur: cur['flip']=t
fl=[x['flip'] for x in fr if 'flip' in x and lo<=x['flip']<=hi]
ph=[]
for t in cb:
    k=bisect.bisect_right(vb,t)-1
    if k>=0 and t-vb[k]<20e6: ph.append(((t-vb[k])%P)/1e6)
print('cb phase after hw vblank med %.2f ms (n %d)'%(st.median(ph),len(ph)))
iv=[round((fl[i]-fl[i-1])/P) for i in range(1,len(fl))]
from collections import Counter
c=Counter(min(x,9) for x in iv); big=[x for x in iv if x>=3]
print('flips',len(fl),'intervals',sorted(c.items()))
print('of >=3: n %d  3: %d  4-5: %d  6+: %d (%.1f%%)'%(len(big),sum(1 for x in big if x==3),sum(1 for x in big if x in(4,5)),sum(1 for x in big if x>=6),100*sum(1 for x in big if x>=6)/max(1,len(big))))
# 4/5 pattern purity: video frames assumed = flips with interval>=3; sum of consecutive pairs ==9 or 10 fine

