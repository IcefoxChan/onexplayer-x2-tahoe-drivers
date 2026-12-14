// MeowNPU Milestone-2: Intel Panther Lake NPU (pci8086,b03e, vpu_50xx / NPU5010) bring-up for macOS (x86_64 xnu)
// Port of Linux drivers/accel/ivpu (LNL buttress + 40xx/50xx IP path). GPL-2.0 (derived from ivpu).
// SAFETY DESIGN: start() only maps BARs and reads fuses. Nothing is powered or DMA-enabled until userspace
// explicitly runs "meownpu-ctl boot <fw>". A failed boot cannot affect system boot.
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOCommandGate.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/OSAtomic.h>
#include <kern/clock.h>
#include "linux_compat.h"
#include "ivpu_hw_btrs_reg.h"
#include "ivpu_hw_ip_reg.h"
#include "vpu_boot_api.h"
#include "vpu_jsm_api.h"
#include "meownpu_uc.h"

#define LOGN(fmt, ...) IOLog("MeowNPU: " fmt "\n", ##__VA_ARGS__)

// ---- constants from ivpu_*.c ----
#define PLL_CDYN_DEFAULT 0x80
#define PLL_EPP_DEFAULT 0x80
#define PLL_PROFILING_FREQ_DEFAULT 38400000
#define PLL_TIMEOUT_US (1500 * 1000)
#define TIMEOUT_US (150 * 1000)
#define WEIGHTS_DEFAULT 0xf711f711u
#define WEIGHTS_ATS_DEFAULT 0x0000f711u
#define PWR_ISLAND_TIMEOUT_US (5 * 1000)
#define MMU_REG_TIMEOUT_US (100 * 1000)
#define MMU_QUEUE_TIMEOUT_US (1000 * 1000)
#define BOOT_TIMEOUT_MS 1000
#define IPC_TIMEOUT_MS 500
#ifndef VPU_IPC_CHAN_GEN_CMD
#define VPU_IPC_CHAN_GEN_CMD 10
#endif
#define D0I3_MSG_TIMEOUT_MS 500
#ifndef VPU_IPC_CHAN_JOB_RET
#define VPU_IPC_CHAN_JOB_RET 11
#endif
#define USER_SSID MEOWNPU_USER_SSID
#define USER_DB_ID 1
#define kMaxUbo 256
#define ITF_FIREWALL_VIOLATION_MASK ((REG_FLD(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, CSS_ROM_CMX)) | (REG_FLD(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, CSS_DBG)) | (REG_FLD(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, CSS_CTRL)) | (REG_FLD(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, DEC400)) | (REG_FLD(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, MSS_NCE)) | (REG_FLD(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, MSS_MBI)) | (REG_FLD(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, MSS_MBI_CMX)))
#define ICB_0_IRQ_MASK ((REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_0, HOST_IPC_FIFO_INT)) | (REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_0, MMU_IRQ_0_INT)) | (REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_0, MMU_IRQ_1_INT)) | (REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_0, MMU_IRQ_2_INT)) | (REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_0, NOC_FIREWALL_INT)) | (REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_0, CPU_INT_REDIRECT_0_INT)) | (REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_0, CPU_INT_REDIRECT_1_INT)))
#define ICB_1_IRQ_MASK ((REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_1, CPU_INT_REDIRECT_2_INT)) | (REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_1, CPU_INT_REDIRECT_3_INT)) | (REG_FLD(VPU_37XX_HOST_SS_ICB_STATUS_1, CPU_INT_REDIRECT_4_INT)))
#define ICB_0_1_IRQ_MASK ((((u64)ICB_1_IRQ_MASK) << 32) | ICB_0_IRQ_MASK)
#define BTRS_LNL_IRQ_MASK ((REG_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, ATS_ERR)) | (REG_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, CFI0_ERR)) | (REG_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, CFI1_ERR)) | (REG_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, IMR0_ERR)) | (REG_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, IMR1_ERR)) | (REG_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, SURV_ERR)))
// MMU (ivpu_mmu.c)
#define IVPU_MMU_REG_CR0 0x00200020u
#define IVPU_MMU_REG_CR0ACK 0x00200024u
#define IVPU_MMU_REG_CR0_ATSCHK_MASK BIT(4)
#define IVPU_MMU_REG_CR0_CMDQEN_MASK BIT(3)
#define IVPU_MMU_REG_CR0_EVTQEN_MASK BIT(2)
#define IVPU_MMU_REG_CR0_SMMUEN_MASK BIT(0)
#define IVPU_MMU_REG_CR1 0x00200028u
#define IVPU_MMU_REG_IRQ_CTRL 0x00200050u
#define IVPU_MMU_REG_IRQ_CTRLACK 0x00200054u
#define IVPU_MMU_REG_GERROR 0x00200060u
#define IVPU_MMU_REG_STRTAB_BASE 0x00200080u
#define IVPU_MMU_REG_STRTAB_BASE_CFG 0x00200088u
#define IVPU_MMU_REG_CMDQ_BASE 0x00200090u
#define IVPU_MMU_REG_CMDQ_PROD 0x00200098u
#define IVPU_MMU_REG_CMDQ_CONS 0x0020009cu
#define IVPU_MMU_REG_CMDQ_CONS_VAL_MASK GENMASK(23, 0)
#define IVPU_MMU_REG_CMDQ_CONS_ERR_MASK GENMASK(30, 24)
#define IVPU_MMU_REG_EVTQ_BASE 0x002000a0u
#define IVPU_MMU_REG_EVTQ_PROD_SEC (0x002000a8u + SZ_64K)
#define IVPU_MMU_REG_EVTQ_CONS_SEC (0x002000acu + SZ_64K)
#define IVPU_MMU_CDTAB_ENT_SIZE 64
#define IVPU_MMU_CDTAB_ENT_COUNT_LOG2 8
#define IVPU_MMU_CDTAB_ENT_COUNT (1u << IVPU_MMU_CDTAB_ENT_COUNT_LOG2)
#define IVPU_MMU_STRTAB_ENT_SIZE 64
#define IVPU_MMU_STRTAB_ENT_COUNT 4
#define IVPU_MMU_STRTAB_CFG_LOG2SIZE 2
#define IVPU_MMU_Q_COUNT_LOG2 4
#define IVPU_MMU_Q_COUNT (1u << IVPU_MMU_Q_COUNT_LOG2)
#define IVPU_MMU_Q_WRAP_MASK GENMASK(IVPU_MMU_Q_COUNT_LOG2, 0)
#define IVPU_MMU_Q_IDX(v) ((v) & (IVPU_MMU_Q_COUNT - 1))
#define IVPU_MMU_Q_WRP(v) ((v) & IVPU_MMU_Q_COUNT)
#define IVPU_MMU_CMDQ_CMD_SIZE 16
#define IVPU_MMU_CMDQ_SIZE (IVPU_MMU_Q_COUNT * IVPU_MMU_CMDQ_CMD_SIZE)
#define IVPU_MMU_EVTQ_SIZE (IVPU_MMU_Q_COUNT * 32)
#define IVPU_MMU_CMD_OPCODE GENMASK(7, 0)
#define IVPU_MMU_CMD_CFGI_1_RANGE GENMASK(4, 0)
#define CMD_CFGI_ALL 0x4
#define CMD_TLBI_NSNH_ALL 0x30
#define CMD_SYNC 0x46
#define IVPU_MMU_Q_BASE_RWA BIT(62)
#define IVPU_MMU_Q_BASE_ADDR_MASK GENMASK_ULL(51, 5)
#define IVPU_MMU_STRTAB_BASE_RA BIT(62)
#define IVPU_MMU_STRTAB_BASE_ADDR_MASK GENMASK_ULL(51, 6)
#define IVPU_MMU_IRQ_EVTQ_EN BIT(2)
#define IVPU_MMU_IRQ_GERROR_EN BIT(0)
#define IVPU_MMU_CR1_TABLE_SH GENMASK(11, 10)
#define IVPU_MMU_CR1_TABLE_OC GENMASK(9, 8)
#define IVPU_MMU_CR1_TABLE_IC GENMASK(7, 6)
#define IVPU_MMU_CR1_QUEUE_SH GENMASK(5, 4)
#define IVPU_MMU_CR1_QUEUE_OC GENMASK(3, 2)
#define IVPU_MMU_CR1_QUEUE_IC GENMASK(1, 0)
#define IVPU_MMU_CACHE_NC 0
#define IVPU_MMU_CACHE_WB 1
#define IVPU_MMU_SH_NSH 0
#define IVPU_MMU_SH_ISH 3
#define IVPU_MMU_CD_0_TCR_T0SZ GENMASK_ULL(5, 0)
#define IVPU_MMU_CD_0_TCR_IPS GENMASK_ULL(34, 32)
#define IVPU_MMU_CD_0_TCR_EPD1 BIT_ULL(30)
#define IVPU_MMU_CD_0_V BIT(31)
#define IVPU_MMU_CD_0_AA64 BIT_ULL(41)
#define IVPU_MMU_CD_0_R BIT_ULL(45)
#define IVPU_MMU_CD_0_A BIT_ULL(46)
#define IVPU_MMU_CD_0_ASET BIT_ULL(47)
#define IVPU_MMU_CD_0_ASID GENMASK_ULL(63, 48)
#define IVPU_MMU_T0SZ_48BIT 16
#define IVPU_MMU_IPS_48BIT 5
#define IVPU_MMU_CD_1_TTB0_MASK GENMASK_ULL(51, 4)
#define IVPU_MMU_STE_0_S1CDMAX GENMASK_ULL(63, 59)
#define IVPU_MMU_STE_0_S1FMT GENMASK_ULL(5, 4)
#define IVPU_MMU_STE_0_CFG_S1_TRANS 5
#define IVPU_MMU_STE_0_CFG GENMASK_ULL(3, 1)
#define IVPU_MMU_STE_0_S1CTXPTR_MASK GENMASK_ULL(51, 6)
#define IVPU_MMU_STE_0_V BIT(0)
#define IVPU_MMU_STE_1_CONT GENMASK_ULL(16, 13)
#define IVPU_MMU_STE_1_STRW GENMASK_ULL(31, 30)
#define IVPU_MMU_STE_1_PRIVCFG GENMASK_ULL(49, 48)
#define IVPU_MMU_STE_1_PRIVCFG_UNPRIV 2ul
#define IVPU_MMU_STE_1_INSTCFG GENMASK_ULL(51, 50)
#define IVPU_MMU_STE_1_INSTCFG_DATA 2ul
#define IVPU_MMU_STE_1_MEV BIT(19)
#define IVPU_MMU_STE_1_S1STALLD BIT(27)
#define IVPU_MMU_STE_1_S1CIR GENMASK_ULL(3, 2)
#define IVPU_MMU_STE_1_S1COR GENMASK_ULL(5, 4)
#define IVPU_MMU_STE_1_S1CSH GENMASK_ULL(7, 6)
#define IVPU_MMU_STE_1_S1DSS GENMASK_ULL(1, 0)
// page tables (ivpu_mmu_context.c)
#define PGD_IDX(va) (((va) >> 39) & 0x1ff)
#define PUD_IDX(va) (((va) >> 30) & 0x1ff)
#define PMD_IDX(va) (((va) >> 21) & 0x1ff)
#define PTE_IDX(va) (((va) >> 12) & 0x1ff)
#define ENTRY_FLAG_NG BIT(11)
#define ENTRY_FLAG_AF BIT(10)
#define ENTRY_FLAG_RO BIT(7)
#define ENTRY_FLAG_USER BIT(6)
#define ENTRY_VALID (BIT(1) | BIT(0))
#define ENTRY_MAPPED (ENTRY_FLAG_AF | ENTRY_FLAG_USER | ENTRY_FLAG_NG | ENTRY_VALID)
// fw / ipc
#define FW_VERSION_HEADER_SIZE SZ_4K
#define FW_FILE_IMAGE_OFFSET (VPU_FW_HEADER_SIZE + FW_VERSION_HEADER_SIZE)
#define WATCHDOG_MSS_REDIRECT 32
#define WATCHDOG_NCE_REDIRECT 33
#define IVPU_IPC_CHAN_BOOT_MSG 0x3ff
#define IVPU_IPC_BOOT_MSG_DATA_ADDR 0x424f4f54
#define IVPU_IPC_HDR_FREE 0
#define IVPU_IPC_HDR_ALLOCATED 1
#define RANGE_RUNTIME_START 0x80000000ull
#define RANGE_RUNTIME_SIZE SZ_64M
#define RANGE_GLOBAL_START 0x90000000ull
#define RANGE_GLOBAL_SIZE SZ_256M
#define RANGE_SHAVE_START 0x80000000ull
#define SHAVE_NN_VA 0x84000000ull   /* inside shave range, right after the 64M runtime window */
#define MAX_FW_FILE (16u << 20)

