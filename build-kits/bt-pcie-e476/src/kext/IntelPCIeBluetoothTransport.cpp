/*
 * IntelPCIeBluetoothTransport.cpp
 *
 * Complete XNU IOKit PCIe Transport Driver for Intel Scorpius Peak Bluetooth
 * (PCI 8086:E476, Subsys 8086:000E — ONEXPLAYER X2, macOS 26 Tahoe x86_64).
 *
 * Hardware protocol ported directly from upstream Linux torvalds/linux:
 *   drivers/bluetooth/btintel_pcie.h, btintel_pcie.c, btintel.h, btintel.c
 *
 * Compiles cleanly against acidanthera/MacKernelSDK with Clang
 * (-arch x86_64 -mkernel -fapple-kext -fno-rtti -fno-exceptions).
 */

#include "IntelPCIeBluetoothTransport.hpp"

#include <IOKit/IOLib.h>
#include <libkern/OSByteOrder.h>
#include <libkern/OSAtomic.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <string.h>

#define BTLOG(fmt, ...) IOLog("IntelPCIeBT: " fmt "\n", ##__VA_ARGS__)

/*
 * Apple IOPCIFamilyDefinitions.h (macOS 13+):
 *   kIOInterruptTypePCIMessaged  = 0x00010000
 *   kIOInterruptTypePCIMessagedX = 0x00020000
 *
 * acidanthera/MacKernelSDK is based on macOS 11 headers and does not declare
 * kIOInterruptTypePCIMessagedX or IOPCIDevice::configureInterrupts().
 * Declare the exact LP64 Itanium C++ ABI symbol exported by com.apple.iokit.IOPCIFamily
 * on macOS 13-26 Tahoe so this kext compiles cleanly against MacKernelSDK while
 * explicitly selecting MSI-X (1 vector) before IOPCIBridge resolves interrupts.
 */
static constexpr uint32_t kIntelBTPciInterruptTypeMSIX = 0x00020000U;

extern "C" {
IOReturn _ZN11IOPCIDevice19configureInterruptsEjjjj(IOPCIDevice *self,
                                                   UInt32 interruptType,
                                                   UInt32 numRequired,
                                                   UInt32 numRequested,
                                                   IOOptionBits options);
}

static inline size_t alignUp(size_t val, size_t align) {
    return (val + align - 1U) & ~(align - 1U);
}

static inline uint16_t readLE16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static inline uint32_t readLE32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

/* ============================================================================
 * IntelPCIeBluetoothTransport
 * ============================================================================ */

OSDefineMetaClassAndStructors(IntelPCIeBluetoothTransport, IOService)

inline void IntelPCIeBluetoothTransport::memoryBarrier() const {
    __sync_synchronize();
    OSSynchronizeIO();
}

inline uint32_t IntelPCIeBluetoothTransport::readReg32(uint32_t offset) const {
    return OSReadLittleInt32(fBar0Base, offset);
}

inline void IntelPCIeBluetoothTransport::writeReg32(uint32_t offset, uint32_t value) const {
    OSWriteLittleInt32(fBar0Base, offset, value);
    memoryBarrier();
}

inline void IntelPCIeBluetoothTransport::writeReg8(uint32_t offset, uint8_t value) const {
    fBar0Base[offset] = value;
    memoryBarrier();
}

inline void IntelPCIeBluetoothTransport::setRegBits(uint32_t offset, uint32_t bits) const {
    writeReg32(offset, readReg32(offset) | bits);
}

inline void IntelPCIeBluetoothTransport::clearRegBits(uint32_t offset, uint32_t bits) const {
    writeReg32(offset, readReg32(offset) & ~bits);
}

bool IntelPCIeBluetoothTransport::init(OSDictionary *dictionary) {
    if (!IOService::init(dictionary))
        return false;

    fIrqLock    = IOSimpleLockAlloc();
    fFwLock     = IOLockAlloc();
    fTxLock     = IOLockAlloc();
    fWaitLock   = IOLockAlloc();
    fRxFifoLock = IOLockAlloc();
    fClientLock = IOLockAlloc();
    fRxFifo     = static_cast<IntelBTRxPacket *>(
        IOMalloc(sizeof(IntelBTRxPacket) * kIntelBTRxFifoSlots));

    if (!fIrqLock || !fFwLock || !fTxLock || !fWaitLock ||
        !fRxFifoLock || !fClientLock || !fRxFifo)
        return false;

    bzero(fRxFifo, sizeof(IntelBTRxPacket) * kIntelBTRxFifoSlots);
    bzero(fStagedBlobs, sizeof(fStagedBlobs));
    bzero(&fLastVersionTLV, sizeof(fLastVersionTLV));
    return true;
}

void IntelPCIeBluetoothTransport::free() {
    freeStagedBlobs();
    if (fRxFifo) {
        IOFree(fRxFifo, sizeof(IntelBTRxPacket) * kIntelBTRxFifoSlots);
        fRxFifo = nullptr;
    }
    if (fClientLock) { IOLockFree(fClientLock); fClientLock = nullptr; }
    if (fRxFifoLock) { IOLockFree(fRxFifoLock); fRxFifoLock = nullptr; }
    if (fWaitLock)   { IOLockFree(fWaitLock);   fWaitLock   = nullptr; }
    if (fTxLock)     { IOLockFree(fTxLock);     fTxLock     = nullptr; }
    if (fFwLock)     { IOLockFree(fFwLock);     fFwLock     = nullptr; }
    if (fIrqLock)    { IOSimpleLockFree(fIrqLock); fIrqLock = nullptr; }
    IOService::free();
}

IOService *IntelPCIeBluetoothTransport::probe(IOService *provider, SInt32 *score) {
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci)
        return nullptr;

    uint16_t vid  = pci->configRead16(kIOPCIConfigVendorID);
    uint16_t did  = pci->configRead16(kIOPCIConfigDeviceID);
    uint16_t svid = pci->configRead16(kIOPCIConfigSubSystemVendorID);
    uint16_t sdid = pci->configRead16(kIOPCIConfigSubSystemID);

    if (vid != BTINTEL_PCI_VENDOR_ID ||
        (did != BTINTEL_PCIE_DEVICE_ID_PTL_FMP2 && did != BTINTEL_PCIE_DEVICE_ID_PTL_H484))
        return nullptr;

    BTLOG("probe matched Intel Scorpius Peak PCIe BT %04x:%04x subsys %04x:%04x",
          vid, did, svid, sdid);
    return IOService::probe(provider, score);
}

bool IntelPCIeBluetoothTransport::start(IOService *provider) {
    if (!IOService::start(provider))
        return false;

    fPciDevice = OSDynamicCast(IOPCIDevice, provider);
    if (!fPciDevice || !fPciDevice->open(this)) {
        BTLOG("failed to open IOPCIDevice provider");
        return false;
    }

    fWorkLoop = IOWorkLoop::workLoop();
    fCommandGate = IOCommandGate::commandGate(this);
    if (!fWorkLoop || !fCommandGate || fWorkLoop->addEventSource(fCommandGate) != kIOReturnSuccess) {
        BTLOG("failed to create workloop / command gate");
        goto fail;
    }

    /* Enable PCI memory space & bus mastering */
    fPciDevice->setMemoryEnable(true);
    fPciDevice->setBusMasterEnable(true);

    if (!mapBar0())
        goto fail;

    /* 1. Shared hardware reset for a clean start before configuring MSI-X */
    if (resetBtHardware() != kIOReturnSuccess) {
        BTLOG("initial CSR shared hardware reset failed");
        goto fail;
    }

    /* 2. Allocate 1 MSI-X vector & map IVAR causes */
    if (!setupMsixInterrupts())
        goto fail;
    configureMsixCauses();

    /* 3. Allocate 128B-aligned DMA descriptor pool + per-slot 4KB TX/RX buffers */
    if (!allocateDmaRings())
        goto fail;

    /* 4. Enable BT function & wait for GP0 alive in primary ROM bootloader stage */
    if (enableBtBootRom() != kIOReturnSuccess) {
        BTLOG("failed to boot Scorpius Peak primary ROM");
        goto fail;
    }

    /* Capture CNVi / CNVr hardware IDs from CSR */
    fCnviReg = readReg32(BTINTEL_PCIE_CSR_HW_REV_REG);
    fCnvrReg = readReg32(BTINTEL_PCIE_CSR_RF_ID_REG);
    BTLOG("ROM alive! CNVi(HW_REV)=0x%08x CNVr(RF_ID)=0x%08x boot_stage=0x%08x",
          fCnviReg, fCnvrReg, fBootStageCache);

    setProperty("IntelBT-CNVi", fCnviReg, 32);
    setProperty("IntelBT-CNVr", fCnvrReg, 32);
    setProperty("IntelBT-BootStage", fBootStageCache, 32);
    setProperty("IntelBT-Stage", "ROM-Bootloader");

    /* 5. Post (64 - 3) = 61 RX buffers to the device */
    if (startRxQueue() != kIOReturnSuccess) {
        BTLOG("failed to arm initial RX FRBD queue");
        goto fail;
    }

    registerService();
    return true;

fail:
    stop(provider);
    return false;
}

void IntelPCIeBluetoothTransport::stop(IOService *provider) {
    /* Wake any blocked userspace RX readers */
    IOLockLock(fRxFifoLock);
    IOLockWakeup(fRxFifoLock, &fRxFifoHead, false);
    IOLockUnlock(fRxFifoLock);

    if (fBar0Base) {
        disableMsixInterrupts();
        (void)resetBtHardware();
    }
    teardownMsixInterrupts();
    freeDmaRings();
    unmapBar0();
    freeStagedBlobs();

    if (fWorkLoop && fCommandGate) {
        fWorkLoop->removeEventSource(fCommandGate);
    }
    OSSafeReleaseNULL(fCommandGate);
    OSSafeReleaseNULL(fWorkLoop);

    if (fPciDevice) {
        fPciDevice->setBusMasterEnable(false);
        fPciDevice->close(this);
        fPciDevice = nullptr;
    }
    IOService::stop(provider);
}

/* ============================================================================
 * BAR0 Mapping & 64-bit Coherent DMA Pool Allocation
 * ============================================================================ */

bool IntelPCIeBluetoothTransport::mapBar0() {
    fBar0Map = fPciDevice->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (!fBar0Map) {
        BTLOG("failed to map PCI BAR0");
        return false;
    }
    fBar0Base = reinterpret_cast<volatile uint8_t *>(fBar0Map->getVirtualAddress());
    BTLOG("BAR0 mapped virt=%p len=0x%llx", fBar0Base,
          static_cast<unsigned long long>(fBar0Map->getLength()));
    return fBar0Base != nullptr;
}

void IntelPCIeBluetoothTransport::unmapBar0() {
    fBar0Base = nullptr;
    OSSafeReleaseNULL(fBar0Map);
}

