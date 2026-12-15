
import struct, json, sys
f=sys.argv[1]; raw=open(f,'rb').read()
E=sorted([struct.unpack_from('<QIIQIHBB',raw,i) for i in range(0,len(raw),32)],key=lambda e:e[0]); E=[e for e in E if e[1]]
P=8333333
# panel frames: txn -> aflip queued -> flip
fr=[];cur=None
for e in E:
    t,ty=e[0],e[1]
    if ty==20: cur={'txn':t}; fr.append(cur)
    elif cur and ty==21 and 'rdy' not in cur: cur['rdy']=t; cur['gw']=e[3]
    elif cur and ty==8 and 'aq' not in cur: cur['aq']=t
    elif cur and ty==6 and e[4]==0 and 'aq' in cur and 'flip' not in cur: cur['flip']=t
fl=[x for x in fr if 'flip' in x]
def hist(v):
    h={}
    for x in v: k=min(round(x),9); h[k]=h.get(k,0)+1
    return dict(sorted(h.items()))
ti=[(fr[i]['txn']-fr[i-1]['txn'])/P for i in range(1,len(fr))]
fi=[(fl[i]['flip']-fl[i-1]['flip'])/P for i in range(1,len(fl))]
print('frames',len(fr),'flipped',len(fl),'secs %.1f'%((E[-1][0]-E[0][0])/1e9))
print('txn intervals (vblanks):',hist(ti))
print('flip intervals (vblanks):',hist(fi))
# video-like: only intervals >=3 vblanks (UI frames < 3 excluded)
v=[x for x in fi if x>=2.5]
n6=sum(1 for x in v if x>=5.5); n45=sum(1 for x in v if 3.5<=x<5.5); n3=sum(1 for x in v if x<3.5)
print('flip intervals >=3 vblanks: n %d | 3: %d | 4-5: %d | 6+: %d (%.1f%%)'%(len(v),n3,n45,n6,100*n6/max(1,len(v))))
# for each 6+ flip interval: was the txn late (txn interval 6+) or the flip late (txn->flip > 1 vblank more than usual)?
late_txn=late_flip=0; rows=[]
for i in range(1,len(fl)):
    g=(fl[i]['flip']-fl[i-1]['flip'])/P
    if g<5.5 or g>12: continue
    tg=(fl[i]['txn']-fl[i-1]['txn'])/P
    l0=(fl[i-1]['flip']-fl[i-1]['txn'])/P; l1=(fl[i]['flip']-fl[i]['txn'])/P
    if tg>=5.5: late_txn+=1
    else: late_flip+=1
    rows.append((g,tg,l0,l1,fl[i].get('gw',0)/1e6))
print('6+ flip gaps: WS frame itself late (txn gap 6+): %d | WS frame on time but its flip later than the previous one: %d'%(late_txn,late_flip))
for r in rows[:12]: print('  gap %.2f txn-gap %.2f lat-prev %.2f lat %.2f gpuW %.1f'%r)

