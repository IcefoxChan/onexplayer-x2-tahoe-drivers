# p136.py: MeowXE3 1.0.36 = 1.0.35 + AGPM (AppleGraphicsPowerManagement) attributes on the framebuffer, mapped to GuC SLPC
# min/max; waitboost capped by AGPM's ceiling. NVRAM meowxe3-agpm=2 off (pass-through as 1.0.35), =3 observe only.
import os, shutil, re
G = '/private/tmp/meow-build-gpurot'
K = G + '/kw/build/gpu-src'
X = K + '/xkpi'
B = G + '/bak136'
os.makedirs(B, exist_ok=True)
def load(p, tag):
    o = B + '/' + os.path.basename(p) + '.' + tag
    if not os.path.exists(o): shutil.copy2(p, o)
    return open(o).read()
def rep(s, a, b):
    assert s.count(a) == 1, ('anchor', a[:70], s.count(a))
    return s.replace(a, b)

p = X + '/override/xe/nmx_xe_module.c'; s = load(p, '1035')
i = s.index('static void nmx_wb_fn(struct work_struct *w)\n{')
j = s.index('static int nmx_wb_get(void)')
NEW = r'''/*
 * MeowXE3 1.0.36 AGPM: AppleGraphicsPowerManagement drives Intel GPUs through IOFramebuffer set/getAttribute with
 * four-char codes (heuristic 2: AGPM pushes floor/ceiling/plimit/boost, the driver does the DVFS). NMXGPUFB forwards
 * those to nmx_agpm_attr(); here they become the GuC SLPC min/max: floor = max(our floor, AGPM floor), ceiling =
 * min(RP0, AGPM ceilings/plimit/cap), boost (AGPM ' bst' or waitboost) = min raised to the ceiling, so waitboost
 * never goes past a thermal/power limit. NVRAM meowxe3-agpm=2: off (attributes not handled, as 1.0.35), =3: observe
 * only (counted, not applied). Counters: MeowXE3AGPM* on NMXGPU.
 */
#define NMX_FCC(a,b,c,d) (((uint32_t)(a)<<24)|((uint32_t)(b)<<16)|((uint32_t)(c)<<8)|(uint32_t)(d))
static volatile int nmx_ag_mode, nmx_ag_mode_read, nmx_ag_boost, nmx_ag_dirty;
static volatile uint32_t nmx_ag_g3f, nmx_ag_g2f, nmx_ag_g3c, nmx_ag_gcf, nmx_ag_p2l, nmx_ag_cap, nmx_ag_capmhz;
static uint32_t nmx_wb_rpn, nmx_ag_cur_min, nmx_ag_cur_max;
static uint64_t nmx_ag_sets, nmx_ag_gets, nmx_ag_unsup, nmx_ag_last_attr, nmx_ag_last_val, nmx_ag_boosts, nmx_ag_capped;
static uint64_t nmx_ag_tml, nmx_ag_bstn, nmx_ag_applies;
static volatile uint32_t nmx_ag_testceil;    /* NVRAM meowxe3-agpm-testceil (MHz): a fake AGPM limit to test the capping */
static uint32_t nmx_ag_mhz(uint64_t v)
{
    if (v == 0) return 0;
    if (v <= 64) return (uint32_t)v * 50u;      /* Intel ratio units (50 MHz) */
    if (v <= 5000) return (uint32_t)v;          /* already MHz */
    return 0;
}
static uint32_t nmx_ag_ceiling(void)
{
    uint32_t c = 0, v[5] = { nmx_ag_g3c, nmx_ag_gcf, nmx_ag_p2l, nmx_ag_capmhz, nmx_ag_testceil };
    for (int k = 0; k < 5; k++)
        if (v[k] && (c == 0 || v[k] < c)) c = v[k];
    return c;
}
static void nmx_ag_kick(void);
static void nmx_ag_publish(uint64_t now)
{
    nmx_wb_pub_ns = now;
    nmx_ag_dirty = 0;
    nmx_xnu_publish_u64("MeowXE3WaitBoostOn", (uint64_t)nmx_wb_on);
    nmx_xnu_publish_u64("MeowXE3WaitBoosts", nmx_wb_boosts);
    nmx_xnu_publish_u64("MeowXE3WaitBoostWaits", nmx_wb_gets);
    nmx_xnu_publish_u64("MeowXE3WaitBoostMs", (nmx_wb_ns + (nmx_wb_boosted ? now - nmx_wb_t0 : 0)) / 1000000);
    nmx_xnu_publish_u64("MeowXE3WaitBoostErrors", nmx_wb_errs);
    nmx_xnu_publish_u64("MeowXE3WaitBoostActive", (uint64_t)nmx_wb_boosted);
    nmx_xnu_publish_u64("MeowXE3AGPMMode", (uint64_t)(uint32_t)nmx_ag_mode);
    nmx_xnu_publish_u64("MeowXE3AGPMSets", nmx_ag_sets);
    nmx_xnu_publish_u64("MeowXE3AGPMGets", nmx_ag_gets);
    nmx_xnu_publish_u64("MeowXE3AGPMUnsupported", nmx_ag_unsup);
    nmx_xnu_publish_u64("MeowXE3AGPMLastAttr", nmx_ag_last_attr);
    nmx_xnu_publish_u64("MeowXE3AGPMLastValue", nmx_ag_last_val);
    nmx_xnu_publish_u64("MeowXE3AGPMFloorMHz", nmx_ag_g3f ? nmx_ag_g3f : nmx_ag_g2f);
    nmx_xnu_publish_u64("MeowXE3AGPMCeilingMHz", nmx_ag_ceiling());
    nmx_xnu_publish_u64("MeowXE3AGPMCeilG3C", nmx_ag_g3c);
    nmx_xnu_publish_u64("MeowXE3AGPMCeilGCF", nmx_ag_gcf);
    nmx_xnu_publish_u64("MeowXE3AGPMPlimitMHz", nmx_ag_p2l);
    nmx_xnu_publish_u64("MeowXE3AGPMCapPercent", nmx_ag_cap);
    nmx_xnu_publish_u64("MeowXE3AGPMThermalSets", nmx_ag_tml);
    nmx_xnu_publish_u64("MeowXE3AGPMBoostSets", nmx_ag_bstn);
    nmx_xnu_publish_u64("MeowXE3AGPMBoost", (uint64_t)nmx_ag_boost);
    nmx_xnu_publish_u64("MeowXE3AGPMBoosts", nmx_ag_boosts);
    nmx_xnu_publish_u64("MeowXE3AGPMCappedBoosts", nmx_ag_capped);
    nmx_xnu_publish_u64("MeowXE3AGPMApplies", nmx_ag_applies);
    nmx_xnu_publish_u64("MeowXE3GPUMinMHz", nmx_ag_cur_min);
    nmx_xnu_publish_u64("MeowXE3GPUMaxMHz", nmx_ag_cur_max);
    nmx_xnu_publish_u64("MeowXE3AGPMTestCeil", nmx_ag_testceil);
}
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
        nmx_ag_mode = nmx_xnu_nvram_int("meowxe3-agpm");
        nmx_ag_mode_read = 1;
        const int tc = nmx_xnu_nvram_int("meowxe3-agpm-testceil");
        nmx_ag_testceil = tc >= 100 && tc <= 5000 ? (uint32_t)tc : 0;
    }
    const int ag = nmx_ag_mode != 2 && nmx_ag_mode != 3;
    uint32_t cl = nmx_wb_rp0;
    if (ag) {
        const uint32_t c = nmx_ag_ceiling();
        if (c && c < cl) cl = c;
    }
    if (cl < nmx_wb_rpn) cl = nmx_wb_rpn;
    uint32_t floor = nmx_wb_floor;
    if (ag) {
        const uint32_t f = nmx_ag_g3f ? nmx_ag_g3f : nmx_ag_g2f;
        if (f > floor) floor = f;
    }
    if (floor > cl) floor = cl;
    const int wb = nmx_wb_on && atomic_read(&nmx_wb_waiters) > 0;
    const int agb = ag && nmx_ag_boost;
    const int want = wb || agb;
    const uint32_t tmin = want ? cl : floor, tmax = cl;
    int err = 0;
    if (tmin != nmx_ag_cur_min || tmax != nmx_ag_cur_max) {
        xe_pm_runtime_get(nmx_wb_xe);
        if (tmax != nmx_ag_cur_max && tmax < nmx_ag_cur_min) {
            err = xe_guc_pc_set_min_freq(pc, tmin);
            if (!err) nmx_ag_cur_min = tmin;
        }
        if (!err && tmax != nmx_ag_cur_max) {
            err = xe_guc_pc_set_max_freq(pc, tmax);
            if (!err) nmx_ag_cur_max = tmax;
        }
        nmx_ag_dirty = 1;
        if (!err && tmin != nmx_ag_cur_min) {
            err = xe_guc_pc_set_min_freq(pc, tmin);
            if (!err) nmx_ag_cur_min = tmin;
        }
        xe_pm_runtime_put(nmx_wb_xe);
        if (err) {
            nmx_wb_errs++;
            if (nmx_wb_errs <= 4)
                printf("MeowXE3 GPU: clock set min %u max %u failed (%d)\n", tmin, tmax, err);
        } else if (ag && (tmax != nmx_wb_rp0 || floor != nmx_wb_floor)) {
            nmx_ag_applies++;
        }
    }
    if (!err && want != nmx_wb_boosted) {
        nmx_wb_boosted = want;
        nmx_ag_dirty = 1;
        if (want) {
            nmx_wb_boosts++; nmx_wb_t0 = now;
            if (agb) nmx_ag_boosts++;
            if (cl < nmx_wb_rp0) nmx_ag_capped++;
        } else nmx_wb_ns += now - nmx_wb_t0;
        if (nmx_wb_boosts == 1 && want)
            printf("MeowXE3 GPU: waitboost on (floor %u MHz, boost %u MHz, release after %u ms)\n", floor, cl, nmx_wb_hyst_ms);
    }
    if (nmx_ag_dirty || now - nmx_wb_pub_ns > 500000000ull)
        nmx_ag_publish(now);
}
static void nmx_ag_kick(void)
{
    nmx_ag_dirty = 1;
    if (nmx_wb_ready && nmx_wb_pc != NULL)
        mod_delayed_work(system_highpri_wq, &nmx_wb_work, 0);
}
/* 0: handled (out set for gets), 1: not an AGPM attribute or AGPM off (caller passes it on), -1: AGPM, unsupported */
extern int (*nmx_agpm_attr_hook)(uint32_t, uint64_t, int, uint64_t *);   /* xnu/nmx_fb.cpp */
static int nmx_agpm_attr(uint32_t a, uint64_t v, int set, uint64_t *out)
{
    switch (a) {
    case NMX_FCC(' ','p','e','n'): case NMX_FCC(' ','p','c','p'): case NMX_FCC(' ','g','3','c'):
    case NMX_FCC(' ','g','c','f'): case NMX_FCC(' ','g','2','f'): case NMX_FCC(' ','g','3','f'):
    case NMX_FCC(' ','l','p','e'): case NMX_FCC(' ','c','t','c'): case NMX_FCC(' ','r','c','x'):
    case NMX_FCC(' ','c','p','g'): case NMX_FCC(' ','c','a','p'): case NMX_FCC(' ','b','s','t'):
    case NMX_FCC(' ','p','2','l'): case NMX_FCC(' ','t','m','l'): case NMX_FCC(' ','p','r','s'):
    case NMX_FCC(' ','a','g','l'): case NMX_FCC('s','f','r','e'): case NMX_FCC('s','s','l','i'):
    case NMX_FCC(' ','m','i','n'): case NMX_FCC('g','n','p','s'): case NMX_FCC(' ','v','f','t'):
    case NMX_FCC(' ','d','g','s'): case NMX_FCC(' ','p','r','t'): case NMX_FCC(' ','p','r','g'):
    case NMX_FCC('g','s','l','i'): case NMX_FCC('g','f','r','e'):
        break;
    default:
        return 1;
    }
    if (!nmx_ag_mode_read) {
        nmx_ag_mode = nmx_xnu_nvram_int("meowxe3-agpm");
        nmx_ag_mode_read = 1;
    }
    if (nmx_ag_mode == 2)
        return 1;
    nmx_ag_last_attr = a;
    const uint32_t rpn = nmx_wb_rpn ? nmx_wb_rpn : 400, rp0 = nmx_wb_rp0 ? nmx_wb_rp0 : 2200;
    if (!set) {
        nmx_ag_gets++;
        nmx_ag_last_val = 0;
        uint64_t o;
        switch (a) {
        case NMX_FCC(' ','m','i','n'): o = rpn / 50u; break;
        case NMX_FCC('g','n','p','s'): o = (rp0 - rpn) / 50u + 1u; break;
        default: nmx_ag_unsup++; nmx_ag_dirty = 1; return -1;
        }
        if (out) *out = o;
        nmx_ag_kick();
        return 0;
    }
    nmx_ag_sets++;
    nmx_ag_last_val = v < 0x100000ull ? v : 0xffffffffull;    /* pointers (pcp/ctc/rcx/cpg) not shown */
    switch (a) {
    case NMX_FCC(' ','g','3','f'): nmx_ag_g3f = nmx_ag_mhz(v); break;
    case NMX_FCC(' ','g','2','f'): nmx_ag_g2f = nmx_ag_mhz(v); break;
    case NMX_FCC(' ','g','3','c'): nmx_ag_g3c = nmx_ag_mhz(v); break;
    case NMX_FCC(' ','g','c','f'): nmx_ag_gcf = nmx_ag_mhz(v); break;
    case NMX_FCC(' ','p','2','l'): nmx_ag_p2l = nmx_ag_mhz(v); break;
    case NMX_FCC(' ','c','a','p'):
        nmx_ag_cap = v <= 100 ? (uint32_t)v : 0;
        nmx_ag_capmhz = (v >= 1 && v < 100) ? rpn + (uint32_t)((rp0 - rpn) * v / 100u) : 0;
        break;
    case NMX_FCC(' ','b','s','t'): nmx_ag_bstn++; nmx_ag_boost = v != 0; break;
    case NMX_FCC(' ','t','m','l'): nmx_ag_tml++; break;
    default: break;      /* parameters for Intel's own DVFS (GuC SLPC does ours): accepted, counted */
    }
    nmx_ag_kick();
    return 0;
}
'''
s = s[:i] + NEW + s[j:]
s = rep(s, '''        nmx_wb_floor = want; nmx_wb_rp0 = rp0;
        nmx_wb_on = nmx_xnu_nvram_int("meowxe3-waitboost") != 2;
        wmb();
        nmx_wb_pc = pc;''', '''        nmx_wb_floor = want; nmx_wb_rp0 = rp0; nmx_wb_rpn = rpn;
        nmx_ag_cur_min = want; nmx_ag_cur_max = rp0;     /* 1.0.36: what the GuC has now */
        nmx_wb_on = nmx_xnu_nvram_int("meowxe3-waitboost") != 2;
        wmb();
        nmx_wb_pc = pc;
        nmx_ag_kick();                                    /* AGPM limits that arrived before the clocks were known */''')