bool IntelPCIeBluetoothTransport::allocDmaRegion(IntelBTDmaRegion *region,
                                                 size_t size,
                                                 size_t alignment,
                                                 bool uncached) {
    bzero(region, sizeof(*region));

    IOOptionBits opts = kIODirectionInOut | kIOMemoryPhysicallyContiguous;
    if (uncached)
        opts |= kIOMapInhibitCache;

    /* 0xFFFFFFFFFFFFF000ULL enforces 4KB physical alignment across full 64-bit address space */
    region->memDesc = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, opts, size, 0xFFFFFFFFFFFFF000ULL);
    if (!region->memDesc)
        return false;

    if (region->memDesc->prepare(kIODirectionInOut) != kIOReturnSuccess) {
        OSSafeReleaseNULL(region->memDesc);
        return false;
    }

    region->dmaCmd = IODMACommand::withSpecification(
        kIODMACommandOutputHost64, 64, 0, IODMACommand::kMapped, 0,
        static_cast<uint32_t>(alignment));
    if (!region->dmaCmd) {
        region->memDesc->complete();
        OSSafeReleaseNULL(region->memDesc);
        return false;
    }

    if (region->dmaCmd->setMemoryDescriptor(region->memDesc, true) != kIOReturnSuccess) {
        OSSafeReleaseNULL(region->dmaCmd);
        region->memDesc->complete();
        OSSafeReleaseNULL(region->memDesc);
        return false;
    }

    UInt64 offset = 0;
    IODMACommand::Segment64 seg {};
    UInt32 numSegs = 1;
    if (region->dmaCmd->gen64IOVMSegments(&offset, &seg, &numSegs) != kIOReturnSuccess ||
        numSegs != 1 || seg.fLength < size) {
        region->dmaCmd->clearMemoryDescriptor();
        OSSafeReleaseNULL(region->dmaCmd);
        region->memDesc->complete();
        OSSafeReleaseNULL(region->memDesc);
        return false;
    }

    region->vaddr = region->memDesc->getBytesNoCopy();
    region->paddr = seg.fIOVMAddr;
    region->size  = size;
    bzero(region->vaddr, size);
    return true;
}

void IntelPCIeBluetoothTransport::freeDmaRegion(IntelBTDmaRegion *region) {
    if (region->dmaCmd) {
        region->dmaCmd->clearMemoryDescriptor();
        OSSafeReleaseNULL(region->dmaCmd);
    }
    if (region->memDesc) {
        region->memDesc->complete();
        OSSafeReleaseNULL(region->memDesc);
    }
    region->vaddr = nullptr;
    region->paddr = 0;
    region->size  = 0;
}

bool IntelPCIeBluetoothTransport::allocateDmaRings() {
    /*
     * Mirror Linux btintel_pcie_alloc():
     * Pack TFD[32] + URBD0[32] + FRBD[64] + URBD1[64] + 4xIA + ctx_info
     * into one 128-byte-aligned physically contiguous DMA page (2688B <= 4096B).
     * Allocate each 4KB TX (32) and RX (64) buffer individually so late kmutil load
     * never fails due to multi-page physical memory fragmentation.
     */
    const size_t tfdSize   = alignUp(sizeof(btintel_pcie_tfd)   * BTINTEL_PCIE_TX_DESCS_COUNT, BTINTEL_PCIE_DMA_ALIGN_128B);
    const size_t urbd0Size = alignUp(sizeof(btintel_pcie_urbd0) * BTINTEL_PCIE_TX_DESCS_COUNT, BTINTEL_PCIE_DMA_ALIGN_128B);
    const size_t frbdSize  = alignUp(sizeof(btintel_pcie_frbd)  * BTINTEL_PCIE_RX_DESCS_COUNT, BTINTEL_PCIE_DMA_ALIGN_128B);
    const size_t urbd1Size = alignUp(sizeof(btintel_pcie_urbd1) * BTINTEL_PCIE_RX_DESCS_COUNT, BTINTEL_PCIE_DMA_ALIGN_128B);
    const size_t iaSize    = alignUp(sizeof(uint16_t) * BTINTEL_PCIE_NUM_QUEUES,               BTINTEL_PCIE_DMA_ALIGN_128B);
    const size_t ctxSize   = alignUp(sizeof(btintel_pcie_ctx_info),                            BTINTEL_PCIE_DMA_ALIGN_128B);
    const size_t totalCtrl = tfdSize + urbd0Size + frbdSize + urbd1Size + (iaSize * 4U) + ctxSize;

    if (!allocDmaRegion(&fCtrlPool, totalCtrl, BTINTEL_PCIE_DMA_ALIGN_128B, true)) {
        BTLOG("failed to allocate DMA control pool (%zu bytes)", totalCtrl);
        return false;
    }

    for (uint32_t i = 0; i < BTINTEL_PCIE_TX_DESCS_COUNT; ++i) {
        if (!allocDmaRegion(&fTxBufs[i], BTINTEL_PCIE_BUFFER_SIZE, BTINTEL_PCIE_PAGE_SIZE, false)) {
            BTLOG("failed to allocate TX DMA buffer %u", i);
            freeDmaRings();
            return false;
        }
    }

    for (uint32_t i = 0; i < BTINTEL_PCIE_RX_DESCS_COUNT; ++i) {
        if (!allocDmaRegion(&fRxBufs[i], BTINTEL_PCIE_BUFFER_SIZE, BTINTEL_PCIE_PAGE_SIZE, false)) {
            BTLOG("failed to allocate RX DMA buffer %u", i);
            freeDmaRings();
            return false;
        }
    }

    uint8_t *v = static_cast<uint8_t *>(fCtrlPool.vaddr);
    uint64_t p = fCtrlPool.paddr;

    fTfds        = reinterpret_cast<btintel_pcie_tfd *>(v);    fTfdsPaddr   = p; v += tfdSize;   p += tfdSize;
    fUrbd0s      = reinterpret_cast<btintel_pcie_urbd0 *>(v);  fUrbd0sPaddr = p; v += urbd0Size; p += urbd0Size;
    fFrbds       = reinterpret_cast<btintel_pcie_frbd *>(v);   fFrbdsPaddr  = p; v += frbdSize;  p += frbdSize;
    fUrbd1s      = reinterpret_cast<btintel_pcie_urbd1 *>(v);  fUrbd1sPaddr = p; v += urbd1Size; p += urbd1Size;

    fTrHia       = reinterpret_cast<volatile uint16_t *>(v);   fTrHiaPaddr  = p; v += iaSize;    p += iaSize;
    fTrTia       = reinterpret_cast<volatile uint16_t *>(v);   fTrTiaPaddr  = p; v += iaSize;    p += iaSize;
    fCrHia       = reinterpret_cast<volatile uint16_t *>(v);   fCrHiaPaddr  = p; v += iaSize;    p += iaSize;
    fCrTia       = reinterpret_cast<volatile uint16_t *>(v);   fCrTiaPaddr  = p; v += iaSize;    p += iaSize;

    fCtxInfo      = reinterpret_cast<btintel_pcie_ctx_info *>(v);
    fCtxInfoPaddr = p;

    initContextInfo();
    BTLOG("DMA rings allocated: ctrl=%zuB ctx_paddr=0x%llx tx=%ux4KB rx=%ux4KB",
          totalCtrl, static_cast<unsigned long long>(fCtxInfoPaddr),
          BTINTEL_PCIE_TX_DESCS_COUNT, BTINTEL_PCIE_RX_DESCS_COUNT);
    return true;
}

void IntelPCIeBluetoothTransport::freeDmaRings() {
    for (uint32_t i = 0; i < BTINTEL_PCIE_RX_DESCS_COUNT; ++i)
        freeDmaRegion(&fRxBufs[i]);
    for (uint32_t i = 0; i < BTINTEL_PCIE_TX_DESCS_COUNT; ++i)
        freeDmaRegion(&fTxBufs[i]);
    freeDmaRegion(&fCtrlPool);

    fCtxInfo = nullptr;
    fTfds = nullptr; fUrbd0s = nullptr;
    fFrbds = nullptr; fUrbd1s = nullptr;
    fTrHia = fTrTia = fCrHia = fCrTia = nullptr;
}

void IntelPCIeBluetoothTransport::initContextInfo() {
    bzero(fCtxInfo, sizeof(*fCtxInfo));
    fCtxInfo->version         = 0x0001;
    fCtxInfo->size            = sizeof(*fCtxInfo);
    fCtxInfo->config          = 0x0000;
    fCtxInfo->addr_tr_hia     = fTrHiaPaddr;
    fCtxInfo->addr_tr_tia     = fTrTiaPaddr;
    fCtxInfo->addr_cr_hia     = fCrHiaPaddr;
    fCtxInfo->addr_cr_tia     = fCrTiaPaddr;
    fCtxInfo->num_tr_ia       = BTINTEL_PCIE_NUM_QUEUES;
    fCtxInfo->num_cr_ia       = BTINTEL_PCIE_NUM_QUEUES;
    fCtxInfo->rbd_size        = BTINTEL_PCIE_RBD_SIZE_4K;
    fCtxInfo->addr_tfdq       = fTfdsPaddr;
    fCtxInfo->addr_urbdq0     = fUrbd0sPaddr;
    fCtxInfo->num_tfdq        = BTINTEL_PCIE_TX_DESCS_COUNT;
    fCtxInfo->num_urbdq0      = BTINTEL_PCIE_TX_DESCS_COUNT;
    fCtxInfo->tfdq_db_vec     = BTINTEL_PCIE_TXQ_NUM;
    fCtxInfo->urbdq0_db_vec   = BTINTEL_PCIE_TXQ_NUM;
    fCtxInfo->addr_frbdq      = fFrbdsPaddr;
    fCtxInfo->addr_urbdq1     = fUrbd1sPaddr;
    fCtxInfo->num_frbdq       = BTINTEL_PCIE_RX_DESCS_COUNT;
    fCtxInfo->frbdq_db_vec    = BTINTEL_PCIE_RXQ_NUM;
    fCtxInfo->num_urbdq1      = BTINTEL_PCIE_RX_DESCS_COUNT;
    fCtxInfo->urbdq_db_vec    = BTINTEL_PCIE_RXQ_NUM;
    fCtxInfo->tr_msi_vec      = 0;
    fCtxInfo->cr_msi_vec      = 0;

    /* Route firmware debug traces to WiFi DBGC (Linux default: zero host DBGC alloc) */
    fCtxInfo->dbg_output_mode = BTINTEL_PCIE_WIFI_DBGC;
    fCtxInfo->dbgc_addr       = 0;
    fCtxInfo->dbgc_size       = 0;
    fCtxInfo->dbg_preset      = 0x00;
    memoryBarrier();
}

void IntelPCIeBluetoothTransport::resetIndexArrays() {
    for (uint32_t i = 0; i < BTINTEL_PCIE_NUM_QUEUES; ++i) {
        fTrHia[i] = 0;
        fTrTia[i] = 0;
        fCrHia[i] = 0;
        fCrTia[i] = 0;
    }
    memoryBarrier();
}

void IntelPCIeBluetoothTransport::freeStagedBlobs() {
    for (uint32_t i = 0; i < kIntelBTBlobCount; ++i) {
        if (fStagedBlobs[i].data) {
            IOFree(fStagedBlobs[i].data, fStagedBlobs[i].capacity);
            fStagedBlobs[i].data      = nullptr;
            fStagedBlobs[i].capacity  = 0;
            fStagedBlobs[i].totalSize = 0;
            fStagedBlobs[i].received  = 0;
        }
    }
}

void IntelPCIeBluetoothTransport::flushRxFifo() {
    IOLockLock(fRxFifoLock);
    fRxFifoHead = 0;
    fRxFifoTail = 0;
    IOLockUnlock(fRxFifoLock);
}

/* ============================================================================
 * Hardware Reset, MSI-X Configuration & Primary ROM Boot
 * ============================================================================ */

IOReturn IntelPCIeBluetoothTransport::resetBtHardware() {
    uint32_t reg = readReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG);
    reg &= ~(BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_ENA |
             BTINTEL_PCIE_CSR_FUNC_CTRL_MAC_INIT |
             BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_INIT);
    reg |= BTINTEL_PCIE_CSR_FUNC_CTRL_BUS_MASTER_DISCON;
    writeReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG, reg);

    for (int retry = 3; retry > 0; --retry) {
        if (readReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG) & BTINTEL_PCIE_CSR_FUNC_CTRL_BUS_MASTER_STS)
            break;
        IOSleep(11);
    }
    IOSleep(11);

    reg = readReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG);
    reg &= ~(BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_ENA |
             BTINTEL_PCIE_CSR_FUNC_CTRL_MAC_INIT |
             BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_INIT);
    reg |= BTINTEL_PCIE_CSR_FUNC_CTRL_SW_RESET;
    writeReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG, reg);
    IOSleep(11);

    uint32_t stage = readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG);
    BTLOG("post-reset FUNC_CTRL=0x%08x BOOT_STAGE=0x%08x",
          readReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG), stage);
    return (stage == 0) ? kIOReturnSuccess : kIOReturnNoDevice;
}

