
# p128.py: MeowXE3 1.0.28 = 1.0.27 + gfx-async (nonblocking direct flips of the panel) + gfx-freq (10 ms GPU clock / RC6 sampler)
import os, shutil, sys
G = '/private/tmp/meow-build-gpurot'
X = G + '/kw/build/gpu-src/xkpi'
B = G + '/bak128'
os.makedirs(B, exist_ok=True)
files = {'fb': X + '/xnu/nmx_fb.cpp', 'br': X + '/override/src/nmx_fb_bridge.c', 'xm': X + '/override/xe/nmx_xe_module.c'}
orig = {'fb': B + '/nmx_fb.cpp.1027', 'br': B + '/nmx_fb_bridge.c.1027', 'xm': B + '/nmx_xe_module.c.1027'}
for k in files:
    if not os.path.exists(orig[k]): shutil.copy2(files[k], orig[k])
src = {k: open(orig[k]).read() for k in files}
def once(k, a, b):
    n = src[k].count(a)
    if n != 1: sys.exit('%s anchor x%d: %r' % (k, n, a[:80]))
    src[k] = src[k].replace(a, b, 1)
def alln(k, a, b, want):
    n = src[k].count(a)
    if n != want: sys.exit('%s anchor x%d (want %d): %r' % (k, n, want, a[:80]))
    src[k] = src[k].replace(a, b)

# ---------------- bridge ----------------
once('br', '#include <drm/drm_drv.h>\n', '#include <drm/drm_drv.h>\n#include <drm/drm_atomic.h>\n#include <drm/drm_atomic_uapi.h>\n#include <linux/completion.h>\n')
once('br', '    struct drm_framebuffer *direct_cur[2];\n', '    struct drm_framebuffer *direct_cur[2];\n    struct drm_framebuffer *direct_prev[2];     /* 1.0.28: still shown until direct_cur\'s nonblocking flip latches */\n')
once('br', '    on = e->dfb != NULL && (fb->direct_cur[0] == e->dfb || fb->direct_cur[1] == e->dfb);',
          '    on = e->dfb != NULL && (fb->direct_cur[0] == e->dfb || fb->direct_cur[1] == e->dfb ||\n                            fb->direct_prev[0] == e->dfb || fb->direct_prev[1] == e->dfb);')
alln('br', 'fb->direct_cur[head] = NULL;', 'fb->direct_cur[head] = NULL; fb->direct_prev[head] = NULL;', 2)
once('br', '            fb->direct_cur[0] = NULL;       /* 1.0.18: a copied frame replaced a direct one on the panel */',
          '            fb->direct_cur[0] = NULL;       /* 1.0.18: a copied frame replaced a direct one on the panel */\n            fb->direct_prev[0] = NULL;')