struct ivpu_ipc_hdr { u32 data_addr; u32 data_size; u16 channel; u8 src_node; u8 dst_node; u8 status; } __packed __aligned(64);
struct ivpu_ipc_tx_buf { struct ivpu_ipc_hdr ipc; struct vpu_jsm_msg jsm; };

struct NpuBo { IOBufferMemoryDescriptor *md; u8 *va; u64 size; u64 vpu; };

class MeowNPU : public IOService {
    OSDeclareDefaultStructors(MeowNPU)
public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type, IOUserClient **handler) override;
    IOReturn cmdBoot(mach_vm_address_t uaddr, u64 len, task_t task);
    IOReturn cmdPing(MeowNPUPing *out);
    IOReturn cmdSleep();
    void cmdStatus(MeowNPUStatus *st);
    IOReturn quiesce();
    IOReturn cmdSleepWarm();
    IOReturn cmdWake();
    u64 warmEntry = 0; u64 lastWakeNs = 0, lastSleepWarmNs = 0, warmSleepAtNs = 0; u32 warmCount = 0;
    IOReturn boAlloc(u64 size, u32 type, u64 *handle, u64 *vpu);
    IOReturn boFreeAll();
    IOReturn submit(u64 cmdVpu, u64 *jobId);
    IOReturn jobWait(u32 jobId, u32 timeoutUs, u64 *status, u64 *waitNs, u64 *evtq);
    IOMemoryDescriptor *boMemory(u32 handle);
    void *boClient = nullptr;
    u32 sleepFlags = 0; // kMeowFlagSleep* (test switches, default 0)
    void systemWillShutdown(IOOptionBits specifier) override;
    IOReturn setPowerState(unsigned long state, IOService *dev) override;
    IOCommandGate *gate = nullptr;
private:
    IOPCIDevice *pci = nullptr;
    IOMemoryMap *mapV = nullptr, *mapB = nullptr;
    volatile u8 *regv = nullptr, *regb = nullptr;
    IOWorkLoop *wl = nullptr;
    IOInterruptEventSource *irq = nullptr;
    u16 origCmd = 0;
    u32 state = kMeowStateOff, errStage = 0, errCode = 0, irqCount = 0, bootCount = 0, reqId = 0;
    u64 lastBootNs = 0, lastPingNs = 0, lastHb = 0;
    char fwVersion[96] = {0};
    u8 minRatio = 0, pnRatio = 0, maxRatio = 0; u32 tileFuse = 0;
    // memory
    NpuBo cdtab{}, strtab{}, cmdq{}, evtq{}, bp{}, fwver{}, fwmem{}, logCrit{}, logVerb{}, shaveNN{}, ipcTx{}, ipcRx{};
    enum { kMaxPt = 160 };
    NpuBo pt[kMaxPt]{}; u32 ptCount = 0;
    NpuBo *gPgd = nullptr, *rPgd = nullptr, *uPgd = nullptr;
    NpuBo ubo[kMaxUbo]{}; u32 uboCount = 0; u64 uNext[3] = {0x80000000ull, 0x100000000ull, 0x200000000ull};
    NpuBo jobq{}; bool dbReg = false; u32 jobNext = 1, doneId = 0, doneStatus = 0, jobsDone = 0, jobsSubmitted = 0;
    void ipcDrain();
    bool jobWaiting = false;
    void msgLog(u32 ch, const vpu_jsm_msg *m);
    int lastIpcRc = 0; u32 lastIpcType = 0, lastRespType = 0, lastRespResult = 0, msgCount = 0; MeowNPUMsgLog msgs[8]{};
public:
    void cmdDebug(MeowNPUDebug *d);
private:
    void tlbInvUser();
    u32 cmdqProd = 0, cmdqCons = 0;
    u64 globalNext = RANGE_GLOBAL_START;

    inline u32 rv(u32 o) { return *(volatile u32 *)(regv + o); }
    inline void wv(u32 o, u32 v) { *(volatile u32 *)(regv + o) = v; }
    inline u64 rv64(u32 o) { return *(volatile u64 *)(regv + o); }
    inline void wv64(u32 o, u64 v) { *(volatile u64 *)(regv + o) = v; }
    inline u32 rb(u32 o) { return *(volatile u32 *)(regb + o); }
    inline void wb(u32 o, u32 v) { *(volatile u32 *)(regb + o) = v; }
    int pollB(u32 off, u32 mask, u32 exp, u32 us);
    int pollV(u32 off, u32 mask, u32 exp, u32 us);
    bool allocBo(NpuBo *b, u64 size, bool contig);
    void freeBo(NpuBo *b);
    NpuBo *allocPt();
    bool mapPage(NpuBo *pgd, u64 va, u64 pa, u64 flags);
    bool mapBo(NpuBo *pgd, NpuBo *b, u64 va, bool ro);
    void unmapPage(NpuBo *pgd, u64 va);
    bool globalBo(NpuBo *b, u64 size);
    int wpDrive(bool enable);
    int d0i3Drive(bool enable);
    int ipReset();
    int powerUp();
    int powerDown();
    int mmuInit();
    int mmuCmd(u64 d0, u64 d1);
    int mmuSync();
    int mmuCr0(u32 v);
    void cdSet(u32 ssid, u64 pgdPa);
    int fwParseAndSetup(const u8 *f, u64 len);
    void bootParams(const vpu_firmware_header *h);
    int bootFw(u64 entry);
    int waitBootMsg();
    int ipcSendRecv(u32 type, u32 respType, const vpu_ipc_msg_payload_query_engine_hb *pl, vpu_jsm_msg *resp, u32 chan);
    void freeAll();
    void interruptOccurred(IOInterruptEventSource *src, int count);
    void readFuses();
    bool irqAttach();
    void irqDetach();
    void cmdRestore();
    bool pmJoined = false;
};
OSDefineMetaClassAndStructors(MeowNPU, IOService)

class MeowNPUUserClient : public IOUserClient {
    OSDeclareDefaultStructors(MeowNPUUserClient)
public:
    MeowNPU *owner = nullptr; task_t task = nullptr; UInt32 ucType = 0;
    bool initWithTask(task_t t, void *sid, UInt32 type) override;
    bool start(IOService *provider) override;
    IOReturn clientClose() override;
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
    IOReturn externalMethod(uint32_t sel, IOExternalMethodArguments *a, IOExternalMethodDispatch *d, OSObject *target, void *ref) override;
};
OSDefineMetaClassAndStructors(MeowNPUUserClient, IOUserClient)
static IOReturn gBoFreeAll(OSObject *o, void *, void *, void *, void *);
static IOReturn gBoMem(OSObject *o, void *h, void *out, void *, void *);

static u64 nowNs() { u64 t; absolutetime_to_nanoseconds(mach_absolute_time(), &t); return t; }

int MeowNPU::pollB(u32 off, u32 mask, u32 exp, u32 us) {
    for (u32 t = 0;; t += 10) { if ((rb(off) & mask) == exp) return 0; if (t >= us) return -1; IODelay(10); }
}
int MeowNPU::pollV(u32 off, u32 mask, u32 exp, u32 us) {
    for (u32 t = 0;; t += 10) { if ((rv(off) & mask) == exp) return 0; if (t >= us) return -1; IODelay(10); }
}

bool MeowNPU::allocBo(NpuBo *b, u64 size, bool contig) {
    size = (size + 0xfff) & ~0xfffull;
    IOOptionBits o = kIODirectionInOut | kIOMemoryKernelUserShared | kIOMapWriteCombineCache;
    if (contig) o |= kIOMemoryPhysicallyContiguous;
    b->md = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, o, size, 0x000000FFFFFFF000ULL);
    if (!b->md) return false;
    if (b->md->prepare() != kIOReturnSuccess) { b->md->release(); b->md = nullptr; return false; }
    b->va = (u8 *)b->md->getBytesNoCopy(); b->size = size; bzero(b->va, size);
    return true;
}
void MeowNPU::freeBo(NpuBo *b) { if (b->md) { b->md->complete(); b->md->release(); } bzero(b, sizeof(*b)); }
NpuBo *MeowNPU::allocPt() {
    if (ptCount >= kMaxPt) return nullptr;
    NpuBo *p = &pt[ptCount];
    if (!allocBo(p, 4096, true)) return nullptr;
    ptCount++; return p;
}
static u64 paOf(NpuBo *b, u64 off) { IOByteCount l; return b->md->getPhysicalSegment(off, &l, kIOMemoryMapperNone); }
static NpuBo *findPt(NpuBo *pts, u32 n, u64 pa) { for (u32 i = 0; i < n; i++) if (pts[i].md && paOf(&pts[i], 0) == pa) return &pts[i]; return nullptr; }

bool MeowNPU::mapPage(NpuBo *pgd, u64 va, u64 pa, u64 flags) {
    NpuBo *lvl = pgd; const u32 idx[3] = { (u32)PGD_IDX(va), (u32)PUD_IDX(va), (u32)PMD_IDX(va) };
    for (int i = 0; i < 3; i++) {
        volatile u64 *e = (volatile u64 *)lvl->va + idx[i];
        if (!(*e & 1)) { NpuBo *n = allocPt(); if (!n) return false; *e = paOf(n, 0) | ENTRY_VALID; }
        lvl = findPt(pt, ptCount, *e & 0x000FFFFFFFFFF000ULL); if (!lvl) return false;
    }
    ((volatile u64 *)lvl->va)[PTE_IDX(va)] = pa | ENTRY_MAPPED | flags;
    return true;
}
void MeowNPU::unmapPage(NpuBo *pgd, u64 va) {
    NpuBo *lvl = pgd; const u32 idx[3] = { (u32)PGD_IDX(va), (u32)PUD_IDX(va), (u32)PMD_IDX(va) };
    for (int i = 0; i < 3; i++) {
        volatile u64 *e = (volatile u64 *)lvl->va + idx[i];
        if (!(*e & 1)) return;
        lvl = findPt(pt, ptCount, *e & 0x000FFFFFFFFFF000ULL); if (!lvl) return;
    }
    ((volatile u64 *)lvl->va)[PTE_IDX(va)] = 0;
}
bool MeowNPU::mapBo(NpuBo *pgd, NpuBo *b, u64 va, bool ro) {
    b->vpu = va;
    for (u64 off = 0; off < b->size; off += 4096) if (!mapPage(pgd, va + off, paOf(b, off), ro ? ENTRY_FLAG_RO : 0)) return false;
    return true;
}
bool MeowNPU::globalBo(NpuBo *b, u64 size) {
    if (!allocBo(b, size, false)) return false;
    u64 va = globalNext; globalNext += (b->size + 0xffff) & ~0xffffull;
    return mapBo(gPgd, b, va, false);
}

