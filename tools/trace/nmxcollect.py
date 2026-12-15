#!/usr/bin/env python3
# nmxcollect.py SECONDS OUT: poll debug.nmxtrace_ring every 1 s for SECONDS, keep every record once (by ring index), save
# to OUT (raw 32-byte records + json pid names). Run with sudo (names of other users' processes).
import ctypes, struct, time, sys, json, subprocess
lc = ctypes.CDLL('/usr/lib/libc.dylib')
def ring():
    n = ctypes.c_size_t(0)
    lc.sysctlbyname(b'debug.nmxtrace_ring', None, ctypes.byref(n), None, 0)
    b = ctypes.create_string_buffer(n.value)
    if lc.sysctlbyname(b'debug.nmxtrace_ring', b, ctypes.byref(n), None, 0): raise SystemExit('read failed')
    return b.raw[:n.value]
T = float(sys.argv[1]); out = sys.argv[2]
seen = -1; recs = []; t0 = time.time(); lost = 0
while time.time() - t0 < T:
    raw = ring()
    magic, ver, N, slots, sev, on, idx, drops, now = struct.unpack_from('<6I3Q', raw, 0)
    body = raw[48:]
    lo = max(idx - N + 64, seen + 1) if seen >= 0 else idx - N + 64
    if seen >= 0 and seen + 1 < idx - N + 64: lost += (idx - N + 64) - (seen + 1)
    for k in range(lo, idx):
        recs.append(body[(k % N) * 32:(k % N) * 32 + 32])
    seen = idx - 1
    time.sleep(1.0)
pids = {}
for r in recs:
    pids[struct.unpack_from('<I', r, 12)[0]] = 1
names = {}
for p in pids:
    try:
        a = subprocess.run(['ps', '-o', 'command=', '-p', str(p)], capture_output=True, text=True).stdout.strip()
    except Exception: a = ''
    n = 'kernel' if p == 0 else a.split('/')[-1][:60] if a else '?'
    if 'gpu-process' in a: n = 'chrome-gpu'
    elif 'Google Chrome Helper' in a and 'renderer' in a: n = 'chrome-rend'
    elif 'Google Chrome Helper' in a: n = 'chrome-helper'
    elif 'VTDecoderXPCService' in a: n = 'vtdecoder'
    elif 'WindowServer' in a: n = 'WindowServer'
    names[p] = n
open(out, 'wb').write(b''.join(recs))
json.dump({'names': {str(k): v for k, v in names.items()}, 'lost': lost, 'secs': T}, open(out + '.json', 'w'))
print('records', len(recs), 'lost', lost, 'names', sorted(set(names.values())))