ASYNC = r'''
/*
 * MeowXE3 1.0.28 gfx-async: a direct flip of the panel (head 0) as a nonblocking atomic page flip of its primary plane
 * only, instead of drm_client_modeset_commit (every plane and the CRTC, blocking until the flip latched at vertical
 * blank: ~3.5-5.5 ms of every frame, in series with the frame's GPU time, so heavy frames missed every other vblank).
 * The commit returns once queued; the next flip first waits for this one's flip_done (one flip in flight, as the DRM
 * core requires of nonblocking commits). NMXAccel completes WindowServer's transaction when the call returns, so the
 * next frame renders while this one waits for vertical blank. Switch nmx_fb_async_flip (NMXAccel
 * debug.nmxfb_async_flip, default 0). An error falls back to the blocking commit for that frame; 3 in a row turn it off.
 */
int nmx_fb_async_flip;
static uint64_t g_af_flips, g_af_fallbacks, g_af_waits, g_af_wait_ns, g_af_submit_ns, g_af_timeouts, g_af_wait_max, g_af_offs;
static int g_af_last_err, g_af_err_run;

/* the one CRTC showing head 0's buffers (a slot buffer or the direct buffer prev); *n = how many show them */
static struct drm_crtc *direct_head0_crtc(struct nmx_fb *fb, const struct drm_framebuffer *prev, int *n)
{
    struct drm_mode_set *ms;
    struct drm_crtc *c = NULL;
    int k = 0;
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client) {
        if (ms->mode == NULL || ms->fb == NULL || ms->crtc == NULL)
            continue;
        if (fb_is_slot(fb, ms->fb) || (prev != NULL && ms->fb == prev)) {
            c = ms->crtc;
            k++;
        }
    }
    mutex_unlock(&fb->client.modeset_mutex);
    *n = k;
    return c;
}

static int direct_async(struct nmx_fb *fb, struct drm_crtc *crtc, struct drm_framebuffer *to)
{
    struct drm_device *dev = fb->client.dev;
    struct drm_modeset_acquire_ctx ctx;
    struct drm_atomic_state *state;
    struct drm_crtc_commit *pc;
    struct drm_crtc_state *cs;
    struct drm_plane_state *ps;
    uint64_t t0 = (uint64_t)ktime_get_ns(), t1, dt;
    int ret;

    /* one flip in flight: the previous commit on this CRTC must have latched (a nonblocking commit is -EBUSY otherwise) */
    spin_lock(&crtc->commit_lock);
    pc = list_first_entry_or_null(&crtc->commit_list, struct drm_crtc_commit, commit_entry);
    if (pc != NULL)
        drm_crtc_commit_get(pc);
    spin_unlock(&crtc->commit_lock);
    if (pc != NULL) {
        if (!try_wait_for_completion(&pc->flip_done)) {
            g_af_waits++;
            if (wait_for_completion_timeout(&pc->flip_done, msecs_to_jiffies(100)) == 0) {
                drm_crtc_commit_put(pc);
                g_af_timeouts++;
                return -ETIMEDOUT;
            }
        }
        drm_crtc_commit_put(pc);
    }
    t1 = (uint64_t)ktime_get_ns();
    dt = t1 - t0;
    g_af_wait_ns += dt;
    if (dt > g_af_wait_max)
        g_af_wait_max = dt;

    drm_modeset_acquire_init(&ctx, 0);
    state = drm_atomic_state_alloc(dev);
    if (state == NULL) {
        ret = -ENOMEM;
        goto out_ctx;
    }
    state->acquire_ctx = &ctx;
retry:
    cs = drm_atomic_get_crtc_state(state, crtc);
    if (IS_ERR(cs)) {
        ret = PTR_ERR(cs);
        goto out;
    }
    if (!cs->active) {
        ret = -EINVAL;
        goto out;
    }
    cs->event = NULL;
    ps = drm_atomic_get_plane_state(state, crtc->primary);
    if (IS_ERR(ps)) {
        ret = PTR_ERR(ps);
        goto out;
    }
    if (ps->crtc != crtc || ps->fb == NULL || ps->fb->width != to->width || ps->fb->height != to->height) {
        ret = -ERANGE;
        goto out;
    }
    drm_atomic_set_fb_for_plane(ps, to);
    state->allow_modeset = false;
    ret = drm_atomic_nonblocking_commit(state);
out:
    if (ret == -EDEADLK) {
        drm_atomic_state_clear(state);
        drm_modeset_backoff(&ctx);
        goto retry;
    }
    drm_atomic_state_put(state);
out_ctx:
    drm_modeset_drop_locks(&ctx);
    drm_modeset_acquire_fini(&ctx);
    g_af_submit_ns += (uint64_t)ktime_get_ns() - t1;
    return ret;
}

void nmx_fb_async_stats(uint64_t o[10])
{
    o[0] = g_af_flips; o[1] = g_af_fallbacks; o[2] = g_af_waits; o[3] = g_af_wait_ns / 1000; o[4] = g_af_submit_ns / 1000;
    o[5] = g_af_timeouts; o[6] = g_af_wait_max / 1000; o[7] = (uint64_t)(int64_t)g_af_last_err; o[8] = g_af_offs;
    o[9] = (uint64_t)nmx_fb_async_flip;
}

int nmx_fb_async_set(int v)
{
    if (v == 0 || v == 1) {
        if (v != nmx_fb_async_flip)
            printf("NullMoth display: nonblocking direct flips %s\n", v ? "on" : "off");
        nmx_fb_async_flip = v;
        g_af_err_run = 0;
    }
    return nmx_fb_async_flip;
}

/* the outputs of head on 'to' (a direct buffer);'''
once('br', "\n/* the outputs of head on 'to' (a direct buffer);", ASYNC)
once('br', '''    home = head == 0 ? fb->slot[fb->front]->fb : fb->ext[0].buf->fb;
    direct_point(fb, head, prev, to);
    uint64_t t0 = (uint64_t)ktime_get_ns();
    int err = -drm_client_modeset_commit(&fb->client);''', '''    home = head == 0 ? fb->slot[fb->front]->fb : fb->ext[0].buf->fb;
    int an = 0, async = 0;
    struct drm_crtc *acrtc = (head == 0 && nmx_fb_async_flip == 1) ? direct_head0_crtc(fb, prev, &an) : NULL;
    direct_point(fb, head, prev, to);
    uint64_t t0 = (uint64_t)ktime_get_ns();
    int err;
    if (acrtc != NULL && an == 1) {      /* 1.0.28 gfx-async */
        int ae = direct_async(fb, acrtc, to);
        if (ae == 0) {
            async = 1;
            g_af_flips++;
            g_af_err_run = 0;
        } else {
            g_af_fallbacks++;
            g_af_last_err = ae;
            if (++g_af_err_run >= 3) {
                nmx_fb_async_flip = 0;
                g_af_offs++;
                printf("NullMoth display: nonblocking direct flip failed 3 times (last %d): blocking flips from now on\\n", ae);
            } else if (g_af_fallbacks <= 8) {
                printf("NullMoth display: nonblocking direct flip failed (%d): blocking commit for this frame\\n", ae);
            }
        }
    } else if (head == 0 && nmx_fb_async_flip == 1) {
        g_af_fallbacks++;
    }
    err = async ? 0 : -drm_client_modeset_commit(&fb->client);''')