// ---- buttress (ivpu_hw_btrs.c, LNL gen) ----
void MeowNPU::readFuses() {
    u32 fmin = rb(VPU_HW_BTRS_LNL_FMIN_FUSE), fmax = rb(VPU_HW_BTRS_LNL_FMAX_FUSE);
    minRatio = REG_GET_FLD(VPU_HW_BTRS_LNL_FMIN_FUSE, MIN_RATIO, fmin);
    pnRatio = REG_GET_FLD(VPU_HW_BTRS_LNL_FMIN_FUSE, PN_RATIO, fmin);
    maxRatio = REG_GET_FLD(VPU_HW_BTRS_LNL_FMAX_FUSE, MAX_RATIO, fmax);
    if (pnRatio < minRatio) pnRatio = minRatio; if (pnRatio > maxRatio) pnRatio = maxRatio;
    u32 f = rb(VPU_HW_BTRS_LNL_TILE_FUSE);
    tileFuse = REG_GET_FLD(VPU_HW_BTRS_LNL_TILE_FUSE, CONFIG, f);
}
int MeowNPU::wpDrive(bool enable) {
    if (pollB(VPU_HW_BTRS_LNL_WP_REQ_CMD, VPU_HW_BTRS_LNL_WP_REQ_CMD_SEND_MASK, 0, PLL_TIMEOUT_US)) return -1;
    u32 v = rb(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD0);
    v = REG_SET_FLD_NUM(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD0, MIN_RATIO, minRatio, v);
    v = REG_SET_FLD_NUM(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD0, MAX_RATIO, maxRatio, v);
    wb(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD0, v);
    v = rb(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD1);
    v = REG_SET_FLD_NUM(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD1, TARGET_RATIO, pnRatio, v);
    v = REG_SET_FLD_NUM(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD1, EPP, enable ? PLL_EPP_DEFAULT : 0, v);
    wb(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD1, v);
    v = rb(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD2);
    v = REG_SET_FLD_NUM(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD2, CONFIG, 0, v);
    v = REG_SET_FLD_NUM(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD2, CDYN, enable ? PLL_CDYN_DEFAULT : 0, v);
    wb(VPU_HW_BTRS_LNL_WP_REQ_PAYLOAD2, v);
    v = rb(VPU_HW_BTRS_LNL_WP_REQ_CMD);
    wb(VPU_HW_BTRS_LNL_WP_REQ_CMD, REG_SET_FLD(VPU_HW_BTRS_LNL_WP_REQ_CMD, SEND, v));
    if (pollB(VPU_HW_BTRS_LNL_WP_REQ_CMD, VPU_HW_BTRS_LNL_WP_REQ_CMD_SEND_MASK, 0, PLL_TIMEOUT_US)) return -2;
    // LNL: no PLL lock poll (wait_for_pll_lock returns 0 for LNL)
    if (pollB(VPU_HW_BTRS_LNL_VPU_STATUS, VPU_HW_BTRS_LNL_VPU_STATUS_READY_MASK, enable ? 1 : 0, PLL_TIMEOUT_US)) return -3;
    if (!enable && pollB(VPU_HW_BTRS_LNL_CDYN, VPU_HW_BTRS_LNL_CDYN_CDYN_MASK, 0, PLL_TIMEOUT_US)) return -4;
    return 0;
}
int MeowNPU::d0i3Drive(bool enable) {
    if (pollB(VPU_HW_BTRS_LNL_D0I3_CONTROL, VPU_HW_BTRS_LNL_D0I3_CONTROL_INPROGRESS_MASK, 0, TIMEOUT_US)) return -1;
    u32 v = rb(VPU_HW_BTRS_LNL_D0I3_CONTROL);
    v = enable ? REG_SET_FLD(VPU_HW_BTRS_LNL_D0I3_CONTROL, I3, v) : REG_CLR_FLD(VPU_HW_BTRS_LNL_D0I3_CONTROL, I3, v);
    wb(VPU_HW_BTRS_LNL_D0I3_CONTROL, v);
    if (pollB(VPU_HW_BTRS_LNL_D0I3_CONTROL, VPU_HW_BTRS_LNL_D0I3_CONTROL_INPROGRESS_MASK, 0, TIMEOUT_US)) return -2;
    if (enable) IODelay(5);
    return 0;
}
int MeowNPU::ipReset() {
    u32 v = rb(VPU_HW_BTRS_LNL_VPU_STATUS); // clock_relinquish_disable_lnl
    wb(VPU_HW_BTRS_LNL_VPU_STATUS, REG_SET_FLD(VPU_HW_BTRS_LNL_VPU_STATUS, DISABLE_CLK_RELINQUISH, v));
    if (pollB(VPU_HW_BTRS_LNL_IP_RESET, VPU_HW_BTRS_LNL_IP_RESET_TRIGGER_MASK, 0, TIMEOUT_US)) return -1;
    v = rb(VPU_HW_BTRS_LNL_IP_RESET);
    wb(VPU_HW_BTRS_LNL_IP_RESET, REG_SET_FLD(VPU_HW_BTRS_LNL_IP_RESET, TRIGGER, v));
    return pollB(VPU_HW_BTRS_LNL_IP_RESET, VPU_HW_BTRS_LNL_IP_RESET_TRIGGER_MASK, 0, TIMEOUT_US) ? -2 : 0;
}

// ---- ivpu_hw_power_up (ivpu_hw.c + ivpu_hw_ip.c 40xx/50xx path) ----
#define STAGE(n) do { errStage = (n); } while (0)
int MeowNPU::powerUp() {
    int r;
    STAGE(10); if ((r = d0i3Drive(false))) return r;
    STAGE(11); if ((r = wpDrive(true))) return r;
    // LNL rev >= B0 (rev 4): no disable_clock_relinquish WA. profiling_freq default -> clear PERF_CLK
    u32 v = rb(VPU_HW_BTRS_LNL_VPU_STATUS);
    wb(VPU_HW_BTRS_LNL_VPU_STATUS, REG_CLR_FLD(VPU_HW_BTRS_LNL_VPU_STATUS, PERF_CLK, v));
    STAGE(12); // host_ss_configure (40xx+: only NOC checks)
    if (!REG_TEST_FLD_NUM(VPU_37XX_HOST_SS_NOC_QREQN, TOP_SOCMMIO, 0, rv(VPU_37XX_HOST_SS_NOC_QREQN))) return -1;
    if (!REG_TEST_FLD_NUM(VPU_37XX_HOST_SS_NOC_QACCEPTN, TOP_SOCMMIO, 0, rv(VPU_37XX_HOST_SS_NOC_QACCEPTN))) return -2;
    if (!REG_TEST_FLD_NUM(VPU_37XX_HOST_SS_NOC_QDENY, TOP_SOCMMIO, 0, rv(VPU_37XX_HOST_SS_NOC_QDENY))) return -3;
    v = rv(VPU_37XX_HOST_SS_AON_VPU_IDLE_GEN); // idle_gen_disable
    wv(VPU_37XX_HOST_SS_AON_VPU_IDLE_GEN, REG_CLR_FLD(VPU_37XX_HOST_SS_AON_VPU_IDLE_GEN, EN, v));
    STAGE(13); if (pollB(VPU_HW_BTRS_LNL_VPU_STATUS, VPU_HW_BTRS_LNL_VPU_STATUS_CLOCK_RESOURCE_OWN_ACK_MASK, VPU_HW_BTRS_LNL_VPU_STATUS_CLOCK_RESOURCE_OWN_ACK_MASK, TIMEOUT_US)) return -1;
    STAGE(14); // pwr_domain_enable
    { // pwr_island_delay_set_50xx (profiling freq default)
        u32 d = REG_SET_FLD_NUM(VPU_50XX_HOST_SS_AON_PWR_ISLAND_EN_POST_DLY, POST_DLY, 0, 0);
        d = REG_SET_FLD_NUM(VPU_50XX_HOST_SS_AON_PWR_ISLAND_EN_POST_DLY, POST1_DLY, 0, d);
        d = REG_SET_FLD_NUM(VPU_50XX_HOST_SS_AON_PWR_ISLAND_EN_POST_DLY, POST2_DLY, 0, d);
        wv(VPU_50XX_HOST_SS_AON_PWR_ISLAND_EN_POST_DLY, d);
        wv(VPU_50XX_HOST_SS_AON_PWR_ISLAND_STATUS_DLY, REG_SET_FLD_NUM(VPU_50XX_HOST_SS_AON_PWR_ISLAND_STATUS_DLY, STATUS_DLY, 3, 0));
    }
    v = rv(VPU_37XX_HOST_SS_AON_PWR_ISLAND_TRICKLE_EN0);
    wv(VPU_37XX_HOST_SS_AON_PWR_ISLAND_TRICKLE_EN0, REG_SET_FLD(VPU_37XX_HOST_SS_AON_PWR_ISLAND_TRICKLE_EN0, MSS_CPU, v));
    IODelay(1);
    v = rv(VPU_37XX_HOST_SS_AON_PWR_ISLAND_EN0);
    wv(VPU_37XX_HOST_SS_AON_PWR_ISLAND_EN0, REG_SET_FLD(VPU_37XX_HOST_SS_AON_PWR_ISLAND_EN0, MSS_CPU, v));
    if (pollV(VPU_37XX_HOST_SS_AON_PWR_ISLAND_STATUS0, VPU_37XX_HOST_SS_AON_PWR_ISLAND_STATUS0_MSS_CPU_MASK, VPU_37XX_HOST_SS_AON_PWR_ISLAND_STATUS0_MSS_CPU_MASK, PWR_ISLAND_TIMEOUT_US)) return -1;
    v = rv(VPU_37XX_TOP_NOC_QREQN);
    if (!REG_TEST_FLD_NUM(VPU_37XX_TOP_NOC_QREQN, CPU_CTRL, 0, v) || !REG_TEST_FLD_NUM(VPU_40XX_TOP_NOC_QREQN, HOSTIF_L2CACHE, 0, v)) return -2;
    v = rv(VPU_40XX_HOST_SS_CPR_CLK_EN);
    v = REG_SET_FLD(VPU_40XX_HOST_SS_CPR_CLK_EN, TOP_NOC, v); v = REG_SET_FLD(VPU_40XX_HOST_SS_CPR_CLK_EN, DSS_MAS, v); v = REG_SET_FLD(VPU_40XX_HOST_SS_CPR_CLK_EN, CSS_MAS, v);
    wv(VPU_40XX_HOST_SS_CPR_CLK_EN, v);
    v = rv(VPU_37XX_HOST_SS_AON_PWR_ISO_EN0);
    wv(VPU_37XX_HOST_SS_AON_PWR_ISO_EN0, REG_CLR_FLD(VPU_37XX_HOST_SS_AON_PWR_ISO_EN0, MSS_CPU, v));
    v = rv(VPU_40XX_HOST_SS_CPR_RST_EN);
    v = REG_SET_FLD(VPU_40XX_HOST_SS_CPR_RST_EN, TOP_NOC, v); v = REG_SET_FLD(VPU_40XX_HOST_SS_CPR_RST_EN, DSS_MAS, v); v = REG_SET_FLD(VPU_40XX_HOST_SS_CPR_RST_EN, CSS_MAS, v);
    wv(VPU_40XX_HOST_SS_CPR_RST_EN, v);
    STAGE(15); // host_ss_axi_enable
    v = rv(VPU_37XX_HOST_SS_NOC_QREQN);
    wv(VPU_37XX_HOST_SS_NOC_QREQN, REG_SET_FLD(VPU_37XX_HOST_SS_NOC_QREQN, TOP_SOCMMIO, v));
    if (pollV(VPU_37XX_HOST_SS_NOC_QACCEPTN, VPU_37XX_HOST_SS_NOC_QACCEPTN_TOP_SOCMMIO_MASK, VPU_37XX_HOST_SS_NOC_QACCEPTN_TOP_SOCMMIO_MASK, 1000)) return -1;
    if (!REG_TEST_FLD_NUM(VPU_37XX_HOST_SS_NOC_QDENY, TOP_SOCMMIO, 0, rv(VPU_37XX_HOST_SS_NOC_QDENY))) return -2;
    wb(VPU_HW_BTRS_LNL_PORT_ARBITRATION_WEIGHTS, WEIGHTS_DEFAULT);
    wb(VPU_HW_BTRS_LNL_PORT_ARBITRATION_WEIGHTS_ATS, WEIGHTS_ATS_DEFAULT);
    STAGE(16); // top_noc_enable
    v = rv(VPU_37XX_TOP_NOC_QREQN);
    v = REG_SET_FLD(VPU_37XX_TOP_NOC_QREQN, CPU_CTRL, v); v = REG_SET_FLD(VPU_40XX_TOP_NOC_QREQN, HOSTIF_L2CACHE, v);
    wv(VPU_37XX_TOP_NOC_QREQN, v);
    v = rv(VPU_37XX_TOP_NOC_QACCEPTN);
    if (!REG_TEST_FLD_NUM(VPU_37XX_TOP_NOC_QACCEPTN, CPU_CTRL, 1, v) || !REG_TEST_FLD_NUM(VPU_40XX_TOP_NOC_QACCEPTN, HOSTIF_L2CACHE, 1, v)) return -1;
    v = rv(VPU_37XX_TOP_NOC_QDENY);
    if (!REG_TEST_FLD_NUM(VPU_37XX_TOP_NOC_QDENY, CPU_CTRL, 0, v) || !REG_TEST_FLD_NUM(VPU_40XX_TOP_NOC_QDENY, HOSTIF_L2CACHE, 0, v)) return -2;
    return 0;
}
int MeowNPU::powerDown() { // ivpu_hw_power_down: reset (ip_reset + wp_disable) + d0i3_enable
    int r = 0;
    if (ipReset()) r = -1;
    if (wpDrive(false)) r = -2;
    if (d0i3Drive(true)) r = -3;
    return r;
}

