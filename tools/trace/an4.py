
import struct, json, bisect, statistics as st, sys
f=sys.argv[1]; raw=open(f,'rb').read(); meta=json.load(open(f+'.json')); names={int(k):v for k,v in meta['names'].items()}
E=sorted([e for e in (struct.unpack_from('<QIIQIHBB',raw,i) for i in range(0,len(raw),32)) if e[1]],key=lambda e:e[0])
nm=lambda p:names.get(p,str(p)); P=8333333
fr=[];cur=None
for e in E:
    t,ty=e[0],e[1]
    if ty==20: cur={'txn':t}; fr.append(cur)
    elif cur is not None and ty==21 and 'rdy' not in cur: cur['rdy']=t
    elif cur is not None and ty==23 and 'rot' not in cur: cur['rot']=t
    elif cur is not None and ty==8 and 'aq' not in cur: cur['aq']=t
    elif cur is not None and ty==6 and e[4]==0 and 'aq' in cur and 'flip' not in cur: cur['flip']=t
tk=[e[0] for e in E if e[1]==13]
def H(v,w=1):
    o={}
    for x in v: k=int(x//w)*w; k=min(k,40); o[k]=o.get(k,0)+1
    return dict(sorted(o.items()))
a=[];b=[];c=[]
for i in range(1,len(fr)):
    F,Pv=fr[i],fr[i-1]
    if 'flip' in Pv: a.append((F['txn']-Pv['flip'])/1e6)
    if 'aq' in Pv: c.append((F['txn']-Pv['aq'])/1e6)
    k=bisect.bisect_right(tk,F['txn'])-1
    if k>=0: b.append((F['txn']-tk[k])/1e6)
print('txn - prev frame flip ms', H(a,2))
print('txn - prev frame aflip-queued ms', H(c,2))
print('txn - last VBL tick ms', H(b,1))
seqpid={e[3]:e[2] for e in E if e[1]==1}
cd=sorted(e[0] for e in E if e[1]==2 and nm(seqpid.get(e[3],-1))=='chrome-gpu')
d=[]
tx=[x['txn'] for x in fr]
for t in cd:
    j=bisect.bisect_left(tx,t)
    if j<len(tx): d.append((tx[j]-t)/1e6)
print('chrome gpu done -> next WS txn ms', H(d,2), 'median %.1f'%st.median(d))
# WS txn types: blocked 25 count
print('blocked(25):',sum(1 for e in E if e[1]==25),'skip(24):',sum(1 for e in E if e[1]==24))

