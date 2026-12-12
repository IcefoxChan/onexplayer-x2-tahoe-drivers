/*
 * IntelPCIeBluetoothTransport.hpp
 *
 * XNU IOKit PCIe Transport Driver for Intel Scorpius Peak Bluetooth
 * (PCI 8086:E476, Subsys 8086:000E — ONEXPLAYER X2, macOS 26 Tahoe x86_64).
 *
 * Compiles cleanly against acidanthera/MacKernelSDK with Clang
 * (-arch x86_64 -mkernel -fapple-kext -fno-rtti -fno-exceptions).
 *
 * Architecture (macOS 12–26 Tahoe):
 *   1. IntelPCIeBluetoothTransport (IOService on IOPCIDevice):
 *      - BAR0 MMIO, CSR shared HW reset, 1-vector MSI-X + IVAR + W1C automask
 *      - 128B-aligned 64-bit coherent DMA descriptor pool (<= 1 page) +
 *        per-slot 4KB TX (32) and RX (64) coherent DMA buffers (fragmentation-safe)
 *      - Full 2-stage Scorpius Peak SFI/DDC firmware loader (IML -> DSBR -> OPFW -> D0 -> DDC)
 *      - Built-in LE_Set_Random_Address (0x2005) quirk before LE_Set_Scan_Parameters (0x200B)
 *   2. IntelPCIeBluetoothUserClient (IOUserClient):
 *      - Selectors: kSelectorGetStatus, kSelectorLoadFirmwareChunk, kSelectorBootStage,
 *        kSelectorSendHci, kSelectorRecvHci, kSelectorReset, kSelectorRegisterRxNotify
 *      - Bridges raw HCI CMD/EVT/ACL/SCO/ISO + async Mach port wakeups to btintel-ctl
 *        (Stages B1-B2) and btintel-vhcid IOUSBHostControllerInterface daemon (Stage B3).
 */

#ifndef INTEL_PCIE_BLUETOOTH_TRANSPORT_HPP
#define INTEL_PCIE_BLUETOOTH_TRANSPORT_HPP

#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOCommandGate.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOLocks.h>

#include "btintel_pcie_regs.h"
#include "btintel_userclient_shared.h"

/* Coherent DMA allocation wrapper (64-bit physical/IOVA address via IODMACommand) */
struct IntelBTDmaRegion {
    IOBufferMemoryDescriptor *memDesc;
    IODMACommand             *dmaCmd;
    void                     *vaddr;
    uint64_t                  paddr;
    size_t                    size;
};

/* Staged firmware blob buffer uploaded from userspace via kSelectorLoadFirmwareChunk */
struct IntelBTStagedBlob {
    uint8_t *data;
    size_t   capacity;
    size_t   totalSize;
    size_t   received;
};

/* Kernel RX packet ring for userspace CLI / VHCI daemon */
static constexpr uint32_t kIntelBTRxFifoSlots = 128U;
struct IntelBTRxPacket {
    uint32_t pciePktType;
    uint16_t length;
    uint8_t  data[BTINTEL_PCIE_BUFFER_SIZE - sizeof(btintel_pcie_rfh_hdr)];
};

class IntelPCIeBluetoothUserClient;

class IntelPCIeBluetoothTransport : public IOService {
    OSDeclareDefaultStructors(IntelPCIeBluetoothTransport)

public:
    bool       init(OSDictionary *dictionary = nullptr) override;
    void       free() override;
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool       start(IOService *provider) override;
    void       stop(IOService *provider) override;

    /* Public UserClient API */
    IOReturn getStatus(IntelPCIeBTStatus *outStatus);
    IOReturn loadFirmwareChunk(uint32_t blobType, uint32_t offset, uint32_t totalSize,
                               const uint8_t *chunkData, uint32_t chunkLen);
    IOReturn executeBootStage(uint32_t stageOp, IntelBTBootStageResult *outResult);
    IOReturn sendHciPacketSync(uint32_t pciePktType, const uint8_t *payload, uint16_t length,
                               bool fromExternalHost = true);
    IOReturn sendHciCommandAndWaitEvent(uint16_t opcode,
                                        const uint8_t *params, uint8_t paramLen,
                                        uint8_t *rspBuf, uint16_t *rspLen,
                                        uint32_t timeoutMs);
    IOReturn dequeueRxPacket(uint32_t *outPciePktType, uint8_t *outBuf, uint16_t *inOutLen,
                             uint32_t timeoutMs);
    IOReturn resetAndReinit();