// ---- MMU (ivpu_mmu.c) ----
int MeowNPU::mmuCr0(u32 v) { wv(IVPU_MMU_REG_CR0, v); return pollV(IVPU_MMU_REG_CR0ACK, 0xffffffffu, v, MMU_REG_TIMEOUT_US); }
int MeowNPU::mmuCmd(u64 d0, u64 d1) {
    if (IVPU_MMU_Q_IDX(cmdqProd) == IVPU_MMU_Q_IDX(cmdqCons) && IVPU_MMU_Q_WRP(cmdqProd) != IVPU_MMU_Q_WRP(cmdqCons)) return -1;
    volatile u64 *q = (volatile u64 *)cmdq.va; u32 i = IVPU_MMU_Q_IDX(cmdqProd) * 2;
    q[i] = d0; q[i + 1] = d1; cmdqProd = (cmdqProd + 1) & IVPU_MMU_Q_WRAP_MASK; return 0;
}
int MeowNPU::mmuSync() {
    if (mmuCmd(FIELD_PREP(IVPU_MMU_CMD_OPCODE, CMD_SYNC), 0)) return -1;
    __asm__ volatile("sfence" ::: "memory");
    wv(IVPU_MMU_REG_CMDQ_PROD, cmdqProd);
    if (pollV(IVPU_MMU_REG_CMDQ_CONS, IVPU_MMU_REG_CMDQ_CONS_VAL_MASK, cmdqProd, MMU_QUEUE_TIMEOUT_US)) {
        errCode = rv(IVPU_MMU_REG_CMDQ_CONS); return -2;
    }
    cmdqCons = cmdqProd; return 0;
}
void MeowNPU::cdSet(u32 ssid, u64 pgdPa) { // A (abort on fault) only for global/reserved, like ivpu_mmu_cdtab_entry_set
    volatile u64 *e = (volatile u64 *)(cdtab.va + ssid * IVPU_MMU_CDTAB_ENT_SIZE);
    u64 cd0 = FIELD_PREP(IVPU_MMU_CD_0_TCR_T0SZ, IVPU_MMU_T0SZ_48BIT) | FIELD_PREP(IVPU_MMU_CD_0_TCR_IPS, IVPU_MMU_IPS_48BIT) |
              FIELD_PREP(IVPU_MMU_CD_0_ASID, ssid) | IVPU_MMU_CD_0_TCR_EPD1 | IVPU_MMU_CD_0_AA64 | IVPU_MMU_CD_0_R | IVPU_MMU_CD_0_ASET |
              (ssid <= 1 ? IVPU_MMU_CD_0_A : 0) | IVPU_MMU_CD_0_V;
    e[1] = pgdPa & IVPU_MMU_CD_1_TTB0_MASK; e[2] = 0; e[3] = 0x0000000000007444ULL;
    __asm__ volatile("sfence" ::: "memory");
    e[0] = cd0;
}
int MeowNPU::mmuInit() {
    if (!cdtab.va && (!allocBo(&cdtab, IVPU_MMU_CDTAB_ENT_COUNT * IVPU_MMU_CDTAB_ENT_SIZE, true) ||
        !allocBo(&strtab, IVPU_MMU_STRTAB_ENT_COUNT * IVPU_MMU_STRTAB_ENT_SIZE, true) ||
        !allocBo(&cmdq, IVPU_MMU_CMDQ_SIZE, true) || !allocBo(&evtq, IVPU_MMU_EVTQ_SIZE, true))) return -1;
    u64 cdPa = paOf(&cdtab, 0);
    static const u32 kSids[2] = {0u, 3u};
    for (u32 sid : kSids) { // ivpu_mmu_strtab_link_cd for STREAM_ID0/3
        volatile u64 *e = (volatile u64 *)(strtab.va + sid * IVPU_MMU_STRTAB_ENT_SIZE);
        u64 s0 = FIELD_PREP(IVPU_MMU_STE_0_CFG, IVPU_MMU_STE_0_CFG_S1_TRANS) | FIELD_PREP(IVPU_MMU_STE_0_S1CDMAX, IVPU_MMU_CDTAB_ENT_COUNT_LOG2) |
                 FIELD_PREP(IVPU_MMU_STE_0_S1FMT, 0) | IVPU_MMU_STE_0_V | (cdPa & IVPU_MMU_STE_0_S1CTXPTR_MASK);
        u64 s1 = FIELD_PREP(IVPU_MMU_STE_1_S1DSS, 0) | FIELD_PREP(IVPU_MMU_STE_1_S1CIR, 0) | FIELD_PREP(IVPU_MMU_STE_1_S1COR, 0) |
                 FIELD_PREP(IVPU_MMU_STE_1_S1CSH, IVPU_MMU_SH_NSH) | FIELD_PREP(IVPU_MMU_STE_1_PRIVCFG, IVPU_MMU_STE_1_PRIVCFG_UNPRIV) |
                 FIELD_PREP(IVPU_MMU_STE_1_INSTCFG, IVPU_MMU_STE_1_INSTCFG_DATA) | FIELD_PREP(IVPU_MMU_STE_1_STRW, 0) |
                 FIELD_PREP(IVPU_MMU_STE_1_CONT, IVPU_MMU_STRTAB_CFG_LOG2SIZE) | IVPU_MMU_STE_1_MEV | IVPU_MMU_STE_1_S1STALLD;
        e[1] = s1; __asm__ volatile("sfence" ::: "memory"); e[0] = s0;
    }
    // ivpu_mmu_reset
    cmdqProd = cmdqCons = 0;
    if (mmuCr0(0)) return -2;
    u32 cr1 = FIELD_PREP(IVPU_MMU_CR1_TABLE_SH, IVPU_MMU_SH_ISH) | FIELD_PREP(IVPU_MMU_CR1_TABLE_OC, IVPU_MMU_CACHE_WB) |
              FIELD_PREP(IVPU_MMU_CR1_TABLE_IC, IVPU_MMU_CACHE_WB) | FIELD_PREP(IVPU_MMU_CR1_QUEUE_SH, IVPU_MMU_SH_ISH) |
              FIELD_PREP(IVPU_MMU_CR1_QUEUE_OC, IVPU_MMU_CACHE_WB) | FIELD_PREP(IVPU_MMU_CR1_QUEUE_IC, IVPU_MMU_CACHE_WB);
    wv(IVPU_MMU_REG_CR1, cr1);
    wv64(IVPU_MMU_REG_STRTAB_BASE, IVPU_MMU_STRTAB_BASE_RA | (paOf(&strtab, 0) & IVPU_MMU_STRTAB_BASE_ADDR_MASK));
    wv(IVPU_MMU_REG_STRTAB_BASE_CFG, IVPU_MMU_STRTAB_CFG_LOG2SIZE);
    wv64(IVPU_MMU_REG_CMDQ_BASE, IVPU_MMU_Q_BASE_RWA | (paOf(&cmdq, 0) & IVPU_MMU_Q_BASE_ADDR_MASK) | IVPU_MMU_Q_COUNT_LOG2);
    wv(IVPU_MMU_REG_CMDQ_PROD, 0); wv(IVPU_MMU_REG_CMDQ_CONS, 0);
    u32 cr0 = IVPU_MMU_REG_CR0_CMDQEN_MASK;
    if (mmuCr0(cr0)) return -3;
    if (mmuCmd(FIELD_PREP(IVPU_MMU_CMD_OPCODE, CMD_CFGI_ALL), FIELD_PREP(IVPU_MMU_CMD_CFGI_1_RANGE, 0x1f)) ||
        mmuCmd(FIELD_PREP(IVPU_MMU_CMD_OPCODE, CMD_TLBI_NSNH_ALL), 0) || mmuSync()) return -4;
    wv64(IVPU_MMU_REG_EVTQ_BASE, IVPU_MMU_Q_BASE_RWA | (paOf(&evtq, 0) & IVPU_MMU_Q_BASE_ADDR_MASK) | IVPU_MMU_Q_COUNT_LOG2);
    wv(IVPU_MMU_REG_EVTQ_PROD_SEC, 0); wv(IVPU_MMU_REG_EVTQ_CONS_SEC, 0);
    cr0 |= IVPU_MMU_REG_CR0_EVTQEN_MASK; if (mmuCr0(cr0)) return -5;
    cr0 |= IVPU_MMU_REG_CR0_ATSCHK_MASK; if (mmuCr0(cr0)) return -6;
    wv(IVPU_MMU_REG_IRQ_CTRL, 0); if (pollV(IVPU_MMU_REG_IRQ_CTRLACK, 0xffffffffu, 0, MMU_REG_TIMEOUT_US)) return -7;
    wv(IVPU_MMU_REG_IRQ_CTRL, IVPU_MMU_IRQ_EVTQ_EN | IVPU_MMU_IRQ_GERROR_EN);
    if (pollV(IVPU_MMU_REG_IRQ_CTRLACK, 0xffffffffu, IVPU_MMU_IRQ_EVTQ_EN | IVPU_MMU_IRQ_GERROR_EN, MMU_REG_TIMEOUT_US)) return -8;
    cr0 |= IVPU_MMU_REG_CR0_SMMUEN_MASK; if (mmuCr0(cr0)) return -9;
    // ivpu_mmu_enable tail: CFGI_ALL + TLBI_NSNH_ALL + SYNC
    if (mmuCmd(FIELD_PREP(IVPU_MMU_CMD_OPCODE, CMD_CFGI_ALL), FIELD_PREP(IVPU_MMU_CMD_CFGI_1_RANGE, 0x1f)) ||
        mmuCmd(FIELD_PREP(IVPU_MMU_CMD_OPCODE, CMD_TLBI_NSNH_ALL), 0) || mmuSync()) return -10;
    // global (ssid 0) + reserved (ssid 1) contexts, then CFGI_ALL + SYNC (cdtab_entry_set with mmu on)
    cdSet(0, paOf(gPgd, 0)); cdSet(1, paOf(rPgd, 0)); if (uPgd) cdSet(USER_SSID, paOf(uPgd, 0));
    if (mmuCmd(FIELD_PREP(IVPU_MMU_CMD_OPCODE, CMD_CFGI_ALL), FIELD_PREP(IVPU_MMU_CMD_CFGI_1_RANGE, 0x1f)) || mmuSync()) return -11;
    return 0;
}

