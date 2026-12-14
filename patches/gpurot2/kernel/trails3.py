p='/private/tmp/meow-build-gpurot/src-rot/kexts/NVRM/accel/nvrm-accel.cpp'
s=open(p).read()
a=r'''        const bool copy = !gNmxSettle.sum || (now && now != gNmxSettle.sum);   // no baseline (verify off): copy once
        if (copy) (void)pipe->iopCopySurface(gNmxSettle.fb, gNmxSettle.head, s);
        if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);
        if (copy && gNmxSettle.sum) {'''
b=r'''        // a frame whose transaction came in meanwhile is copied under the same lock: never put this older one over it
        const bool copy = gNmxSettle.gen == __atomic_load_n(&gNmxSettleGen, __ATOMIC_ACQUIRE) &&
                          (!gNmxSettle.sum || (now && now != gNmxSettle.sum));   // no baseline (verify off): copy once
        if (copy) (void)pipe->iopCopySurface(gNmxSettle.fb, gNmxSettle.head, s);
        if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);
        if (copy) {'''
assert s.count(a)==1; s=s.replace(a,b)
a2=r'''ALOG("trails: panel surface 0x%x changed after its ordered copy (NMXPublished %llu) -- copied again (#%lld)",
                     s->getSurfaceID(), (unsigned long long)nmxPublished(s), (long long)n + 1);'''
b2=r'''ALOG("trails: panel surface 0x%x %s after its ordered copy (NMXPublished %llu) -- copied again (#%lld)",
                     s->getSurfaceID(), gNmxSettle.sum ? "changed" : "idle", (unsigned long long)nmxPublished(s), (long long)n + 1);'''
assert s.count(a2)==1; s=s.replace(a2,b2)
open(p,'w').write(s); print('ok')
