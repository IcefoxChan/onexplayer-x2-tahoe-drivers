/*
 * X2CpuPM 0.3 (inert: knobs ignored, MSR dump of the calling CPU only): the X2's (Panther Lake, XCPM on a MacBookPro16,2 profile: HWP, EPP 0x80) CPU power knobs without
 * OpenCore. debug.x2cpupm_msr: per CPU IA32_PM_ENABLE (0x770), HWP_CAPABILITIES (0x771), HWP_REQUEST (0x774),
 * ENERGY_PERF_BIAS (0x1B0), PERF_STATUS (0x198). debug.x2cpupm_epp / debug.x2cpupm_min: -1 = leave XCPM's value, else a
 * timer (debug.x2cpupm_ms, default 20 ms) puts that EPP / minimum ratio into every CPU's HWP_REQUEST when it differs;
 * debug.x2cpupm_des: -1 = leave, 0 = HWP autonomous (no desired ratio), n = desired ratio n.
 * debug.x2cpupm_stats counts ticks and rewrites (how often XCPM wrote its own value back). Boot values: NVRAM
 * x2cpupm-epp, x2cpupm-min, x2cpupm-ms; NVRAM x2cpupm-off=1 = never touch anything.
 */
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <kern/thread_call.h>
#include <sys/sysctl.h>
#include <mach/mach_types.h>
extern "C" { int cpu_number(void); boolean_t ml_set_interrupts_enabled(boolean_t); }

static inline uint64_t rdmsr64(uint32_t m) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return ((uint64_t)hi << 32) | lo; }
static inline void wrmsr64(uint32_t m, uint64_t v) { __asm__ volatile("wrmsr" :: "c"(m), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }

#define NCPU 64
struct msrrow { uint64_t cpu, pm_enable, hwp_cap, hwp_req, epb, perf_status; };
static struct msrrow g_rows[NCPU];
static int g_epp = -1, g_min = -1, g_des = -1, g_ms = 20, g_off = 0, g_hwp = 0;
static volatile SInt32 g_ticks, g_rewrites;
static thread_call_t g_tc;
static volatile int g_stopping;

static void readAction(void *) {
    int c = cpu_number(); if (c < 0 || c >= NCPU) return;
    struct msrrow r; r.cpu = (uint64_t)c;
    r.pm_enable = rdmsr64(0x770);
    r.hwp_cap = (r.pm_enable & 1) ? rdmsr64(0x771) : 0;
    r.hwp_req = (r.pm_enable & 1) ? rdmsr64(0x774) : 0;
    r.epb = rdmsr64(0x1B0); r.perf_status = rdmsr64(0x198);
    g_rows[c] = r;
}
static void enforceAction(void *) {
    if (!(rdmsr64(0x770) & 1)) return;       /* 0.2: HWP is turned on by XCPM after this kext starts */
    g_hwp = 1;
    const int epp = g_epp, mn = g_min, des = g_des;
    uint64_t v = rdmsr64(0x774), n = v;
    if (des >= 0 && des <= 255) n = (n & ~(0xFFull << 16)) | ((uint64_t)des << 16);
    if (epp >= 0 && epp <= 255) n = (n & ~(0xFFull << 24)) | ((uint64_t)epp << 24);
    if (mn > 0 && mn <= 255) {
        uint64_t mx = (n >> 8) & 0xFF;
        uint64_t m = (uint64_t)mn; if (mx && m > mx) m = mx;
        if ((n & 0xFF) < m) n = (n & ~0xFFull) | m;
    }
    if (n != v) { wrmsr64(0x774, n); OSIncrementAtomic(&g_rewrites); }
}
static void tick(thread_call_param_t, thread_call_param_t) {
    if (g_stopping || g_off) return;
    if (g_epp < 0 && g_min <= 0 && g_des < 0) return;           /* nothing to hold: the timer stops until a knob is set */
    OSIncrementAtomic(&g_ticks);
    /* 0.3: no cross-CPU calls at all (0.2's 50 Hz mp_rendezvous_no_intrs hung the X2: NMIPI spinlock timeout) */
    uint64_t d; clock_interval_to_deadline(g_ms > 0 ? g_ms : 20, kMillisecondScale, &d);
    thread_call_enter_delayed(g_tc, d);
}
static void kick() { return;
 if (g_tc && !g_off && (g_epp >= 0 || g_min > 0 || g_des >= 0)) thread_call_enter(g_tc); }

static int sysMsr(struct sysctl_oid *, void *, int, struct sysctl_req *req) {
    bzero(g_rows, sizeof(g_rows));
    { boolean_t e = ml_set_interrupts_enabled(FALSE); readAction(nullptr); ml_set_interrupts_enabled(e); }   /* 0.3: this CPU only */
    return SYSCTL_OUT(req, g_rows, sizeof(g_rows));
}
static int sysKnob(struct sysctl_oid *oidp, void *arg1, int, struct sysctl_req *req) {
    int *p = (int *)arg1, v = *p;
    int err = sysctl_handle_int(oidp, &v, 0, req);
    if (err || !req->newptr) return err;
    if (p == &g_ms && (v < 5 || v > 1000)) return EINVAL;
    if ((p == &g_epp || p == &g_min || p == &g_des) && (v < -1 || v > 255)) return EINVAL;
    *p = v; kick();
    return 0;
}
static int sysStats(struct sysctl_oid *, void *, int, struct sysctl_req *req) {
    int64_t s[4] = { g_ticks, g_rewrites, g_hwp, g_off };
    return SYSCTL_OUT(req, s, sizeof(s));
}
SYSCTL_PROC(_debug, OID_AUTO, x2cpupm_msr, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED, 0, 0, sysMsr, "S", "");
SYSCTL_PROC(_debug, OID_AUTO, x2cpupm_epp, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &g_epp, 0, sysKnob, "I", "");
SYSCTL_PROC(_debug, OID_AUTO, x2cpupm_min, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &g_min, 0, sysKnob, "I", "");
SYSCTL_PROC(_debug, OID_AUTO, x2cpupm_des, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &g_des, 0, sysKnob, "I", "");
SYSCTL_PROC(_debug, OID_AUTO, x2cpupm_ms, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &g_ms, 0, sysKnob, "I", "");
SYSCTL_PROC(_debug, OID_AUTO, x2cpupm_stats, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED, 0, 0, sysStats, "S", "");

static int nvramInt(const char *key, int dflt) {
    IORegistryEntry *o = IORegistryEntry::fromPath("/options", gIODTPlane);
    if (!o) return dflt;
    int v = dflt;
    if (OSData *d = OSDynamicCast(OSData, o->getProperty(key))) {
        char b[16]; unsigned n = d->getLength() < 15 ? d->getLength() : 15;
        memcpy(b, d->getBytesNoCopy(), n); b[n] = 0;
        int s = 1, x = 0, any = 0; const char *q = b; if (*q == '-') { s = -1; q++; }
        if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) { q += 2; for (; *q; q++) { int h = (*q >= '0' && *q <= '9') ? *q - '0' : (*q >= 'a' && *q <= 'f') ? *q - 'a' + 10 : (*q >= 'A' && *q <= 'F') ? *q - 'A' + 10 : -1; if (h < 0) break; x = x * 16 + h; any = 1; } }
        else for (; *q >= '0' && *q <= '9'; q++) { x = x * 10 + (*q - '0'); any = 1; }
        if (any) v = s * x;
    }
    o->release();
    return v;
}