// ---- firmware (ivpu_fw.c) ----
int MeowNPU::fwParseAndSetup(const u8 *f, u64 len) {
    if (len <= FW_FILE_IMAGE_OFFSET) return -1;
    const vpu_firmware_header *h = (const vpu_firmware_header *)f;
    if (h->header_version != VPU_FW_HEADER_VERSION) return -2;
    u64 bpAddr = h->boot_params_load_address, bpSize = SZ_4K;
    u64 verAddr = h->firmware_version_load_address, verSize = (h->firmware_version_size + 0xfff) & ~0xfffull;
    if (verSize != SZ_4K) return -3;
    u64 rtAddr = h->image_load_address, rtSize = h->runtime_size - bpSize - verSize, imgSize = h->image_size;
    auto inRt = [](u64 a, u64 s) { return a >= RANGE_RUNTIME_START && a + s <= RANGE_RUNTIME_START + RANGE_RUNTIME_SIZE; };
    if (!inRt(bpAddr, bpSize) || !inRt(verAddr, verSize) || !inRt(rtAddr, rtSize)) return -4;
    if (FW_FILE_IMAGE_OFFSET + imgSize > len || (rtAddr & 0xfff) || (rtSize & 0xfff) || rtSize < imgSize) return -5;
    if (h->entry_point < rtAddr || h->entry_point + SZ_4K > rtAddr + imgSize) return -6;
    if (h->shave_nn_fw_size > SZ_2M) return -7;
    snprintf(fwVersion, sizeof(fwVersion), "%s", (const char *)f + VPU_FW_HEADER_SIZE);
    LOGN("fw: hdr v%u fmt %u api boot %u.%u jsm %u.%u version '%s' rt 0x%llx+0x%llx img 0x%llx bp 0x%llx entry 0x%llx ro 0x%llx+0x%llx",
         h->header_version, h->image_format, h->api_version[VPU_BOOT_API_VER_INDEX] >> 16, h->api_version[VPU_BOOT_API_VER_INDEX] & 0xffff,
         h->api_version[VPU_JSM_API_VER_INDEX] >> 16, h->api_version[VPU_JSM_API_VER_INDEX] & 0xffff, fwVersion,
         rtAddr, rtSize, imgSize, bpAddr, (u64)h->entry_point, (u64)h->ro_section_start_address, (u64)h->ro_section_size);
    if (!allocBo(&bp, bpSize, false) || !mapBo(gPgd, &bp, bpAddr, false)) return -10;
    if (!allocBo(&fwver, verSize, false) || !mapBo(gPgd, &fwver, verAddr, false)) return -11;
    if (!allocBo(&fwmem, rtSize, false) || !mapBo(gPgd, &fwmem, rtAddr, false)) return -12;
    if (h->ro_section_start_address && h->ro_section_size) { // ivpu_mmu_context_set_pages_ro
        for (u64 va = h->ro_section_start_address; va < h->ro_section_start_address + h->ro_section_size; va += 4096)
            if (!mapPage(gPgd, va, paOf(&fwmem, va - rtAddr), ENTRY_FLAG_RO)) return -13;
    }
    if (!globalBo(&logCrit, SZ_512K) || !globalBo(&logVerb, SZ_1M)) return -14;
    if (h->shave_nn_fw_size) { if (!allocBo(&shaveNN, h->shave_nn_fw_size, false) || !mapBo(gPgd, &shaveNN, SHAVE_NN_VA, false)) return -15; }
    if (!globalBo(&ipcTx, SZ_16K) || !globalBo(&ipcRx, SZ_16K)) return -16;
    // ivpu_fw_load
    bcopy(f + FW_FILE_IMAGE_OFFSET, fwmem.va + (h->image_load_address - rtAddr), imgSize);
    bootParams(h);
    __asm__ volatile("sfence" ::: "memory");
    return 0;
}
void MeowNPU::bootParams(const vpu_firmware_header *h) {
    vpu_boot_params *b = (vpu_boot_params *)bp.va; bzero(b, sizeof(*b));
    b->boot_type = VPU_BOOT_TYPE_COLDBOOT;
    b->magic = VPU_BOOT_PARAMS_MAGIC;
    b->vpu_id = 0; // PCI bus number
    b->perf_clk_frequency = PLL_PROFILING_FREQ_DEFAULT;
    b->shared_region_base = RANGE_GLOBAL_START;
    b->shared_region_size = RANGE_GLOBAL_SIZE;
    b->ipc_header_area_start = ipcRx.vpu;
    b->ipc_header_area_size = (u32)(ipcRx.size / 2);
    b->ipc_payload_area_start = ipcRx.vpu + ipcRx.size / 2;
    b->ipc_payload_area_size = (u32)(ipcRx.size / 2);
    b->autoconfig = 1;
    b->cache_defaults[VPU_BOOT_L2_CACHE_CFG_NN].use = 1;
    b->cache_defaults[VPU_BOOT_L2_CACHE_CFG_NN].cfg = (u8)(RANGE_SHAVE_START >> 31);
    if (shaveNN.md) b->shave_nn_fw_base = shaveNN.vpu;
    b->watchdog_irq_mss = WATCHDOG_MSS_REDIRECT;
    b->watchdog_irq_nce = WATCHDOG_NCE_REDIRECT;
    b->si_stepping = pci->configRead8(kIOPCIConfigRevisionID);
    b->device_id = 0xb03e;
    b->feature_exclusion = tileFuse;
    b->sku = 0;
    b->min_freq_pll_ratio = minRatio; b->pn_freq_pll_ratio = pnRatio; b->max_freq_pll_ratio = maxRatio;
    b->default_trace_level = 3; /* IVPU_FW_LOG_ERROR -> VPU_TRACE_LEVEL_ERROR */
    b->tracing_buff_message_format_mask = BIT(VPU_TRACING_FORMAT_STRING);
    b->trace_destination_mask = VPU_TRACE_DESTINATION_VERBOSE_TRACING;
    b->trace_hw_component_mask = 0xffffffffffffffffULL;
    b->crit_tracing_buff_addr = logCrit.vpu; b->crit_tracing_buff_size = (u32)logCrit.size;
    b->verbose_tracing_buff_addr = logVerb.vpu; b->verbose_tracing_buff_size = (u32)logVerb.size;
    b->punit_telemetry_sram_base = rb(VPU_HW_BTRS_LNL_VPU_TELEMETRY_OFFSET);
    b->punit_telemetry_sram_size = rb(VPU_HW_BTRS_LNL_VPU_TELEMETRY_SIZE);
    b->vpu_telemetry_enable = rb(VPU_HW_BTRS_LNL_VPU_TELEMETRY_ENABLE);
    b->vpu_scheduling_mode = VPU_SCHEDULING_MODE_OS;
    b->dvfs_mode = 0;
    b->d0i3_delayed_entry = 1;
    b->vpu_uses_ecc_mca_signal = 0;
    clock_sec_t s; clock_usec_t us; clock_get_calendar_microtime(&s, &us);
    b->system_time_us = (u64)s * 1000000ull + us;
}
int MeowNPU::bootFw(u64 entry) { // ivpu_hw_boot_fw (40xx/50xx)
    u32 v = rv(VPU_37XX_HOST_IF_TCU_PTW_OVERRIDES); // snoop_disable_40xx (force_snoop off)
    v = REG_SET_FLD(VPU_40XX_HOST_IF_TCU_PTW_OVERRIDES, SNOOP_OVERRIDE_EN, v);
    v = REG_SET_FLD(VPU_40XX_HOST_IF_TCU_PTW_OVERRIDES, AW_SNOOP_OVERRIDE, v);
    v = REG_CLR_FLD(VPU_40XX_HOST_IF_TCU_PTW_OVERRIDES, AR_SNOOP_OVERRIDE, v);
    wv(VPU_37XX_HOST_IF_TCU_PTW_OVERRIDES, v);
    v = rv(VPU_37XX_HOST_IF_TBU_MMUSSIDV); // tbu_mmu_enable_40xx
    v = REG_SET_FLD(VPU_37XX_HOST_IF_TBU_MMUSSIDV, TBU0_AWMMUSSIDV, v); v = REG_SET_FLD(VPU_37XX_HOST_IF_TBU_MMUSSIDV, TBU0_ARMMUSSIDV, v);
    v = REG_SET_FLD(VPU_37XX_HOST_IF_TBU_MMUSSIDV, TBU1_AWMMUSSIDV, v); v = REG_SET_FLD(VPU_37XX_HOST_IF_TBU_MMUSSIDV, TBU1_ARMMUSSIDV, v);
    v = REG_SET_FLD(VPU_37XX_HOST_IF_TBU_MMUSSIDV, TBU2_AWMMUSSIDV, v); v = REG_SET_FLD(VPU_37XX_HOST_IF_TBU_MMUSSIDV, TBU2_ARMMUSSIDV, v);
    wv(VPU_37XX_HOST_IF_TBU_MMUSSIDV, v);
    v = rv(VPU_40XX_CPU_SS_CPR_NOC_QREQN); // soc_cpu_drive_40xx(true)
    wv(VPU_40XX_CPU_SS_CPR_NOC_QREQN, REG_SET_FLD(VPU_40XX_CPU_SS_CPR_NOC_QREQN, TOP_MMIO, v));
    if (!REG_TEST_FLD_NUM(VPU_40XX_CPU_SS_CPR_NOC_QACCEPTN, TOP_MMIO, 1, rv(VPU_40XX_CPU_SS_CPR_NOC_QACCEPTN))) return -1;
    if (!REG_TEST_FLD_NUM(VPU_40XX_CPU_SS_CPR_NOC_QDENY, TOP_MMIO, 0, rv(VPU_40XX_CPU_SS_CPR_NOC_QDENY))) return -2;
    u64 v64 = entry << __builtin_ctzll(VPU_40XX_HOST_SS_VERIFICATION_ADDRESS_LO_IMAGE_LOCATION_MASK);
    wv64(VPU_40XX_HOST_SS_VERIFICATION_ADDRESS_LO, v64);
    v = rv(VPU_40XX_HOST_SS_VERIFICATION_ADDRESS_LO);
    wv(VPU_40XX_HOST_SS_VERIFICATION_ADDRESS_LO, REG_SET_FLD(VPU_40XX_HOST_SS_VERIFICATION_ADDRESS_LO, DONE, v));
    return 0;
}
static inline void *rxPtr(NpuBo *rx, u32 vpu, u32 sz) { if (vpu < rx->vpu || vpu + sz > rx->vpu + rx->size) return nullptr; return rx->va + (vpu - rx->vpu); }
int MeowNPU::waitBootMsg() { // ivpu_wait_for_ready (polled)
    u64 deadline = nowNs() + (u64)BOOT_TIMEOUT_MS * 1000000ull;
    while (nowNs() < deadline) {
        while (REG_GET_FLD(VPU_37XX_HOST_SS_TIM_IPC_FIFO_STAT, FILL_LEVEL, rv(VPU_37XX_HOST_SS_TIM_IPC_FIFO_STAT))) {
            u32 a = rv(VPU_37XX_HOST_SS_TIM_IPC_FIFO_ATM);
            if (a == 0xffffffffu) return -2;
            ivpu_ipc_hdr *hdr = (ivpu_ipc_hdr *)rxPtr(&ipcRx, a, sizeof(ivpu_ipc_hdr));
            if (!hdr) continue;
            u16 ch = hdr->channel; u32 da = hdr->data_addr; hdr->status = IVPU_IPC_HDR_FREE;
            if (ch == IVPU_IPC_CHAN_BOOT_MSG) return da == IVPU_IPC_BOOT_MSG_DATA_ADDR ? 0 : -3;
        }
        IOSleep(1);
    }
    return -1;
}
int MeowNPU::ipcSendRecv(u32 type, u32 respType, const vpu_ipc_msg_payload_query_engine_hb *pl, vpu_jsm_msg *resp, u32 chan) {
    ivpu_ipc_tx_buf *tx = (ivpu_ipc_tx_buf *)ipcTx.va; u32 txVpu = (u32)ipcTx.vpu;
    bzero(tx, sizeof(*tx));
    tx->ipc.data_addr = txVpu + offsetof(ivpu_ipc_tx_buf, jsm);
    tx->ipc.data_size = sizeof(vpu_jsm_msg);
    tx->ipc.channel = (u16)chan; tx->ipc.src_node = 0; tx->ipc.dst_node = 1; tx->ipc.status = IVPU_IPC_HDR_ALLOCATED;
    tx->jsm.type = type; tx->jsm.status = VPU_JSM_MSG_ALLOCATED;
    if (pl) bcopy(pl, &tx->jsm.payload, sizeof(tx->jsm.payload)); // 0.3.0: whole payload union (was 8 bytes: register_db lost its jobq fields)
    u32 id = ++reqId; tx->jsm.request_id = id;
    __asm__ volatile("sfence" ::: "memory");
    wv(VPU_40XX_CPU_SS_TIM_IPC_FIFO, txVpu); // ivpu_hw_ip_ipc_tx_set
    u64 deadline = nowNs() + (u64)IPC_TIMEOUT_MS * 1000000ull;
    while (nowNs() < deadline) {
        while (REG_GET_FLD(VPU_37XX_HOST_SS_TIM_IPC_FIFO_STAT, FILL_LEVEL, rv(VPU_37XX_HOST_SS_TIM_IPC_FIFO_STAT))) {
            u32 a = rv(VPU_37XX_HOST_SS_TIM_IPC_FIFO_ATM);
            if (a == 0xffffffffu) return -2;
            ivpu_ipc_hdr *hdr = (ivpu_ipc_hdr *)rxPtr(&ipcRx, a, sizeof(ivpu_ipc_hdr));
            if (!hdr) continue;
            vpu_jsm_msg *m = (vpu_jsm_msg *)rxPtr(&ipcRx, hdr->data_addr, sizeof(vpu_jsm_msg));
            bool match = m && hdr->channel == chan && m->request_id == id;
            if (match) bcopy(m, resp, sizeof(*resp));
            if (m && hdr->channel == VPU_IPC_CHAN_JOB_RET && m->type == VPU_JSM_MSG_JOB_DONE) { doneId = m->payload.job_done.job_id; doneStatus = m->payload.job_done.job_status; jobsDone++; }
            if (m) m->status = VPU_JSM_MSG_FREE;
            hdr->status = IVPU_IPC_HDR_FREE;
            if (m) msgLog(hdr->channel, m);
            if (match) { tx->ipc.status = IVPU_IPC_HDR_FREE; lastIpcType = type; lastRespType = resp->type; lastRespResult = resp->result; lastIpcRc = resp->type == respType ? 0 : -3; return lastIpcRc; }
        }
        IODelay(50);
    }
    lastIpcType = type; lastIpcRc = -1; return -1;
}

