# p137.py: MeowXE3 1.0.37 = 1.0.36 + drop tracer (always-on event ring + drop snapshots, read through NMXAccel 1.0.26
# sysctls debug.nmxtrace_ring / debug.nmxtrace_drops; off: sysctl debug.nmxtrace=0).
import os, shutil
G = '/private/tmp/meow-build-gpurot'
K = G + '/kw/build/gpu-src'
X = K + '/xkpi'
D = K + '/kpi/drm-kmod/drivers'
B = G + '/bak137'
os.makedirs(B, exist_ok=True)
def load(p):
    o = B + '/' + os.path.basename(p) + '.1036'
    if not os.path.exists(o): shutil.copy2(p, o)
    return open(o).read()
def rep(s, a, b):
    assert s.count(a) == 1, ('anchor', a[:80], s.count(a))
    return s.replace(a, b)
EXT = 'extern void nmx_tr(unsigned int, unsigned long long, unsigned int);   /* MeowXE3 1.0.37 drop tracer (xnu/nmx_kext.cpp) */\n'

# --- core: xnu/nmx_kext.cpp
p = X + '/xnu/nmx_kext.cpp'; s = load(p)
CORE = r'''/*
 * MeowXE3 1.0.37 drop tracer: every stage of a frame writes a 32-byte record (mach time = ns, type, pid, a, b, the GT
 * clock of the last 10 ms sample, waitboost state) into a 16384-entry ring, lock-free. When a panel (pipe 0) flip
 * completes more than 40 ms after the previous one while the last 16 flip gaps had a median of 14-36 ms (30/60 fps
 * content), the 1024 records before it are copied into one of 16 drop slots. Read through NMXAccel 1.0.26
 * (debug.nmxtrace_ring / debug.nmxtrace_drops, platform function nmxTraceRead); off: debug.nmxtrace=0.
 * Types: 1 exec (sched job pushed: a = fence ctx<<32|seqno), 2 job fence signalled (a = ctx<<32|seqno), 3 syncobj wait
 * begins on an unsignalled fence (a = ctx<<32|seqno, b = count), 4 wait ends (a = ns from the fence callback to the
 * waiter running, b = wait us), 5 vblank (b = pipe), 6 flip done (b = pipe), 7/8 async flip start / queued (a = ns
 * waited for the previous flip, b = submit us, bit 31 error), 9 GuC min/max set (a = min, b = max), 10 boost (a = min,
 * b = on), 11 AGPM setAttribute (a = attr, b = value), 12 drop (a = gap ns, b = slot), 20-29 NMXAccel, 30-39 marks.
 */
struct NmxTrEv { uint64_t t; uint32_t type, pid; uint64_t a; uint32_t b; uint16_t mhz; uint8_t wb, rsv; };
#define NMX_TR_N 16384u
#define NMX_TR_SLOTS 16u
#define NMX_TR_SEV 1024u
struct NmxTrSlot { uint64_t t, gap, idx; uint32_t n, seq; NmxTrEv ev[NMX_TR_SEV]; };
struct NmxTrHdr { uint32_t magic, version, n, slots, sev, on; uint64_t idx, drops, now; };
static NmxTrEv gNmxTr[NMX_TR_N];
static NmxTrSlot gNmxTrSlot[NMX_TR_SLOTS];
static volatile uint64_t gNmxTrIdx, gNmxTrDrops;
extern "C" { volatile int nmx_tr_on = 1; volatile uint32_t nmx_tr_mhz = 0, nmx_tr_wb = 0; }
extern "C" unsigned long long nmx_tr_now(void) { return mach_absolute_time(); }
extern "C" void nmx_tr(unsigned int type, unsigned long long a, unsigned int b)
{
    if (!nmx_tr_on) return;
    const uint64_t i = __atomic_fetch_add(&gNmxTrIdx, 1, __ATOMIC_RELAXED);
    NmxTrEv *e = &gNmxTr[i & (NMX_TR_N - 1)];
    __atomic_store_n(&e->type, 0u, __ATOMIC_RELAXED);
    e->t = mach_absolute_time(); e->pid = (uint32_t)proc_selfpid(); e->a = a; e->b = b;
    e->mhz = (uint16_t)nmx_tr_mhz; e->wb = (uint8_t)nmx_tr_wb; e->rsv = 0;
    __atomic_store_n(&e->type, type, __ATOMIC_RELEASE);
}
extern "C" void nmx_tr_flip(unsigned int pipe)   /* drm_vblank.c send_vblank_event, under dev->event_lock */
{
    nmx_tr(6, 0, pipe);
    if (pipe != 0 || !nmx_tr_on) return;
    static uint64_t last; static uint32_t gaps[16]; static unsigned gi;
    const uint64_t now = mach_absolute_time(), g = last ? now - last : 0;
    last = now;
    if (!g) return;
    const uint32_t gus = g > 4000000000000ull ? 0xffffffffu : (uint32_t)(g / 1000);
    if (gus > 40000 && gus < 1000000 && gi >= 16) {
        uint32_t s[16];
        for (unsigned k = 0; k < 16; k++) s[k] = gaps[k];
        for (unsigned k = 1; k < 16; k++) { const uint32_t x = s[k]; unsigned j = k; while (j > 0 && s[j - 1] > x) { s[j] = s[j - 1]; j--; } s[j] = x; }
        const uint32_t med = (s[7] + s[8]) / 2;
        if (med >= 14000 && med <= 36000) {
            const uint64_t d = gNmxTrDrops;
            NmxTrSlot *sl = &gNmxTrSlot[d % NMX_TR_SLOTS];
            const uint64_t end = gNmxTrIdx, n = end < NMX_TR_SEV ? end : NMX_TR_SEV;
            sl->seq = 0;
            for (uint64_t k = 0; k < n; k++) sl->ev[k] = gNmxTr[(end - n + k) & (NMX_TR_N - 1)];
            sl->t = now; sl->gap = g; sl->idx = end; sl->n = (uint32_t)n; sl->seq = (uint32_t)(d + 1);
            gNmxTrDrops = d + 1;
            nmx_tr(12, g, (uint32_t)(d % NMX_TR_SLOTS));
        }
    }
    gaps[gi % 16] = gus; gi++;
}
/* which 0: header + ring, 1: header + drop slots, 2: on, 3: off. *len in: buffer size; out: bytes (or needed) */
extern "C" int nmx_tr_read(int which, void *buf, uint64_t *len)
{
    if (which == 2 || which == 3) { nmx_tr_on = which == 2; return kIOReturnSuccess; }
    if (len == nullptr || (which != 0 && which != 1)) return kIOReturnBadArgument;
    NmxTrHdr h;
    h.magic = 0x544d584eu; h.version = 1; h.n = NMX_TR_N; h.slots = NMX_TR_SLOTS; h.sev = NMX_TR_SEV; h.on = (uint32_t)nmx_tr_on;
    h.idx = gNmxTrIdx; h.drops = gNmxTrDrops; h.now = mach_absolute_time();
    const uint64_t body = which == 0 ? sizeof gNmxTr : sizeof gNmxTrSlot;
    if (buf == nullptr || *len < sizeof h + body) { *len = sizeof h + body; return kIOReturnNoSpace; }
    memcpy(buf, &h, sizeof h);
    memcpy((char *)buf + sizeof h, which == 0 ? (const void *)gNmxTr : (const void *)gNmxTrSlot, body);
    *len = sizeof h + body;
    return kIOReturnSuccess;
}
'''
s = rep(s, 'static IOService *gNmxGpuSvc;', CORE + 'static IOService *gNmxGpuSvc;')
if '#include <sys/proc.h>' not in s:
    s = rep(s, '#include <kern/thread.h>\n', '#include <kern/thread.h>\n#include <kern/clock.h>\n#include <sys/proc.h>\n')