    void     attachUserClient(IntelPCIeBluetoothUserClient *client);
    void     detachUserClient(IntelPCIeBluetoothUserClient *client);

private:
    /* BAR0 MMIO & memory barrier helpers */
    inline void     memoryBarrier() const;
    inline uint32_t readReg32(uint32_t offset) const;
    inline void     writeReg32(uint32_t offset, uint32_t value) const;
    inline void     writeReg8(uint32_t offset, uint8_t value) const;
    inline void     setRegBits(uint32_t offset, uint32_t bits) const;
    inline void     clearRegBits(uint32_t offset, uint32_t bits) const;

    /* PCIe, DMA, and MSI-X lifecycle */
    bool     mapBar0();
    void     unmapBar0();
    bool     allocDmaRegion(IntelBTDmaRegion *region, size_t size, size_t alignment, bool uncached);
    void     freeDmaRegion(IntelBTDmaRegion *region);
    bool     allocateDmaRings();
    void     freeDmaRings();
    void     initContextInfo();
    void     resetIndexArrays();
    void     freeStagedBlobs();
    void     flushRxFifo();

    IOReturn resetBtHardware();
    bool     setupMsixInterrupts();
    void     teardownMsixInterrupts();
    void     configureMsixCauses();
    void     enableMsixInterrupts();
    void     disableMsixInterrupts();

    IOReturn enableBtBootRom();
    IOReturn startRxQueue();
    IOReturn submitSingleRxBuffer();

    /* MSI-X Interrupt & Ring Completion Handlers (invoked on fWorkLoop) */
    static void interruptOccurred(OSObject *owner, IOInterruptEventSource *sender, int count);
    void        handleMsixInterrupt();
    void        handleTxCompletions();
    void        handleRxCompletions();
    void        handleGp0AliveInterrupt();
    void        handleGp1MailboxInterrupt();
    void        handleHwExceptionInterrupt();

    void        processCompletedRxBuffer(uint16_t frbdTag, uint8_t status);
    void        dispatchRxFrame(uint32_t pciePktType, const uint8_t *data, uint16_t len);
    void        injectSyntheticCmdComplete(uint16_t opcode);

    /* Intel Scorpius Peak Firmware Download Primitives */
    IOReturn    readVersionTLV(IntelBTVersionTLV *outVer);
    IOReturn    parseVersionTLV(const uint8_t *buf, uint16_t len, IntelBTVersionTLV *outVer);
    IOReturn    extractBootAddressFromSfi(const uint8_t *sfi, size_t sfiLen,
                                          size_t cmdOffset, uint32_t *outBootAddr);
    IOReturn    secureSendFragment(uint8_t fragType, const uint8_t *data, uint32_t len);
    IOReturn    downloadSfiImage(const uint8_t *sfi, size_t sfiLen,
                                 const IntelBTVersionTLV &ver, uint32_t *outBootAddr);
    IOReturn    sendIntelResetAndBoot(uint32_t bootAddr, bool expectD0Transition);
    IOReturn    sendDsbrCommand(uint8_t enable, uint8_t value, uint32_t *outHciStatus);
    IOReturn    applyDdcBlob(const uint8_t *ddc, size_t ddcLen, uint32_t *outRecordsApplied);
    IOReturn    setIntelEventMask();

    /* Event wait/wake helpers using fWaitLock + IOLockSleepDeadline */
    bool        waitConditionLocked(volatile bool *flag, uint32_t timeoutMs);
    bool        waitFlag(volatile bool *flag, uint32_t timeoutMs);
    void        signalFlag(volatile bool *flag);

private:
    IOPCIDevice            *fPciDevice        = nullptr;
    IOMemoryMap            *fBar0Map          = nullptr;
    volatile uint8_t       *fBar0Base         = nullptr;
    IOWorkLoop             *fWorkLoop         = nullptr;
    IOCommandGate          *fCommandGate      = nullptr;
    IOInterruptEventSource *fInterruptSource  = nullptr;

    /* Locks (strict lock hierarchy: fFwLock -> fTxLock -> fWaitLock; fRxFifoLock & fIrqLock are leaves) */
    IOSimpleLock           *fIrqLock          = nullptr;
    IOLock                 *fFwLock           = nullptr;
    IOLock                 *fTxLock           = nullptr;
    IOLock                 *fWaitLock         = nullptr;
    IOLock                 *fRxFifoLock       = nullptr;
    IOLock                 *fClientLock       = nullptr;

    /* Coherent DMA allocations: 1-page control pool + individual 4KB TX/RX pages */
    IntelBTDmaRegion        fCtrlPool {};
    IntelBTDmaRegion        fTxBufs[BTINTEL_PCIE_TX_DESCS_COUNT] {};
    IntelBTDmaRegion        fRxBufs[BTINTEL_PCIE_RX_DESCS_COUNT] {};

