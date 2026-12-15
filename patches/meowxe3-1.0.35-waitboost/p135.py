# p135.py: MeowXE3 1.0.35 = 1.0.34 + waitboost (GPU clock boost while a client blocks on an unsignalled fence)
# + _windowserver may create high-priority exec queues (CAP_SYS_NICE for uid 88).
import os, shutil
G = '/private/tmp/meow-build-gpurot'
K = G + '/kw/build/gpu-src'
X = K + '/xkpi'
B = G + '/bak135'
os.makedirs(B, exist_ok=True)
def load(p, tag):
    o = B + '/' + os.path.basename(p) + '.' + tag
    if not os.path.exists(o): shutil.copy2(p, o)
    return open(o).read()
def rep(s, a, b):
    assert s.count(a) == 1, ('anchor', a[:70], s.count(a))
    return s.replace(a, b)

# 1. drm_syncobj.c: boost around a real (blocking) wait on an unsignalled fence
p = K + '/kpi/drm-kmod/drivers/gpu/drm/drm_syncobj.c'; s = load(p, '1034')
s = rep(s, 'static signed long drm_syncobj_array_wait_timeout(struct drm_syncobj **syncobjs,',
'''/* MeowXE3 1.0.35 waitboost: set by xe (override/xe/nmx_xe_module.c); NULL = off */
int (*nmx_waitboost_get_hook)(void);
void (*nmx_waitboost_put_hook)(void);
static signed long drm_syncobj_array_wait_timeout(struct drm_syncobj **syncobjs,''')
s = rep(s, '''	uint32_t signaled_count, i;

	if (flags & (DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT |
		     DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE)) {''', '''	uint32_t signaled_count, i;
	int nmx_wb = 0;

	if (flags & (DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT |
		     DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE)) {''')
s = rep(s, '''	do {
		set_current_state(TASK_INTERRUPTIBLE);

		signaled_count = 0;''', '''	if (timeout != 0 && nmx_waitboost_get_hook != NULL &&
	    !(flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE)) {
		for (i = 0; i < count; ++i) {
			fence = entries[i].fence;
			if (fence && !dma_fence_is_signaled(fence)) {
				nmx_wb = nmx_waitboost_get_hook();
				break;
			}
		}
	}

	do {
		set_current_state(TASK_INTERRUPTIBLE);

		signaled_count = 0;''')
s = rep(s, '''done_waiting:
	__set_current_state(TASK_RUNNING);
''', '''done_waiting:
	__set_current_state(TASK_RUNNING);
	if (nmx_wb && nmx_waitboost_put_hook != NULL)
		nmx_waitboost_put_hook();
''')
open(p, 'w').write(s)