// ---- interrupts ----
void MeowNPU::interruptOccurred(IOInterruptEventSource *, int) {
    if (state != kMeowStatePowered && state != kMeowStateBooted) return;
    irqCount++;
    wb(VPU_HW_BTRS_LNL_GLOBAL_INT_MASK, 1);
    u32 bs = rb(VPU_HW_BTRS_LNL_INTERRUPT_STAT) & BTRS_LNL_IRQ_MASK;
    if (bs) {
        if (REG_TEST_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, ATS_ERR, bs)) wb(VPU_HW_BTRS_LNL_ATS_ERR_CLEAR, 1);
        if (REG_TEST_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, CFI0_ERR, bs)) wb(VPU_HW_BTRS_LNL_CFI0_ERR_CLEAR, 1);
        if (REG_TEST_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, CFI1_ERR, bs)) wb(VPU_HW_BTRS_LNL_CFI1_ERR_CLEAR, 1);
        if (REG_TEST_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, IMR0_ERR, bs)) wb(VPU_HW_BTRS_LNL_IMR_ERR_CFI0_CLEAR, 1);
        if (REG_TEST_FLD(VPU_HW_BTRS_LNL_INTERRUPT_STAT, IMR1_ERR, bs)) wb(VPU_HW_BTRS_LNL_IMR_ERR_CFI1_CLEAR, 1);
        wb(VPU_HW_BTRS_LNL_INTERRUPT_STAT, bs);
        LOGN("irq: BTRS status 0x%x", bs);
    }
    u32 is = rv(VPU_37XX_HOST_SS_ICB_STATUS_0) & ICB_0_IRQ_MASK;
    if (is & VPU_37XX_HOST_SS_ICB_STATUS_0_HOST_IPC_FIFO_INT_MASK) { ipcDrain(); if (jobWaiting) gate->commandWakeup(&doneId, false); }
    if (is) { wv(VPU_37XX_HOST_SS_ICB_CLEAR_0, is); if (is & ~VPU_37XX_HOST_SS_ICB_STATUS_0_HOST_IPC_FIFO_INT_MASK) LOGN("irq: ICB0 0x%x gerror 0x%x", is, rv(IVPU_MMU_REG_GERROR)); }
    wb(VPU_HW_BTRS_LNL_GLOBAL_INT_MASK, 0);
}

// ---- lifecycle ----
bool MeowNPU::start(IOService *provider) {
    if (!IOService::start(provider)) return false;
    pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci || pci->configRead32(0) != 0xb03e8086) return false;
    pci->retain();
    origCmd = pci->configRead16(kIOPCIConfigCommand);
    pci->setMemoryEnable(true);
    mapV = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    mapB = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress4);
    if (!mapV || !mapB) { LOGN("BAR map failed"); stop(provider); return false; }
    regv = (volatile u8 *)mapV->getVirtualAddress(); regb = (volatile u8 *)mapB->getVirtualAddress();
    readFuses();
    LOGN("M2.1 attach: rev 0x%02x VPU_STATUS 0x%08x TILE_FUSE cfg 0x%x ratios min %u pn %u max %u. Idle until 'meownpu-ctl boot'.",
         pci->configRead8(kIOPCIConfigRevisionID), rb(VPU_HW_BTRS_LNL_VPU_STATUS), tileFuse, minRatio, pnRatio, maxRatio);
    wl = getWorkLoop(); if (wl) wl->retain();
    gate = IOCommandGate::commandGate(this);
    if (!wl || !gate || wl->addEventSource(gate) != kIOReturnSuccess) { stop(provider); return false; }
    // v0.2.1: MSI is registered only in cmdBoot (userspace-triggered); at system boot we just read fuses,
    // then put PCI CMD back to its firmware value so the device is untouched until 'meownpu-ctl boot'.
    cmdRestore();
    static IOPMPowerState pst[2] = {
        { kIOPMPowerStateVersion1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
        { kIOPMPowerStateVersion1, kIOPMPowerOn, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0 } };
    PMinit(); provider->joinPMtree(this);
    if (registerPowerDriver(this, pst, 2) == kIOReturnSuccess) pmJoined = true; else { PMstop(); }
    LOGN("attach done: CMD restored to 0x%04x, PM %s, MSI deferred to boot", origCmd, pmJoined ? "joined" : "not joined");
    setProperty("MeowNPUState", "off");
    registerService();
    return true;
}
bool MeowNPU::irqAttach() {
    if (irq) return true;
    int msiIndex = -1, t = 0;
    for (int i = 0; pci->getInterruptType(i, &t) == kIOReturnSuccess; i++) if (t & kIOInterruptTypePCIMessaged) { msiIndex = i; break; }
    if (msiIndex < 0) return false;
    irq = IOInterruptEventSource::interruptEventSource(this, OSMemberFunctionCast(IOInterruptEventAction, this, &MeowNPU::interruptOccurred), pci, msiIndex);
    if (irq && wl->addEventSource(irq) == kIOReturnSuccess) irq->enable(); else OSSafeReleaseNULL(irq);
    return irq != nullptr;
}
void MeowNPU::irqDetach() {
    if (!irq) return;
    irq->disable(); if (wl) wl->removeEventSource(irq); OSSafeReleaseNULL(irq);
}
void MeowNPU::cmdRestore() { if (pci) pci->configWrite16(kIOPCIConfigCommand, origCmd); }
IOReturn MeowNPU::quiesce() { // shutdown / restart / PM off / stop: leave the device as firmware gave it
    if (state != kMeowStateOff && state != kMeowStateFailed) cmdSleep();
    irqDetach();
    cmdRestore();
    return kIOReturnSuccess;
}
static IOReturn gQuiesce(OSObject *o, void *, void *, void *, void *) { return ((MeowNPU *)o)->quiesce(); }
void MeowNPU::systemWillShutdown(IOOptionBits spec) {
    if (gate) gate->runAction(gQuiesce); else quiesce();
    LOGN("systemWillShutdown(0x%x): quiesced, CMD 0x%04x", (unsigned)spec, pci ? pci->configRead16(kIOPCIConfigCommand) : 0);
    IOService::systemWillShutdown(spec);
}
IOReturn MeowNPU::setPowerState(unsigned long ps, IOService *) {
    if (ps == 0) { if (gate) gate->runAction(gQuiesce); else quiesce(); LOGN("setPowerState(0): quiesced"); }
    return kIOPMAckImplied;
}
void MeowNPU::freeAll() {
    NpuBo *all[] = {&cdtab, &strtab, &cmdq, &evtq, &bp, &fwver, &fwmem, &logCrit, &logVerb, &shaveNN, &ipcTx, &ipcRx};
    for (NpuBo *b : all) freeBo(b);
    for (u32 i = 0; i < ptCount; i++) freeBo(&pt[i]);
    for (u32 i = 0; i < uboCount; i++) freeBo(&ubo[i]);
    uboCount = 0; uNext[0] = 0x80000000ull; uNext[1] = 0x100000000ull; uNext[2] = 0x200000000ull;
    freeBo(&jobq); dbReg = false;
    ptCount = 0; gPgd = rPgd = uPgd = nullptr; globalNext = RANGE_GLOBAL_START;
}
IOReturn MeowNPU::cmdSleep() {
    if (state == kMeowStateOff) return kIOReturnSuccess;
    if (state == kMeowStateWarmSleep) { // already powered down; just drop the saved fw state + memory (next boot is cold)
        pci->setBusMasterEnable(false); freeAll(); warmEntry = 0;
        state = kMeowStateOff; setProperty("MeowNPUState", "off"); LOGN("sleep: dropped warm state"); return kIOReturnSuccess; }
    wb(VPU_HW_BTRS_LNL_GLOBAL_INT_MASK, 1);
    wv64(VPU_37XX_HOST_SS_ICB_ENABLE_0, 0); wv(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, 0);
    int r = powerDown();
    // pci bus master off before freeing DMA memory
    pci->setBusMasterEnable(false);
    if (sleepFlags & kMeowFlagSleepDetachMsi) irqDetach(); // test switch; default off (0.2.0 behaviour)
    freeAll();
    state = kMeowStateOff; setProperty("MeowNPUState", "off");
    LOGN("sleep: power_down rc %d, VPU_STATUS 0x%08x D0I3 0x%x flags %u", r, rb(VPU_HW_BTRS_LNL_VPU_STATUS), rb(VPU_HW_BTRS_LNL_D0I3_CONTROL), sleepFlags);
    if (sleepFlags & kMeowFlagSleepRestoreCmd) cmdRestore(); // test switch; default off
    return r ? kIOReturnIOError : kIOReturnSuccess;
}
IOReturn MeowNPU::cmdBoot(mach_vm_address_t uaddr, u64 len, task_t task) {
    if (state == kMeowStateBooted) return kIOReturnSuccess;
    if (state == kMeowStateWarmSleep) { if (cmdWake() == kIOReturnSuccess) return kIOReturnSuccess; } // warm first, cold fallback (cmdWake leaves state off on failure)
    if (len < FW_FILE_IMAGE_OFFSET || len > MAX_FW_FILE) return kIOReturnBadArgument;
    IOMemoryDescriptor *umd = IOMemoryDescriptor::withAddressRange(uaddr, len, kIODirectionOut, task);
    if (!umd) return kIOReturnNoMemory;
    u8 *f = (u8 *)IOMalloc(len);
    if (!f || umd->prepare() != kIOReturnSuccess) { if (f) IOFree(f, len); umd->release(); return kIOReturnNoMemory; }
    umd->readBytes(0, f, len); umd->complete(); umd->release();
    u64 t0 = nowNs(); int r; errStage = 0; errCode = 0;
    pci->setMemoryEnable(true);
    readFuses();
    if (!irqAttach()) LOGN("boot: MSI not registered (polling only)");
    pci->setBusMasterEnable(true);
    state = kMeowStatePowered;
    if ((r = powerUp())) { errCode = (u32)r; goto fail; }
    STAGE(20); gPgd = allocPt(); rPgd = allocPt(); uPgd = allocPt(); if (!gPgd || !rPgd || !uPgd) { r = -1; errCode = 1; goto fail; }
    STAGE(21); if ((r = mmuInit())) { errCode = (u32)r; goto fail; }
    STAGE(30); if ((r = fwParseAndSetup(f, len))) { errCode = (u32)r; goto fail; }
    STAGE(40); if ((r = bootFw(((const vpu_firmware_header *)f)->entry_point))) { errCode = (u32)r; goto fail; }
    STAGE(41); if ((r = waitBootMsg())) { errCode = (u32)r; goto fail; }
    // ivpu_hw_irq_clear + irq_enable
    wv64(VPU_37XX_HOST_SS_ICB_CLEAR_0, ICB_0_1_IRQ_MASK);
    wv(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, ITF_FIREWALL_VIOLATION_MASK);
    wv64(VPU_37XX_HOST_SS_ICB_ENABLE_0, ICB_0_1_IRQ_MASK);
    wb(VPU_HW_BTRS_LNL_LOCAL_INT_MASK, (u32)~BTRS_LNL_IRQ_MASK); // unmask handled BTRS sources (Linux: btrs_irq_enable)
    wb(VPU_HW_BTRS_LNL_GLOBAL_INT_MASK, 0);
    IOFree(f, len);
    state = kMeowStateBooted; bootCount++; lastBootNs = nowNs() - t0; errStage = 0;
    setProperty("MeowNPUState", "booted"); setProperty("MeowNPUFirmware", fwVersion);
    LOGN("boot OK in %llu us, fw '%s', pagetables %u", lastBootNs / 1000, fwVersion, ptCount);
    return kIOReturnSuccess;
fail:
    IOFree(f, len);
    LOGN("boot FAILED stage %u code %d VPU_STATUS 0x%08x CR0ACK 0x%x GERROR 0x%x CMDQ_CONS 0x%x FIFO_STAT 0x%x", errStage, r,
         rb(VPU_HW_BTRS_LNL_VPU_STATUS), errStage >= 21 ? rv(IVPU_MMU_REG_CR0ACK) : 0, errStage >= 21 ? rv(IVPU_MMU_REG_GERROR) : 0,
         errStage >= 21 ? rv(IVPU_MMU_REG_CMDQ_CONS) : 0, errStage >= 21 ? rv(VPU_37XX_HOST_SS_TIM_IPC_FIFO_STAT) : 0);
    u32 st = errStage, ec = errCode;
    cmdSleep();
    errStage = st; errCode = ec; state = kMeowStateFailed; setProperty("MeowNPUState", "failed");
    return kIOReturnIOError;
}
IOReturn MeowNPU::cmdPing(MeowNPUPing *out) {
    if (state != kMeowStateBooted) return kIOReturnNotReady;
    vpu_ipc_msg_payload_query_engine_hb pl = {}; pl.engine_idx = VPU_ENGINE_COMPUTE;
    vpu_jsm_msg resp = {}; u64 t0 = nowNs();
    int r = ipcSendRecv(VPU_JSM_MSG_QUERY_ENGINE_HB, VPU_JSM_MSG_QUERY_ENGINE_HB_DONE, &pl, &resp, VPU_IPC_CHAN_ASYNC_CMD);
    out->latency_ns = nowNs() - t0; out->resp_type = resp.type; out->result = r ? (u32)r : resp.result;
    out->heartbeat = resp.payload.query_engine_hb_done.heartbeat;
    lastPingNs = out->latency_ns; lastHb = out->heartbeat;
    LOGN("ping: rc %d resp 0x%x result 0x%x heartbeat %llu latency %llu us", r, resp.type, resp.result, out->heartbeat, out->latency_ns / 1000);
    return r ? kIOReturnTimeout : kIOReturnSuccess;
}
void MeowNPU::cmdStatus(MeowNPUStatus *s) {
    bzero(s, sizeof(*s));
    bool tmpMem = !(pci->configRead16(kIOPCIConfigCommand) & kIOPCICommandMemorySpace);
    if (tmpMem) pci->setMemoryEnable(true);
    s->state = state; s->last_err_stage = errStage; s->last_err = errCode;
    s->vpu_status = rb(VPU_HW_BTRS_LNL_VPU_STATUS); s->tile_fuse = rb(VPU_HW_BTRS_LNL_TILE_FUSE);
    s->fmin_fuse = rb(VPU_HW_BTRS_LNL_FMIN_FUSE); s->fmax_fuse = rb(VPU_HW_BTRS_LNL_FMAX_FUSE);
    s->pll_freq = rb(VPU_HW_BTRS_LNL_PLL_FREQ); s->d0i3_ctrl = rb(VPU_HW_BTRS_LNL_D0I3_CONTROL); s->btrs_int_stat = rb(VPU_HW_BTRS_LNL_INTERRUPT_STAT);
    if (state == kMeowStatePowered || state == kMeowStateBooted) { // REGV only while IP is powered (not in warm sleep)
        s->mmu_cr0ack = rv(IVPU_MMU_REG_CR0ACK); s->mmu_gerror = rv(IVPU_MMU_REG_GERROR); s->mmu_cmdq_cons = rv(IVPU_MMU_REG_CMDQ_CONS);
        s->mmu_evtq_prod = rv(IVPU_MMU_REG_EVTQ_PROD_SEC); s->icb_status0 = rv(VPU_37XX_HOST_SS_ICB_STATUS_0); s->ipc_fifo_stat = rv(VPU_37XX_HOST_SS_TIM_IPC_FIFO_STAT);
    }
    s->irq_count = irqCount; s->boot_count = bootCount; s->last_boot_ns = lastBootNs; s->last_ping_ns = lastPingNs; s->last_heartbeat = lastHb;
    strlcpy(s->fw_version, fwVersion, sizeof(s->fw_version));
    if (tmpMem) cmdRestore();
}
void MeowNPU::stop(IOService *provider) {
    if (gate) gate->runAction(gQuiesce); else if (pci) quiesce();
    irqDetach();
    if (pmJoined) { PMstop(); pmJoined = false; }
    if (gate) { if (wl) wl->removeEventSource(gate); OSSafeReleaseNULL(gate); }
    OSSafeReleaseNULL(wl);
    freeAll();
    OSSafeReleaseNULL(mapV); OSSafeReleaseNULL(mapB); regv = regb = nullptr;
    if (pci) { pci->configWrite16(kIOPCIConfigCommand, origCmd); OSSafeReleaseNULL(pci); }
    IOService::stop(provider);
}
IOReturn MeowNPU::newUserClient(task_t owningTask, void *securityID, UInt32 type, IOUserClient **handler) {
    // type 0: admin (root) full control. type 1 (0.3.0): unprivileged inference client (status, warm sleep/wake, BO/submit/wait only).
    if (type != 1 && IOUserClient::clientHasPrivilege(securityID, kIOClientPrivilegeAdministrator) != kIOReturnSuccess) return kIOReturnNotPrivileged;
    MeowNPUUserClient *uc = OSTypeAlloc(MeowNPUUserClient);
    if (!uc) return kIOReturnNoMemory;
    if (!uc->initWithTask(owningTask, securityID, type) || !uc->attach(this) || !uc->start(this)) { uc->detach(this); uc->release(); return kIOReturnError; }
    *handler = uc; return kIOReturnSuccess;
}
bool MeowNPUUserClient::initWithTask(task_t t, void *sid, UInt32 type) { if (!IOUserClient::initWithTask(t, sid, type)) return false; task = t; ucType = type; return true; }
bool MeowNPUUserClient::start(IOService *provider) { owner = OSDynamicCast(MeowNPU, provider); return owner && IOUserClient::start(provider); }
IOReturn MeowNPUUserClient::clientClose() { if (owner && owner->gate && owner->boClient == this) { owner->gate->runAction(gBoFreeAll); owner->boClient = nullptr; } terminate(); return kIOReturnSuccess; }
IOReturn MeowNPUUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) {
    if (!owner || !owner->gate || owner->boClient != this) return kIOReturnNotPermitted;
    IOMemoryDescriptor *md = nullptr; owner->gate->runAction(gBoMem, (void *)(uintptr_t)type, &md);
    if (!md) return kIOReturnBadArgument;
    md->retain(); *memory = md; *options = 0; return kIOReturnSuccess; }