s = rep(s, '    nmx_waitboost_put_hook = nmx_wb_put;\n', '    nmx_waitboost_put_hook = nmx_wb_put;\n    nmx_agpm_attr_hook = nmx_agpm_attr;                /* 1.0.36 AGPM */\n')
open(p, 'w').write(s)

p = X + '/xnu/nmx_fb.cpp'; s = load(p, '1035')
s = rep(s, 'extern "C" int nmx_xnu_nvram_int(const char *key);    /* xnu/nmx_kext.cpp */\n',
 'extern "C" int nmx_xnu_nvram_int(const char *key);    /* xnu/nmx_kext.cpp */\n'
 '/* 1.0.36 AGPM: set by override/xe/nmx_xe_module.c; 1 = not handled */\n'
 'extern "C" { int (*nmx_agpm_attr_hook)(uint32_t a, uint64_t v, int set, uint64_t *out) = nullptr; }\n'
 'static inline int nmx_agpm_attr(uint32_t a, uint64_t v, int set, uint64_t *out)\n'
 '{ int (*h)(uint32_t, uint64_t, int, uint64_t *) = nmx_agpm_attr_hook; return h ? h(a, v, set, out) : 1; }\n')
s = rep(s, '''        nmx_trace("publish: cb setAttribute", (long)attribute);
        if (attribute == kIOWindowServerActiveAttribute) return kIOReturnSuccess;''', '''        nmx_trace("publish: cb setAttribute", (long)attribute);
        if (attribute == kIOWindowServerActiveAttribute) return kIOReturnSuccess;
        {   /* MeowXE3 1.0.36: AppleGraphicsPowerManagement attributes -> GuC SLPC min/max */
            const int ag = nmx_agpm_attr((uint32_t)attribute, (uint64_t)value, 1, nullptr);
            if (ag == 0) return kIOReturnSuccess;
            if (ag < 0) return kIOReturnUnsupported;
        }''')
s = rep(s, '''        if (attribute == kIOHardwareCursorAttribute) {   /* MeowXE3 1.0.26 */''', '''        {   /* MeowXE3 1.0.36: AGPM queries */
            uint64_t o = 0;
            const int ag = nmx_agpm_attr((uint32_t)attribute, 0, 0, &o);
            if (ag == 0) { if (value) *value = (uintptr_t)o; return kIOReturnSuccess; }
            if (ag < 0) return kIOReturnUnsupported;
        }
        if (attribute == kIOHardwareCursorAttribute) {   /* MeowXE3 1.0.26 */''')
open(p, 'w').write(s)
print('p136 applied')
