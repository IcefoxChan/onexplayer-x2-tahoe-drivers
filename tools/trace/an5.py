
import struct, bisect, sys
raw=open('/tmp/c26.bin','rb').read()
E=sorted([e for e in (struct.unpack_from('<QIIQIHBB',raw,i) for i in range(0,len(raw),32)) if e[1]],key=lambda e:e[0])
cb=sorted(int(l.split()[0]) for l in open('/tmp/cvdl.txt'))
tx=[e[0] for e in E if e[1]==20 and cb[0]<=e[0]<=cb[-1]]
o={}
for t in tx:
    k=bisect.bisect_right(cb,t)-1; d=(t-cb[k])/1e6; o[int(d*2)/2]=o.get(int(d*2)/2,0)+1
print('WS txn after CVDisplayLink cb (ms, 0.5 bins), n',len(tx)); print(dict(sorted(o.items())))
# txn interval in vblanks for txns in this window
iv=[round((tx[i]-tx[i-1])/8333333) for i in range(1,len(tx))]
from collections import Counter; print('txn interval vblanks', sorted(Counter(min(x,9) for x in iv).items()))