once('br', '''    mutex_lock(&fb->flip_lock);
    fb->direct_cur[head] = to;
    mutex_unlock(&fb->flip_lock);
    return 0;
}''', '''    mutex_lock(&fb->flip_lock);
    fb->direct_cur[head] = to;
    fb->direct_prev[head] = async ? prev : NULL;
    mutex_unlock(&fb->flip_lock);
    return 0;
}''')
once('br', 'int nmx_fb_gpufreq(void *devp, uint32_t freq[7])\n', '''/* MeowXE3 1.0.28 gfx-freq: one cheap sample (no forcewake, no GuC request): actual clock, RC state, RC6 counter */
int (*nmx_xe_gpusample_hook)(struct drm_device *dev, uint32_t *act, uint32_t *cst, uint32_t *rc6);
int nmx_fb_gpusample(void *devp, uint32_t *act, uint32_t *cst, uint32_t *rc6)
{
    struct nmx_fb *fb = fb_of(devp);
    if (fb == NULL || fb->client.dev == NULL || nmx_xe_gpusample_hook == NULL)
        return ENODEV;
    return nmx_xe_gpusample_hook(fb->client.dev, act, cst, rc6);
}

int nmx_fb_gpufreq(void *devp, uint32_t freq[7])
''')

# ---------------- xe module ----------------
once('xm', '#include "xe_pm.h"\n', '#include "xe_pm.h"\n#include "xe_mmio.h"\n#include "regs/xe_gt_regs.h"\n')
once('xm', 'extern int (*nmx_xe_fb_persist_hook)(struct drm_framebuffer *f, int pin);', 'extern int (*nmx_xe_fb_persist_hook)(struct drm_framebuffer *f, int pin);\nextern int (*nmx_xe_gpusample_hook)(struct drm_device *dev, uint32_t *act, uint32_t *cst, uint32_t *rc6);   /* 1.0.28 */')
once('xm', '''/*
 * MeowXE3: the eDP panel's backlight''', '''/*
 * MeowXE3 1.0.28 gfx-freq: one sample for NMXGPUFB's 10 ms sampler. Register reads only: the actual clock
 * (MTL_MIRROR_TARGET_WP1, 0 while the GT sleeps in RC6), the GT's RC state (GT_CORE_STATUS, 3 = C6) and the RC6
 * residency counter (GT_GFX_RC6, 1.28 us units, 32 bits). No forcewake (it would wake the GT and spoil RC6) and no
 * GuC request; nothing when the device is runtime-suspended.
 */
static int nmx_xe_gpusample(struct drm_device *dev, uint32_t *act, uint32_t *cst, uint32_t *rc6)
{
    if (dev == NULL || dev->driver == NULL || dev->driver->name == NULL || strcmp(dev->driver->name, "xe") != 0)
        return ENODEV;
    struct xe_device *xe = to_xe_device(dev);
    struct xe_gt *gt = xe_root_mmio_gt(xe);
    if (gt == NULL)
        return ENODEV;
    if (!xe_pm_runtime_get_if_active(xe))
        return EAGAIN;
    *act = xe_guc_pc_get_act_freq(&gt->uc.guc.pc);
    *cst = REG_FIELD_GET(RCN_MASK, xe_mmio_read32(&gt->mmio, GT_CORE_STATUS));
    *rc6 = (uint32_t)xe_guc_pc_rc6_residency(&gt->uc.guc.pc);
    xe_pm_runtime_put(xe);
    return 0;
}

/*
 * MeowXE3: the eDP panel's backlight''')
once('xm', '    nmx_xe_gpufreq_hook = nmx_xe_gpufreq;\n', '    nmx_xe_gpufreq_hook = nmx_xe_gpufreq;\n    nmx_xe_gpusample_hook = nmx_xe_gpusample;\n')

