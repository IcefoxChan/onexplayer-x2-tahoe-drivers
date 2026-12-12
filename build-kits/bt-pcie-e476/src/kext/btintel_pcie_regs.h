/*
 * btintel_pcie_regs.h
 *
 * Intel Scorpius Peak (Panther Lake 8086:E476) PCIe Bluetooth
 * BAR0 CSR Register Map, MSI-X IVAR Causes, DMA Ring Descriptors,
 * and Intel TLV/SFI/DDC HCI Protocol Definitions.
 *
 * Verified against upstream Linux torvalds/linux:
 *   - drivers/bluetooth/btintel_pcie.h
 *   - drivers/bluetooth/btintel_pcie.c
 *   - drivers/bluetooth/btintel.h
 *   - drivers/bluetooth/btintel.c
 *
 * Hardware target (ONEXPLAYER X2):
 *   PCI\VEN_8086&DEV_E476&SUBSYS_000E8086&REV_01 (PCI 00:14.7, ACPI PC00.BTPC)
 *   CNVi: Scorpius Peak (BTINTEL_HWID_SCP = 0x1F, BTINTEL_CNVI_SCP = 0xA00 -> 00a0)
 *   CNVr: Filmore Peak 2 / BE201 (BTINTEL_CNVR_FMP2 = 0x910 step C0 -> 0291)
 *   Firmware files:
 *     1. intel/ibt-00a0-0291-iml.sfi  (Intermediate Loader, bootAddr 0xB02FF000)
 *     2. intel/ibt-00a0-0291-pci.sfi  (Operational Firmware, bootAddr 0x10000800)
 *     3. intel/ibt-00a0-0291-pci.ddc  (Device Data Configuration)
 */

#ifndef BTINTEL_PCIE_REGS_H
#define BTINTEL_PCIE_REGS_H

#include <stdint.h>
#include <stddef.h>

#ifndef BT_BIT
#define BT_BIT(n) (1U << (n))
#endif

/* ============================================================================
 * 1. PCI Device IDs & Hardware Variants
 * ============================================================================ */

#define BTINTEL_PCI_VENDOR_ID                   0x8086U
#define BTINTEL_PCIE_DEVICE_ID_WCL_BZRIW        0x4D76U /* BlazarIW, Wildcat Lake */
#define BTINTEL_PCIE_DEVICE_ID_LNL_BZRI         0xA876U /* BlazarI, Lunar Lake */
#define BTINTEL_PCIE_DEVICE_ID_PTL_H484         0xE376U /* Scorpius, Panther Lake-H484 */
#define BTINTEL_PCIE_DEVICE_ID_PTL_FMP2         0xE476U /* Scorpius, Panther Lake-H404 (ONEXPLAYER X2) */
#define BTINTEL_PCIE_DEVICE_ID_NVL_HX_SCP2      0xD346U /* Scorpius2, Nova Lake-PCD-H */
#define BTINTEL_PCIE_DEVICE_ID_NVL_S_SCP2       0x6E74U /* Scorpius2, Nova Lake-PCD-S */

#define BTINTEL_SUBSYS_ONEXPLAYER_FMP2          0x000EU /* BE201 / Filmore Peak 2 */

/* Intel HW platform (always 0x37 for modern CNVi/PCIe) & variant IDs */
#define BTINTEL_HW_PLATFORM_INTEL               0x37U
#define BTINTEL_HWID_BZRI                       0x1EU   /* BlazarI  - Lunar Lake */
#define BTINTEL_HWID_SCP                        0x1FU   /* Scorpius Peak - Panther Lake */
#define BTINTEL_HWID_SCP2                       0x20U   /* Scorpius Peak2 - Nova Lake */
#define BTINTEL_HWID_SCP2F                      0x21U   /* Scorpius Peak2-F - Nova Lake */
#define BTINTEL_HWID_BZRIW                      0x22U   /* BlazarIW - Wildcat Lake */
#define BTINTEL_HWID_DRC                        0x23U   /* Draco */

/* CNVi / CNVr Top IDs (packed + swab16 to form ibt-<cnvi>-<cnvr>-* filenames) */
#define BTINTEL_CNVI_SCP                        0xA00U  /* Scorpius Peak A0 -> 0x00A0 */
#define BTINTEL_CNVR_FMP2                       0x910U  /* Filmore Peak 2 C0 (step 2) -> 0x0291 */
#define BTINTEL_CNVR_WHP2                       0xA10U  /* Whale Peak 2 B0 (step 1) -> 0x01A1 */

