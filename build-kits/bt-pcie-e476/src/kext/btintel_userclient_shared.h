/*
 * btintel_userclient_shared.h
 *
 * Shared Kernel <-> Userspace ABI for IntelPCIeBluetoothTransport.kext,
 * btintel-ctl (Stage B1/B2 CLI), and btintel-vhcid (Stage B3 IOUSBHost VHCI daemon).
 */

#ifndef BTINTEL_USERCLIENT_SHARED_H
#define BTINTEL_USERCLIENT_SHARED_H

#include <stdint.h>
#include "btintel_pcie_regs.h"

#define kIntelPCIeBTServiceName     "IntelPCIeBluetoothTransport"
#define kIntelPCIeBTUserClientName  "IntelPCIeBluetoothUserClient"

/* Maximum firmware blob sizes accepted by kSelectorLoadFirmwareChunk */
#define kIntelBTMaxImlBlobSize      (256U * 1024U)
#define kIntelBTMaxOpfwBlobSize     (2U * 1024U * 1024U)
#define kIntelBTMaxDdcBlobSize      (64U * 1024U)
#define kIntelBTMaxHciPayloadSize   (BTINTEL_PCIE_BUFFER_SIZE - sizeof(btintel_pcie_rfh_hdr) - BTINTEL_PCIE_HCI_TYPE_LEN)

/* IOUserClient externalMethod selectors */
enum IntelPCIeBTSelector : uint32_t {
    kSelectorGetStatus         = 0,  /* Out struct: IntelPCIeBTStatus */
    kSelectorLoadFirmwareChunk = 1,  /* In scalar[3]: {blobType, offset, totalSize}, In struct: bytes */
    kSelectorBootStage         = 2,  /* In scalar[1]: stageOp, Out struct: IntelBTBootStageResult */
    kSelectorSendHci           = 3,  /* In scalar[1]: pciePktType, In struct: raw HCI packet */
    kSelectorRecvHci           = 4,  /* In scalar[0..1]: [timeoutMs], Out scalar[1]: pciePktType, Out struct: raw HCI packet */
    kSelectorReset             = 5,  /* In scalar[0]: CSR shared HW reset + ROM re-init */
    kSelectorRegisterRxNotify  = 6,  /* Async scalar[0]: register Mach port wakeup when RX FIFO becomes non-empty */
    kSelectorCount
};

/* Firmware blob slots for kSelectorLoadFirmwareChunk */
enum IntelPCIeBTBlobType : uint32_t {
    kIntelBTBlobIML  = 0,
    kIntelBTBlobOPFW = 1,
    kIntelBTBlobDDC  = 2,
    kIntelBTBlobCount
};

/* Operations for kSelectorBootStage */
enum IntelPCIeBTBootStageOp : uint32_t {
    kIntelBTBootStageProbe = 0,  /* HCI_Intel_Read_Version (0xFC05 0xFF) */
    kIntelBTBootStageIML   = 1,  /* Stage 1: Secure-send IML + Intel Reset + DSBR (0xFC0A) */
    kIntelBTBootStageOPFW  = 2,  /* Stage 2: Secure-send OPFW + Intel Reset + D0 write + GP0 */
    kIntelBTBootStageDDC   = 3,  /* Stage 3: Write DDC (0xFC8B) + Event Mask (0xFC52) + Operational */
    kIntelBTBootStageFull  = 4,  /* Run Stages 1 -> 2 -> 3 sequentially */
};

/* Alive interrupt state machine (mirrors Linux btintel_pcie.c) */
enum IntelPCIeBTAliveCtxt : uint32_t {
    kAliveCtxtRom = 0,
    kAliveCtxtFwDl,
    kAliveCtxtHciReset,
    kAliveCtxtIntelHciReset1,
    kAliveCtxtIntelHciReset2,
    kAliveCtxtD0,
    kAliveCtxtD3,
};

#pragma pack(push, 1)

/* Parsed Intel Read Version TLV subset (fixed-layout kernel/user struct) */
struct IntelBTVersionTLV {
    uint32_t cnvi_top;
    uint32_t cnvr_top;
    uint32_t cnvi_bt;
    uint32_t cnvr_bt;
    uint32_t build_num;
    uint32_t git_sha1;
    uint16_t dev_rev_id;
    uint16_t timestamp;
    uint8_t  img_type;
    uint8_t  build_type;
    uint8_t  sbe_type;
    uint8_t  secure_boot;
    uint8_t  otp_lock;
    uint8_t  api_lock;
    uint8_t  debug_lock;
    uint8_t  limited_cce;
    uint8_t  unlock_policy;
    uint8_t  min_fw_nn;
    uint8_t  min_fw_cw;
    uint8_t  min_fw_yy;
    uint8_t  otp_bdaddr[6];
    uint8_t  reserved[2];
    char     fw_id[64];
};

/* Device status snapshot returned by kSelectorGetStatus */
struct IntelPCIeBTStatus {
    uint16_t pciVendorId;
    uint16_t pciDeviceId;
    uint16_t pciSubsysVendorId;
    uint16_t pciSubsysDeviceId;
    uint32_t csrHwRev;          /* CNVi hardware revision */
    uint32_t csrRfId;           /* CNVr RF ID */
    uint32_t bootStageLive;     /* Live BAR0 CSR_BOOT_STAGE_REG */
    uint32_t bootStageCache;    /* Last GP0-cached CSR_BOOT_STAGE_REG */
    uint32_t imgRespCache;      /* Last GP0-cached CSR_IMG_RESPONSE_REG */
    uint32_t aliveContext;      /* IntelPCIeBTAliveCtxt */
    uint32_t txCount;
    uint32_t rxCount;
    uint32_t errCount;
    uint32_t rxPendingCount;
    uint32_t fwOperational;
    uint32_t inBootloader;
    uint32_t coreHalted;
    int32_t  msixVectorIndex;
    uint32_t msixInterruptType;
    uint32_t stagedImlSize;
    uint32_t stagedOpfwSize;
    uint32_t stagedDdcSize;
};

/* Result returned by kSelectorBootStage */
struct IntelBTBootStageResult {
    uint32_t          stageExecuted;
    uint32_t          bootAddrUsed;
    uint32_t          bootStageReg;
    uint32_t          imgRespReg;
    uint32_t          dsbrStatus;
    uint32_t          ddcRecordsApplied;
    IntelBTVersionTLV version;
};

#pragma pack(pop)

#ifdef __cplusplus
static_assert(sizeof(IntelBTVersionTLV) == 112, "IntelBTVersionTLV layout size check");
static_assert(sizeof(IntelPCIeBTStatus) == 80,  "IntelPCIeBTStatus layout size check");
static_assert(sizeof(IntelBTBootStageResult) == 136, "IntelBTBootStageResult layout size check");
#endif

#endif /* BTINTEL_USERCLIENT_SHARED_H */
