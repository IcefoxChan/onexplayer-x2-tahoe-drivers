p='/private/tmp/meow-build-gpurot/src-rot/kexts/NVRM/accel/nvrm-accel.cpp'
s=open(p).read()
def sub(a,b):
    global s; assert s.count(a)==1,(a[:70],s.count(a)); s=s.replace(a,b)
sub(r'''static int gNmxSettleMs = 40;''', r'''static int gNmxSettleMs = 40;
static int gNmxSettleVerify = 0;   // 1: checksum every ordered frame (~1 ms CPU) and re-copy only a surface that changed''')
sub(r'''NVACCEL_CNT(nmxfb_settle_checks,''', r'''SYSCTL_INT(_debug, OID_AUTO, nmxfb_settle_verify, CTLFLAG_RW | CTLFLAG_LOCKED, &gNmxSettleVerify, 0,
           "gfx-trails: 1 = checksum each ordered frame and count/re-copy only surfaces that changed after their copy (diagnostic)");
NVACCEL_CNT(nmxfb_settle_checks,''')
sub(r'''    sysctl_register_oid(&sysctl__debug_nmxfb_settle_copies);''', r'''    sysctl_register_oid(&sysctl__debug_nmxfb_settle_copies); sysctl_register_oid(&sysctl__debug_nmxfb_settle_verify);''')
sub(r'''        OSAddAtomic64(1, &gCntNmxSettleChecks);
        const uint64_t now = nmxSettleSum(s, pipe);
        if (now && now != gNmxSettle.sum) {
            gNmxSettle.sum = now;
            if (gNmxFrontLock) IOLockLock(gNmxFrontLock);
            (void)pipe->iopCopySurface(gNmxSettle.fb, gNmxSettle.head, s);
            if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);''', r'''        OSAddAtomic64(1, &gCntNmxSettleChecks);
        if (gNmxFrontLock) IOLockLock(gNmxFrontLock);
        const uint64_t now = gNmxSettle.sum ? nmxSettleSum(s, pipe) : 0;
        const bool copy = !gNmxSettle.sum || (now && now != gNmxSettle.sum);   // no baseline (verify off): copy once
        if (copy) (void)pipe->iopCopySurface(gNmxSettle.fb, gNmxSettle.head, s);
        if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);
        if (copy && gNmxSettle.sum) {''')
sub(r'''    const uint64_t sum = nmxSettleSum(s, pipe);
    if (!sum) return;
    IOLockLock(gNmxSettle.lk);''', r'''    uint64_t sum = 0;
    if (gNmxSettleVerify == 1) {
        if (gNmxFrontLock) IOLockLock(gNmxFrontLock);
        sum = nmxSettleSum(s, pipe);
        if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);
    }
    IOLockLock(gNmxSettle.lk);''')
open(p,'w').write(s); print('trails v2 patched')
