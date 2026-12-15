
import struct, json, statistics as st, sys, math
f=sys.argv[1]; raw=open(f,'rb').read()
E=sorted([e for e in (struct.unpack_from('<QIIQIHBB',raw,i) for i in range(0,len(raw),32)) if e[1]],key=lambda e:e[0])
P=8333333
fr=[];cur=None
for e in E:
    t,ty=e[0],e[1]
    if ty==20: cur={'txn':t}; fr.append(cur)
    elif cur is not None and ty==8 and 'aq' not in cur: cur['aq']=t
    elif cur is not None and ty==6 and e[4]==0 and 'aq' in cur and 'flip' not in cur: cur['flip']=t
fl=[x['flip'] for x in fr if 'flip' in x]
tx=[x['txn'] for x in fr]
def fit(ts):
    best=None
    for per in [39.80e6+i*0.01e6 for i in range(41)]:
        # circular mean of phase
        sx=sum(math.cos(2*math.pi*(t%per)/per) for t in ts); sy=sum(math.sin(2*math.pi*(t%per)/per) for t in ts)
        R=math.hypot(sx,sy)
        if best is None or R>best[0]: best=(R,per,math.atan2(sy,sx)/(2*math.pi)*per)
    return best
for name,ts in (('flip',fl),('txn',tx)):
    R,per,ph=fit(ts)
    t0=ts[0]; n=int((ts[-1]-t0)/per)
    # for each slot, earliest event at offset in [-1,+3] vblanks of the 'on time' point; on-time point = grid + mode offset
    base=lambda k: (math.floor((t0-ph)/per)+k)*per+ph
    offs=[]
    import bisect
    for k in range(1,n):
        g=base(k); i=bisect.bisect_left(ts,g-per/2); j=bisect.bisect_left(ts,g+per/2)
        offs.append([ (t-g)/1e6 for t in ts[i:j]])
    # lateness relative to grid in vblanks (pick event closest after min)
    allo=[o for s in offs for o in s]
    o={}
    for x in allo: b=int(math.floor(x/P*1e6+0.5)); o[b]=o.get(b,0)+1
    print(name,'events',len(ts),'fit period %.3f ms R/n %.2f'%(per/1e6,R/len(ts)),'slots',len(offs),'empty',sum(1 for s in offs if not s))
    print('  offset vs 25fps grid (vblanks, all events):',dict(sorted(o.items())))

