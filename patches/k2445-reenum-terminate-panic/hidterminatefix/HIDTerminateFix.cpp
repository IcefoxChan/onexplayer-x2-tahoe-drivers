//
//  HIDTerminateFix.cpp  (JOJ-43, ONEXPLAYER X2 / macOS 26 Tahoe)
//
//  IOHIDDevice::willTerminate / didTerminate lock _reserved->eventSource unconditionally. When an IOHIDDevice is
//  terminated before IOHIDDevice::start stored its event source (K2445 USB re-enumeration / shutdown), the
//  terminate thread faults in IOEventSource::closeGate (CR2 0x30 / 0x31 / 0x48). This Lilu plugin wraps both
//  methods globally: an object whose _reserved or eventSource is not a kernel pointer goes to IOService's
//  implementation instead, and the intercept (class, provider class, raw pointers) is exposed via the read-only
//  sysctl debug.hidtermfix. No heap allocation and no IOLog in the hooks.
//
#include <Headers/plugin_start.hpp>
#include <Headers/kern_api.hpp>
#include <Headers/kern_patcher.hpp>
#include <IOKit/IOService.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <sys/sysctl.h>

// 1.0.1: OSDynamicCast(IOHIDDevice) before touching this+0xc8 (1.0.0 faulted reading a non-IOHIDDevice field, CR2 0xffffff94fc3e1010);
// every intercept records tag, vptr and caller.

extern "C" bool htf_lnk_willTerminate(IOService *, IOService *, IOOptionBits) __asm("__ZN11IOHIDDevice13willTerminateEP9IOServicej");
extern "C" bool htf_lnk_didTerminate(IOService *, IOService *, IOOptionBits, bool *) __asm("__ZN11IOHIDDevice12didTerminateEP9IOServicejPb");

static const char *kSymWill = "__ZN11IOHIDDevice13willTerminateEP9IOServicej";
static const char *kSymDid  = "__ZN11IOHIDDevice12didTerminateEP9IOServicejPb";
static const uintptr_t kKernMin = 0xffffff8000000000ULL;

static mach_vm_address_t orgWill {0}, orgDid {0};
static mach_vm_address_t solvedWill {0}, solvedDid {0};
static const char *routeMode = "not-run";
static int routeOk = 0;
static uint32_t cntWill {0}, cntDid {0}, cntHits {0};

struct HtfEntry {
	uint32_t n;
	char hook;
	const char *tag;
	char cls[48];
	char pcls[48];
	uintptr_t that, prov, res, es, vptr, ret;
};
static constexpr uint32_t kEntries = 12;
static HtfEntry entries[kEntries];

extern "C" bool htf_IOService_willTerminate(IOService *, IOService *, IOOptionBits) __asm("__ZN9IOService13willTerminateEPS_j");
extern "C" bool htf_IOService_didTerminate(IOService *, IOService *, IOOptionBits, bool *) __asm("__ZN9IOService12didTerminateEPS_jPb");

// 0 = valid IOHIDDevice with live event source, else tag
static const char *htfCheck(IOService *that, uintptr_t &res, uintptr_t &es) {
	res = 0; es = 0;
	if ((uintptr_t)that < kKernMin) return "bad-this";
	if (!OSDynamicCast(IOHIDDevice, that)) return "non-hid";
	res = __atomic_load_n((const uintptr_t *)((uintptr_t)that + 0xc8), __ATOMIC_ACQUIRE);
	if (res < kKernMin) return "bad-res";
	es = __atomic_load_n((const uintptr_t *)(res + 0x48), __ATOMIC_ACQUIRE);
	if (es < kKernMin) return "bad-es";
	return nullptr;
}

static void htfRecord(char hook, const char *tag, IOService *that, IOService *provider, uintptr_t res, uintptr_t es, uintptr_t ret) {
	uint32_t n = __atomic_add_fetch(&cntHits, 1, __ATOMIC_SEQ_CST);
	HtfEntry &e = entries[(n - 1) % kEntries];
	__atomic_store_n(&e.n, 0, __ATOMIC_RELEASE);
	e.hook = hook; e.tag = tag;
	const OSMetaClass *mc = ((uintptr_t)that >= kKernMin) ? that->getMetaClass() : nullptr;
	strlcpy(e.cls, mc ? mc->getClassName() : "?", sizeof(e.cls));
	const OSMetaClass *pmc = ((uintptr_t)provider >= kKernMin) ? provider->getMetaClass() : nullptr;
	strlcpy(e.pcls, provider ? (pmc ? pmc->getClassName() : "?") : "null", sizeof(e.pcls));
	e.that = (uintptr_t)that; e.prov = (uintptr_t)provider; e.res = res; e.es = es;
	e.vptr = ((uintptr_t)that >= kKernMin) ? *(const uintptr_t *)that : 0;
	e.ret = ret;
	__atomic_store_n(&e.n, n, __ATOMIC_RELEASE);
}