#define BTINTEL_HW_PLATFORM(cnvx_bt)            ((uint8_t)(((cnvx_bt) & 0x0000FF00U) >> 8))
#define BTINTEL_HW_VARIANT(cnvx_bt)             ((uint8_t)(((cnvx_bt) & 0x003F0000U) >> 16))
#define BTINTEL_CNVX_TOP_TYPE(cnvx_top)         ((cnvx_top) & 0x00000FFFU)
#define BTINTEL_CNVX_TOP_DASH(cnvx_top)         (((cnvx_top) & 0x00F00000U) >> 20)
#define BTINTEL_CNVX_TOP_STEP(cnvx_top)         (((cnvx_top) & 0x0F000000U) >> 24)
#define BTINTEL_CNVX_TOP_PACK_SWAB(t, s)        ((uint16_t)(((((t) << 4) | (s)) >> 8) | (((((t) << 4) | (s)) & 0xFFU) << 8)))

#define BTINTEL_IMG_BOOTLOADER                  0x01U   /* Primary ROM bootloader */
#define BTINTEL_IMG_IML                         0x02U   /* Intermediate Loader (-iml.sfi) */
#define BTINTEL_IMG_OP                          0x03U   /* Operational Firmware (-pci.sfi) */

/* ============================================================================
 * 2. BAR0 MMIO Control & Status Registers (CSR)
 * ============================================================================ */

#define BTINTEL_PCIE_CSR_BASE                   0x0000U
#define BTINTEL_PCIE_CSR_FUNC_CTRL_REG          (BTINTEL_PCIE_CSR_BASE + 0x0024U)
#define BTINTEL_PCIE_CSR_HW_REV_REG             (BTINTEL_PCIE_CSR_BASE + 0x0028U)
#define BTINTEL_PCIE_CSR_RF_ID_REG              (BTINTEL_PCIE_CSR_BASE + 0x009CU)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_REG         (BTINTEL_PCIE_CSR_BASE + 0x0108U)
#define BTINTEL_PCIE_CSR_IPC_CONTROL_REG        (BTINTEL_PCIE_CSR_BASE + 0x010CU)
#define BTINTEL_PCIE_CSR_IPC_STATUS_REG         (BTINTEL_PCIE_CSR_BASE + 0x0110U)
#define BTINTEL_PCIE_CSR_IPC_SLEEP_CTL_REG      (BTINTEL_PCIE_CSR_BASE + 0x0114U)
#define BTINTEL_PCIE_CSR_CI_ADDR_LSB_REG        (BTINTEL_PCIE_CSR_BASE + 0x0118U)
#define BTINTEL_PCIE_CSR_CI_ADDR_MSB_REG        (BTINTEL_PCIE_CSR_BASE + 0x011CU)
#define BTINTEL_PCIE_CSR_IMG_RESPONSE_REG       (BTINTEL_PCIE_CSR_BASE + 0x012CU)
#define BTINTEL_PCIE_CSR_IPC_DOORBELL_VEC_REG   (BTINTEL_PCIE_CSR_BASE + 0x0130U)
#define BTINTEL_PCIE_CSR_MBOX_1_REG             (BTINTEL_PCIE_CSR_BASE + 0x0170U)
#define BTINTEL_PCIE_CSR_MBOX_2_REG             (BTINTEL_PCIE_CSR_BASE + 0x0174U)
#define BTINTEL_PCIE_CSR_MBOX_3_REG             (BTINTEL_PCIE_CSR_BASE + 0x0178U)
#define BTINTEL_PCIE_CSR_MBOX_4_REG             (BTINTEL_PCIE_CSR_BASE + 0x017CU)
#define BTINTEL_PCIE_CSR_MBOX_STATUS_REG        (BTINTEL_PCIE_CSR_BASE + 0x0180U)
#define BTINTEL_PCIE_PRPH_DEV_ADDR_REG          (BTINTEL_PCIE_CSR_BASE + 0x0440U)
#define BTINTEL_PCIE_PRPH_DEV_RD_REG            (BTINTEL_PCIE_CSR_BASE + 0x0458U)
#define BTINTEL_PCIE_CSR_HBUS_TARG_WRPTR        (BTINTEL_PCIE_CSR_BASE + 0x0460U)