bool IntelPCIeBluetoothTransport::setupMsixInterrupts() {
    /*
     * Request exactly 1 MSI-X vector BEFORE calling getInterruptType(),
     * because the first getInterruptType() call triggers lazy interrupt
     * resolution in IOPCIBridge (which otherwise prefers MSI over MSI-X
     * for non-Ethernet PCI classes).
     */
    IOReturn cfgRet = _ZN11IOPCIDevice19configureInterruptsEjjjj(
        fPciDevice, kIntelBTPciInterruptTypeMSIX, 1, 1, 0);
    BTLOG("IOPCIDevice::configureInterrupts(MSI-X, 1, 1) -> 0x%08x", cfgRet);

    int msixIndex = -1;
    int msiIndex  = -1;
    uint32_t selectedType = 0;

    for (int idx = 0; idx < 32; ++idx) {
        int intrType = 0;
        if (fPciDevice->getInterruptType(idx, &intrType) != kIOReturnSuccess)
            break;
        BTLOG("PCI interrupt[%d] type=0x%08x", idx, static_cast<unsigned>(intrType));
        if ((static_cast<uint32_t>(intrType) & kIntelBTPciInterruptTypeMSIX) && msixIndex < 0) {
            msixIndex    = idx;
            selectedType = static_cast<uint32_t>(intrType);
            break;
        }
        if ((static_cast<uint32_t>(intrType) & kIOInterruptTypePCIMessaged) && msiIndex < 0) {
            msiIndex     = idx;
            selectedType = static_cast<uint32_t>(intrType);
        }
    }

    int chosenIdx = (msixIndex >= 0) ? msixIndex : msiIndex;
    if (chosenIdx < 0) {
        BTLOG("no MSI-X or MSI interrupt vector available on IOPCIDevice");
        return false;
    }

    fInterruptSource = IOInterruptEventSource::interruptEventSource(
        this, &IntelPCIeBluetoothTransport::interruptOccurred, fPciDevice, chosenIdx);
    if (!fInterruptSource || fWorkLoop->addEventSource(fInterruptSource) != kIOReturnSuccess) {
        BTLOG("failed to attach IOInterruptEventSource (index=%d)", chosenIdx);
        return false;
    }

    fMsixVectorIndex = chosenIdx;
    fMsixIntrType    = selectedType;
    fInterruptSource->enable();
    BTLOG("attached %s vector at index=%d (type=0x%08x)",
          (msixIndex >= 0) ? "MSI-X" : "MSI-fallback", chosenIdx, selectedType);
    return true;
}

void IntelPCIeBluetoothTransport::teardownMsixInterrupts() {
    if (fInterruptSource) {
        fInterruptSource->disable();
        if (fWorkLoop)
            fWorkLoop->removeEventSource(fInterruptSource);
        OSSafeReleaseNULL(fInterruptSource);
    }
    fMsixVectorIndex = -1;
    fMsixIntrType    = 0;
}

void IntelPCIeBluetoothTransport::configureMsixCauses() {
    static const struct {
        uint32_t causeBit;
        uint32_t maskReg;
        uint8_t  ivarCause;
    } kCauses[] = {
        { BTINTEL_PCIE_MSIX_FH_INT_CAUSES_0,      BTINTEL_PCIE_CSR_MSIX_FH_INT_MASK, BTINTEL_PCIE_IVAR_CAUSE_FH_TX     },
        { BTINTEL_PCIE_MSIX_FH_INT_CAUSES_1,      BTINTEL_PCIE_CSR_MSIX_FH_INT_MASK, BTINTEL_PCIE_IVAR_CAUSE_FH_RX     },
        { BTINTEL_PCIE_MSIX_HW_INT_CAUSES_GP0,    BTINTEL_PCIE_CSR_MSIX_HW_INT_MASK, BTINTEL_PCIE_IVAR_CAUSE_HW_GP0    },
        { BTINTEL_PCIE_MSIX_HW_INT_CAUSES_GP1,    BTINTEL_PCIE_CSR_MSIX_HW_INT_MASK, BTINTEL_PCIE_IVAR_CAUSE_HW_GP1    },
        { BTINTEL_PCIE_MSIX_HW_INT_CAUSES_HWEXP,  BTINTEL_PCIE_CSR_MSIX_HW_INT_MASK, BTINTEL_PCIE_IVAR_CAUSE_HW_HWEXP  },
        { BTINTEL_PCIE_MSIX_HW_INT_CAUSES_FWTRIG, BTINTEL_PCIE_CSR_MSIX_HW_INT_MASK, BTINTEL_PCIE_IVAR_CAUSE_HW_FWTRIG },
    };

    const uint8_t ivarVal = static_cast<uint8_t>(0U | BTINTEL_PCIE_MSIX_NON_AUTO_CLEAR_CAUSE);
    for (size_t i = 0; i < sizeof(kCauses) / sizeof(kCauses[0]); ++i) {
        writeReg8(BTINTEL_PCIE_CSR_MSIX_IVAR(kCauses[i].ivarCause), ivarVal);
        clearRegBits(kCauses[i].maskReg, kCauses[i].causeBit);
    }

    fFhInitMask = ~readReg32(BTINTEL_PCIE_CSR_MSIX_FH_INT_MASK);
    fHwInitMask = ~readReg32(BTINTEL_PCIE_CSR_MSIX_HW_INT_MASK);
}

void IntelPCIeBluetoothTransport::enableMsixInterrupts() {
    IOSimpleLockLock(fIrqLock);
    writeReg32(BTINTEL_PCIE_CSR_MSIX_FH_INT_MASK, ~fFhInitMask);
    writeReg32(BTINTEL_PCIE_CSR_MSIX_HW_INT_MASK, ~fHwInitMask);
    IOSimpleLockUnlock(fIrqLock);
}

void IntelPCIeBluetoothTransport::disableMsixInterrupts() {
    IOSimpleLockLock(fIrqLock);
    writeReg32(BTINTEL_PCIE_CSR_MSIX_FH_INT_MASK, 0xFFFFFFFFU);
    writeReg32(BTINTEL_PCIE_CSR_MSIX_HW_INT_MASK, 0xFFFFFFFFU);
    IOSimpleLockUnlock(fIrqLock);
}

IOReturn IntelPCIeBluetoothTransport::enableBtBootRom() {
    IOLockLock(fWaitLock);
    fGp0Received    = false;
    fBootStageCache = 0;
    fAliveCtxt      = kAliveCtxtRom;
    IOLockUnlock(fWaitLock);

    writeReg32(BTINTEL_PCIE_CSR_CI_ADDR_LSB_REG, static_cast<uint32_t>(fCtxInfoPaddr & 0xFFFFFFFFULL));
    writeReg32(BTINTEL_PCIE_CSR_CI_ADDR_MSB_REG, static_cast<uint32_t>(fCtxInfoPaddr >> 32));

    uint32_t reg = readReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG);
    reg &= ~(BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_INIT |
             BTINTEL_PCIE_CSR_FUNC_CTRL_BUS_MASTER_DISCON |
             BTINTEL_PCIE_CSR_FUNC_CTRL_SW_RESET);
    reg |= (BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_ENA | BTINTEL_PCIE_CSR_FUNC_CTRL_MAC_INIT);
    writeReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG, reg);

    /* Kick BT function initialization */
    setRegBits(BTINTEL_PCIE_CSR_FUNC_CTRL_REG, BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_INIT);
    (void)readReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG);

    if (!waitFlag(&fGp0Received, BTINTEL_PCIE_INTR_TIMEOUT_MS)) {
        BTLOG("timeout waiting for ROM GP0 alive (live BOOT_STAGE=0x%08x FUNC_CTRL=0x%08x)",
              readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG),
              readReg32(BTINTEL_PCIE_CSR_FUNC_CTRL_REG));
        return kIOReturnTimeout;
    }

    if ((fBootStageCache & BTINTEL_PCIE_CSR_BOOT_STAGE_ROM) == 0) {
        BTLOG("unexpected post-GP0 boot_stage=0x%08x (expected ROM bit 0)", fBootStageCache);
        return kIOReturnNoDevice;
    }

    return kIOReturnSuccess;
}

/* ============================================================================
 * RX Queue Management & MSI-X Interrupt Dispatch
 * ============================================================================ */