static bool htfWill(IOService *that, IOService *provider, IOOptionBits options) {
	__atomic_add_fetch(&cntWill, 1, __ATOMIC_RELAXED);
	uintptr_t res, es;
	const char *tag = htfCheck(that, res, es);
	if (!tag)
		return FunctionCast(htfWill, orgWill)(that, provider, options);
	htfRecord('W', tag, that, provider, res, es, (uintptr_t)__builtin_return_address(0));
	return htf_IOService_willTerminate(that, provider, options);
}

static bool htfDid(IOService *that, IOService *provider, IOOptionBits options, bool *defer) {
	__atomic_add_fetch(&cntDid, 1, __ATOMIC_RELAXED);
	uintptr_t res, es;
	const char *tag = htfCheck(that, res, es);
	if (!tag)
		return FunctionCast(htfDid, orgDid)(that, provider, options, defer);
	htfRecord('D', tag, that, provider, res, es, (uintptr_t)__builtin_return_address(0));
	return htf_IOService_didTerminate(that, provider, options, defer);
}

static int htfSysctl(struct sysctl_oid *, void *, int, struct sysctl_req *req) {
	char out[3600];
	size_t len = 0;
	auto app = [&](const char *fmt, auto... a) {
		if (len < sizeof(out) - 1) {
			int w = snprintf(out + len, sizeof(out) - len, fmt, a...);
			if (w > 0) len += (size_t)w;
			if (len >= sizeof(out)) len = sizeof(out) - 1;
		}
	};
	uint32_t hits = __atomic_load_n(&cntHits, __ATOMIC_ACQUIRE);
	app("v=%s mode=%s ok=%d will=0x%llx did=0x%llx orgWill=0x%llx orgDid=0x%llx calls will=%u did=%u hits=%u",
		xStringify(MODULE_VERSION), routeMode, routeOk, (unsigned long long)(uintptr_t)&htf_lnk_willTerminate,
		(unsigned long long)(uintptr_t)&htf_lnk_didTerminate, (unsigned long long)orgWill, (unsigned long long)orgDid,
		__atomic_load_n(&cntWill, __ATOMIC_RELAXED), __atomic_load_n(&cntDid, __ATOMIC_RELAXED), hits);
	for (uint32_t i = 0; i < kEntries; i++) {
		const HtfEntry &e = entries[i];
		uint32_t n = __atomic_load_n(&e.n, __ATOMIC_ACQUIRE);
		if (!n) continue;
		app("\n#%u %s %s this=%s@0x%llx provider=%s@0x%llx res=0x%llx es=0x%llx vptr=0x%llx ret=0x%llx", n, e.hook == 'W' ? "will" : "did",
			e.tag, e.cls, (unsigned long long)e.that, e.pcls, (unsigned long long)e.prov, (unsigned long long)e.res, (unsigned long long)e.es,
			(unsigned long long)e.vptr, (unsigned long long)e.ret);
	}
	return SYSCTL_OUT(req, out, len + 1);
}

SYSCTL_PROC(_debug, OID_AUTO, hidtermfix, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, htfSysctl, "A", "JOJ-43 IOHIDDevice terminate guard");

static void htfPatcherLoaded(void *, KernelPatcher &patcher) {
	solvedWill = patcher.solveSymbol(KernelPatcher::KernelID, kSymWill);
	patcher.clearError();
	solvedDid = patcher.solveSymbol(KernelPatcher::KernelID, kSymDid);
	patcher.clearError();
	mach_vm_address_t lnkWill = (mach_vm_address_t)(uintptr_t)&htf_lnk_willTerminate;
	mach_vm_address_t lnkDid = (mach_vm_address_t)(uintptr_t)&htf_lnk_didTerminate;
	if (solvedWill && solvedDid && (solvedWill != lnkWill || solvedDid != lnkDid)) {
		routeMode = "mismatch-skipped";
		return;
	}
	KernelPatcher::RouteRequest reqs[] {
		{kSymWill, htfWill, orgWill},
		{kSymDid, htfDid, orgDid},
	};
	routeMode = (solvedWill && solvedDid) ? "symbol" : "linked";
	reqs[0].symbol = nullptr; reqs[0].from = lnkWill;
	reqs[1].symbol = nullptr; reqs[1].from = lnkDid;
	routeOk = patcher.routeMultiple(KernelPatcher::KernelID, reqs, arrsize(reqs)) ? 1 : -1;
	if (routeOk < 0) patcher.clearError();
}

static void htfStart() {
	sysctl_register_oid(&sysctl__debug_hidtermfix);
	lilu.onPatcherLoadForce(htfPatcherLoaded);
}

static const char *bootargOff[] {"-htfoff"};
static const char *bootargDebug[] {"-htfdbg"};
static const char *bootargBeta[] {"-htfbeta"};

PluginConfiguration ADDPR(config) {
	xStringify(PRODUCT_NAME),
	parseModuleVersion(xStringify(MODULE_VERSION)),
	LiluAPI::AllowNormal | LiluAPI::AllowInstallerRecovery | LiluAPI::AllowSafeMode,
	bootargOff, arrsize(bootargOff),
	bootargDebug, arrsize(bootargDebug),
	bootargBeta, arrsize(bootargBeta),
	KernelVersion::ElCapitan,
	KernelVersion::Tahoe,
	htfStart
};