/* CSR_FUNC_CTRL_REG (0x024) bit definitions */
#define BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_ENA          BT_BIT(0)
#define BTINTEL_PCIE_CSR_FUNC_CTRL_MAC_INIT          BT_BIT(6)
#define BTINTEL_PCIE_CSR_FUNC_CTRL_FUNC_INIT         BT_BIT(7)
#define BTINTEL_PCIE_CSR_FUNC_CTRL_MAC_ACCESS_STS    BT_BIT(20)
#define BTINTEL_PCIE_CSR_FUNC_CTRL_MAC_ACCESS_REQ    BT_BIT(21)
#define BTINTEL_PCIE_CSR_FUNC_CTRL_BUS_MASTER_STS    BT_BIT(28)
#define BTINTEL_PCIE_CSR_FUNC_CTRL_BUS_MASTER_DISCON BT_BIT(29)
#define BTINTEL_PCIE_CSR_FUNC_CTRL_SW_RESET          BT_BIT(31)

/* CSR_BOOT_STAGE_REG (0x108) bit definitions */
#define BTINTEL_PCIE_CSR_BOOT_STAGE_ROM             BT_BIT(0)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_IML             BT_BIT(1)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_OPFW            BT_BIT(2)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_ROM_LOCKDOWN    BT_BIT(10)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_IML_LOCKDOWN    BT_BIT(11)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_DEVICE_WARNING  BT_BIT(12)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_ABORT_HANDLER   BT_BIT(13)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_DEVICE_HALTED   BT_BIT(14)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_MAC_ACCESS_ON   BT_BIT(16)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_ALIVE           BT_BIT(23)
#define BTINTEL_PCIE_CSR_BOOT_STAGE_D3_STATE_READY  BT_BIT(24)

/* CSR_IPC_DOORBELL_VEC_REG (0x130) */
#define BTINTEL_PCIE_CSR_DOORBELL_MBOX_READ_CONFIRM BT_BIT(4)

/* CSR_MBOX_STATUS_REG (0x180) */
#define BTINTEL_PCIE_CSR_MBOX_STATUS_MBOX1          BT_BIT(0)
#define BTINTEL_PCIE_CSR_MBOX_STATUS_MBOX2          BT_BIT(1)
#define BTINTEL_PCIE_CSR_MBOX_STATUS_MBOX3          BT_BIT(2)
#define BTINTEL_PCIE_CSR_MBOX_STATUS_MBOX4          BT_BIT(3)

/* CSR_IPC_SLEEP_CTL_REG (0x114) D-states */
enum btintel_pcie_dx_state : uint32_t {
    BTINTEL_PCIE_STATE_D0      = 0,
    BTINTEL_PCIE_STATE_D3_HOT  = 2,
    BTINTEL_PCIE_STATE_D3_COLD = 3,
};

/* ============================================================================
 * 3. BAR0 MSI-X Registers & Cause Vector Mapping
 * ============================================================================ */

#define BTINTEL_PCIE_CSR_MSIX_BASE              0x2000U
#define BTINTEL_PCIE_CSR_MSIX_FH_INT_CAUSES     (BTINTEL_PCIE_CSR_MSIX_BASE + 0x0800U) /* W1C */
#define BTINTEL_PCIE_CSR_MSIX_FH_INT_MASK       (BTINTEL_PCIE_CSR_MSIX_BASE + 0x0804U) /* 0=unmasked */
#define BTINTEL_PCIE_CSR_MSIX_HW_INT_CAUSES     (BTINTEL_PCIE_CSR_MSIX_BASE + 0x0808U) /* W1C */
#define BTINTEL_PCIE_CSR_MSIX_HW_INT_MASK       (BTINTEL_PCIE_CSR_MSIX_BASE + 0x080CU) /* 0=unmasked */
#define BTINTEL_PCIE_CSR_MSIX_AUTOMASK_ST       (BTINTEL_PCIE_CSR_MSIX_BASE + 0x0810U) /* W1C to re-enable */
#define BTINTEL_PCIE_CSR_MSIX_AUTOMASK_EN       (BTINTEL_PCIE_CSR_MSIX_BASE + 0x0814U)
#define BTINTEL_PCIE_CSR_MSIX_IVAR_BASE         (BTINTEL_PCIE_CSR_MSIX_BASE + 0x0880U)
#define BTINTEL_PCIE_CSR_MSIX_IVAR(cause)       (BTINTEL_PCIE_CSR_MSIX_IVAR_BASE + (cause))