# ---------------- nmx_fb.cpp ----------------
GS = r'''/*
 * MeowXE3 1.0.28 gfx-freq: the render GT's clock and RC6 sampled every gNmxGs.periodMs (10 ms) instead of the 5-second
 * snapshot (which read 0 MHz whenever it fell into RC6). Each ~1 s window: samples awake (clock > 0), their mean / max /
 * min clock and a clock histogram, the mean over all samples (0 in RC6), RC6 residency from the hardware counter and
 * from the sampled RC state. NMXAccel exposes them as debug.nmxgpu_* (nmxGfxStats). Also carries the gfx-async switch.
 */
extern "C" int nmx_fb_gpusample(void *dev, uint32_t *act, uint32_t *cst, uint32_t *rc6);
extern "C" void nmx_fb_async_stats(uint64_t o[10]);
extern "C" int nmx_fb_async_set(int v);
struct NmxGfxStats { uint32_t version; int32_t setAsync; int32_t setSampleMs; uint32_t n; uint64_t v[40]; };
#define NMX_GFXSTATS_VERSION 1u
static struct {
    void *dev; thread_call_t call; volatile bool stop; volatile uint32_t periodMs;
    bool have; uint32_t n, busy, c6, actMax, actMinBusy, rc6Start; uint64_t actSum, actSumAll, tStart; uint32_t hist[6];
    volatile uint64_t pub[16]; volatile uint32_t lastAct, lastCst; volatile uint64_t samples, errors, windows;
    volatile uint32_t freq[7];
} gNmxGs = { nullptr, nullptr, false, 10 };
static void nmxGsArm()
{
    const uint32_t ms = gNmxGs.periodMs;
    if (!ms || gNmxGs.stop || !gNmxGs.call) return;
    uint64_t d;
    clock_interval_to_deadline(ms, kMillisecondScale, &d);
    thread_call_enter_delayed(gNmxGs.call, d);
}
static void nmxGsFire(thread_call_param_t, thread_call_param_t)
{
    if (gNmxGs.stop || !gNmxGs.dev) return;
    uint32_t act = 0, cst = 0, rc6 = 0;
    const uint64_t now = mach_absolute_time();          /* x86: the timebase is ns */
    if (nmx_fb_gpusample(gNmxGs.dev, &act, &cst, &rc6) == 0) {
        gNmxGs.samples++; gNmxGs.lastAct = act; gNmxGs.lastCst = cst;
        if (!gNmxGs.have) {
            gNmxGs.have = true; gNmxGs.tStart = now; gNmxGs.rc6Start = rc6;
            gNmxGs.n = gNmxGs.busy = gNmxGs.c6 = gNmxGs.actMax = 0; gNmxGs.actMinBusy = ~0u; gNmxGs.actSum = gNmxGs.actSumAll = 0;
            for (unsigned i = 0; i < 6; i++) gNmxGs.hist[i] = 0;
        } else {
            gNmxGs.n++; gNmxGs.actSumAll += act;
            if (act) {
                gNmxGs.busy++; gNmxGs.actSum += act;
                if (act > gNmxGs.actMax) gNmxGs.actMax = act;
                if (act < gNmxGs.actMinBusy) gNmxGs.actMinBusy = act;
                gNmxGs.hist[act < 600 ? 0 : act < 1000 ? 1 : act < 1400 ? 2 : act < 1800 ? 3 : act < 2200 ? 4 : 5]++;
            }
            if (cst == 3) gNmxGs.c6++;
            const uint64_t dt = now - gNmxGs.tStart;
            if (dt >= 1000000000ull && gNmxGs.n) {
                const uint64_t rc6ns = (uint64_t)(uint32_t)(rc6 - gNmxGs.rc6Start) * 1280ull;
                uint64_t p[16];
                p[0] = dt / 1000000; p[1] = gNmxGs.n; p[2] = gNmxGs.busy;
                p[3] = gNmxGs.busy ? gNmxGs.actSum / gNmxGs.busy : 0; p[4] = gNmxGs.actSumAll / gNmxGs.n;
                p[5] = gNmxGs.actMax; p[6] = gNmxGs.busy ? gNmxGs.actMinBusy : 0;
                p[7] = rc6ns >= dt ? 1000 : rc6ns * 1000 / dt; p[8] = (uint64_t)gNmxGs.c6 * 1000 / gNmxGs.n;
                for (unsigned i = 0; i < 6; i++) p[9 + i] = gNmxGs.hist[i];
                p[15] = ++gNmxGs.windows;
                for (unsigned i = 0; i < 16; i++) gNmxGs.pub[i] = p[i];
                gNmxGs.tStart = now; gNmxGs.rc6Start = rc6;
                gNmxGs.n = gNmxGs.busy = gNmxGs.c6 = gNmxGs.actMax = 0; gNmxGs.actMinBusy = ~0u; gNmxGs.actSum = gNmxGs.actSumAll = 0;
                for (unsigned i = 0; i < 6; i++) gNmxGs.hist[i] = 0;
            }
        }
    } else {
        gNmxGs.errors++;
    }
    nmxGsArm();
}
static void nmxGsStart(void *dev)
{
    if (gNmxGs.dev || !dev) return;
    gNmxGs.call = thread_call_allocate(nmxGsFire, nullptr);
    if (!gNmxGs.call) return;
    gNmxGs.dev = dev;
    nmxGsArm();
}
static void nmxGsStop(void *dev)
{
    if (!gNmxGs.dev || gNmxGs.dev != dev) return;
    gNmxGs.stop = true;
    if (gNmxGs.call) {
        thread_call_cancel(gNmxGs.call);
        while (!thread_call_free(gNmxGs.call)) { thread_call_cancel(gNmxGs.call); IOSleep(5); }
        gNmxGs.call = nullptr;
    }
    gNmxGs.dev = nullptr;
}
static IOReturn nmxGfxStats(NmxGfxStats *q)
{
    if (!q || q->version != NMX_GFXSTATS_VERSION) return kIOReturnBadArgument;
    if (q->setAsync == 0 || q->setAsync == 1) nmx_fb_async_set(q->setAsync);
    if (q->setSampleMs >= 0 && q->setSampleMs <= 1000) {
        const uint32_t was = gNmxGs.periodMs;
        gNmxGs.periodMs = (uint32_t)q->setSampleMs;
        gNmxGs.have = false;
        if (!was && gNmxGs.periodMs) nmxGsArm();
    }
    uint64_t a[10];
    nmx_fb_async_stats(a);
    for (unsigned i = 0; i < 10; i++) q->v[i] = a[i];
    q->v[10] = gNmxGs.periodMs; q->v[11] = gNmxGs.lastAct; q->v[12] = gNmxGs.lastCst; q->v[13] = gNmxGs.samples;
    q->v[14] = gNmxGs.errors; q->v[15] = gNmxGs.dev ? 1 : 0;
    for (unsigned i = 0; i < 16; i++) q->v[16 + i] = gNmxGs.pub[i];
    for (unsigned i = 0; i < 7; i++) q->v[32 + i] = gNmxGs.freq[i];
    q->n = 39;
    return kIOReturnSuccess;
}

static int gNmxDirectCap = -1;'''
once('fb', 'static int gNmxDirectCap = -1;', GS)
once('fb', '''                if (nmx_fb_gpufreq(me->fDev, f) == 0) {
                    char fs[160];''', '''                if (nmx_fb_gpufreq(me->fDev, f) == 0) {
                    for (unsigned i = 0; i < 7; i++) gNmxGs.freq[i] = f[i];    /* 1.0.28: for debug.nmxgpu_freq */
                    char fs[160];''')