# 2. nmx_xe_module.c: the boost itself
p = X + '/override/xe/nmx_xe_module.c'; s = load(p, '1034')
s = rep(s, '#define kNmxMinFreqDefault 1500u\nstatic int nmx_xe_minfreq_done;\n', '''#define kNmxMinFreqDefault 1500u
static int nmx_xe_minfreq_done;

/*
 * MeowXE3 1.0.35 waitboost, after i915's waitboost (intel_rps_boost / SLPC boost): compositing is bursty, so GuC SLPC
 * never raises the clock above the minimum for it. While at least one client blocks in DRM_IOCTL_SYNCOBJ_(TIMELINE_)WAIT
 * on a fence that has not signalled, the SLPC minimum goes to RP0 (one H2G request from a work item, as xe's sysfs
 * min_freq); when the last waiter leaves, it goes back to the floor after meowxe3-waitboost-ms (default 40 ms: longer
 * than a 30 fps frame, so steady playback stays boosted instead of costing two H2G requests per frame). RC6 still
 * powers the GT down when idle. NVRAM meowxe3-waitboost=2 turns it off (re-read about once a second, so it switches
 * live). Counters: IORegistry properties MeowXE3WaitBoost* on the GPU service (ioreg -c NMXGPU).
 */
extern int (*nmx_waitboost_get_hook)(void);
extern void (*nmx_waitboost_put_hook)(void);
void nmx_xnu_publish_u64(const char *key, uint64_t v);   /* xnu/nmx_kext.cpp */
static struct xe_guc_pc *volatile nmx_wb_pc;
static struct xe_device *nmx_wb_xe;
static uint32_t nmx_wb_floor, nmx_wb_rp0;
static atomic_t nmx_wb_waiters;
static volatile int nmx_wb_on = 1, nmx_wb_boosted;
static unsigned nmx_wb_hyst_ms = 40;
static uint64_t nmx_wb_boosts, nmx_wb_gets, nmx_wb_errs, nmx_wb_ns, nmx_wb_t0, nmx_wb_cfg_ns, nmx_wb_pub_ns;
static struct delayed_work nmx_wb_work;
static int nmx_wb_ready;
static void nmx_wb_fn(struct work_struct *w)
{
    struct xe_guc_pc *pc = nmx_wb_pc;
    const uint64_t now = (uint64_t)ktime_get_ns();
    if (pc == NULL)
        return;
    if (now - nmx_wb_cfg_ns > 1000000000ull) {
        nmx_wb_cfg_ns = now;
        nmx_wb_on = nmx_xnu_nvram_int("meowxe3-waitboost") != 2;
        const int ms = nmx_xnu_nvram_int("meowxe3-waitboost-ms");
        nmx_wb_hyst_ms = ms >= 5 && ms <= 1000 ? (unsigned)ms : 40;
    }
    const int want = nmx_wb_on && atomic_read(&nmx_wb_waiters) > 0;
    if (want != nmx_wb_boosted) {
        xe_pm_runtime_get(nmx_wb_xe);
        const int err = xe_guc_pc_set_min_freq(pc, want ? nmx_wb_rp0 : nmx_wb_floor);
        xe_pm_runtime_put(nmx_wb_xe);
        if (err) {
            nmx_wb_errs++;
            if (nmx_wb_errs <= 4)
                printf("MeowXE3 GPU: waitboost %s failed (%d)\\n", want ? "raise" : "release", err);
        } else {
            nmx_wb_boosted = want;
            if (want) { nmx_wb_boosts++; nmx_wb_t0 = now; }
            else nmx_wb_ns += now - nmx_wb_t0;
            if (nmx_wb_boosts == 1 && want)
                printf("MeowXE3 GPU: waitboost on (floor %u MHz, boost %u MHz, release after %u ms)\\n", nmx_wb_floor, nmx_wb_rp0, nmx_wb_hyst_ms);
        }
    }
    if (now - nmx_wb_pub_ns > 500000000ull) {
        nmx_wb_pub_ns = now;
        nmx_xnu_publish_u64("MeowXE3WaitBoostOn", (uint64_t)nmx_wb_on);
        nmx_xnu_publish_u64("MeowXE3WaitBoosts", nmx_wb_boosts);
        nmx_xnu_publish_u64("MeowXE3WaitBoostWaits", nmx_wb_gets);
        nmx_xnu_publish_u64("MeowXE3WaitBoostMs", (nmx_wb_ns + (nmx_wb_boosted ? now - nmx_wb_t0 : 0)) / 1000000);
        nmx_xnu_publish_u64("MeowXE3WaitBoostErrors", nmx_wb_errs);
        nmx_xnu_publish_u64("MeowXE3WaitBoostActive", (uint64_t)nmx_wb_boosted);
    }
}
static int nmx_wb_get(void)
{
    if (!nmx_wb_ready || nmx_wb_pc == NULL || !nmx_wb_on)
        return 0;
    nmx_wb_gets++;
    if (atomic_inc_return(&nmx_wb_waiters) == 1 && !nmx_wb_boosted)
        mod_delayed_work(system_highpri_wq, &nmx_wb_work, 0);
    return 1;
}
static void nmx_wb_put(void)
{
    if (atomic_dec_return(&nmx_wb_waiters) == 0)
        mod_delayed_work(system_highpri_wq, &nmx_wb_work, msecs_to_jiffies(nmx_wb_hyst_ms));
}
''')
s = rep(s, '''    nmx_xe_minfreq_done = 1;
    printf("MeowXE3 GPU: minimum clock %u MHz (RPn %u, RP0 %u; meowxe3-gpu-minfreq %d): %d\\n", want, rpn, rp0, nv, err);''',
'''    nmx_xe_minfreq_done = 1;
    printf("MeowXE3 GPU: minimum clock %u MHz (RPn %u, RP0 %u; meowxe3-gpu-minfreq %d): %d\\n", want, rpn, rp0, nv, err);
    if (!err && rp0 > want) {    /* 1.0.35 waitboost: floor and boost clocks known now */
        nmx_wb_floor = want; nmx_wb_rp0 = rp0;
        nmx_wb_on = nmx_xnu_nvram_int("meowxe3-waitboost") != 2;
        wmb();
        nmx_wb_pc = pc;
        printf("MeowXE3 GPU: waitboost %s (meowxe3-waitboost=2 turns it off)\\n", nmx_wb_on ? "armed" : "off");
    }''')