IOReturn IntelPCIeBluetoothTransport::submitSingleRxBuffer() {
    uint16_t idx = fTrHia[BTINTEL_PCIE_RXQ_NUM];
    if (idx >= BTINTEL_PCIE_RX_DESCS_COUNT)
        return kIOReturnOverrun;

    btintel_pcie_frbd *frbd = &fFrbds[idx];
    bzero(frbd, sizeof(*frbd));
    frbd->tag  = idx;
    frbd->addr = fRxBufs[idx].paddr;
    memoryBarrier();

    idx = static_cast<uint16_t>((idx + 1U) % BTINTEL_PCIE_RX_DESCS_COUNT);
    fTrHia[BTINTEL_PCIE_RXQ_NUM] = idx;
    memoryBarrier();

    uint32_t db = static_cast<uint32_t>(idx) | (BTINTEL_PCIE_RX_DB_VEC << 16);
    writeReg32(BTINTEL_PCIE_CSR_HBUS_TARG_WRPTR, db);
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::startRxQueue() {
    /* Linux firmware race workaround: post exactly (64 - 3) = 61 RX descriptors */
    for (uint32_t i = 0; i < BTINTEL_PCIE_RX_DESCS_COUNT - BTINTEL_PCIE_RX_PREPOST_GUARD; ++i) {
        IOReturn ret = submitSingleRxBuffer();
        if (ret != kIOReturnSuccess)
            return ret;
    }
    return kIOReturnSuccess;
}

void IntelPCIeBluetoothTransport::interruptOccurred(OSObject *owner,
                                                    IOInterruptEventSource *sender,
                                                    int count) {
    (void)sender;
    (void)count;
    IntelPCIeBluetoothTransport *self = OSDynamicCast(IntelPCIeBluetoothTransport, owner);
    if (self)
        self->handleMsixInterrupt();
}

void IntelPCIeBluetoothTransport::handleMsixInterrupt() {
    IOSimpleLockLock(fIrqLock);
    uint32_t intrFh = readReg32(BTINTEL_PCIE_CSR_MSIX_FH_INT_CAUSES);
    uint32_t intrHw = readReg32(BTINTEL_PCIE_CSR_MSIX_HW_INT_CAUSES);
    writeReg32(BTINTEL_PCIE_CSR_MSIX_FH_INT_CAUSES, intrFh);
    writeReg32(BTINTEL_PCIE_CSR_MSIX_HW_INT_CAUSES, intrHw);
    IOSimpleLockUnlock(fIrqLock);

    if ((intrFh | intrHw) == 0) {
        writeReg32(BTINTEL_PCIE_CSR_MSIX_AUTOMASK_ST, BT_BIT(0));
        return;
    }

    if (intrHw & BTINTEL_PCIE_MSIX_HW_INT_CAUSES_HWEXP)
        handleHwExceptionInterrupt();
    if (intrHw & BTINTEL_PCIE_MSIX_HW_INT_CAUSES_GP1)
        handleGp1MailboxInterrupt();

    if (intrFh & BTINTEL_PCIE_MSIX_FH_INT_CAUSES_0) {
        handleTxCompletions();
        if (fCrHia[BTINTEL_PCIE_RXQ_NUM] != fCrTia[BTINTEL_PCIE_RXQ_NUM])
            handleRxCompletions();
    }
    if (intrFh & BTINTEL_PCIE_MSIX_FH_INT_CAUSES_1) {
        handleRxCompletions();
        if (fCrHia[BTINTEL_PCIE_TXQ_NUM] != fCrTia[BTINTEL_PCIE_TXQ_NUM])
            handleTxCompletions();
    }

    if (intrHw & BTINTEL_PCIE_MSIX_HW_INT_CAUSES_GP0)
        handleGp0AliveInterrupt();

    /* W1C AUTOMASK_ST bit 0 to re-enable vector 0 delivery */
    writeReg32(BTINTEL_PCIE_CSR_MSIX_AUTOMASK_ST, BT_BIT(0));
}

void IntelPCIeBluetoothTransport::handleTxCompletions() {
    memoryBarrier();
    uint16_t crTia = fCrTia[BTINTEL_PCIE_TXQ_NUM];
    uint16_t crHia = fCrHia[BTINTEL_PCIE_TXQ_NUM];

    if (crTia == crHia || crHia >= BTINTEL_PCIE_TX_DESCS_COUNT)
        return;

    bool completedAny = false;
    while (crTia != crHia) {
        completedAny = true;
        if (fUrbd0s[crTia].tfd_index >= BTINTEL_PCIE_TX_DESCS_COUNT)
            break;
        crTia = static_cast<uint16_t>((crTia + 1U) % BTINTEL_PCIE_TX_DESCS_COUNT);
        fCrTia[BTINTEL_PCIE_TXQ_NUM] = crTia;
    }
    memoryBarrier();

    if (completedAny)
        signalFlag(&fTxWaitDone);
}

void IntelPCIeBluetoothTransport::handleRxCompletions() {
    memoryBarrier();
    uint16_t crHia = fCrHia[BTINTEL_PCIE_RXQ_NUM];
    uint16_t crTia = fCrTia[BTINTEL_PCIE_RXQ_NUM];

    if (crTia == crHia || crHia >= BTINTEL_PCIE_RX_DESCS_COUNT)
        return;

    while (crTia != crHia) {
        btintel_pcie_urbd1 desc = fUrbd1s[crTia];
        if (desc.frbd_tag >= BTINTEL_PCIE_RX_DESCS_COUNT) {
            fErrCount++;
            return;
        }
        processCompletedRxBuffer(desc.frbd_tag, static_cast<uint8_t>(desc.status));
        crTia = static_cast<uint16_t>((crTia + 1U) % BTINTEL_PCIE_RX_DESCS_COUNT);
        fCrTia[BTINTEL_PCIE_RXQ_NUM] = crTia;
    }
    memoryBarrier();
}

void IntelPCIeBluetoothTransport::handleGp0AliveInterrupt() {
    fBootStageCache = readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG);
    fImgRespCache   = readReg32(BTINTEL_PCIE_CSR_IMG_RESPONSE_REG);

    if (fBootStageCache & BTINTEL_PCIE_CSR_BOOT_STAGE_DEVICE_WARNING) {
        BTLOG("WARNING: controller device warning boot_stage=0x%08x", fBootStageCache);
    }

    if (fBootStageCache & (BTINTEL_PCIE_CSR_BOOT_STAGE_ABORT_HANDLER |
                           BTINTEL_PCIE_CSR_BOOT_STAGE_ROM_LOCKDOWN  |
                           BTINTEL_PCIE_CSR_BOOT_STAGE_IML_LOCKDOWN)) {
        BTLOG("ERROR: GP0 fatal/lockdown boot_stage=0x%08x img_resp=0x%08x",
              fBootStageCache, fImgRespCache);
        fErrCount++;
        return;
    }

    bool rearmRx = false;
    bool signalD0 = false;
    bool signalGp0 = false;

    IOLockLock(fWaitLock);
    switch (fAliveCtxt) {
    case kAliveCtxtRom:
        fAliveCtxt = kAliveCtxtFwDl;
        signalGp0  = true;
        break;
    case kAliveCtxtIntelHciReset1:
        if (fBootStageCache & BTINTEL_PCIE_CSR_BOOT_STAGE_OPFW) {
            rearmRx   = true;
            signalGp0 = true;
        } else if ((fBootStageCache & BTINTEL_PCIE_CSR_BOOT_STAGE_IML) &&
                   !(fBootStageCache & BTINTEL_PCIE_CSR_BOOT_STAGE_OPFW)) {
            rearmRx    = true;
            signalGp0  = true;
            fAliveCtxt = kAliveCtxtFwDl;
        }
        break;
    case kAliveCtxtIntelHciReset2:
        fAliveCtxt = kAliveCtxtD0;
        signalD0   = true;
        signalGp0  = true;
        break;
    case kAliveCtxtD0:
        if (fBootStageCache & BTINTEL_PCIE_CSR_BOOT_STAGE_D3_STATE_READY) {
            fAliveCtxt = kAliveCtxtD3;
            signalGp0  = true;
        }
        break;
    case kAliveCtxtD3:
        if ((fBootStageCache & BTINTEL_PCIE_CSR_BOOT_STAGE_D3_STATE_READY) == 0) {
            fAliveCtxt = kAliveCtxtD0;
            rearmRx    = true;
            signalGp0  = true;
        }
        break;
    case kAliveCtxtHciReset:
        fAliveCtxt = kAliveCtxtD0;
        rearmRx    = true;
        signalGp0  = true;
        break;
    default:
        signalGp0 = true;
        break;
    }
    IOLockUnlock(fWaitLock);

    if (rearmRx) {
        resetIndexArrays();
        (void)startRxQueue();
    }

    if (signalD0)
        signalFlag(&fD0Ready);
    if (signalGp0)
        signalFlag(&fGp0Received);
}

void IntelPCIeBluetoothTransport::handleGp1MailboxInterrupt() {
    uint32_t sts = readReg32(BTINTEL_PCIE_CSR_MBOX_STATUS_REG);
    uint32_t m1  = (sts & BTINTEL_PCIE_CSR_MBOX_STATUS_MBOX1) ? readReg32(BTINTEL_PCIE_CSR_MBOX_1_REG) : 0;
    uint32_t m2  = (sts & BTINTEL_PCIE_CSR_MBOX_STATUS_MBOX2) ? readReg32(BTINTEL_PCIE_CSR_MBOX_2_REG) : 0;
    uint32_t m3  = (sts & BTINTEL_PCIE_CSR_MBOX_STATUS_MBOX3) ? readReg32(BTINTEL_PCIE_CSR_MBOX_3_REG) : 0;
    uint32_t m4  = (sts & BTINTEL_PCIE_CSR_MBOX_STATUS_MBOX4) ? readReg32(BTINTEL_PCIE_CSR_MBOX_4_REG) : 0;
    BTLOG("GP1 mailbox sts=0x%08x m1=0x%08x m2=0x%08x m3=0x%08x m4=0x%08x", sts, m1, m2, m3, m4);
    setRegBits(BTINTEL_PCIE_CSR_IPC_DOORBELL_VEC_REG, BTINTEL_PCIE_CSR_DOORBELL_MBOX_READ_CONFIRM);
}

void IntelPCIeBluetoothTransport::handleHwExceptionInterrupt() {
    BTLOG("HARDWARE EXCEPTION! boot_stage=0x%08x ipc_status=0x%08x",
          readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG),
          readReg32(BTINTEL_PCIE_CSR_IPC_STATUS_REG));
    fCoreHalted = true;
    fErrCount++;
}

/* ============================================================================
 * HCI RX Framing & TX Submission (4-Byte PCIe Type + RFH Header Strip)
 * ============================================================================ */

void IntelPCIeBluetoothTransport::processCompletedRxBuffer(uint16_t frbdTag, uint8_t status) {
    (void)status;
    memoryBarrier();
    const uint8_t *buf = static_cast<const uint8_t *>(fRxBufs[frbdTag].vaddr);

    btintel_pcie_rfh_hdr rfh {};
    memcpy(&rfh, buf, sizeof(rfh));

    const uint16_t pktLen = static_cast<uint16_t>(rfh.packet_len);
    if (pktLen < BTINTEL_PCIE_HCI_TYPE_LEN ||
        pktLen > (BTINTEL_PCIE_BUFFER_SIZE - sizeof(btintel_pcie_rfh_hdr))) {
        fErrCount++;
        (void)submitSingleRxBuffer();
        return;
    }

    const uint8_t *body = buf + sizeof(btintel_pcie_rfh_hdr);
    uint32_t pcieType   = readLE32(body);
    const uint8_t *hci  = body + BTINTEL_PCIE_HCI_TYPE_LEN;
    uint16_t hciLen     = static_cast<uint16_t>(pktLen - BTINTEL_PCIE_HCI_TYPE_LEN);

    dispatchRxFrame(pcieType, hci, hciLen);
    (void)submitSingleRxBuffer();
}

void IntelPCIeBluetoothTransport::dispatchRxFrame(uint32_t pciePktType,
                                                  const uint8_t *data,
                                                  uint16_t len) {
    uint16_t expectedLen = 0;
    switch (pciePktType) {
    case BTINTEL_PCIE_HCI_EVT_PKT:
        if (len < sizeof(btintel_hci_evt_hdr)) { fErrCount++; return; }
        expectedLen = static_cast<uint16_t>(sizeof(btintel_hci_evt_hdr) + data[1]);
        break;
    case BTINTEL_PCIE_HCI_ACL_PKT:
        if (len < sizeof(btintel_hci_acl_hdr)) { fErrCount++; return; }
        expectedLen = static_cast<uint16_t>(sizeof(btintel_hci_acl_hdr) + readLE16(data + 2));
        break;
    case BTINTEL_PCIE_HCI_SCO_PKT:
        if (len < sizeof(btintel_hci_sco_hdr)) { fErrCount++; return; }
        expectedLen = static_cast<uint16_t>(sizeof(btintel_hci_sco_hdr) + data[2]);
        break;
    case BTINTEL_PCIE_HCI_ISO_PKT:
        if (len < sizeof(btintel_hci_iso_hdr)) { fErrCount++; return; }
        expectedLen = static_cast<uint16_t>(sizeof(btintel_hci_iso_hdr) + (readLE16(data + 2) & 0x3FFFU));
        break;
    default:
        fErrCount++;
        return;
    }

    if (len < expectedLen) {
        fErrCount++;
        return;
    }
    fRxCount++;

    /* Intercept Intel vendor events during bootloader / OPFW transition */
    if (pciePktType == BTINTEL_PCIE_HCI_EVT_PKT && expectedLen >= 3 && data[0] == BTINTEL_HCI_EV_VENDOR) {
        uint8_t subEvt = data[2];
        if (fInBootloader) {
            if (subEvt == BTINTEL_HCI_VENDOR_EVT_BOOTUP) {
                uint32_t liveStage = fBar0Base ? readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG) : fBootStageCache;
                fBootStageCache = liveStage;
                signalFlag(&fBootupReceived);
                if (liveStage & BTINTEL_PCIE_CSR_BOOT_STAGE_OPFW) {
                    /* Crucial Scorpius Peak PCIe handshake: write D0 immediately after OPFW bootup */
                    IOLockLock(fWaitLock);
                    fAliveCtxt = kAliveCtxtIntelHciReset2;
                    IOLockUnlock(fWaitLock);
                    writeReg32(BTINTEL_PCIE_CSR_IPC_SLEEP_CTL_REG, BTINTEL_PCIE_STATE_D0);
                } else if (liveStage & BTINTEL_PCIE_CSR_BOOT_STAGE_IML) {
                    /* IML has no D0 transition; signal completion immediately */
                    signalFlag(&fD0Ready);
                }
                return;
            }
            if (subEvt == BTINTEL_HCI_VENDOR_EVT_SEC_SEND_RES) {
                fSecSendStatus = (expectedLen >= 4) ? data[3] : 0xFFU;
                signalFlag(&fSecSendDone);
                return;
            }
        }
        if (subEvt == BTINTEL_HCI_VENDOR_EVT_FW_DEBUG)
            return; /* Suppress 0x97 FW debug event from macOS bluetoothd */
    }

    /* Capture synchronous Command Complete reply for internal commands */
    if (pciePktType == BTINTEL_PCIE_HCI_EVT_PKT && expectedLen >= 5 && data[0] == BTINTEL_HCI_EV_CMD_COMPLETE) {
        uint16_t rspOp = readLE16(data + 3);
        IOLockLock(fWaitLock);
        if (fPendingSyncOpcode != 0 && rspOp == fPendingSyncOpcode) {
            uint16_t copyLen = (expectedLen <= sizeof(fSyncRspBuf)) ? expectedLen : sizeof(fSyncRspBuf);
            memcpy(fSyncRspBuf, data, copyLen);
            fSyncRspLen        = copyLen;
            fPendingSyncOpcode = 0;
            fSyncRspReady      = true;
            IOLockWakeup(fWaitLock, const_cast<bool *>(&fSyncRspReady), false);
            IOLockUnlock(fWaitLock);
            return;
        }
        IOLockUnlock(fWaitLock);
    }

    /* Enqueue into kernel RX FIFO for userspace CLI / VHCI daemon */
    IOLockLock(fRxFifoLock);
    uint32_t nextHead = (fRxFifoHead + 1U) % kIntelBTRxFifoSlots;
    if (nextHead != fRxFifoTail) {
        IntelBTRxPacket &slot = fRxFifo[fRxFifoHead];
        slot.pciePktType = pciePktType;
        slot.length      = expectedLen;
        memcpy(slot.data, data, expectedLen);
        fRxFifoHead = nextHead;
        IOLockWakeup(fRxFifoLock, &fRxFifoHead, false);
    } else {
        fErrCount++;
    }
    IOLockUnlock(fRxFifoLock);

    IntelPCIeBluetoothUserClient *client = nullptr;
    IOLockLock(fClientLock);
    client = fUserClient;
    if (client)
        client->retain();
    IOLockUnlock(fClientLock);

    if (client) {
        client->notifyRxPacketAvailable();
        client->release();
    }
}

