#!/usr/bin/env python3
# nmxanalyze.py FILE [-v N]: drops in a nmxcollect.py capture, per stage, with a cause per drop.
import struct, json, sys, statistics as st
f = sys.argv[1]; V = int(sys.argv[sys.argv.index('-v') + 1]) if '-v' in sys.argv else 0
raw = open(f, 'rb').read(); meta = json.load(open(f + '.json')); names = {int(k): v for k, v in meta['names'].items()}
E = [struct.unpack_from('<QIIQIHBB', raw, i) for i in range(0, len(raw), 32)]
E = [e for e in E if e[1]]
E.sort(key=lambda e: e[0])
nm = lambda p: names.get(p, str(p))
# frames on the panel path: txn(20) -> ready(21)/skip(24) -> aflip queued(8) -> flip (first FLIP pipe 0 after it)
frames = []; cur = None
for e in E:
    t, ty, pid, a, b, mhz, wb, _ = e
    if ty == 20: cur = {'txn': t, 'mhz': mhz, 'wb': wb}; frames.append(cur)
    elif ty == 25 and frames: pass
    elif cur is not None and ty == 21 and 'ready' not in cur: cur['ready'] = t; cur['gpuw'] = a
    elif cur is not None and ty == 24: cur['skip'] = 1
    elif cur is not None and ty == 8 and 'aq' not in cur: cur['aq'] = t; cur['aw'] = a
    elif cur is not None and ty == 6 and b == 0 and 'aq' in cur and 'flip' not in cur: cur['flip'] = t
fl = [x for x in frames if 'flip' in x]
print('capture %.0f s, %d records, %d WS panel frames, %d flipped, %d skipped' % (meta['secs'], len(E), len(frames), len(fl), sum(1 for x in frames if x.get('skip'))))
gaps = [(fl[i]['flip'] - fl[i - 1]['flip']) / 1e6 for i in range(1, len(fl))]
if not gaps: sys.exit()
hist = {}
for g in gaps:
    k = '<12' if g < 12 else '12-20' if g < 20 else '20-29' if g < 29 else '29-38' if g < 38 else '38-46' if g < 46 else '46-60' if g < 60 else '>=60'
    hist[k] = hist.get(k, 0) + 1
print('flip gaps: n %d median %.1f  %s' % (len(gaps), st.median(gaps), {k: hist[k] for k in ['<12','12-20','20-29','29-38','38-46','46-60','>=60'] if k in hist}))
# chrome-gpu / decoder bursts (exec clusters split by > 4 ms) and their GPU completion
def bursts(who):
    ex = [e for e in E if e[1] == 1 and nm(e[2]) == who]
    out = []
    for e in ex:
        if out and e[0] - out[-1][1] < 4e6: out[-1][1] = e[0]; out[-1][2] += 1
        else: out.append([e[0], e[0], 1])
    return out
cb = bursts('chrome-gpu'); db = bursts('vtdecoder'); wsb = bursts('WindowServer')
for who, bb in (('chrome-gpu', cb), ('vtdecoder', db), ('WindowServer', wsb)):
    if len(bb) > 2:
        iv = [(bb[i][0] - bb[i - 1][0]) / 1e6 for i in range(1, len(bb))]
        print('%-12s exec bursts %d  interval median %.1f  p90 %.1f  max %.1f' % (who, len(bb), st.median(iv), sorted(iv)[int(len(iv) * .9)], max(iv)))
import bisect
cbt = [x[0] for x in cb]; dbt = [x[0] for x in db]
wake = [e for e in E if e[1] == 4]
cls = {}; rows = []
for i in range(16, len(fl)):
    g = (fl[i]['flip'] - fl[i - 1]['flip']) / 1e6
    med = st.median(gaps[i - 16:i - 1]) if i >= 17 else 0
    if g <= 40 or not (14 <= med <= 36) or g > 1000: continue
    F, P = fl[i], fl[i - 1]
    prevtx = frames[frames.index(F) - 1]['txn'] if frames.index(F) > 0 else P['txn']
    txn = (F['txn'] - P['flip']) / 1e6; gw = F.get('gpuw', 0) / 1e6; latch = (F['flip'] - F['aq']) / 1e6; aw = F.get('aw', 0) / 1e6
    txgap = (F['txn'] - prevtx) / 1e6
    # chrome: last burst start before this txn and the gap before it
    k = bisect.bisect_left(cbt, F['txn']) - 1
    c_last = (F['txn'] - cbt[k]) / 1e6 if k >= 0 else -1
    c_gap = (cbt[k] - cbt[k - 1]) / 1e6 if k >= 1 else -1
    j = bisect.bisect_left(dbt, F['txn']) - 1
    d_last = (F['txn'] - dbt[j]) / 1e6 if j >= 0 else -1
    d_gap = (dbt[j] - dbt[j - 1]) / 1e6 if j >= 1 else -1
    ww = [e[3] / 1e6 for e in wake if P['flip'] - 20e6 <= e[0] <= F['flip']]
    mw = max(ww) if ww else 0
    clk = [e for e in E if e[1] in (9, 10, 11) and P['flip'] - 20e6 <= e[0] <= F['flip']]
    if F.get('skip'): c = 'skipped (not ready)'
    elif latch > 12.5: c = 'flip latched late'
    elif gw > 10: c = 'WS GPU slow'
    elif c_gap > 40 and 0 <= c_last < 15: c = 'Chrome frame late (gap %.0f)' % c_gap
    elif d_gap > 40 and 0 <= d_last < 15: c = 'decoder late'
    elif c_last > 15: c = 'WS late after Chrome frame'
    elif clk: c = 'clock/AGPM change'
    else: c = 'other'
    key = c.split(' (')[0]; cls[key] = cls.get(key, 0) + 1
    rows.append((g, txn, txgap, gw, latch, aw, c_last, c_gap, d_last, d_gap, mw, F['mhz'], F['wb'], len(clk), c))