s = rep(s, '''    nmx_xe_apply_minfreq(pc);
    freq[0] = xe_guc_pc_get_act_freq(pc);''', '''    nmx_wb_xe = xe;
    nmx_xe_apply_minfreq(pc);
    freq[0] = xe_guc_pc_get_act_freq(pc);''')
s = rep(s, '''    nmx_xe_gpusample_hook = nmx_xe_gpusample;
''', '''    nmx_xe_gpusample_hook = nmx_xe_gpusample;
    INIT_DELAYED_WORK(&nmx_wb_work, nmx_wb_fn);      /* 1.0.35 waitboost */
    atomic_set(&nmx_wb_waiters, 0);
    nmx_wb_ready = 1;
    nmx_waitboost_get_hook = nmx_wb_get;
    nmx_waitboost_put_hook = nmx_wb_put;
''')
open(p, 'w').write(s)

# 3. nmx_kext.cpp: counters as IORegistry properties
p = X + '/xnu/nmx_kext.cpp'; s = load(p, '1034')
s = rep(s, '''bool NMXGPU::start(IOService *provider)
{
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (pci == nullptr || g_lock == nullptr || !IOService::start(provider))
        return false;
''', '''static IOService *gNmxGpuSvc;    /* 1.0.35: where waitboost publishes its counters */
extern "C" void nmx_xnu_publish_u64(const char *key, uint64_t v)
{
    IOService *s = gNmxGpuSvc;
    if (s != nullptr && key != nullptr)
        s->setProperty(key, (unsigned long long)v, 64);
}
bool NMXGPU::start(IOService *provider)
{
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (pci == nullptr || g_lock == nullptr || !IOService::start(provider))
        return false;
    if (gNmxGpuSvc == nullptr) gNmxGpuSvc = this;
''')
open(p, 'w').write(s)

# 4. priv_check: WindowServer (_windowserver, uid 88) may raise its GPU queue priority (xe CAP_SYS_NICE)
p = X + '/bsdcompat/src/nmx_misc.c'; s = load(p, '1034')
s = rep(s, '''int priv_check(struct thread *td, int priv)
{
    return kauth_cred_issuser(kauth_cred_get()) ? 0 : EPERM;
}''', '''int priv_check(struct thread *td, int priv)
{
    /* 1.0.35: xe's CAP_SYS_NICE (PRIV_SCHED_SETPRIORITY: high-priority exec queues, longer timeslices) also for
       WindowServer (_windowserver, uid 88), as macOS gives the compositor priority on the GPU */
    if (priv == PRIV_SCHED_SETPRIORITY && kauth_cred_getuid(kauth_cred_get()) == 88)
        return 0;
    return kauth_cred_issuser(kauth_cred_get()) ? 0 : EPERM;
}''')
open(p, 'w').write(s)
print('p135 applied')
