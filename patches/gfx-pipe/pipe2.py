p='/private/tmp/meow-build-gpurot/src-rot/kexts/NVRM/accel/nvrm-accel.cpp'
s=open(p).read()
a='''static int gNmxEarly = 0;
static SInt64 gCntNmxEarlyFrames, gCntNmxEarlyDrops, gCntNmxEarlySkips;
static IOLock *gNmxPQLock;
'''
assert s.count(a)==1; s=s.replace(a,'static IOLock *gNmxPQLock;\n')
b='SYSCTL_INT(_debug, OID_AUTO, nmxfb_early_complete,'
assert s.count(b)==1
s=s.replace(b,'static int gNmxEarly = 0;   // gfx-pipe (see NMXPanelOrdered)\nstatic SInt64 gCntNmxEarlyFrames, gCntNmxEarlyDrops, gCntNmxEarlySkips;\n'+b)
open(p,'w').write(s); print('moved')