open(p, 'w').write(s)

# --- nmx_fb.cpp: GT clock for the records, platform functions for NMXAccel
p = X + '/xnu/nmx_fb.cpp'; s = load(p)
s = rep(s, 'gNmxGs.samples++; gNmxGs.lastAct = act; gNmxGs.lastCst = cst;', 'gNmxGs.samples++; gNmxGs.lastAct = act; gNmxGs.lastCst = cst; nmx_tr_mhz = act;')
s = rep(s, 'extern "C" void nmx_fb_async_stats(uint64_t o[10]);', 'extern "C" void nmx_fb_async_stats(uint64_t o[10]);\n'
        'extern "C" { extern volatile uint32_t nmx_tr_mhz; void nmx_tr(unsigned int, unsigned long long, unsigned int); int nmx_tr_read(int, void *, uint64_t *); }   /* 1.0.37 */')
s = rep(s, '        if (fn->isEqualTo("nmxGfxStats"))                   /* 1.0.28: gfx-async switch + counters, gfx-freq sampler */\n',
        '        if (fn->isEqualTo("nmxTraceFn")) {                  /* 1.0.37 drop tracer: NMXAccel records through nmx_tr */\n'
        '            if (!p1) return kIOReturnBadArgument;\n'
        '            *(void **)p1 = (void *)&nmx_tr;\n'
        '            return kIOReturnSuccess;\n'
        '        }\n'
        '        if (fn->isEqualTo("nmxTraceRead"))\n'
        '            return (IOReturn)nmx_tr_read((int)(uintptr_t)p1, p2, (uint64_t *)p3);\n'
        '        if (fn->isEqualTo("nmxGfxStats"))                   /* 1.0.28: gfx-async switch + counters, gfx-freq sampler */\n')