#define BTINTEL_PCIE_MSIX_NON_AUTO_CLEAR_CAUSE  BT_BIT(7)
#define BTINTEL_PCIE_MSIX_VEC_MIN               1U
#define BTINTEL_PCIE_MSIX_VEC_MAX               1U

/* FH interrupt causes (CSR_MSIX_FH_INT_CAUSES) */
#define BTINTEL_PCIE_MSIX_FH_INT_CAUSES_0       BT_BIT(0)   /* cause 0x00: TX completion (URBD0) */
#define BTINTEL_PCIE_MSIX_FH_INT_CAUSES_1       BT_BIT(1)   /* cause 0x01: RX completion (URBD1) */

/* HW interrupt causes (CSR_MSIX_HW_INT_CAUSES) */
#define BTINTEL_PCIE_MSIX_HW_INT_CAUSES_GP0     BT_BIT(0)   /* cause 0x20: Alive / Boot stage / Dx */
#define BTINTEL_PCIE_MSIX_HW_INT_CAUSES_GP1     BT_BIT(1)   /* cause 0x21: Mailbox */
#define BTINTEL_PCIE_MSIX_HW_INT_CAUSES_HWEXP   BT_BIT(3)   /* cause 0x23: Hardware exception */
#define BTINTEL_PCIE_MSIX_HW_INT_CAUSES_FWTRIG  BT_BIT(5)   /* cause 0x25: FW-triggered dump */

/* IVAR byte offsets for btintel_pcie_config_msix() */
#define BTINTEL_PCIE_IVAR_CAUSE_FH_TX           0x00U
#define BTINTEL_PCIE_IVAR_CAUSE_FH_RX           0x01U
#define BTINTEL_PCIE_IVAR_CAUSE_HW_GP0          0x20U
#define BTINTEL_PCIE_IVAR_CAUSE_HW_GP1          0x21U
#define BTINTEL_PCIE_IVAR_CAUSE_HW_HWEXP        0x23U
#define BTINTEL_PCIE_IVAR_CAUSE_HW_FWTRIG       0x25U

/* Context info dbg_output_mode values */
#define BTINTEL_PCIE_DRAM                       0x01U
#define BTINTEL_PCIE_WIFI_DBGC                  0x06U   /* Linux default: zero host DBGC alloc */

/* ============================================================================
 * 4. Queue Geometry, Doorbells & Timeouts
 * ============================================================================ */

#define BTINTEL_PCIE_DMA_ALIGN_128B             128U
#define BTINTEL_PCIE_PAGE_SIZE                  4096U
#define BTINTEL_PCIE_TX_DESCS_COUNT             32U
#define BTINTEL_PCIE_RX_DESCS_COUNT             64U
#define BTINTEL_PCIE_RX_PREPOST_GUARD           3U      /* Post (count - 3) = 61 FRBDs */
#define BTINTEL_PCIE_BUFFER_SIZE                4096U

#define BTINTEL_PCIE_TXQ_NUM                    0U
#define BTINTEL_PCIE_RXQ_NUM                    1U
#define BTINTEL_PCIE_NUM_QUEUES                 2U

#define BTINTEL_PCIE_TX_DB_VEC                  0U      /* Doorbell upper 16 bits for TX */
#define BTINTEL_PCIE_RX_DB_VEC                  513U    /* Doorbell upper 16 bits for RX */
#define BTINTEL_PCIE_RBD_SIZE_4K                0x04U

#define BTINTEL_PCIE_TX_WAIT_TIMEOUT_MS         500U
#define BTINTEL_PCIE_INTR_TIMEOUT_MS            3000U
#define BTINTEL_PCIE_DX_TIMEOUT_MS              200U
#define BTINTEL_PCIE_DX_MAX_RETRIES             3U

/* ============================================================================
 * 5. Intel PCIe 4-Byte HCI Framing & Key HCI Opcodes
 * ============================================================================ */