void IntelPCIeBluetoothTransport::injectSyntheticCmdComplete(uint16_t opcode) {
    uint8_t evt[6] = {
        BTINTEL_HCI_EV_CMD_COMPLETE, 0x04, 0x01,
        static_cast<uint8_t>(opcode & 0xFFU),
        static_cast<uint8_t>(opcode >> 8),
        0x00 /* status = success */
    };
    dispatchRxFrame(BTINTEL_PCIE_HCI_EVT_PKT, evt, sizeof(evt));
}

IOReturn IntelPCIeBluetoothTransport::sendHciPacketSync(uint32_t pciePktType,
                                                        const uint8_t *payload,
                                                        uint16_t length,
                                                        bool fromExternalHost) {
    if (fCoreHalted)
        return kIOReturnNotReady;
    if (!payload || length == 0 ||
        length > (BTINTEL_PCIE_BUFFER_SIZE - BTINTEL_PCIE_HCI_TYPE_LEN))
        return kIOReturnMessageTooLarge;

    uint16_t opcode = 0xFFFFU;
    if (pciePktType == BTINTEL_PCIE_HCI_CMD_PKT && length >= sizeof(btintel_hci_cmd_hdr)) {
        opcode = readLE16(payload);

        /*
         * Built-in IntelBTPatcher replacement for macOS 12-26 Tahoe:
         * Intel controllers require LE_Set_Random_Address (0x2005) before
         * macOS bluetoothd issues LE_Set_Scan_Parameters (0x200B).
         * Capture and swallow its Command Complete synchronously so bluetoothd's
         * HCI command flow counter stays untouched.
         */
        if (opcode == BTINTEL_HCI_OP_STD_RESET) {
            fLeRandAddrSent = false;
        } else if (fromExternalHost && opcode == BTINTEL_HCI_OP_LE_SET_SCAN_PARAM &&
                   !fLeRandAddrSent && fFwOperational) {
            static const uint8_t kRandAddrParam[6] = { 0x94, 0x50, 0x64, 0xD0, 0x78, 0x6B };
            fLeRandAddrSent = true;
            (void)sendHciCommandAndWaitEvent(BTINTEL_HCI_OP_LE_SET_RANDOM_ADDR,
                                             kRandAddrParam, sizeof(kRandAddrParam),
                                             nullptr, nullptr, 1000U);
        }
    }

    IOLockLock(fTxLock);

    const uint16_t tfdIdx = fTrHia[BTINTEL_PCIE_TXQ_NUM];
    if (tfdIdx >= BTINTEL_PCIE_TX_DESCS_COUNT) {
        IOLockUnlock(fTxLock);
        return kIOReturnOverrun;
    }

    const bool waitAlive = (pciePktType == BTINTEL_PCIE_HCI_CMD_PKT) &&
                           (opcode == BTINTEL_HCI_OP_INTEL_RESET || opcode == BTINTEL_HCI_OP_STD_RESET);
    if (waitAlive) {
        IOLockLock(fWaitLock);
        fGp0Received = false;
        fAliveCtxt   = (opcode == BTINTEL_HCI_OP_INTEL_RESET) ? kAliveCtxtIntelHciReset1 : kAliveCtxtHciReset;
        IOLockUnlock(fWaitLock);
    }

    if (fromExternalHost && fInBootloader &&
        pciePktType == BTINTEL_PCIE_HCI_CMD_PKT && opcode == BTINTEL_HCI_OP_INTEL_RESET) {
        injectSyntheticCmdComplete(opcode);
    }

    /* Prepend 4-byte LE PCIe packet type into per-slot TX DMA buffer */
    uint8_t *txBuf = static_cast<uint8_t *>(fTxBufs[tfdIdx].vaddr);
    OSWriteLittleInt32(txBuf, 0, pciePktType);
    memcpy(txBuf + BTINTEL_PCIE_HCI_TYPE_LEN, payload, length);

    btintel_pcie_tfd *tfd = &fTfds[tfdIdx];
    bzero(tfd, sizeof(*tfd));
    tfd->type = 0x00;
    tfd->size = static_cast<uint16_t>(length + BTINTEL_PCIE_HCI_TYPE_LEN);
    tfd->addr = fTxBufs[tfdIdx].paddr;
    memoryBarrier();

    IOLockLock(fWaitLock);
    fTxWaitDone = false;
    IOLockUnlock(fWaitLock);

    const uint16_t nextIdx = static_cast<uint16_t>((tfdIdx + 1U) % BTINTEL_PCIE_TX_DESCS_COUNT);
    fTrHia[BTINTEL_PCIE_TXQ_NUM] = nextIdx;
    memoryBarrier();

    /* Ring TX doorbell */
    writeReg32(BTINTEL_PCIE_CSR_HBUS_TARG_WRPTR,
               static_cast<uint32_t>(nextIdx) | (BTINTEL_PCIE_TX_DB_VEC << 16));

    bool txOk = waitFlag(&fTxWaitDone, BTINTEL_PCIE_TX_WAIT_TIMEOUT_MS);
    if (!txOk) {
        BTLOG("TX timeout (%u ms) opcode=0x%04x boot_stage=0x%08x",
              BTINTEL_PCIE_TX_WAIT_TIMEOUT_MS, opcode,
              readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG));
        fErrCount++;
        IOLockUnlock(fTxLock);
        return kIOReturnTimeout;
    }

    if (waitAlive && !waitFlag(&fGp0Received, BTINTEL_PCIE_INTR_TIMEOUT_MS)) {
        BTLOG("GP0 alive timeout after opcode=0x%04x (boot_stage=0x%08x)",
              opcode, readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG));
        fErrCount++;
        IOLockUnlock(fTxLock);
        return kIOReturnTimeout;
    }

    fTxCount++;
    IOLockUnlock(fTxLock);
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::sendHciCommandAndWaitEvent(uint16_t opcode,
                                                                 const uint8_t *params,
                                                                 uint8_t paramLen,
                                                                 uint8_t *rspBuf,
                                                                 uint16_t *rspLen,
                                                                 uint32_t timeoutMs) {
    uint8_t cmd[260];
    cmd[0] = static_cast<uint8_t>(opcode & 0xFFU);
    cmd[1] = static_cast<uint8_t>(opcode >> 8);
    cmd[2] = paramLen;
    if (paramLen > 0 && params)
        memcpy(cmd + 3, params, paramLen);

    IOLockLock(fWaitLock);
    fSyncRspReady      = false;
    fSyncRspLen        = 0;
    fPendingSyncOpcode = opcode;
    IOLockUnlock(fWaitLock);

    IOReturn ret = sendHciPacketSync(BTINTEL_PCIE_HCI_CMD_PKT, cmd,
                                     static_cast<uint16_t>(3U + paramLen), false);
    if (ret != kIOReturnSuccess) {
        IOLockLock(fWaitLock);
        fPendingSyncOpcode = 0;
        IOLockUnlock(fWaitLock);
        return ret;
    }

    IOLockLock(fWaitLock);
    bool gotRsp = waitConditionLocked(&fSyncRspReady, timeoutMs);
    if (!gotRsp) {
        fPendingSyncOpcode = 0;
        IOLockUnlock(fWaitLock);
        return kIOReturnTimeout;
    }
    if (rspBuf && rspLen) {
        uint16_t n = (*rspLen < fSyncRspLen) ? *rspLen : fSyncRspLen;
        memcpy(rspBuf, fSyncRspBuf, n);
        *rspLen = n;
    }
    IOLockUnlock(fWaitLock);
    return kIOReturnSuccess;
}

/* ============================================================================
 * Intel Scorpius Peak 2-Stage Firmware Boot (ROM -> IML -> OPFW -> D0 -> DDC)
 * ============================================================================ */

IOReturn IntelPCIeBluetoothTransport::readVersionTLV(IntelBTVersionTLV *outVer) {
    const uint8_t param = 0xFF;
    uint8_t rsp[512];
    uint16_t rspLen = sizeof(rsp);
    IOReturn ret = sendHciCommandAndWaitEvent(BTINTEL_HCI_OP_READ_VERSION, &param, 1,
                                              rsp, &rspLen, BTINTEL_PCIE_INTR_TIMEOUT_MS);
    if (ret != kIOReturnSuccess || rspLen < 6)
        return (ret != kIOReturnSuccess) ? ret : kIOReturnIOError;
    /* rsp[0..4] = EVT(0x0E), plen, ncmd, opcode_lo, opcode_hi; rsp[5] = status */
    if (rsp[5] != 0x00) {
        BTLOG("Intel Read Version (0xFC05) failed status=0x%02x", rsp[5]);
        return kIOReturnIOError;
    }
    ret = parseVersionTLV(rsp + 6, static_cast<uint16_t>(rspLen - 6), outVer);
    if (ret == kIOReturnSuccess)
        fLastVersionTLV = *outVer;
    return ret;
}