once('fb', '''        if ((fMemTimer = thread_call_allocate(memFire, this)) != nullptr) {''', '''        if (fFlags & kFbAccelHead) nmxGsStart(fDev);    /* 1.0.28 gfx-freq */
        if ((fMemTimer = thread_call_allocate(memFire, this)) != nullptr) {''')
once('fb', '''        if (fMemTimer) {
            thread_call_cancel(fMemTimer);
            while (!thread_call_free(fMemTimer)) { thread_call_cancel(fMemTimer); IOSleep(5); }
            fMemTimer = nullptr;
        }
        OSSafeReleaseNULL(fAccel);''', '''        if (fMemTimer) {
            thread_call_cancel(fMemTimer);
            while (!thread_call_free(fMemTimer)) { thread_call_cancel(fMemTimer); IOSleep(5); }
            fMemTimer = nullptr;
        }
        nmxGsStop(fDev);                /* 1.0.28 */
        OSSafeReleaseNULL(fAccel);''')
once('fb', '''        if (fn->isEqualTo("nmxDisplayReady")) {             /* NMXAccel armed this head (its phase 1) */''', '''        if (fn->isEqualTo("nmxGfxStats"))                   /* 1.0.28: gfx-async switch + counters, gfx-freq sampler */
            return nmxGfxStats((NmxGfxStats *)p1);
        if (fn->isEqualTo("nmxDisplayReady")) {             /* NMXAccel armed this head (its phase 1) */''')
for k in files: open(files[k], 'w').write(src[k])
print('p128 applied')