/* Intel PCIe prepends a 4-byte LE packet type header (NOT 1-byte UART H4) */
#define BTINTEL_PCIE_HCI_TYPE_LEN               4U
#define BTINTEL_PCIE_HCI_CMD_PKT                0x00000001U
#define BTINTEL_PCIE_HCI_ACL_PKT                0x00000002U
#define BTINTEL_PCIE_HCI_SCO_PKT                0x00000003U
#define BTINTEL_PCIE_HCI_EVT_PKT                0x00000004U
#define BTINTEL_PCIE_HCI_ISO_PKT                0x00000005U

/* Standard & Intel Vendor HCI Opcodes */
#define BTINTEL_HCI_OP_STD_RESET                0x0C03U
#define BTINTEL_HCI_OP_READ_LOCAL_NAME          0x0C14U
#define BTINTEL_HCI_OP_READ_LOCAL_VERSION       0x1001U
#define BTINTEL_HCI_OP_READ_BUFFER_SIZE         0x1005U
#define BTINTEL_HCI_OP_READ_BD_ADDR             0x1009U
#define BTINTEL_HCI_OP_LE_SET_RANDOM_ADDR       0x2005U
#define BTINTEL_HCI_OP_LE_SET_SCAN_PARAM        0x200BU
#define BTINTEL_HCI_OP_INTEL_RESET              0xFC01U /* Boot into IML or OPFW (no real Cmd Complete!) */
#define BTINTEL_HCI_OP_READ_VERSION             0xFC05U /* Param: { 0xFF } -> TLV version */
#define BTINTEL_HCI_OP_SECURE_SEND              0xFC09U /* Fragmented SFI download */
#define BTINTEL_HCI_OP_SET_DSBR                 0xFC0AU /* Required on SCP (0x1F) in IML stage */
#define BTINTEL_HCI_OP_WRITE_BOOT_PARAMS        0xFC0EU /* Embedded inside .sfi to supply boot_addr */
#define BTINTEL_HCI_OP_SET_EVENT_MASK           0xFC52U /* { 87 0c 00 00 00 00 00 00 } */
#define BTINTEL_HCI_OP_WRITE_DDC                0xFC8BU /* Apply .ddc TLV records */

/* HCI Event codes & Intel Vendor Sub-events (evt == 0xFF) */
#define BTINTEL_HCI_EV_CMD_COMPLETE             0x0EU
#define BTINTEL_HCI_EV_CMD_STATUS               0x0FU
#define BTINTEL_HCI_EV_VENDOR                   0xFFU
#define BTINTEL_HCI_VENDOR_EVT_BOOTUP           0x02U   /* Device booted into IML or OPFW */
#define BTINTEL_HCI_VENDOR_EVT_SEC_SEND_RES     0x06U   /* SFI secure-send result */
#define BTINTEL_HCI_VENDOR_EVT_FW_DEBUG         0x97U   /* Suppress from host stack */

/* SFI CSS Header offsets & versions (torvalds/linux btintel.c) */
#define BTINTEL_SFI_CSS_HEADER_OFFSET           0x08U
#define BTINTEL_SFI_RSA_HEADER_LEN              644U
#define BTINTEL_SFI_ECDSA_OFFSET                644U
#define BTINTEL_SFI_ECDSA_HEADER_LEN            320U
#define BTINTEL_SFI_RSA_HEADER_VER              0x00010000U
#define BTINTEL_SFI_ECDSA_HEADER_VER            0x00020000U
#define BTINTEL_SFI_HYBRID_HEADER_VER           0x00069700U
#define BTINTEL_SFI_HYBRID_CMD_OFFSET           2116U