open(p, 'w').write(s)

# --- drm_vblank.c: vblank + flip done
p = D + '/gpu/drm/drm_vblank.c'; s = load(p)
s = rep(s, '#include "drm_internal.h"\n', '#include "drm_internal.h"\n' + EXT + 'extern void nmx_tr_flip(unsigned int);\n')
s = rep(s, 'static void send_vblank_event(struct drm_device *dev,\n\t\tstruct drm_pending_vblank_event *e,\n\t\tu64 seq, ktime_t now)\n{\n\tstruct timespec64 tv;\n',
        'static void send_vblank_event(struct drm_device *dev,\n\t\tstruct drm_pending_vblank_event *e,\n\t\tu64 seq, ktime_t now)\n{\n\tstruct timespec64 tv;\n\n\tnmx_tr_flip(e->pipe);\n')
s = rep(s, '\tdrm_update_vblank_count(dev, pipe, true);\n\n\tspin_unlock(&dev->vblank_time_lock);\n\n\twake_up(&vblank->queue);\n',
        '\tdrm_update_vblank_count(dev, pipe, true);\n\n\tspin_unlock(&dev->vblank_time_lock);\n\n\tnmx_tr(5, 0, pipe);\n\twake_up(&vblank->queue);\n')
open(p, 'w').write(s)

# --- dma-fence.c / sched_fence.c: job fence signalled
p = D + '/dma-buf/dma-fence.c'; s = load(p)
s = rep(s, '#include <linux/seq_file.h>\n', '#include <linux/seq_file.h>\nvoid nmx_tr_fence(struct dma_fence *f);   /* MeowXE3 1.0.37 (scheduler/sched_fence.c) */\n')
s = rep(s, '\tfence->timestamp = timestamp;\n\tset_bit(DMA_FENCE_FLAG_TIMESTAMP_BIT, &fence->flags);\n\n\tlist_for_each_entry_safe',
        '\tfence->timestamp = timestamp;\n\tset_bit(DMA_FENCE_FLAG_TIMESTAMP_BIT, &fence->flags);\n\tnmx_tr_fence(fence);\n\n\tlist_for_each_entry_safe')
open(p, 'w').write(s)
p = D + '/gpu/drm/scheduler/sched_fence.c'; s = load(p)
s = rep(s, 'module_init(drm_sched_fence_slab_init);\n',
        EXT + 'void nmx_tr_fence(struct dma_fence *f)\n{\n\tif (f->ops == &drm_sched_fence_ops_finished)\n'
        '\t\tnmx_tr(2, ((unsigned long long)f->context << 32) | (unsigned int)f->seqno, 0);\n}\n\nmodule_init(drm_sched_fence_slab_init);\n')
open(p, 'w').write(s)
p = D + '/gpu/drm/scheduler/sched_entity.c'; s = load(p)
s = rep(s, '\tsched_job->submit_ts = submit_ts = ktime_get();\n',
        '\tsched_job->submit_ts = submit_ts = ktime_get();\n'
        '\tnmx_tr(1, ((unsigned long long)sched_job->s_fence->finished.context << 32) | (unsigned int)sched_job->s_fence->finished.seqno, 0);\n')
s = rep(s, 'void drm_sched_entity_push_job(struct drm_sched_job *sched_job)\n{', EXT + 'void drm_sched_entity_push_job(struct drm_sched_job *sched_job)\n{')
open(p, 'w').write(s)

# --- drm_syncobj.c: wait begin / end + wake-up latency (on top of the 1.0.35 waitboost)
p = D + '/gpu/drm/drm_syncobj.c'; s = open(p).read()
o = B + '/drm_syncobj.c.1036'
if not os.path.exists(o): shutil.copy2(p, o)
s = open(o).read()
s = rep(s, '\tstruct dma_fence_cb fence_cb;\n\tu64    point;\n};\n', '\tstruct dma_fence_cb fence_cb;\n\tu64    point;\n\tu64    nmx_wk;   /* MeowXE3 1.0.37: when the fence callback woke the waiter */\n};\n' + EXT + 'extern unsigned long long nmx_tr_now(void);\n')
s = rep(s, '\t\tcontainer_of(cb, struct syncobj_wait_entry, fence_cb);\n\n\twake_up_process(wait->task);\n',
        '\t\tcontainer_of(cb, struct syncobj_wait_entry, fence_cb);\n\n\twait->nmx_wk = nmx_tr_now();\n\twake_up_process(wait->task);\n')
