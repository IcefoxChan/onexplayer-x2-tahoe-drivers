// MeowNPU Milestone-1: read-only probe of Intel Panther Lake NPU (pci8086,b03e, vpu_50xx)
// Offsets: Linux drivers/accel/ivpu/ivpu_hw_btrs_reg.h (BTRS LNL gen, BAR4 = REGB), ivpu_hw_ip_reg.h (BAR0 = REGV)
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/OSByteOrder.h>

#define LOGN(fmt, ...) IOLog("MeowNPU: " fmt "\n", ##__VA_ARGS__)

class MeowNPU : public IOService {
    OSDeclareDefaultStructors(MeowNPU)
public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
private:
    IOPCIDevice *pci = nullptr;
    IOMemoryMap *regv = nullptr, *regb = nullptr;
    UInt16 origCmd = 0;
};
OSDefineMetaClassAndStructors(MeowNPU, IOService)

struct RegDesc { UInt32 off; const char *name; };
static const RegDesc kBtrs[] = {
    {0x000, "BTRS_LNL_INTERRUPT_STAT"}, {0x004, "BTRS_LNL_LOCAL_INT_MASK"}, {0x008, "BTRS_LNL_GLOBAL_INT_MASK"},
    {0x00c, "BTRS_LNL_HM_ATS"}, {0x010, "BTRS_LNL_ATS_ERR_LOG1"}, {0x01c, "BTRS_LNL_CFI0_ERR_LOG"},
    {0x070, "BTRS_LNL_PCODE_MAILBOX_STATUS"}, {0x074, "BTRS_LNL_PCODE_MAILBOX_SHADOW"},
    {0x130, "BTRS_LNL_WP_REQ_PAYLOAD0"}, {0x134, "BTRS_LNL_WP_REQ_PAYLOAD1"}, {0x138, "BTRS_LNL_WP_REQ_PAYLOAD2"},
    {0x13c, "BTRS_LNL_WP_REQ_CMD"}, {0x148, "BTRS_LNL_PLL_FREQ"}, {0x14c, "BTRS_LNL_CDYN"},
    {0x150, "BTRS_LNL_TILE_FUSE"}, {0x154, "BTRS_LNL_VPU_STATUS"}, {0x160, "BTRS_LNL_IP_RESET"},
    {0x164, "BTRS_LNL_D0I3_CONTROL"}, {0x168, "BTRS_LNL_TELEMETRY_OFFSET"}, {0x16c, "BTRS_LNL_TELEMETRY_SIZE"},
    {0x170, "BTRS_LNL_TELEMETRY_ENABLE"}, {0x174, "BTRS_LNL_FMIN_FUSE"}, {0x178, "BTRS_LNL_FMAX_FUSE"},
};
// Always-on / host-SS registers in BAR0; only read when ReadREGV=true in personality.
static const RegDesc kIp[] = {
    {0x00080, "HOST_SS_CPR_CLK_EN"}, {0x00090, "HOST_SS_CPR_RST_EN"}, {0x00108, "HOST_SS_HW_VERSION"},
    {0x0010c, "HOST_SS_SW_VERSION"}, {0x3002c, "HOST_SS_AON_PWR_ISLAND_STATUS0"},
    {0x3006c, "HOST_SS_AON_PWR_ISLAND_STATUS_DLY"}, {0x30200, "HOST_SS_AON_VPU_IDLE_GEN"},
};