/* Intel Version TLV IDs (btintel.h) */
enum btintel_ver_tlv_type : uint8_t {
    INTEL_TLV_CNVI_TOP       = 0x10,
    INTEL_TLV_CNVR_TOP       = 0x11,
    INTEL_TLV_CNVI_BT        = 0x12,
    INTEL_TLV_CNVR_BT        = 0x13,
    INTEL_TLV_CNVI_OTP       = 0x14,
    INTEL_TLV_CNVR_OTP       = 0x15,
    INTEL_TLV_DEV_REV_ID     = 0x16,
    INTEL_TLV_USB_VENDOR_ID  = 0x17,
    INTEL_TLV_USB_PRODUCT_ID = 0x18,
    INTEL_TLV_PCIE_VENDOR_ID = 0x19,
    INTEL_TLV_PCIE_DEVICE_ID = 0x1A,
    INTEL_TLV_PCIE_SUBSYS_ID = 0x1B,
    INTEL_TLV_IMAGE_TYPE     = 0x1C,
    INTEL_TLV_TIME_STAMP     = 0x1D,
    INTEL_TLV_BUILD_TYPE     = 0x1E,
    INTEL_TLV_BUILD_NUM      = 0x1F,
    INTEL_TLV_FW_BUILD_PROD  = 0x20,
    INTEL_TLV_FW_BUILD_HW    = 0x21,
    INTEL_TLV_FW_STEP        = 0x22,
    INTEL_TLV_BT_SPEC        = 0x23,
    INTEL_TLV_MFG_NAME       = 0x24,
    INTEL_TLV_HCI_REV        = 0x25,
    INTEL_TLV_LMP_SUBVER     = 0x26,
    INTEL_TLV_OTP_PATCH_VER  = 0x27,
    INTEL_TLV_SECURE_BOOT    = 0x28,
    INTEL_TLV_KEY_FROM_HDR   = 0x29,
    INTEL_TLV_OTP_LOCK       = 0x2A,
    INTEL_TLV_API_LOCK       = 0x2B,
    INTEL_TLV_DEBUG_LOCK     = 0x2C,
    INTEL_TLV_MIN_FW         = 0x2D,
    INTEL_TLV_LIMITED_CCE    = 0x2E,
    INTEL_TLV_SBE_TYPE       = 0x2F,
    INTEL_TLV_OTP_BDADDR     = 0x30,
    INTEL_TLV_UNLOCKED_STATE = 0x31,
    INTEL_TLV_GIT_SHA1       = 0x32,
    INTEL_TLV_UNLOCK_POLICY  = 0x3C,
    INTEL_TLV_PLATFORM_ID    = 0x3D,
    INTEL_TLV_FW_ID          = 0x50,
};

/* ============================================================================
 * 6. Packed Hardware DMA Structures (ABI-verified against Linux btintel_pcie.h)
 * ============================================================================ */

#pragma pack(push, 1)

/* Context Information v2 (38 DWords = 152 bytes, host write-only, dev read-only) */
struct btintel_pcie_ctx_info {
    uint16_t version;           /* 0x0001 */
    uint16_t size;              /* sizeof(struct btintel_pcie_ctx_info) == 152 */
    uint32_t config;            /* 0x0000 */
    uint32_t reserved_dw02;
    uint32_t reserved_dw03;
    uint64_t addr_tr_hia;       /* Transfer Ring Head Index Array (host writes) */
    uint64_t addr_tr_tia;       /* Transfer Ring Tail Index Array (device writes) */
    uint64_t addr_cr_hia;       /* Completion Ring Head Index Array (device writes) */
    uint64_t addr_cr_tia;       /* Completion Ring Tail Index Array (host writes) */
    uint16_t num_tr_ia;         /* BTINTEL_PCIE_NUM_QUEUES (2) */
    uint16_t num_cr_ia;         /* BTINTEL_PCIE_NUM_QUEUES (2) */
    uint32_t rbd_size : 4;      /* BTINTEL_PCIE_RBD_SIZE_4K (0x4) */
    uint32_t reserved_dw13 : 28;
    uint64_t addr_tfdq;         /* TX Transfer Frame Descriptor queue */
    uint64_t addr_urbdq0;       /* TX Completion (URBD0) queue */
    uint16_t num_tfdq;          /* 32 */
    uint16_t num_urbdq0;        /* 32 */
    uint16_t tfdq_db_vec;       /* 0 (BTINTEL_PCIE_TXQ_NUM) */
    uint16_t urbdq0_db_vec;     /* 0 (BTINTEL_PCIE_TXQ_NUM) */
    uint64_t addr_frbdq;        /* RX Free Receive Buffer Descriptor queue */
    uint64_t addr_urbdq1;       /* RX Completion (URBD1) queue */
    uint16_t num_frbdq;         /* 64 */
    uint16_t frbdq_db_vec;      /* 1 (BTINTEL_PCIE_RXQ_NUM) */
    uint16_t num_urbdq1;        /* 64 */
    uint16_t urbdq_db_vec;      /* 1 (BTINTEL_PCIE_RXQ_NUM) */
    uint16_t tr_msi_vec;        /* 0 */
    uint16_t cr_msi_vec;        /* 0 */
    uint32_t reserved_dw27;
    uint64_t dbgc_addr;         /* 0 when dbg_output_mode == BTINTEL_PCIE_WIFI_DBGC */
    uint32_t dbgc_size;         /* 0 when dbg_output_mode == BTINTEL_PCIE_WIFI_DBGC */
    uint32_t early_enable : 1;
    uint32_t reserved_dw31 : 3;
    uint32_t dbg_output_mode : 4;   /* BTINTEL_PCIE_WIFI_DBGC (0x06) */
    uint32_t dbg_preset : 8;
    uint32_t reserved2_dw31 : 16;
    uint64_t ext_addr;
    uint32_t ext_size;
    uint32_t test_param;
    uint32_t reserved_dw36;
    uint32_t reserved_dw37;
};