struct BootArgs { MeowNPU *o; mach_vm_address_t a; u64 l; task_t t; };
static IOReturn gBoot(OSObject *, void *p, void *, void *, void *) { BootArgs *b = (BootArgs *)p; return b->o->cmdBoot(b->a, b->l, b->t); }
static IOReturn gPing(OSObject *o, void *p, void *, void *, void *) { return ((MeowNPU *)o)->cmdPing((MeowNPUPing *)p); }
static IOReturn gQuiesceUC(OSObject *o, void *, void *, void *, void *) { return ((MeowNPU *)o)->quiesce(); }
// ---- 0.2.3 warm D0i3 sleep / wake (Linux ivpu_pm runtime suspend/resume) ----
IOReturn MeowNPU::cmdSleepWarm() {
    if (state != kMeowStateBooted) return kIOReturnNotReady;
    u64 t0 = nowNs();
    vpu_ipc_msg_payload_query_engine_hb pl = {}; pl.engine_idx = 1; // same layout as pwr_d0i3_enter {send_response=1, reserved}
    vpu_jsm_msg resp = {};
    int r = ipcSendRecv(VPU_JSM_MSG_PWR_D0I3_ENTER, VPU_JSM_MSG_PWR_D0I3_ENTER_DONE, &pl, &resp, VPU_IPC_CHAN_GEN_CMD);
    int ri = pollB(VPU_HW_BTRS_LNL_VPU_STATUS, VPU_HW_BTRS_LNL_VPU_STATUS_IDLE_MASK, VPU_HW_BTRS_LNL_VPU_STATUS_IDLE_MASK, TIMEOUT_US);
    wb(VPU_HW_BTRS_LNL_GLOBAL_INT_MASK, 1);
    wv64(VPU_37XX_HOST_SS_ICB_ENABLE_0, 0); wv(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, 0);
    int rp = powerDown();
    pci->setBusMasterEnable(false);
    u64 ret = ((vpu_boot_params *)bp.va)->save_restore_ret_address;
    if (r || ri || rp || !ret) { // no usable warm state: drop everything, next boot is cold
        freeAll(); warmEntry = 0; state = kMeowStateOff; setProperty("MeowNPUState", "off");
        LOGN("sleepwarm: no warm state (ipc %d resp 0x%x idle %d pd %d ret 0x%llx) -> off, next boot cold", r, resp.type, ri, rp, ret);
        return kIOReturnIOError; }
    warmEntry = ret; state = kMeowStateWarmSleep; setProperty("MeowNPUState", "warm-sleep"); warmSleepAtNs = nowNs(); lastSleepWarmNs = warmSleepAtNs - t0;
    LOGN("sleepwarm: OK in %llu us, warm entry 0x%llx, VPU_STATUS 0x%08x D0I3 0x%x", lastSleepWarmNs / 1000, warmEntry, rb(VPU_HW_BTRS_LNL_VPU_STATUS), rb(VPU_HW_BTRS_LNL_D0I3_CONTROL));
    return kIOReturnSuccess;
}
IOReturn MeowNPU::cmdWake() {
    if (state == kMeowStateBooted) return kIOReturnSuccess;
    if (state != kMeowStateWarmSleep || !warmEntry) return kIOReturnNotReady; // caller must cold boot with firmware
    u64 t0 = nowNs(); int r; errStage = 0; errCode = 0;
    pci->setMemoryEnable(true); pci->setBusMasterEnable(true);
    state = kMeowStatePowered;
    if ((r = powerUp())) { errCode = (u32)r; goto fail; }
    STAGE(51); if ((r = mmuInit())) { errCode = (u32)r; goto fail; } // reuses the existing tables (alloc skipped)
    STAGE(52); { vpu_boot_params *b = (vpu_boot_params *)bp.va;
        b->d0i3_residency_time_us = (nowNs() - warmSleepAtNs) / 1000; b->save_restore_ret_address = 0; b->boot_type = VPU_BOOT_TYPE_WARMBOOT;
        __asm__ volatile("sfence" ::: "memory"); }
    STAGE(53); if ((r = bootFw(warmEntry))) { errCode = (u32)r; goto fail; }
    STAGE(54); if ((r = waitBootMsg())) { errCode = (u32)r; goto fail; }
    wv64(VPU_37XX_HOST_SS_ICB_CLEAR_0, ICB_0_1_IRQ_MASK);
    wv(VPU_37XX_HOST_SS_FW_SOC_IRQ_EN, ITF_FIREWALL_VIOLATION_MASK);
    wv64(VPU_37XX_HOST_SS_ICB_ENABLE_0, ICB_0_1_IRQ_MASK);
    wb(VPU_HW_BTRS_LNL_LOCAL_INT_MASK, (u32)~BTRS_LNL_IRQ_MASK);
    wb(VPU_HW_BTRS_LNL_GLOBAL_INT_MASK, 0);
    state = kMeowStateBooted; warmCount++; lastWakeNs = nowNs() - t0; errStage = 0; setProperty("MeowNPUState", "booted");
    LOGN("wake: warm boot OK in %llu us (count %u)", lastWakeNs / 1000, warmCount);
    return kIOReturnSuccess;
fail:
    LOGN("wake: warm boot FAILED stage %u code %d VPU_STATUS 0x%08x -> off, cold boot needed", errStage, r, rb(VPU_HW_BTRS_LNL_VPU_STATUS));
    { u32 st = errStage, ec = errCode; state = kMeowStateBooted; cmdSleep(); errStage = st; errCode = ec; } // full power down + free, state off
    warmEntry = 0;
    return kIOReturnIOError;
}
// ---- 0.3.0 inference: user context (SSID 2), buffer objects, OS-scheduler job queue (ivpu_job.c) ----
void MeowNPU::ipcDrain() {
    while (REG_GET_FLD(VPU_37XX_HOST_SS_TIM_IPC_FIFO_STAT, FILL_LEVEL, rv(VPU_37XX_HOST_SS_TIM_IPC_FIFO_STAT))) {
        u32 a = rv(VPU_37XX_HOST_SS_TIM_IPC_FIFO_ATM);
        if (a == 0xffffffffu) return;
        ivpu_ipc_hdr *hdr = (ivpu_ipc_hdr *)rxPtr(&ipcRx, a, sizeof(ivpu_ipc_hdr));
        if (!hdr) continue;
        vpu_jsm_msg *m = (vpu_jsm_msg *)rxPtr(&ipcRx, hdr->data_addr, sizeof(vpu_jsm_msg));
        if (m && hdr->channel == VPU_IPC_CHAN_JOB_RET && m->type == VPU_JSM_MSG_JOB_DONE) { doneId = m->payload.job_done.job_id; doneStatus = m->payload.job_done.job_status; jobsDone++; }
        if (m) msgLog(hdr->channel, m);
        if (m) m->status = VPU_JSM_MSG_FREE;
        hdr->status = IVPU_IPC_HDR_FREE;
    }
}
void MeowNPU::tlbInvUser() {
    if (state != kMeowStateBooted) return; // warm wake / cold boot re-run CFGI_ALL + TLBI_NSNH_ALL
    mmuCmd(FIELD_PREP(IVPU_MMU_CMD_OPCODE, 0x11 /* CMD_TLBI_NH_ASID */) | ((u64)USER_SSID << 48), 0); mmuSync();
}
IOReturn MeowNPU::boAlloc(u64 size, u32 type, u64 *handle, u64 *vpu) {
    if (state != kMeowStateBooted && state != kMeowStateWarmSleep) return kIOReturnNotReady;
    if (!uPgd || type > kMeowBoDma || !size || size > (64ull << 20)) return kIOReturnBadArgument;
    if (uboCount >= kMaxUbo) return kIOReturnNoResources;
    NpuBo *b = &ubo[uboCount];
    if (!allocBo(b, size, false)) return kIOReturnNoMemory;
    static const u32 kRange[3] = {1, 0, 2}; // fw -> user range 0x1_0000_0000, shave -> 0x8000_0000 (ivpu_gem: HIGH_MEM/SHAVE), dma -> 0x2_0000_0000
    u32 ri = kRange[type]; u64 va = uNext[ri]; uNext[ri] += (b->size + 0xffff) & ~0xffffull;
    if (!mapBo(uPgd, b, va, false)) { freeBo(b); return kIOReturnNoResources; }
    *handle = uboCount++; *vpu = va;
    return kIOReturnSuccess;
}
IOReturn MeowNPU::boFreeAll() {
    if (!uboCount) return kIOReturnSuccess;
    if (jobsSubmitted != jobsDone && state == kMeowStateBooted) LOGN("bo: free with %u jobs in flight", jobsSubmitted - jobsDone);
    for (u32 i = 0; i < uboCount; i++) { // clear PTEs (tables stay), then drop memory
        NpuBo *b = &ubo[i];
        for (u64 off = 0; off < b->size; off += 4096) unmapPage(uPgd, b->vpu + off);
        freeBo(b);
    }
    uboCount = 0; uNext[0] = 0x80000000ull; uNext[1] = 0x100000000ull; uNext[2] = 0x200000000ull;
    tlbInvUser();
    return kIOReturnSuccess;
}
IOMemoryDescriptor *MeowNPU::boMemory(u32 h) { return h < uboCount ? ubo[h].md : nullptr; }
IOReturn MeowNPU::submit(u64 cmdVpu, u64 *jobId) {
    if (state != kMeowStateBooted) return kIOReturnNotReady;
    if (!dbReg) {
        if (!jobq.md) { if (!globalBo(&jobq, 4096)) return kIOReturnNoMemory; }
        vpu_job_queue *q = (vpu_job_queue *)jobq.va; bzero(q, 4096); q->header.engine_idx = VPU_ENGINE_COMPUTE;
        __asm__ volatile("sfence" ::: "memory");
        vpu_jsm_msg req = {}; req.payload.register_db.db_idx = USER_DB_ID; req.payload.register_db.jobq_base = jobq.vpu;
        req.payload.register_db.jobq_size = 4096; req.payload.register_db.host_ssid = USER_SSID;
        vpu_jsm_msg resp = {};
        int r = ipcSendRecv(VPU_JSM_MSG_REGISTER_DB, VPU_JSM_MSG_REGISTER_DB_DONE, (const vpu_ipc_msg_payload_query_engine_hb *)&req.payload, &resp, VPU_IPC_CHAN_ASYNC_CMD);
        if (r) { LOGN("submit: REGISTER_DB failed %d resp 0x%x", r, resp.type); return kIOReturnIOError; }
        dbReg = true; LOGN("submit: doorbell %u registered, jobq 0x%llx ssid %u", USER_DB_ID, jobq.vpu, USER_SSID);
    }
    vpu_job_queue *q = (vpu_job_queue *)jobq.va;
    u32 n = (u32)((4096 - sizeof(vpu_job_queue_header)) / sizeof(union vpu_jobq_slot));
    u32 tail = q->header.tail, next = (tail + 1) % n;
    if (next == q->header.head) return kIOReturnBusy;
    vpu_job_queue_entry *e = &q->slot[tail].job; bzero(e, sizeof(*e));
    e->batch_buf_addr = cmdVpu; e->job_id = jobNext; e->flags = 0;
    __asm__ volatile("sfence" ::: "memory");
    q->header.tail = next;
    __asm__ volatile("sfence" ::: "memory");
    wv(VPU_40XX_CPU_SS_DOORBELL_0 + USER_DB_ID * (VPU_40XX_CPU_SS_DOORBELL_1 - VPU_40XX_CPU_SS_DOORBELL_0), VPU_40XX_CPU_SS_DOORBELL_0_SET_MASK);
    *jobId = jobNext++; jobsSubmitted++;
    return kIOReturnSuccess;
}
IOReturn MeowNPU::jobWait(u32 id, u32 timeoutUs, u64 *status, u64 *waitNs, u64 *evOut) {
    if (state != kMeowStateBooted) return kIOReturnNotReady;
    u64 t0 = nowNs(), dl = t0 + (u64)timeoutUs * 1000ull;
    for (;;) {
        ipcDrain();
        if (doneId == id) { *status = doneStatus; *waitNs = nowNs() - t0; *evOut = rv(IVPU_MMU_REG_EVTQ_PROD_SEC); return kIOReturnSuccess; }
        u64 now = nowNs(); if (now > dl) break;
        if (irqCount > 2 && !(sleepFlags & 0x100)) { // MSI works: sleep on the gate until JOB_DONE irq (or 2 ms poll tick)
            u64 until = now + 2000000ull; if (until > dl) until = dl; AbsoluteTime at; nanoseconds_to_absolutetime(until, &at);
            jobWaiting = true; gate->commandSleep(&doneId, at, THREAD_UNINT); jobWaiting = false;
        } else IODelay(5);
    }
    *status = 0xffffffffull; *waitNs = nowNs() - t0; *evOut = rv(IVPU_MMU_REG_EVTQ_PROD_SEC);
    u32 *ev = (u32 *)evtq.va;
    LOGN("job %u timeout: head %u tail %u doneId %u evtq prod 0x%x ev0 %08x %08x %08x %08x %08x %08x", id, ((vpu_job_queue *)jobq.va)->header.head, ((vpu_job_queue *)jobq.va)->header.tail, doneId, (u32)*evOut, ev[0], ev[1], ev[2], ev[3], ev[4], ev[5]);
    return kIOReturnTimeout;
}
void MeowNPU::msgLog(u32 ch, const vpu_jsm_msg *m) {
    MeowNPUMsgLog *l = &msgs[msgCount++ % 8]; l->chan = ch; l->type = m->type; l->status = m->status; l->request_id = m->request_id; l->result = m->result;
    bcopy(&m->payload, l->w, sizeof(l->w));
}
void MeowNPU::cmdDebug(MeowNPUDebug *d) {
    bzero(d, sizeof(*d));
    d->last_ipc_rc = lastIpcRc; d->last_ipc_type = lastIpcType; d->last_resp_type = lastRespType; d->last_resp_result = lastRespResult; d->db_reg = dbReg;
    if (jobq.va) { d->jobq_head = ((vpu_job_queue *)jobq.va)->header.head; d->jobq_tail = ((vpu_job_queue *)jobq.va)->header.tail; d->jobq_vpu = jobq.vpu; }
    d->done_id = doneId; d->done_status = doneStatus; d->jobs_done = jobsDone; d->jobs_submitted = jobsSubmitted; d->msg_count = msgCount; d->irq_count = irqCount; d->ubo_count = uboCount;
    bcopy(msgs, d->msgs, sizeof(msgs));
    if (state == kMeowStateBooted) { ipcDrain(); d->evtq_prod = rv(IVPU_MMU_REG_EVTQ_PROD_SEC); d->evtq_cons = rv(IVPU_MMU_REG_EVTQ_CONS_SEC); }
    if (evtq.va) bcopy(evtq.va, d->evt, sizeof(d->evt));
}
static IOReturn gDebug(OSObject *o, void *p, void *, void *, void *) { ((MeowNPU *)o)->cmdDebug((MeowNPUDebug *)p); return kIOReturnSuccess; }
static IOReturn gBoFreeAll(OSObject *o, void *, void *, void *, void *) { return ((MeowNPU *)o)->boFreeAll(); }
struct UcArgs { MeowNPU *o; IOExternalMethodArguments *a; };
static IOReturn gBoAlloc(OSObject *o, void *p, void *, void *, void *) { IOExternalMethodArguments *a = (IOExternalMethodArguments *)p;
    return ((MeowNPU *)o)->boAlloc(a->scalarInput[0], (u32)a->scalarInput[1], &a->scalarOutput[0], &a->scalarOutput[1]); }