IOReturn IntelPCIeBluetoothTransport::parseVersionTLV(const uint8_t *buf, uint16_t len,
                                                      IntelBTVersionTLV *outVer) {
    bzero(outVer, sizeof(*outVer));
    size_t off = 0;
    while (off + 2 <= len) {
        uint8_t type = buf[off];
        uint8_t tlen = buf[off + 1];
        off += 2;
        if (off + tlen > len)
            return kIOReturnBadArgument;
        const uint8_t *val = buf + off;
        switch (type) {
        case INTEL_TLV_CNVI_TOP:      if (tlen >= 4) outVer->cnvi_top = readLE32(val); break;
        case INTEL_TLV_CNVR_TOP:      if (tlen >= 4) outVer->cnvr_top = readLE32(val); break;
        case INTEL_TLV_CNVI_BT:       if (tlen >= 4) outVer->cnvi_bt  = readLE32(val); break;
        case INTEL_TLV_CNVR_BT:       if (tlen >= 4) outVer->cnvr_bt  = readLE32(val); break;
        case INTEL_TLV_DEV_REV_ID:    if (tlen >= 2) outVer->dev_rev_id = readLE16(val); break;
        case INTEL_TLV_IMAGE_TYPE:    if (tlen >= 1) outVer->img_type = val[0]; break;
        case INTEL_TLV_TIME_STAMP:
            if (tlen >= 2) {
                outVer->min_fw_cw = val[0];
                outVer->min_fw_yy = val[1];
                outVer->timestamp = readLE16(val);
            }
            break;
        case INTEL_TLV_BUILD_TYPE:    if (tlen >= 1) outVer->build_type = val[0]; break;
        case INTEL_TLV_BUILD_NUM:
            if (tlen >= 4) {
                outVer->min_fw_nn = val[0];
                outVer->build_num = readLE32(val);
            }
            break;
        case INTEL_TLV_SECURE_BOOT:   if (tlen >= 1) outVer->secure_boot = val[0]; break;
        case INTEL_TLV_OTP_LOCK:      if (tlen >= 1) outVer->otp_lock = val[0]; break;
        case INTEL_TLV_API_LOCK:      if (tlen >= 1) outVer->api_lock = val[0]; break;
        case INTEL_TLV_DEBUG_LOCK:    if (tlen >= 1) outVer->debug_lock = val[0]; break;
        case INTEL_TLV_MIN_FW:
            if (tlen >= 3) {
                outVer->min_fw_nn = val[0];
                outVer->min_fw_cw = val[1];
                outVer->min_fw_yy = val[2];
            }
            break;
        case INTEL_TLV_LIMITED_CCE:   if (tlen >= 1) outVer->limited_cce = val[0]; break;
        case INTEL_TLV_SBE_TYPE:      if (tlen >= 1) outVer->sbe_type = val[0]; break;
        case INTEL_TLV_OTP_BDADDR:    if (tlen >= 6) memcpy(outVer->otp_bdaddr, val, 6); break;
        case INTEL_TLV_GIT_SHA1:      if (tlen >= 4) outVer->git_sha1 = readLE32(val); break;
        case INTEL_TLV_UNLOCK_POLICY: if (tlen >= 1) outVer->unlock_policy = val[0]; break;
        case INTEL_TLV_FW_ID: {
            size_t n = (tlen < sizeof(outVer->fw_id) - 1) ? tlen : (sizeof(outVer->fw_id) - 1);
            memcpy(outVer->fw_id, val, n);
            outVer->fw_id[n] = '\0';
            break;
        }
        default: break;
        }
        off += tlen;
    }
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::extractBootAddressFromSfi(const uint8_t *sfi,
                                                                size_t sfiLen,
                                                                size_t cmdOffset,
                                                                uint32_t *outBootAddr) {
    *outBootAddr = 0;
    size_t off = cmdOffset;
    while (off + 3 <= sfiLen) {
        uint16_t op  = readLE16(sfi + off);
        uint8_t plen = sfi[off + 2];
        if (off + 3U + plen > sfiLen)
            break;
        if (op == BTINTEL_HCI_OP_WRITE_BOOT_PARAMS && plen >= 4) {
            *outBootAddr = readLE32(sfi + off + 3);
            return kIOReturnSuccess;
        }
        off += 3U + plen;
    }
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::secureSendFragment(uint8_t fragType,
                                                         const uint8_t *data,
                                                         uint32_t len) {
    while (len > 0) {
        uint8_t chunk = (len > 252U) ? 252U : static_cast<uint8_t>(len);
        uint8_t param[253];
        param[0] = fragType;
        memcpy(param + 1, data, chunk);

        uint8_t rsp[16];
        uint16_t rspLen = sizeof(rsp);
        IOReturn ret = sendHciCommandAndWaitEvent(BTINTEL_HCI_OP_SECURE_SEND,
                                                  param, static_cast<uint8_t>(chunk + 1U),
                                                  rsp, &rspLen, BTINTEL_PCIE_INTR_TIMEOUT_MS);
        if (ret != kIOReturnSuccess)
            return ret;
        if (rspLen >= 6 && rsp[5] != 0x00) {
            BTLOG("Secure Send (0xFC09) fragType=0x%02x failed status=0x%02x", fragType, rsp[5]);
            return kIOReturnIOError;
        }
        data += chunk;
        len  -= chunk;
    }
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::downloadSfiImage(const uint8_t *sfi, size_t sfiLen,
                                                       const IntelBTVersionTLV &ver,
                                                       uint32_t *outBootAddr) {
    const size_t minHeader = BTINTEL_SFI_RSA_HEADER_LEN + BTINTEL_SFI_ECDSA_HEADER_LEN;
    if (!sfi || sfiLen < minHeader)
        return kIOReturnBadArgument;

    const uint32_t cssVer0 = readLE32(sfi + BTINTEL_SFI_CSS_HEADER_OFFSET);
    if (cssVer0 != BTINTEL_SFI_RSA_HEADER_VER) {
        BTLOG("unexpected SFI CSS header version 0x%08x", cssVer0);
        return kIOReturnBadArgument;
    }
    if (sfi[BTINTEL_SFI_ECDSA_OFFSET] != 0x06U) {
        BTLOG("missing ECDSA header tag at offset %u (got 0x%02x)",
              BTINTEL_SFI_ECDSA_OFFSET, sfi[BTINTEL_SFI_ECDSA_OFFSET]);
        return kIOReturnBadArgument;
    }
    const uint32_t cssVer1 = readLE32(sfi + BTINTEL_SFI_ECDSA_OFFSET + BTINTEL_SFI_CSS_HEADER_OFFSET);
    if (cssVer1 != BTINTEL_SFI_ECDSA_HEADER_VER) {
        BTLOG("unexpected ECDSA CSS header version 0x%08x", cssVer1);
        return kIOReturnBadArgument;
    }

    extractBootAddressFromSfi(sfi, sfiLen, minHeader, outBootAddr);
    BTLOG("downloading SFI (%zu bytes, sbe_type=%u, bootAddr=0x%08x)",
          sfiLen, ver.sbe_type, *outBootAddr);

    IOLockLock(fWaitLock);
    fSecSendDone   = false;
    fSecSendStatus = 0xFFU;
    IOLockUnlock(fWaitLock);

    IOReturn ret;
    if (ver.sbe_type == 0x01U) {
        ret = secureSendFragment(0x00, sfi + 644, 128);       /* ECDSA CSS header */
        if (ret == kIOReturnSuccess) ret = secureSendFragment(0x03, sfi + 644 + 128, 96); /* PKey */
        if (ret == kIOReturnSuccess) ret = secureSendFragment(0x02, sfi + 644 + 224, 96); /* Sig */
    } else {
        ret = secureSendFragment(0x00, sfi, 128);             /* RSA CSS header */
        if (ret == kIOReturnSuccess) ret = secureSendFragment(0x03, sfi + 128, 256);      /* PKey */
        if (ret == kIOReturnSuccess) ret = secureSendFragment(0x02, sfi + 388, 256);      /* Sig */
    }
    if (ret != kIOReturnSuccess)
        return ret;

    /* Stream 4-byte aligned HCI command payload fragments */
    size_t off = minHeader;
    size_t fragStart = off;
    uint32_t fragLen = 0;

    while (off < sfiLen) {
        if (off + 3U > sfiLen)
            return kIOReturnBadArgument;
        uint8_t plen = sfi[off + 2];
        size_t cmdLen = 3U + plen;
        if (off + cmdLen > sfiLen)
            return kIOReturnBadArgument;

        fragLen += static_cast<uint32_t>(cmdLen);
        off     += cmdLen;

        if ((fragLen % 4U) == 0) {
            ret = secureSendFragment(0x01, sfi + fragStart, fragLen);
            if (ret != kIOReturnSuccess)
                return ret;
            fragStart = off;
            fragLen   = 0;
        }
    }
    if (fragLen != 0)
        return kIOReturnBadArgument;

    if (!waitFlag(&fSecSendDone, 5000U)) {
        BTLOG("timeout waiting for Intel Secure Send Result event (0xFF 0x06)");
        return kIOReturnTimeout;
    }
    if (fSecSendStatus != 0x00U) {
        BTLOG("Secure Send Result returned error status=0x%02x", fSecSendStatus);
        return kIOReturnIOError;
    }
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::sendIntelResetAndBoot(uint32_t bootAddr,
                                                            bool expectD0Transition) {
    (void)expectD0Transition;
    btintel_intel_reset_params params {
        0x00, 0x01, 0x00, 0x01, OSSwapHostToLittleInt32(bootAddr)
    };

    IOLockLock(fWaitLock);
    fBootupReceived = false;
    fD0Ready        = false;
    IOLockUnlock(fWaitLock);

    uint8_t cmd[3 + sizeof(params)];
    cmd[0] = static_cast<uint8_t>(BTINTEL_HCI_OP_INTEL_RESET & 0xFFU);
    cmd[1] = static_cast<uint8_t>(BTINTEL_HCI_OP_INTEL_RESET >> 8);
    cmd[2] = static_cast<uint8_t>(sizeof(params));
    memcpy(cmd + 3, &params, sizeof(params));

    IOReturn ret = sendHciPacketSync(BTINTEL_PCIE_HCI_CMD_PKT, cmd, sizeof(cmd), false);
    if (ret != kIOReturnSuccess)
        return ret;
    if (!waitFlag(&fBootupReceived, 5000U)) {
        BTLOG("timeout waiting for Intel Bootup vendor event (0xFF 0x02), boot_stage=0x%08x",
              readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG));
        return kIOReturnTimeout;
    }
    if (!waitFlag(&fD0Ready, 2000U)) {
        BTLOG("timeout waiting for D0 transition after bootup, boot_stage=0x%08x",
              readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG));
        return kIOReturnTimeout;
    }
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::sendDsbrCommand(uint8_t enable, uint8_t value,
                                                      uint32_t *outHciStatus) {
    btintel_dsbr_cmd cmd { enable, value };
    uint8_t rsp[16];
    uint16_t rspLen = sizeof(rsp);
    IOReturn ret = sendHciCommandAndWaitEvent(BTINTEL_HCI_OP_SET_DSBR,
                                              reinterpret_cast<const uint8_t *>(&cmd), sizeof(cmd),
                                              rsp, &rspLen, BTINTEL_PCIE_INTR_TIMEOUT_MS);
    if (outHciStatus)
        *outHciStatus = (ret == kIOReturnSuccess && rspLen >= 6) ? rsp[5] : 0xFFU;
    if (ret != kIOReturnSuccess)
        return ret;
    return (rspLen >= 6 && rsp[5] == 0x00U) ? kIOReturnSuccess : kIOReturnIOError;
}

IOReturn IntelPCIeBluetoothTransport::applyDdcBlob(const uint8_t *ddc, size_t ddcLen,
                                                   uint32_t *outRecordsApplied) {
    if (outRecordsApplied)
        *outRecordsApplied = 0;
    if (!ddc || ddcLen == 0)
        return kIOReturnSuccess;

    uint32_t applied = 0;
    size_t off = 0;
    while (off < ddcLen) {
        size_t recLen = static_cast<size_t>(ddc[off]) + 1U;
        if (recLen < 3U || recLen > 255U || off + recLen > ddcLen)
            return kIOReturnBadArgument;

        uint8_t rsp[16];
        uint16_t rspLen = sizeof(rsp);
        IOReturn ret = sendHciCommandAndWaitEvent(BTINTEL_HCI_OP_WRITE_DDC,
                                                  ddc + off, static_cast<uint8_t>(recLen),
                                                  rsp, &rspLen, BTINTEL_PCIE_INTR_TIMEOUT_MS);
        if (ret != kIOReturnSuccess)
            return ret;
        if (rspLen >= 6 && rsp[5] != 0x00U) {
            BTLOG("Intel_Write_DDC record %u returned status=0x%02x", applied, rsp[5]);
            return kIOReturnIOError;
        }
        applied++;
        off += recLen;
    }
    if (outRecordsApplied)
        *outRecordsApplied = applied;
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::setIntelEventMask() {
    static const uint8_t kMask[8] = { 0x87, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
    return sendHciCommandAndWaitEvent(BTINTEL_HCI_OP_SET_EVENT_MASK, kMask, sizeof(kMask),
                                      nullptr, nullptr, BTINTEL_PCIE_INTR_TIMEOUT_MS);
}

/* ============================================================================
 * Wait / Signal Synchronization Primitives (IOLockSleepDeadline)
 * ============================================================================ */

bool IntelPCIeBluetoothTransport::waitConditionLocked(volatile bool *flag, uint32_t timeoutMs) {
    if (*flag)
        return true;

    uint64_t deadline = 0;
    clock_interval_to_deadline(timeoutMs, kMillisecondScale, &deadline);

    while (!(*flag)) {
        int waitRes = IOLockSleepDeadline(fWaitLock,
                                          const_cast<void *>(reinterpret_cast<const volatile void *>(flag)),
                                          static_cast<AbsoluteTime>(deadline),
                                          THREAD_ABORTSAFE);
        if (*flag)
            return true;
        if (waitRes == THREAD_TIMED_OUT || waitRes == THREAD_INTERRUPTED)
            return false;
    }
    return true;
}

bool IntelPCIeBluetoothTransport::waitFlag(volatile bool *flag, uint32_t timeoutMs) {
    IOLockLock(fWaitLock);
    bool ok = waitConditionLocked(flag, timeoutMs);
    IOLockUnlock(fWaitLock);
    return ok;
}

void IntelPCIeBluetoothTransport::signalFlag(volatile bool *flag) {
    IOLockLock(fWaitLock);
    *flag = true;
    IOLockWakeup(fWaitLock, const_cast<bool *>(flag), false);
    IOLockUnlock(fWaitLock);
}

/* ============================================================================
 * Public UserClient Operations
 * ============================================================================ */

IOReturn IntelPCIeBluetoothTransport::getStatus(IntelPCIeBTStatus *outStatus) {
    if (!outStatus || !fPciDevice)
        return kIOReturnBadArgument;

    bzero(outStatus, sizeof(*outStatus));
    outStatus->pciVendorId       = fPciDevice->configRead16(kIOPCIConfigVendorID);
    outStatus->pciDeviceId       = fPciDevice->configRead16(kIOPCIConfigDeviceID);
    outStatus->pciSubsysVendorId = fPciDevice->configRead16(kIOPCIConfigSubSystemVendorID);
    outStatus->pciSubsysDeviceId = fPciDevice->configRead16(kIOPCIConfigSubSystemID);
    outStatus->csrHwRev          = fCnviReg;
    outStatus->csrRfId           = fCnvrReg;
    outStatus->bootStageLive     = fBar0Base ? readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG) : 0U;
    outStatus->bootStageCache    = fBootStageCache;
    outStatus->imgRespCache      = fImgRespCache;
    outStatus->aliveContext      = fAliveCtxt;
    outStatus->txCount           = fTxCount;
    outStatus->rxCount           = fRxCount;
    outStatus->errCount          = fErrCount;

    IOLockLock(fRxFifoLock);
    outStatus->rxPendingCount = (fRxFifoHead >= fRxFifoTail)
                                    ? (fRxFifoHead - fRxFifoTail)
                                    : (kIntelBTRxFifoSlots - fRxFifoTail + fRxFifoHead);
    IOLockUnlock(fRxFifoLock);

    outStatus->fwOperational     = fFwOperational ? 1U : 0U;
    outStatus->inBootloader      = fInBootloader ? 1U : 0U;
    outStatus->coreHalted        = fCoreHalted ? 1U : 0U;
    outStatus->msixVectorIndex   = fMsixVectorIndex;
    outStatus->msixInterruptType = fMsixIntrType;

    IOLockLock(fFwLock);
    outStatus->stagedImlSize  = static_cast<uint32_t>(fStagedBlobs[kIntelBTBlobIML].received);
    outStatus->stagedOpfwSize = static_cast<uint32_t>(fStagedBlobs[kIntelBTBlobOPFW].received);
    outStatus->stagedDdcSize  = static_cast<uint32_t>(fStagedBlobs[kIntelBTBlobDDC].received);
    IOLockUnlock(fFwLock);

    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::loadFirmwareChunk(uint32_t blobType,
                                                        uint32_t offset,
                                                        uint32_t totalSize,
                                                        const uint8_t *chunkData,
                                                        uint32_t chunkLen) {
    if (blobType >= kIntelBTBlobCount || !chunkData || chunkLen == 0 || totalSize == 0)
        return kIOReturnBadArgument;

    uint32_t maxAllowed = 0;
    switch (blobType) {
    case kIntelBTBlobIML:  maxAllowed = kIntelBTMaxImlBlobSize;  break;
    case kIntelBTBlobOPFW: maxAllowed = kIntelBTMaxOpfwBlobSize; break;
    case kIntelBTBlobDDC:  maxAllowed = kIntelBTMaxDdcBlobSize;  break;
    default: return kIOReturnBadArgument;
    }

    if (totalSize > maxAllowed)
        return kIOReturnMessageTooLarge;
    if (static_cast<uint64_t>(offset) + static_cast<uint64_t>(chunkLen) > totalSize)
        return kIOReturnBadArgument;

    IOLockLock(fFwLock);
    IntelBTStagedBlob &blob = fStagedBlobs[blobType];

    if (offset == 0 || blob.data == nullptr || blob.totalSize != totalSize) {
        if (blob.data) {
            IOFree(blob.data, blob.capacity);
            blob.data      = nullptr;
            blob.capacity  = 0;
            blob.totalSize = 0;
            blob.received  = 0;
        }
        blob.data = static_cast<uint8_t *>(IOMalloc(totalSize));
        if (!blob.data) {
            IOLockUnlock(fFwLock);
            return kIOReturnNoMemory;
        }
        bzero(blob.data, totalSize);
        blob.capacity  = totalSize;
        blob.totalSize = totalSize;
        blob.received  = 0;
    }

    memcpy(blob.data + offset, chunkData, chunkLen);
    if (offset + chunkLen > blob.received)
        blob.received = offset + chunkLen;

    IOLockUnlock(fFwLock);
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::executeBootStage(uint32_t stageOp,
                                                       IntelBTBootStageResult *outResult) {
    if (!outResult)
        return kIOReturnBadArgument;

    bzero(outResult, sizeof(*outResult));
    outResult->stageExecuted = stageOp;

    IOLockLock(fFwLock);

    IOReturn ret = kIOReturnSuccess;
    IntelBTVersionTLV ver {};

    auto populateTail = [&]() {
        outResult->bootStageReg = fBar0Base ? readReg32(BTINTEL_PCIE_CSR_BOOT_STAGE_REG) : fBootStageCache;
        outResult->imgRespReg   = fImgRespCache;
        outResult->version      = ver;
    };

    switch (stageOp) {
    case kIntelBTBootStageProbe:
        ret = readVersionTLV(&ver);
        populateTail();
        break;

    case kIntelBTBootStageIML: {
        const IntelBTStagedBlob &iml = fStagedBlobs[kIntelBTBlobIML];
        if (!iml.data || iml.totalSize == 0 || iml.received < iml.totalSize) {
            ret = kIOReturnNotReady;
            break;
        }
        fInBootloader  = true;
        fFwOperational = false;

        ret = readVersionTLV(&ver);
        if (ret != kIOReturnSuccess)
            break;

        const uint8_t platform = BTINTEL_HW_PLATFORM(ver.cnvi_bt);
        const uint8_t variant  = BTINTEL_HW_VARIANT(ver.cnvi_bt);
        if (platform != BTINTEL_HW_PLATFORM_INTEL || variant != BTINTEL_HWID_SCP) {
            BTLOG("unsupported Intel platform=0x%02x variant=0x%02x", platform, variant);
            ret = kIOReturnUnsupported;
            break;
        }

        if (ver.img_type == BTINTEL_IMG_BOOTLOADER) {
            uint32_t imlBootAddr = 0;
            ret = downloadSfiImage(iml.data, iml.totalSize, ver, &imlBootAddr);
            outResult->bootAddrUsed = imlBootAddr;
            if (ret != kIOReturnSuccess)
                break;

            ret = sendIntelResetAndBoot(imlBootAddr, false);
            if (ret != kIOReturnSuccess)
                break;

            ret = readVersionTLV(&ver);
            if (ret != kIOReturnSuccess)
                break;
        }

        if (ver.img_type == BTINTEL_IMG_IML) {
            /* Scorpius Peak (0x1F) requires DSBR (0xFC0A) in IML stage (default 0x00, 0x00) */
            uint32_t dsbrStatus = 0;
            IOReturn dsbrRet = sendDsbrCommand(0x00, 0x00, &dsbrStatus);
            outResult->dsbrStatus = dsbrStatus;
            if (dsbrRet != kIOReturnSuccess)
                BTLOG("warning: DSBR (0xFC0A) returned 0x%08x (hci_status=0x%02x)", dsbrRet, dsbrStatus);
            setProperty("IntelBT-Stage", "IML-Loaded");
            BTLOG("IML stage active (img_type=0x%02x fw_id=%s)", ver.img_type, ver.fw_id);
        }
        populateTail();
        break;
    }

    case kIntelBTBootStageOPFW: {
        const IntelBTStagedBlob &opfw = fStagedBlobs[kIntelBTBlobOPFW];
        if (!opfw.data || opfw.totalSize == 0 || opfw.received < opfw.totalSize) {
            ret = kIOReturnNotReady;
            break;
        }
        fInBootloader  = true;
        fFwOperational = false;

        ret = readVersionTLV(&ver);
        if (ret != kIOReturnSuccess)
            break;

        if (ver.img_type != BTINTEL_IMG_OP) {
            uint32_t opBootAddr = 0;
            ret = downloadSfiImage(opfw.data, opfw.totalSize, ver, &opBootAddr);
            outResult->bootAddrUsed = opBootAddr;
            if (ret != kIOReturnSuccess)
                break;

            ret = sendIntelResetAndBoot(opBootAddr, true);
            if (ret != kIOReturnSuccess)
                break;
        }

        fInBootloader = false;
        ret = readVersionTLV(&ver);
        if (ret == kIOReturnSuccess) {
            setProperty("IntelBT-Stage", "OPFW-D0-PreDDC");
            BTLOG("OPFW booted in D0! img_type=0x%02x build=%u sha1=0x%08x",
                  ver.img_type, ver.build_num, ver.git_sha1);
        }
        populateTail();
        break;
    }

    case kIntelBTBootStageDDC: {
        const IntelBTStagedBlob &ddc = fStagedBlobs[kIntelBTBlobDDC];
        fInBootloader = false;

        uint32_t recordsApplied = 0;
        if (ddc.data && ddc.received >= ddc.totalSize && ddc.totalSize > 0) {
            ret = applyDdcBlob(ddc.data, ddc.totalSize, &recordsApplied);
            outResult->ddcRecordsApplied = recordsApplied;
            if (ret != kIOReturnSuccess)
                BTLOG("warning: DDC apply returned 0x%08x (applied=%u)", ret, recordsApplied);
        }

        (void)setIntelEventMask();
        ret = readVersionTLV(&ver);
        flushRxFifo();
        fFwOperational  = true;
        fLeRandAddrSent = false;
        setProperty("IntelBT-Stage", "Operational-D0");
        BTLOG("Scorpius Peak operational firmware ready in D0 (DDC records=%u)", recordsApplied);
        populateTail();
        break;
    }

    case kIntelBTBootStageFull: {
        IOLockUnlock(fFwLock);
        ret = executeBootStage(kIntelBTBootStageIML, outResult);
        if (ret != kIOReturnSuccess)
            return ret;
        ret = executeBootStage(kIntelBTBootStageOPFW, outResult);
        if (ret != kIOReturnSuccess)
            return ret;
        return executeBootStage(kIntelBTBootStageDDC, outResult);
    }

    default:
        ret = kIOReturnBadArgument;
        break;
    }

    IOLockUnlock(fFwLock);
    return ret;
}

IOReturn IntelPCIeBluetoothTransport::dequeueRxPacket(uint32_t *outPciePktType,
                                                      uint8_t *outBuf,
                                                      uint16_t *inOutLen,
                                                      uint32_t timeoutMs) {
    if (!outPciePktType || !outBuf || !inOutLen)
        return kIOReturnBadArgument;

    if (timeoutMs > 5000U)
        timeoutMs = 5000U;

    IOLockLock(fRxFifoLock);
    if (fRxFifoHead == fRxFifoTail && timeoutMs > 0) {
        uint64_t deadline = 0;
        clock_interval_to_deadline(timeoutMs, kMillisecondScale, &deadline);
        while (fRxFifoHead == fRxFifoTail) {
            int waitRes = IOLockSleepDeadline(fRxFifoLock, &fRxFifoHead,
                                              static_cast<AbsoluteTime>(deadline),
                                              THREAD_ABORTSAFE);
            if (fRxFifoHead != fRxFifoTail)
                break;
            if (waitRes == THREAD_TIMED_OUT || waitRes == THREAD_INTERRUPTED) {
                IOLockUnlock(fRxFifoLock);
                return kIOReturnUnderrun;
            }
        }
    }

    if (fRxFifoHead == fRxFifoTail) {
        IOLockUnlock(fRxFifoLock);
        return kIOReturnUnderrun;
    }

    const IntelBTRxPacket &slot = fRxFifo[fRxFifoTail];
    if (*inOutLen < slot.length) {
        *inOutLen = slot.length;
        IOLockUnlock(fRxFifoLock);
        return kIOReturnNoSpace;
    }

    *outPciePktType = slot.pciePktType;
    *inOutLen       = slot.length;
    memcpy(outBuf, slot.data, slot.length);
    fRxFifoTail = (fRxFifoTail + 1U) % kIntelBTRxFifoSlots;
    IOLockUnlock(fRxFifoLock);
    return kIOReturnSuccess;
}

IOReturn IntelPCIeBluetoothTransport::resetAndReinit() {
    IOLockLock(fFwLock);
    disableMsixInterrupts();
    IOReturn ret = resetBtHardware();
    if (ret != kIOReturnSuccess) {
        IOLockUnlock(fFwLock);
        return ret;
    }
    resetIndexArrays();
    flushRxFifo();
    configureMsixCauses();
    enableMsixInterrupts();

    ret = enableBtBootRom();
    if (ret != kIOReturnSuccess) {
        IOLockUnlock(fFwLock);
        return ret;
    }

    fInBootloader   = true;
    fFwOperational  = false;
    fCoreHalted     = false;
    fLeRandAddrSent = false;
    setProperty("IntelBT-Stage", "ROM-Bootloader");
    ret = startRxQueue();
    IOLockUnlock(fFwLock);
    return ret;
}

void IntelPCIeBluetoothTransport::attachUserClient(IntelPCIeBluetoothUserClient *client) {
    IOLockLock(fClientLock);
    fUserClient = client;
    IOLockUnlock(fClientLock);
}

void IntelPCIeBluetoothTransport::detachUserClient(IntelPCIeBluetoothUserClient *client) {
    IOLockLock(fClientLock);
    if (fUserClient == client)
        fUserClient = nullptr;
    IOLockUnlock(fClientLock);
}

/* ============================================================================
 * IntelPCIeBluetoothUserClient
 * ============================================================================ */

OSDefineMetaClassAndStructors(IntelPCIeBluetoothUserClient, IOUserClient)

bool IntelPCIeBluetoothUserClient::initWithTask(task_t owningTask, void *securityToken,
                                                UInt32 type, OSDictionary *properties) {
    if (!IOUserClient::initWithTask(owningTask, securityToken, type, properties))
        return false;
    fOwningTask = owningTask;
    fNotifyLock = IOLockAlloc();
    if (!fNotifyLock)
        return false;
    bzero(fRxAsyncRef, sizeof(fRxAsyncRef));
    fHasRxAsyncRef = false;
    return true;
}

bool IntelPCIeBluetoothUserClient::start(IOService *provider) {
    fDriver = OSDynamicCast(IntelPCIeBluetoothTransport, provider);
    if (!fDriver || !IOUserClient::start(provider))
        return false;
    fDriver->attachUserClient(this);
    return true;
}

void IntelPCIeBluetoothUserClient::clearAsyncNotifyLocked() {
    if (fHasRxAsyncRef) {
        IOUserClient::releaseAsyncReference64(fRxAsyncRef);
        bzero(fRxAsyncRef, sizeof(fRxAsyncRef));
        fHasRxAsyncRef = false;
    }
}

void IntelPCIeBluetoothUserClient::stop(IOService *provider) {
    if (fNotifyLock) {
        IOLockLock(fNotifyLock);
        clearAsyncNotifyLocked();
        IOLockUnlock(fNotifyLock);
    }
    if (fDriver) {
        fDriver->detachUserClient(this);
        fDriver = nullptr;
    }
    IOUserClient::stop(provider);
}

void IntelPCIeBluetoothUserClient::free() {
    if (fNotifyLock) {
        IOLockLock(fNotifyLock);
        clearAsyncNotifyLocked();
        IOLockUnlock(fNotifyLock);
        IOLockFree(fNotifyLock);
        fNotifyLock = nullptr;
    }
    IOUserClient::free();
}

IOReturn IntelPCIeBluetoothUserClient::clientClose() {
    if (fNotifyLock) {
        IOLockLock(fNotifyLock);
        clearAsyncNotifyLocked();
        IOLockUnlock(fNotifyLock);
    }
    terminate();
    return kIOReturnSuccess;
}

void IntelPCIeBluetoothUserClient::notifyRxPacketAvailable() {
    if (!fNotifyLock)
        return;

    OSAsyncReference64 refCopy {};
    bool haveRef = false;

    IOLockLock(fNotifyLock);
    if (fHasRxAsyncRef) {
        memcpy(refCopy, fRxAsyncRef, sizeof(refCopy));
        haveRef = true;
    }
    IOLockUnlock(fNotifyLock);

    if (haveRef) {
        io_user_reference_t notifyArgs[1] = { 1ULL };
        (void)IOUserClient::sendAsyncResult64WithOptions(
            refCopy, kIOReturnSuccess, notifyArgs, 1, kIOUserNotifyOptionCanDrop);
    }
}

IOReturn IntelPCIeBluetoothUserClient::externalMethod(uint32_t selector,
                                                      IOExternalMethodArguments *args,
                                                      IOExternalMethodDispatch *dispatch,
                                                      OSObject *target,
                                                      void *reference) {
    (void)dispatch;
    (void)target;
    (void)reference;

    if (!fDriver || !args)
        return kIOReturnNotAttached;

    switch (selector) {
    case kSelectorGetStatus:
        if (!args->structureOutput || args->structureOutputSize < sizeof(IntelPCIeBTStatus))
            return kIOReturnBadArgument;
        args->structureOutputSize = sizeof(IntelPCIeBTStatus);
        return fDriver->getStatus(static_cast<IntelPCIeBTStatus *>(args->structureOutput));

    case kSelectorLoadFirmwareChunk: {
        if (args->scalarInputCount < 3)
            return kIOReturnBadArgument;
        const uint32_t blobType  = static_cast<uint32_t>(args->scalarInput[0]);
        const uint32_t offset    = static_cast<uint32_t>(args->scalarInput[1]);
        const uint32_t totalSize = static_cast<uint32_t>(args->scalarInput[2]);

        if (args->structureInput && args->structureInputSize > 0) {
            return fDriver->loadFirmwareChunk(blobType, offset, totalSize,
                                              static_cast<const uint8_t *>(args->structureInput),
                                              args->structureInputSize);
        }
        if (args->structureInputDescriptor) {
            IOMemoryDescriptor *md = args->structureInputDescriptor;
            if (md->prepare(kIODirectionOut) != kIOReturnSuccess)
                return kIOReturnVMError;
            const size_t mdLen = md->getLength();
            if (mdLen == 0 || mdLen > kIntelBTMaxOpfwBlobSize) {
                md->complete();
                return kIOReturnBadArgument;
            }
            uint8_t *tmp = static_cast<uint8_t *>(IOMalloc(mdLen));
            if (!tmp) {
                md->complete();
                return kIOReturnNoMemory;
            }
            md->readBytes(0, tmp, mdLen);
            md->complete();
            IOReturn ret = fDriver->loadFirmwareChunk(blobType, offset, totalSize,
                                                      tmp, static_cast<uint32_t>(mdLen));
            IOFree(tmp, mdLen);
            return ret;
        }
        return kIOReturnBadArgument;
    }

    case kSelectorBootStage: {
        if (args->scalarInputCount < 1 || !args->structureOutput ||
            args->structureOutputSize < sizeof(IntelBTBootStageResult))
            return kIOReturnBadArgument;
        args->structureOutputSize = sizeof(IntelBTBootStageResult);
        return fDriver->executeBootStage(static_cast<uint32_t>(args->scalarInput[0]),
                                         static_cast<IntelBTBootStageResult *>(args->structureOutput));
    }

    case kSelectorSendHci:
        if (args->scalarInputCount < 1 || !args->structureInput || args->structureInputSize == 0)
            return kIOReturnBadArgument;
        if (args->structureInputSize > (BTINTEL_PCIE_BUFFER_SIZE - BTINTEL_PCIE_HCI_TYPE_LEN))
            return kIOReturnMessageTooLarge;
        return fDriver->sendHciPacketSync(static_cast<uint32_t>(args->scalarInput[0]),
                                          static_cast<const uint8_t *>(args->structureInput),
                                          static_cast<uint16_t>(args->structureInputSize),
                                          true);

    case kSelectorRecvHci: {
        if (args->scalarOutputCount < 1 || !args->structureOutput || args->structureOutputSize == 0)
            return kIOReturnBadArgument;
        uint32_t timeoutMs = (args->scalarInputCount >= 1)
                                 ? static_cast<uint32_t>(args->scalarInput[0])
                                 : 0U;
        uint32_t pktType = 0;
        uint16_t len = (args->structureOutputSize > 0xFFFFU)
                           ? static_cast<uint16_t>(0xFFFFU)
                           : static_cast<uint16_t>(args->structureOutputSize);
        IOReturn ret = fDriver->dequeueRxPacket(&pktType,
                                                static_cast<uint8_t *>(args->structureOutput),
                                                &len,
                                                timeoutMs);
        if (ret == kIOReturnSuccess) {
            args->scalarOutput[0]     = pktType;
            args->structureOutputSize = len;
        }
        return ret;
    }

    case kSelectorReset:
        return fDriver->resetAndReinit();

    case kSelectorRegisterRxNotify: {
        if (!args->asyncReference || args->asyncReferenceCount < kIOAsyncCalloutCount ||
            args->asyncWakePort == MACH_PORT_NULL)
            return kIOReturnBadArgument;
        uint32_t copyCount = (args->asyncReferenceCount < kOSAsyncRef64Count)
                                 ? args->asyncReferenceCount
                                 : static_cast<uint32_t>(kOSAsyncRef64Count);
        IOLockLock(fNotifyLock);
        clearAsyncNotifyLocked();
        bzero(fRxAsyncRef, sizeof(fRxAsyncRef));
        memcpy(fRxAsyncRef, args->asyncReference, copyCount * sizeof(io_user_reference_t));
        fHasRxAsyncRef = true;
        IOLockUnlock(fNotifyLock);
        return kIOReturnSuccess;
    }

    default:
        return kIOReturnUnsupported;
    }
}