/* TX Transfer Frame Descriptor (16 bytes) */
struct btintel_pcie_tfd {
    uint8_t  type;              /* Always 0x00 */
    uint16_t size;              /* Total payload bytes (incl. 4-byte PCIe HCI type) */
    uint8_t  reserved;
    uint64_t addr;              /* 64-bit DMA address of TX data buffer */
    uint32_t reserved1;
};

/* TX Completion Descriptor (4 bytes) */
struct btintel_pcie_urbd0 {
    uint32_t tfd_index : 16;
    uint32_t num_txq : 8;
    uint32_t cmpl_count : 4;
    uint32_t reserved : 3;
    uint32_t immediate_cmpl : 1;
};

/* RX Free Receive Buffer Descriptor (16 bytes) */
struct btintel_pcie_frbd {
    uint32_t tag : 16;          /* Buffer index [0..63] */
    uint32_t reserved : 16;
    uint32_t reserved2;
    uint64_t addr;              /* 64-bit DMA address of 4KB RX data buffer */
};

/* RX Completion Descriptor (4 bytes) */
struct btintel_pcie_urbd1 {
    uint32_t frbd_tag : 16;     /* Echoed FRBD tag [0..63] */
    uint32_t status : 1;
    uint32_t reserved : 14;
    uint32_t fixed : 1;
};

/* RX RFH Packet Header prepended at offset 0 of every RX DMA buffer (8 bytes) */
struct btintel_pcie_rfh_hdr {
    uint64_t packet_len : 16;   /* Length AFTER rfh_hdr (incl. 4-byte PCIe HCI type) */
    uint64_t rxq : 6;
    uint64_t reserved : 10;
    uint64_t cmd_id : 16;
    uint64_t reserved1 : 16;
};

/* Standard HCI packet headers for validation & framing */
struct btintel_hci_cmd_hdr {
    uint16_t opcode;
    uint8_t  plen;
};

struct btintel_hci_evt_hdr {
    uint8_t  evt;
    uint8_t  plen;
};

struct btintel_hci_acl_hdr {
    uint16_t handle;
    uint16_t dlen;
};

struct btintel_hci_sco_hdr {
    uint16_t handle;
    uint8_t  dlen;
};

struct btintel_hci_iso_hdr {
    uint16_t handle;
    uint16_t dlen;
};

struct btintel_intel_reset_params {
    uint8_t  reset_type;        /* 0x00 */
    uint8_t  patch_enable;      /* 0x01 */
    uint8_t  ddc_reload;        /* 0x00 */
    uint8_t  boot_option;       /* 0x01 */
    uint32_t boot_param;        /* LE32 boot address from CMD_WRITE_BOOT_PARAMS */
};

struct btintel_dsbr_cmd {
    uint8_t  enable;
    uint8_t  dsbr;
};

#pragma pack(pop)

#ifdef __cplusplus
static_assert(sizeof(btintel_pcie_ctx_info) == 152, "ctx_info must be 38 DWords (152 bytes)");
static_assert(sizeof(btintel_pcie_tfd)      == 16,  "tfd must be 16 bytes");
static_assert(sizeof(btintel_pcie_urbd0)    == 4,   "urbd0 must be 4 bytes");
static_assert(sizeof(btintel_pcie_frbd)     == 16,  "frbd must be 16 bytes");
static_assert(sizeof(btintel_pcie_urbd1)    == 4,   "urbd1 must be 4 bytes");
static_assert(sizeof(btintel_pcie_rfh_hdr)  == 8,   "rfh_hdr must be 8 bytes");
#endif

#endif /* BTINTEL_PCIE_REGS_H */