s = rep(s, '\tint nmx_wb = 0;\n', '\tint nmx_wb = 0;\n\tunsigned long long nmx_tw = 0;\n')
s = rep(s, '''	if (timeout != 0 && nmx_waitboost_get_hook != NULL &&
	    !(flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE)) {
		for (i = 0; i < count; ++i) {
			fence = entries[i].fence;
			if (fence && !dma_fence_is_signaled(fence)) {
				nmx_wb = nmx_waitboost_get_hook();
				break;
			}
		}
	}
''', '''	if (timeout != 0 && !(flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE)) {
		for (i = 0; i < count; ++i) {
			fence = entries[i].fence;
			if (fence && !dma_fence_is_signaled(fence)) {
				nmx_tw = nmx_tr_now();
				nmx_tr(3, ((unsigned long long)fence->context << 32) | (unsigned int)fence->seqno, count);
				if (nmx_waitboost_get_hook != NULL)
					nmx_wb = nmx_waitboost_get_hook();
				break;
			}
		}
	}
''')
s = rep(s, '''done_waiting:
	__set_current_state(TASK_RUNNING);
''', '''done_waiting:
	__set_current_state(TASK_RUNNING);
	if (nmx_tw) {
		unsigned long long wk = 0, now = nmx_tr_now();
		for (i = 0; i < count; ++i)
			if (entries[i].nmx_wk && (!wk || entries[i].nmx_wk < wk))
				wk = entries[i].nmx_wk;
		nmx_tr(4, wk && now > wk ? now - wk : 0, (unsigned int)((now - nmx_tw) / 1000));
	}
''')
open(p, 'w').write(s)

# --- nmx_fb_bridge.c: async flip start / queued
p = X + '/override/src/nmx_fb_bridge.c'; s = load(p)
s = rep(s, 'int nmx_fb_async_flip;\n', 'int nmx_fb_async_flip;\n' + EXT)
s = rep(s, '''    uint64_t t0 = (uint64_t)ktime_get_ns(), t1, dt;
    int ret;

    /* one flip in flight''', '''    uint64_t t0 = (uint64_t)ktime_get_ns(), t1, dt;
    int ret;

    nmx_tr(7, 0, 0);
    /* one flip in flight''')
s = rep(s, '''    g_af_submit_ns += (uint64_t)ktime_get_ns() - t1;
    return ret;
}''', '''    g_af_submit_ns += (uint64_t)ktime_get_ns() - t1;
    nmx_tr(8, dt, (unsigned int)(((uint64_t)ktime_get_ns() - t1) / 1000) | (ret ? 0x80000000u : 0));
    return ret;
}''')
open(p, 'w').write(s)

# --- nmx_xe_module.c: clock sets, boost state, AGPM attributes
p = X + '/override/xe/nmx_xe_module.c'; s = load(p)
s = rep(s, 'static void nmx_wb_fn(struct work_struct *w)\n{', EXT + 'extern volatile uint32_t nmx_tr_wb;\n' + 'static void nmx_wb_fn(struct work_struct *w)\n{')
i = s.index('static int nmx_agpm_attr(uint32_t a, uint64_t v, int set, uint64_t *out)')
j = s.index('{\n', i) + 2
s = s[:j] + '    if (set) nmx_tr(11, a, (unsigned int)v);   /* 1.0.37 */\n' + s[j:]
s = rep(s, '''    if (tmin != nmx_ag_cur_min || tmax != nmx_ag_cur_max) {
        xe_pm_runtime_get(nmx_wb_xe);''', '''    if (tmin != nmx_ag_cur_min || tmax != nmx_ag_cur_max) {
        nmx_tr(9, tmin, tmax);   /* 1.0.37 */
        xe_pm_runtime_get(nmx_wb_xe);''')
s = rep(s, '        nmx_wb_boosted = want;\n', '        nmx_wb_boosted = want;\n        nmx_tr_wb = (uint32_t)want; nmx_tr(10, tmin, (unsigned int)want);   /* 1.0.37 */\n')
open(p, 'w').write(s)
print('p137 applied')