static IOReturn gSubmit(OSObject *o, void *p, void *, void *, void *) { IOExternalMethodArguments *a = (IOExternalMethodArguments *)p;
    return ((MeowNPU *)o)->submit(a->scalarInput[0], &a->scalarOutput[0]); }
static IOReturn gJobWait(OSObject *o, void *p, void *, void *, void *) { IOExternalMethodArguments *a = (IOExternalMethodArguments *)p;
    return ((MeowNPU *)o)->jobWait((u32)a->scalarInput[0], (u32)a->scalarInput[1], &a->scalarOutput[0], &a->scalarOutput[1], &a->scalarOutput[2]); }
static IOReturn gBoMem(OSObject *o, void *h, void *out, void *, void *) { *(IOMemoryDescriptor **)out = ((MeowNPU *)o)->boMemory((u32)(uintptr_t)h); return kIOReturnSuccess; }
static IOReturn gSleepWarm(OSObject *o, void *, void *, void *, void *) { return ((MeowNPU *)o)->cmdSleepWarm(); }
static IOReturn gWake(OSObject *o, void *p, void *, void *, void *) { IOReturn r = ((MeowNPU *)o)->cmdWake(); return r; }
static IOReturn gSleep(OSObject *o, void *, void *, void *, void *) { return ((MeowNPU *)o)->cmdSleep(); }
static IOReturn gStatus(OSObject *o, void *p, void *, void *, void *) { ((MeowNPU *)o)->cmdStatus((MeowNPUStatus *)p); return kIOReturnSuccess; }
IOReturn MeowNPUUserClient::externalMethod(uint32_t sel, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *) {
    if (!owner || !owner->gate) return kIOReturnNotReady;
    if (ucType == 1 && (sel == kMeowNPUBoot || sel == kMeowNPUSleep || sel == kMeowNPUFlags || sel == kMeowNPUQuiesce)) return kIOReturnNotPrivileged;
    switch (sel) {
    case kMeowNPUStatus:
        if (a->structureOutputSize < sizeof(MeowNPUStatus)) return kIOReturnBadArgument;
        a->structureOutputSize = sizeof(MeowNPUStatus);
        return owner->gate->runAction(gStatus, a->structureOutput);
    case kMeowNPUBoot: {
        if (a->scalarInputCount != 2) return kIOReturnBadArgument;
        BootArgs b = { owner, (mach_vm_address_t)a->scalarInput[0], a->scalarInput[1], task };
        return owner->gate->runAction(gBoot, &b);
    }
    case kMeowNPUPing:
        if (a->structureOutputSize < sizeof(MeowNPUPing)) return kIOReturnBadArgument;
        a->structureOutputSize = sizeof(MeowNPUPing);
        return owner->gate->runAction(gPing, a->structureOutput);
    case kMeowNPUSleep: return owner->gate->runAction(gSleep);
    case kMeowNPUFlags: {
        if (a->scalarOutputCount < 1) return kIOReturnBadArgument;
        a->scalarOutput[0] = owner->sleepFlags;
        if (a->scalarInputCount >= 1) owner->sleepFlags = (u32)a->scalarInput[0] & (kMeowFlagSleepDetachMsi | kMeowFlagSleepRestoreCmd);
        return kIOReturnSuccess; }
    case kMeowNPUQuiesce: return owner->gate->runAction(gQuiesceUC);
    case kMeowNPUSleepWarm: return owner->gate->runAction(gSleepWarm);
    case kMeowNPUWake: return owner->gate->runAction(gWake);
    case kMeowNPUBoAlloc:
        if (a->scalarInputCount != 2 || a->scalarOutputCount < 2) return kIOReturnBadArgument;
        if (owner->boClient && owner->boClient != this) return kIOReturnExclusiveAccess;
        owner->boClient = this; a->scalarOutputCount = 2; return owner->gate->runAction(gBoAlloc, a);
    case kMeowNPUBoFreeAll: if (owner->boClient != this) return kIOReturnNotPermitted; owner->boClient = nullptr; return owner->gate->runAction(gBoFreeAll);
    case kMeowNPUSubmit:
        if (owner->boClient != this || a->scalarInputCount != 1 || a->scalarOutputCount < 1) return kIOReturnBadArgument;
        a->scalarOutputCount = 1; return owner->gate->runAction(gSubmit, a);
    case kMeowNPUDebug:
        if (a->structureOutputSize < sizeof(MeowNPUDebug)) return kIOReturnBadArgument;
        a->structureOutputSize = sizeof(MeowNPUDebug); return owner->gate->runAction(gDebug, a->structureOutput);
    case kMeowNPUJobWait:
        if (a->scalarInputCount != 2 || a->scalarOutputCount < 3) return kIOReturnBadArgument;
        a->scalarOutputCount = 3; return owner->gate->runAction(gJobWait, a);
    }
    return kIOReturnUnsupported;
}