bool MeowNPU::start(IOService *provider) {
    if (!IOService::start(provider)) return false;
    pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci) return false;
    pci->retain();
    UInt32 id = pci->configRead32(0x00);
    UInt8 rev = pci->configRead8(0x08);
    UInt32 cls = pci->configRead32(0x08) >> 8;
    origCmd = pci->configRead16(0x04);
    UInt8 pmcap = 0; UInt16 pmcsr = 0xffff;
    if (pci->findPCICapability(kIOPCIPowerManagementCapability, &pmcap)) pmcsr = pci->configRead16(pmcap + 4);
    LOGN("M1 probe: id=0x%08x rev=0x%02x class=0x%06x cmd=0x%04x pmcap=0x%02x pmcsr=0x%04x (D%u)",
         id, rev, cls, origCmd, pmcap, pmcsr, pmcsr & 3);
    if (id != 0xb03e8086) { LOGN("unexpected id, abort"); pci->release(); pci = nullptr; return false; }
    if (pmcap && (pmcsr & 3) != 0) { LOGN("device not in D0, refusing MMIO reads"); pci->release(); pci = nullptr; return false; }

    pci->setMemoryEnable(true);
    pci->setBusMasterEnable(true);
    LOGN("cmd after enable=0x%04x", pci->configRead16(0x04));

    regv = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    regb = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress4);
    if (!regv || !regb) { LOGN("BAR map failed regv=%p regb=%p", regv, regb); stop(provider); return false; }
    LOGN("BAR0 phys=0x%llx len=0x%llx  BAR4 phys=0x%llx len=0x%llx",
         (unsigned long long)regv->getPhysicalAddress(), (unsigned long long)regv->getLength(),
         (unsigned long long)regb->getPhysicalAddress(), (unsigned long long)regb->getLength());

    volatile UInt32 *b = (volatile UInt32 *)regb->getVirtualAddress();
    UInt32 st = 0, fuse = 0, fmin = 0, fmax = 0, pll = 0;
    for (unsigned i = 0; i < sizeof(kBtrs)/sizeof(kBtrs[0]); i++) {
        UInt32 v = b[kBtrs[i].off / 4];
        LOGN("REGB[0x%03x] %-30s = 0x%08x", kBtrs[i].off, kBtrs[i].name, v);
        setProperty(kBtrs[i].name, v, 32);
        if (kBtrs[i].off == 0x154) st = v; if (kBtrs[i].off == 0x150) fuse = v;
        if (kBtrs[i].off == 0x174) fmin = v; if (kBtrs[i].off == 0x178) fmax = v; if (kBtrs[i].off == 0x148) pll = v;
    }
    LOGN("decode: VPU_STATUS ready=%u idle=%u dpu_idle=%u clk_own=%u pwr_own=%u platform=%u | TILE_FUSE valid=%u config=0x%x | FMIN min=%u pn=%u FMAX max=%u (x50MHz) | PLL ratio=%u",
         st & 1, (st >> 1) & 1, (st >> 2) & 1, (st >> 6) & 1, (st >> 7) & 1, st >> 29,
         fuse & 1, (fuse >> 1) & 0x7f, fmin & 0xff, (fmin >> 8) & 0xff, fmax & 0xff, pll & 0xffff);

    OSBoolean *rv = OSDynamicCast(OSBoolean, getProperty("ReadREGV"));
    if (rv && rv->isTrue()) {
        volatile UInt32 *v = (volatile UInt32 *)regv->getVirtualAddress();
        for (unsigned i = 0; i < sizeof(kIp)/sizeof(kIp[0]); i++) {
            UInt32 x = v[kIp[i].off / 4];
            LOGN("REGV[0x%05x] %-34s = 0x%08x", kIp[i].off, kIp[i].name, x);
            setProperty(kIp[i].name, x, 32);
        }
    } else LOGN("REGV (BAR0) reads skipped (ReadREGV=false; IP not powered before WP request)");
    LOGN("M1 done; idle, no DMA, no IRQ registered");
    registerService();
    return true;
}

void MeowNPU::stop(IOService *provider) {
    OSSafeReleaseNULL(regv);
    OSSafeReleaseNULL(regb);
    if (pci) {
        pci->configWrite16(0x04, origCmd);
        LOGN("stop: cmd restored to 0x%04x (now 0x%04x), BARs unmapped", origCmd, pci->configRead16(0x04));
        OSSafeReleaseNULL(pci);
    }
    IOService::stop(provider);
}