print('drops (flip gap > 40 ms in 30/60 fps playback): %d of %d flips' % (len(rows), len(fl)))
for k, v in sorted(cls.items(), key=lambda x: -x[1]): print('  %-28s %d' % (k, v))
print('  gap   txn@  txgap  gpuW latch awPrev | chrome last gap | dec last gap | maxwake  MHz wb clk | cause')
for r in rows[:V]:
    print(' %5.1f %5.1f %6.1f %5.1f %5.1f %5.1f | %6.1f %6.1f | %6.1f %6.1f | %6.2f %5d %d %d | %s' % r)

# 1.0.38 extras: stage latency in vblanks, WS transaction phase vs the hardware vblank, VBL tick phase
vb = [e[0] for e in E if e[1] == 5 and e[4] == 0]
P = 8333333
def prevvb(t):
    k = bisect.bisect_right(vb, t) - 1
    return vb[k] if k >= 0 else None
nv = {}; ph = {}
for x in fl:
    n = int((x['flip'] - x['txn'] + P - 1) // P); nv[n] = nv.get(n, 0) + 1
    v = prevvb(x['txn'])
    if v is not None and x['txn'] - v < 20 * P:
        b = int(((x['txn'] - v) % P) / 1e6); ph[b] = ph.get(b, 0) + 1
print('txn->flip in vblanks:', dict(sorted(nv.items())))
print('WS txn phase after hw vblank (ms bucket):', dict(sorted(ph.items())))
tk = [e for e in E if e[1] == 13]
if tk:
    tp = {}
    for e in tk:
        v = prevvb(e[0])
        if v is not None and e[0] - v < 20 * P:
            b = int(((e[0] - v) % P) / 1e6); tp[b] = tp.get(b, 0) + 1
    print('VBL tick phase after hw vblank (ms bucket):', dict(sorted(tp.items())), ' ticks', len(tk))
print('flip gap stdev %.1f ms' % st.pstdev(gaps))

# video chain: Chrome GPU frame burst -> its GPU done -> next WS transaction -> flip
seqpid = {}
for e in E:
    if e[1] == 1: seqpid[e[3]] = e[2]
cdone = sorted(e[0] for e in E if e[1] == 2 and nm(seqpid.get(e[3], -1)) == 'chrome-gpu')
txt = [x['txn'] for x in fl]
def h(v, edges):
    o = {}
    for x in v:
        k = next((f'<{b}' for b in edges if x < b), f'>={edges[-1]}'); o[k] = o.get(k, 0) + 1
    return o
A = []; Bv = []; C = []; T = []; vf = []
for b0, b1, n in cb:
    if n < 2: continue
    k = bisect.bisect_left(cdone, b1)
    if k >= len(cdone): continue
    d = cdone[k]
    j = bisect.bisect_left(txt, d)
    if j >= len(fl): continue
    F = fl[j]
    A.append((d - b0) / 1e6); Bv.append((F['txn'] - d) / 1e6); C.append((F['flip'] - F['txn']) / 1e6); T.append((F['flip'] - b0) / 1e6); vf.append(F['flip'])
print('video frames (chrome bursts >=2 execs): %d' % len(A))
if A:
    print(' chrome exec->gpu done ms  med %.1f p90 %.1f' % (st.median(A), sorted(A)[int(len(A)*.9)]), h(A, [2,4,8,16,33]))
    print(' chrome done->WS txn ms    med %.1f p90 %.1f' % (st.median(Bv), sorted(Bv)[int(len(Bv)*.9)]), h(Bv, [2,4,8,12,17,25,33]))
    print(' WS txn->flip ms           med %.1f p90 %.1f' % (st.median(C), sorted(C)[int(len(C)*.9)]), h(C, [4,8.4,12.5,16.7,25]))
    print(' chrome start->flip ms     med %.1f p90 %.1f' % (st.median(T), sorted(T)[int(len(T)*.9)]))
    vg = [(vf[i] - vf[i-1]) / 1e6 for i in range(1, len(vf)) if vf[i] != vf[i-1]]
    print(' displayed video cadence: med %.1f stdev %.1f' % (st.median(vg), st.pstdev(vg)), h(vg, [30,38,46,55,70]))
    ci = [(cb[i][0] - cb[i-1][0]) / 1e6 for i in range(1, len(cb)) if cb[i][2] >= 2 and cb[i-1][2] >= 2]