    /* Pointers carved out of fCtrlPool (128-byte aligned) */
    btintel_pcie_ctx_info  *fCtxInfo          = nullptr;
    uint64_t                fCtxInfoPaddr     = 0;

    volatile uint16_t      *fTrHia            = nullptr;
    volatile uint16_t      *fTrTia            = nullptr;
    volatile uint16_t      *fCrHia            = nullptr;
    volatile uint16_t      *fCrTia            = nullptr;
    uint64_t                fTrHiaPaddr       = 0;
    uint64_t                fTrTiaPaddr       = 0;
    uint64_t                fCrHiaPaddr       = 0;
    uint64_t                fCrTiaPaddr       = 0;

    btintel_pcie_tfd       *fTfds             = nullptr;
    btintel_pcie_urbd0     *fUrbd0s           = nullptr;
    uint64_t                fTfdsPaddr        = 0;
    uint64_t                fUrbd0sPaddr      = 0;

    btintel_pcie_frbd      *fFrbds            = nullptr;
    btintel_pcie_urbd1     *fUrbd1s           = nullptr;
    uint64_t                fFrbdsPaddr       = 0;
    uint64_t                fUrbd1sPaddr      = 0;

    /* Interrupt masks & hardware state */
    int32_t                 fMsixVectorIndex  = -1;
    uint32_t                fMsixIntrType     = 0;
    uint32_t                fFhInitMask       = 0;
    uint32_t                fHwInitMask       = 0;
    uint32_t                fCnviReg          = 0;
    uint32_t                fCnvrReg          = 0;
    volatile uint32_t       fBootStageCache   = 0;
    volatile uint32_t       fImgRespCache     = 0;
    volatile uint32_t       fAliveCtxt        = kAliveCtxtRom;

    volatile bool           fTxWaitDone       = false;
    volatile bool           fGp0Received      = false;
    volatile bool           fSecSendDone      = false;
    volatile uint8_t        fSecSendStatus    = 0xFF;
    volatile bool           fBootupReceived   = false;
    volatile bool           fD0Ready          = false;

    bool                    fInBootloader     = true;
    bool                    fFwOperational    = false;
    bool                    fLeRandAddrSent   = false; /* Built-in IntelBTPatcher replacement */
    bool                    fCoreHalted       = false;

    /* Synchronous command/response capture for internal bootloader & quirk commands */
    volatile uint16_t       fPendingSyncOpcode = 0;
    volatile bool           fSyncRspReady      = false;
    uint8_t                 fSyncRspBuf[512] {};
    uint16_t                fSyncRspLen        = 0;

    /* Staged firmware blobs */
    IntelBTStagedBlob       fStagedBlobs[kIntelBTBlobCount] {};
    IntelBTVersionTLV       fLastVersionTLV {};

    /* RX FIFO for UserClient / CLI / VHCI daemon */
    IntelBTRxPacket        *fRxFifo           = nullptr;
    uint32_t                fRxFifoHead       = 0;
    uint32_t                fRxFifoTail       = 0;

    /* Counters & UserClient reference */
    uint32_t                fTxCount          = 0;
    uint32_t                fRxCount          = 0;
    uint32_t                fErrCount         = 0;
    IntelPCIeBluetoothUserClient *fUserClient = nullptr;
};

/* ============================================================================
 * IOUserClient bridge for Stage B1-B2 CLI & Stage B3 Tahoe VHCI Daemon
 * ============================================================================ */

class IntelPCIeBluetoothUserClient : public IOUserClient {
    OSDeclareDefaultStructors(IntelPCIeBluetoothUserClient)

public:
    bool     initWithTask(task_t owningTask, void *securityToken,
                          UInt32 type, OSDictionary *properties) override;
    bool     start(IOService *provider) override;
    void     stop(IOService *provider) override;
    void     free() override;
    IOReturn clientClose() override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *arguments,
                            IOExternalMethodDispatch *dispatch, OSObject *target,
                            void *reference) override;
    void     notifyRxPacketAvailable();

private:
    void     clearAsyncNotifyLocked();

    IntelPCIeBluetoothTransport *fDriver          = nullptr;
    task_t                       fOwningTask      = nullptr;
    IOLock                      *fNotifyLock      = nullptr;
    OSAsyncReference64           fRxAsyncRef {};
    bool                         fHasRxAsyncRef   = false;
};

#endif /* INTEL_PCIE_BLUETOOTH_TRANSPORT_HPP */
