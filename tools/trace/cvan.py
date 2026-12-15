
import struct, bisect, statistics as st
raw=open('/tmp/cv.bin','rb').read()
E=sorted([struct.unpack_from('<QIIQIHBB',raw,i) for i in range(0,len(raw),32)],key=lambda e:e[0])
vb=[e[0] for e in E if e[1]==5 and e[4]==0]; tk=[e[0] for e in E if e[1]==13]
L=[tuple(map(int,l.split())) for l in open('/tmp/cvdl.txt')]
cb=[a for a,b in L]; ot=[b for a,b in L]
iv=[(cb[i]-cb[i-1])/1e6 for i in range(1,len(cb))]
def h(v,w=1.0):
    o={}
    for x in v: k=round(x/w)*w; o[k]=o.get(k,0)+1
    return dict(sorted(o.items()))
print('CVDisplayLink callbacks', len(cb), 'interval ms med %.2f stdev %.2f max %.2f'%(st.median(iv),st.pstdev(iv),max(iv)), h(iv))
def ph(ts, ref):
    o=[]
    for t in ts:
        k=bisect.bisect_right(ref,t)-1
        if k>=0 and t-ref[k]<20e6: o.append(((t-ref[k])%8333333)/1e6)
    return o
p=ph(cb,vb); print('callback phase after hw vblank (ms): n %d'%len(p), h(p))
p2=ph(cb,tk); print('callback delay after VBL tick (ms): n %d'%len(p2), h(p2,0.5))
d=[(ot[i]-cb[i])/1e6 for i in range(len(cb))]; print('outputTime - now ms: med %.2f'%st.median(d))
ti=[(tk[i]-tk[i-1])/1e6 for i in range(1,len(tk))]; print('VBL tick interval stdev %.2f max %.2f'%(st.pstdev(ti),max(ti)))
print('hw vblank events', len(vb), 'in capture; ticks', len(tk))