class X2CpuPM : public IOService {
    OSDeclareDefaultStructors(X2CpuPM)
public:
    bool start(IOService *provider) override {
        if (!IOService::start(provider)) return false;
        g_off = nvramInt("x2cpupm-off", 0) == 1;
        g_epp = nvramInt("x2cpupm-epp", -1);
        g_min = nvramInt("x2cpupm-min", -1);
        g_des = nvramInt("x2cpupm-des", -1); if (g_des < -1 || g_des > 255) g_des = -1;
        g_ms = nvramInt("x2cpupm-ms", 20); if (g_ms < 5 || g_ms > 1000) g_ms = 20;
        if (g_epp < -1 || g_epp > 255) g_epp = -1;
        if (g_min < -1 || g_min > 255) g_min = -1;
        g_hwp = (rdmsr64(0x770) & 1) != 0;
        sysctl_register_oid(&sysctl__debug_x2cpupm_msr);
        sysctl_register_oid(&sysctl__debug_x2cpupm_epp);
        sysctl_register_oid(&sysctl__debug_x2cpupm_min);
        sysctl_register_oid(&sysctl__debug_x2cpupm_des);
        sysctl_register_oid(&sysctl__debug_x2cpupm_ms);
        sysctl_register_oid(&sysctl__debug_x2cpupm_stats);
        g_tc = thread_call_allocate(tick, nullptr);
        IOLog("X2CpuPM 0.3 (inert): HWP %s at start, epp %d, min %d, des %d, every %d ms%s\n", g_hwp ? "on" : "off", g_epp, g_min, g_des, g_ms, g_off ? " (x2cpupm-off=1: inactive)" : "");
        kick();
        registerService();
        return true;
    }
    void stop(IOService *provider) override {
        g_stopping = 1;
        if (g_tc) { thread_call_cancel(g_tc); IOSleep(1100); thread_call_free(g_tc); g_tc = nullptr; }
        sysctl_unregister_oid(&sysctl__debug_x2cpupm_msr);
        sysctl_unregister_oid(&sysctl__debug_x2cpupm_epp);
        sysctl_unregister_oid(&sysctl__debug_x2cpupm_min);
        sysctl_unregister_oid(&sysctl__debug_x2cpupm_des);
        sysctl_unregister_oid(&sysctl__debug_x2cpupm_ms);
        sysctl_unregister_oid(&sysctl__debug_x2cpupm_stats);
        IOService::stop(provider);
    }
};
OSDefineMetaClassAndStructors(X2CpuPM, IOService)

