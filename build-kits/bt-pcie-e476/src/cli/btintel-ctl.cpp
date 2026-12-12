/*
 * btintel-ctl.cpp
 *
 * Stage B1-B2 control & bring-up CLI for IntelPCIeBluetoothTransport.kext
 * (Intel Scorpius Peak PCIe Bluetooth 8086:E476, Subsys 8086:000E — ONEXPLAYER X2).
 *
 * Build on macOS:
 *   clang++ -arch x86_64 -std=c++17 -O2 -Wall -Wextra -mmacosx-version-min=12.0 \
 *       -Isrc/kext src/cli/btintel-ctl.cpp \
 *       -framework IOKit -framework CoreFoundation -o build/btintel-ctl
 */

#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CoreFoundation.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "btintel_pcie_regs.h"
#include "btintel_userclient_shared.h"

namespace {

constexpr uint32_t kUploadChunkSize = 4096U;

static inline uint16_t readLE16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static const char *aliveCtxtName(uint32_t ctxt) {
    switch (ctxt) {
    case kAliveCtxtRom:            return "ROM";
    case kAliveCtxtFwDl:           return "FW_DL";
    case kAliveCtxtHciReset:       return "HCI_RESET";
    case kAliveCtxtIntelHciReset1: return "INTEL_RESET_1";
    case kAliveCtxtIntelHciReset2: return "INTEL_RESET_2";
    case kAliveCtxtD0:             return "D0";
    case kAliveCtxtD3:             return "D3";
    default:                       return "UNKNOWN";
    }
}

static const char *imgTypeName(uint8_t t) {
    switch (t) {
    case BTINTEL_IMG_BOOTLOADER: return "Bootloader (ROM)";
    case BTINTEL_IMG_IML:        return "Intermediate Loader (IML)";
    case BTINTEL_IMG_OP:         return "Operational Firmware (OPFW)";
    default:                     return "Unknown";
    }
}

static const char *hciVersionName(uint8_t ver) {
    switch (ver) {
    case 0x09: return "Bluetooth 5.0";
    case 0x0A: return "Bluetooth 5.1";
    case 0x0B: return "Bluetooth 5.2";
    case 0x0C: return "Bluetooth 5.3";
    case 0x0D: return "Bluetooth 5.4";
    case 0x0E: return "Bluetooth 6.0";
    case 0x0F: return "Bluetooth 6.1";
    default:   return "Bluetooth (newer/other)";
    }
}

static std::string decodeBootStage(uint32_t reg) {
    if (reg == 0)
        return "RESET/0";
    std::string s;
    auto add = [&](uint32_t bit, const char *name) {
        if (reg & bit) {
            if (!s.empty()) s += "|";
            s += name;
        }
    };
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_ROM,            "ROM");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_IML,            "IML");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_OPFW,           "OPFW");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_ROM_LOCKDOWN,   "ROM_LOCKDOWN");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_IML_LOCKDOWN,   "IML_LOCKDOWN");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_DEVICE_WARNING, "WARNING");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_ABORT_HANDLER,  "ABORT");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_DEVICE_HALTED,  "HALTED");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_MAC_ACCESS_ON,  "MAC_ACCESS");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_ALIVE,          "ALIVE");
    add(BTINTEL_PCIE_CSR_BOOT_STAGE_D3_STATE_READY, "D3_READY");
    return s.empty() ? "OTHER" : s;
}

static void printHex(const uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        std::printf("%02x%s", buf[i], (i + 1 < len) ? " " : "");
    }
    std::printf("\n");
}

static bool readFileBytes(const std::string &path, std::vector<uint8_t> &out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        std::fprintf(stderr, "ERROR: cannot open file: %s\n", path.c_str());
        return false;
    }
    std::streamsize sz = ifs.tellg();
    if (sz <= 0) {
        std::fprintf(stderr, "ERROR: empty or unreadable file: %s\n", path.c_str());
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char *>(out.data()), sz)) {
        std::fprintf(stderr, "ERROR: failed reading %s\n", path.c_str());
        return false;
    }
    return true;
}

class BtIntelClient {
public:
    ~BtIntelClient() { close(); }

    bool open() {
        CFMutableDictionaryRef matching = IOServiceMatching(kIntelPCIeBTServiceName);
        if (!matching) {
            std::fprintf(stderr, "ERROR: IOServiceMatching(%s) failed\n", kIntelPCIeBTServiceName);
            return false;
        }
        io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, matching);
        if (service == IO_OBJECT_NULL) {
            std::fprintf(stderr,
                         "ERROR: %s service not found in IORegistry (is IntelPCIeBluetoothTransport.kext loaded?)\n",
                         kIntelPCIeBTServiceName);
            return false;
        }
        kern_return_t kr = IOServiceOpen(service, mach_task_self(), 0, &conn_);
        IOObjectRelease(service);
        if (kr != KERN_SUCCESS) {
            std::fprintf(stderr, "ERROR: IOServiceOpen failed: 0x%08x\n", kr);
            conn_ = IO_OBJECT_NULL;
            return false;
        }
        return true;
    }

    void close() {
        if (conn_ != IO_OBJECT_NULL) {
            IOServiceClose(conn_);
            conn_ = IO_OBJECT_NULL;
        }
    }

    bool getStatus(IntelPCIeBTStatus &st) {
        size_t outSize = sizeof(st);
        kern_return_t kr = IOConnectCallStructMethod(conn_, kSelectorGetStatus,
                                                     nullptr, 0, &st, &outSize);
        if (kr != KERN_SUCCESS || outSize < sizeof(st)) {
            std::fprintf(stderr, "ERROR: kSelectorGetStatus failed: 0x%08x (outSize=%zu)\n", kr, outSize);
            return false;
        }
        return true;
    }

    bool uploadBlob(uint32_t blobType, const std::vector<uint8_t> &bytes, const char *label) {
        const uint32_t total = static_cast<uint32_t>(bytes.size());
        uint32_t offset = 0;
        while (offset < total) {
            uint32_t chunk = (total - offset > kUploadChunkSize) ? kUploadChunkSize : (total - offset);
            uint64_t scalars[3] = { blobType, offset, total };
            kern_return_t kr = IOConnectCallMethod(conn_, kSelectorLoadFirmwareChunk,
                                                   scalars, 3,
                                                   bytes.data() + offset, chunk,
                                                   nullptr, nullptr,
                                                   nullptr, nullptr);
            if (kr != KERN_SUCCESS) {
                std::fprintf(stderr, "ERROR: upload %s failed at offset %u/%u: 0x%08x\n",
                             label, offset, total, kr);
                return false;
            }
            offset += chunk;
        }
        std::printf("  Uploaded %-24s (%u bytes in %u chunks)\n",
                    label, total, (total + kUploadChunkSize - 1U) / kUploadChunkSize);
        return true;
    }

    bool bootStage(uint32_t stageOp, IntelBTBootStageResult &res) {
        uint64_t inScalar[1] = { stageOp };
        size_t outSize = sizeof(res);
        kern_return_t kr = IOConnectCallMethod(conn_, kSelectorBootStage,
                                               inScalar, 1,
                                               nullptr, 0,
                                               nullptr, nullptr,
                                               &res, &outSize);
        if (kr != KERN_SUCCESS) {
            std::fprintf(stderr, "ERROR: kSelectorBootStage(%u) failed: 0x%08x\n", stageOp, kr);
            return false;
        }
        return true;
    }

    bool resetController() {
        kern_return_t kr = IOConnectCallScalarMethod(conn_, kSelectorReset, nullptr, 0, nullptr, nullptr);
        if (kr != KERN_SUCCESS) {
            std::fprintf(stderr, "ERROR: kSelectorReset failed: 0x%08x\n", kr);
            return false;
        }
        return true;
    }

    bool sendHci(uint32_t pciePktType, const uint8_t *data, size_t len) {
        uint64_t inScalar[1] = { pciePktType };
        kern_return_t kr = IOConnectCallMethod(conn_, kSelectorSendHci,
                                               inScalar, 1,
                                               data, len,
                                               nullptr, nullptr,
                                               nullptr, nullptr);
        if (kr != KERN_SUCCESS) {
            std::fprintf(stderr, "ERROR: kSelectorSendHci(type=%u, len=%zu) failed: 0x%08x\n",
                         pciePktType, len, kr);
            return false;
        }
        return true;
    }

    bool recvHci(uint32_t timeoutMs, uint32_t &outType, std::vector<uint8_t> &outBuf) {
        uint64_t inScalar[1] = { timeoutMs };
        uint64_t outScalar[1] = { 0 };
        uint32_t outScalarCnt = 1;
        outBuf.resize(BTINTEL_PCIE_BUFFER_SIZE);
        size_t outSize = outBuf.size();

        kern_return_t kr = IOConnectCallMethod(conn_, kSelectorRecvHci,
                                               inScalar, 1,
                                               nullptr, 0,
                                               outScalar, &outScalarCnt,
                                               outBuf.data(), &outSize);
        if (kr != KERN_SUCCESS)
            return false;

        outType = static_cast<uint32_t>(outScalar[0]);
        outBuf.resize(outSize);
        return true;
    }

    bool sendHciCommandExpectComplete(uint16_t opcode,
                                      const uint8_t *params, uint8_t plen,
                                      std::vector<uint8_t> &outEvt,
                                      uint32_t timeoutMs = 3000U) {
        std::vector<uint8_t> cmd(3U + plen);
        cmd[0] = static_cast<uint8_t>(opcode & 0xFFU);
        cmd[1] = static_cast<uint8_t>(opcode >> 8);
        cmd[2] = plen;
        if (plen > 0 && params)
            std::memcpy(cmd.data() + 3, params, plen);

        if (!sendHci(BTINTEL_PCIE_HCI_CMD_PKT, cmd.data(), cmd.size()))
            return false;

        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (std::chrono::steady_clock::now() < deadline) {
            auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                           deadline - std::chrono::steady_clock::now()).count();
            if (rem <= 0)
                break;
            uint32_t pktType = 0;
            std::vector<uint8_t> rx;
            if (!recvHci(static_cast<uint32_t>(rem > 500 ? 500 : rem), pktType, rx))
                continue;
            if (pktType == BTINTEL_PCIE_HCI_EVT_PKT && rx.size() >= 5 &&
                rx[0] == BTINTEL_HCI_EV_CMD_COMPLETE && readLE16(rx.data() + 3) == opcode) {
                outEvt = std::move(rx);
                return true;
            }
            std::printf("  [async rx type=%u len=%zu]: ", pktType, rx.size());
            printHex(rx.data(), rx.size() > 32 ? 32 : rx.size());
        }
        std::fprintf(stderr, "ERROR: timeout waiting for Command Complete (opcode 0x%04x)\n", opcode);
        return false;
    }

private:
    io_connect_t conn_ = IO_OBJECT_NULL;
};

static void printStatus(const IntelPCIeBTStatus &st) {
    std::printf("=== IntelPCIeBluetoothTransport Status ===\n");
    std::printf("  PCI ID           : %04x:%04x (Subsys %04x:%04x)\n",
                st.pciVendorId, st.pciDeviceId, st.pciSubsysVendorId, st.pciSubsysDeviceId);
    std::printf("  CNVi (HW_REV)    : 0x%08x\n", st.csrHwRev);
    std::printf("  CNVr (RF_ID)     : 0x%08x\n", st.csrRfId);
    std::printf("  Boot Stage Live  : 0x%08x [%s]\n",
                st.bootStageLive, decodeBootStage(st.bootStageLive).c_str());
    std::printf("  Boot Stage Cache : 0x%08x [%s]\n",
                st.bootStageCache, decodeBootStage(st.bootStageCache).c_str());
    std::printf("  Image Response   : 0x%08x\n", st.imgRespCache);
    std::printf("  Alive Context    : %u (%s)\n", st.aliveContext, aliveCtxtName(st.aliveContext));
    std::printf("  Interrupt Vector : idx=%d type=0x%08x (%s)\n",
                st.msixVectorIndex, st.msixInterruptType,
                (st.msixInterruptType & 0x00020000U) ? "MSI-X" : "MSI");
    std::printf("  State Flags      : operational=%u bootloader=%u halted=%u\n",
                st.fwOperational, st.inBootloader, st.coreHalted);
    std::printf("  Packet Counters  : tx=%u rx=%u err=%u rxPending=%u\n",
                st.txCount, st.rxCount, st.errCount, st.rxPendingCount);
    std::printf("  Staged Firmware  : IML=%uB OPFW=%uB DDC=%uB\n",
                st.stagedImlSize, st.stagedOpfwSize, st.stagedDdcSize);
}

static void printTLV(const IntelBTVersionTLV &v) {
    const uint8_t platform = BTINTEL_HW_PLATFORM(v.cnvi_bt);
    const uint8_t variant  = BTINTEL_HW_VARIANT(v.cnvi_bt);
    const uint16_t cnvi    = BTINTEL_CNVX_TOP_PACK_SWAB(BTINTEL_CNVX_TOP_TYPE(v.cnvi_top),
                                                        BTINTEL_CNVX_TOP_STEP(v.cnvi_top));
    const uint16_t cnvr    = BTINTEL_CNVX_TOP_PACK_SWAB(BTINTEL_CNVX_TOP_TYPE(v.cnvr_top),
                                                        BTINTEL_CNVX_TOP_STEP(v.cnvr_top));
    std::printf("  Intel Version TLV:\n");
    std::printf("    Platform / Variant : 0x%02x / 0x%02x (%s)\n",
                platform, variant, (variant == BTINTEL_HWID_SCP) ? "Scorpius Peak" : "Other");
    std::printf("    CNVi / CNVr Top    : 0x%08x / 0x%08x -> ibt-%04x-%04x\n",
                v.cnvi_top, v.cnvr_top, cnvi, cnvr);
    std::printf("    Image Type         : 0x%02x (%s)\n", v.img_type, imgTypeName(v.img_type));
    std::printf("    SBE / SecureBoot   : sbe=%u secure=%u otp_lock=%u api_lock=%u unlock_pol=0x%02x\n",
                v.sbe_type, v.secure_boot, v.otp_lock, v.api_lock, v.unlock_policy);
    std::printf("    Build / Timestamp  : build=%u type=%u year=%u week=%u sha1=0x%08x\n",
                v.build_num, v.build_type, 2000U + (v.timestamp >> 8), v.timestamp & 0xFFU, v.git_sha1);
    std::printf("    FW ID              : \"%s\"\n", v.fw_id[0] ? v.fw_id : "(none)");
    std::printf("    OTP BD_ADDR        : %02X:%02X:%02X:%02X:%02X:%02X\n",
                v.otp_bdaddr[5], v.otp_bdaddr[4], v.otp_bdaddr[3],
                v.otp_bdaddr[2], v.otp_bdaddr[1], v.otp_bdaddr[0]);
}

static bool runFirmwareBoot(BtIntelClient &cli, const std::string &fwDir) {
    const std::string imlPath  = fwDir + "/ibt-00a0-0291-iml.sfi";
    const std::string opfwPath = fwDir + "/ibt-00a0-0291-pci.sfi";
    const std::string ddcPath  = fwDir + "/ibt-00a0-0291-pci.ddc";

    std::vector<uint8_t> iml, opfw, ddc;
    if (!readFileBytes(imlPath, iml) ||
        !readFileBytes(opfwPath, opfw) ||
        !readFileBytes(ddcPath, ddc))
        return false;

    std::printf("=== Uploading Scorpius Peak Firmware Blobs ===\n");
    if (!cli.uploadBlob(kIntelBTBlobIML,  iml,  "ibt-00a0-0291-iml.sfi") ||
        !cli.uploadBlob(kIntelBTBlobOPFW, opfw, "ibt-00a0-0291-pci.sfi") ||
        !cli.uploadBlob(kIntelBTBlobDDC,  ddc,  "ibt-00a0-0291-pci.ddc"))
        return false;

    IntelBTBootStageResult res {};

    std::printf("=== Stage B2.0: Probe Bootloader TLV (0xFC05) ===\n");
    if (!cli.bootStage(kIntelBTBootStageProbe, res))
        return false;
    printTLV(res.version);

    auto t0 = std::chrono::steady_clock::now();
    std::printf("=== Stage B2.1: Download IML + Intel Reset + DSBR (0xFC0A) ===\n");
    if (!cli.bootStage(kIntelBTBootStageIML, res))
        return false;
    auto t1 = std::chrono::steady_clock::now();
    std::printf("  IML booted in %lld ms (bootAddr=0x%08x, dsbrStatus=0x%02x, bootStage=0x%08x)\n",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()),
                res.bootAddrUsed, res.dsbrStatus, res.bootStageReg);
    printTLV(res.version);

    std::printf("=== Stage B2.2: Download OPFW + Intel Reset + D0 Handshake ===\n");
    if (!cli.bootStage(kIntelBTBootStageOPFW, res))
        return false;
    auto t2 = std::chrono::steady_clock::now();
    std::printf("  OPFW booted in %lld ms (bootAddr=0x%08x, bootStage=0x%08x [%s])\n",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count()),
                res.bootAddrUsed, res.bootStageReg, decodeBootStage(res.bootStageReg).c_str());
    printTLV(res.version);

    std::printf("=== Stage B2.3: Apply DDC (0xFC8B) + Intel Event Mask (0xFC52) ===\n");
    if (!cli.bootStage(kIntelBTBootStageDDC, res))
        return false;
    std::printf("  DDC applied (%u record(s)), controller is now OPERATIONAL in D0!\n",
                res.ddcRecordsApplied);
    return true;
}

static bool runHciTests(BtIntelClient &cli) {
    std::printf("=== Stage B2 HCI Verification ===\n");
    std::vector<uint8_t> evt;

    /* 1. HCI_Reset (0x0C03) */
    std::printf("[1/4] Sending HCI_Reset (0x0C03)...\n");
    if (!cli.sendHciCommandExpectComplete(BTINTEL_HCI_OP_STD_RESET, nullptr, 0, evt))
        return false;
    uint8_t resetStatus = (evt.size() >= 6) ? evt[5] : 0xFF;
    std::printf("      HCI_Reset status = 0x%02x (%s)\n",
                resetStatus, (resetStatus == 0x00) ? "SUCCESS" : "FAILED");
    if (resetStatus != 0x00)
        return false;

    /* 2. HCI_Read_Local_Version_Information (0x1001) */
    std::printf("[2/4] Sending HCI_Read_Local_Version (0x1001)...\n");
    if (!cli.sendHciCommandExpectComplete(BTINTEL_HCI_OP_READ_LOCAL_VERSION, nullptr, 0, evt))
        return false;
    if (evt.size() < 14 || evt[5] != 0x00) {
        std::fprintf(stderr, "ERROR: unexpected 0x1001 response (len=%zu, status=0x%02x)\n",
                     evt.size(), evt.size() >= 6 ? evt[5] : 0xFF);
        return false;
    }
    uint8_t  hciVer  = evt[6];
    uint16_t hciRev  = readLE16(evt.data() + 7);
    uint8_t  lmpVer  = evt[9];
    uint16_t mfg     = readLE16(evt.data() + 10);
    uint16_t lmpSub  = readLE16(evt.data() + 12);
    std::printf("      HCI Version  : 0x%02x (%s), Revision: 0x%04x\n", hciVer, hciVersionName(hciVer), hciRev);
    std::printf("      LMP Version  : 0x%02x, Subversion: 0x%04x\n", lmpVer, lmpSub);
    std::printf("      Manufacturer : 0x%04x (%s)\n", mfg, (mfg == 0x0002) ? "Intel Corp." : "Other");

    /* 3. HCI_Read_BD_ADDR (0x1009) */
    std::printf("[3/4] Sending HCI_Read_BD_ADDR (0x1009)...\n");
    if (!cli.sendHciCommandExpectComplete(BTINTEL_HCI_OP_READ_BD_ADDR, nullptr, 0, evt))
        return false;
    if (evt.size() < 12 || evt[5] != 0x00) {
        std::fprintf(stderr, "ERROR: unexpected 0x1009 response (len=%zu, status=0x%02x)\n",
                     evt.size(), evt.size() >= 6 ? evt[5] : 0xFF);
        return false;
    }
    const uint8_t *bda = evt.data() + 6;
    std::printf("      BD_ADDR      : %02X:%02X:%02X:%02X:%02X:%02X\n",
                bda[5], bda[4], bda[3], bda[2], bda[1], bda[0]);
    if (bda[0] == 0x00 && bda[1] == 0x8B && bda[2] == 0x9E &&
        bda[3] == 0x19 && bda[4] == 0x03 && bda[5] == 0x00) {
        std::printf("      WARNING: Controller reported Intel default dummy BD_ADDR!\n");
    }

    /* 4. HCI_Read_Buffer_Size (0x1005) */
    std::printf("[4/4] Sending HCI_Read_Buffer_Size (0x1005)...\n");
    if (cli.sendHciCommandExpectComplete(BTINTEL_HCI_OP_READ_BUFFER_SIZE, nullptr, 0, evt) &&
        evt.size() >= 13 && evt[5] == 0x00) {
        uint16_t aclMtu = readLE16(evt.data() + 6);
        uint8_t  scoMtu = evt[8];
        uint16_t aclNum = readLE16(evt.data() + 9);
        uint16_t scoNum = readLE16(evt.data() + 11);
        std::printf("      ACL Buffers  : %u x %u bytes | SCO Buffers: %u x %u bytes\n",
                    aclNum, aclMtu, scoNum, scoMtu);
    }
    return true;
}

static void usage(const char *prog) {
    std::fprintf(stderr,
        "Usage: %s <command> [args...]\n"
        "Commands:\n"
        "  status                  Query PCIe BT driver status (CNVi/CNVr/boot stage/MSI-X)\n"
        "  probe                   Send HCI_Intel_Read_Version (0xFC05) and print TLV\n"
        "  boot [fw_dir]           Upload IML -> OPFW -> DDC from fw_dir (default: ./firmware)\n"
        "  hci-test                Run HCI_Reset (0x0C03), Read_Local_Version (0x1001), Read_BD_ADDR (0x1009)\n"
        "  bringup [fw_dir]        Run status -> boot -> hci-test -> status (full Stage B2 test)\n"
        "  reset                   CSR shared hardware reset + ROM re-init\n"
        "  raw-cmd <op_hex> [hex]  Send raw HCI command (e.g. raw-cmd 1009)\n",
        prog);
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(argv[0]);
        return 1;
    }

    const std::string cmd = argv[1];
    BtIntelClient cli;
    if (!cli.open())
        return 2;

    if (cmd == "status") {
        IntelPCIeBTStatus st {};
        if (!cli.getStatus(st))
            return 3;
        printStatus(st);
        return 0;
    }

    if (cmd == "probe") {
        IntelBTBootStageResult res {};
        if (!cli.bootStage(kIntelBTBootStageProbe, res))
            return 3;
        std::printf("=== Bootloader Probe (0xFC05) ===\n");
        std::printf("  BOOT_STAGE=0x%08x [%s] IMG_RESP=0x%08x\n",
                    res.bootStageReg, decodeBootStage(res.bootStageReg).c_str(), res.imgRespReg);
        printTLV(res.version);
        return 0;
    }

    if (cmd == "boot") {
        std::string fwDir = (argc >= 3) ? argv[2] : "./firmware";
        return runFirmwareBoot(cli, fwDir) ? 0 : 4;
    }

    if (cmd == "hci-test") {
        return runHciTests(cli) ? 0 : 5;
    }

    if (cmd == "bringup") {
        std::string fwDir = (argc >= 3) ? argv[2] : "./firmware";
        IntelPCIeBTStatus st {};
        if (!cli.getStatus(st))
            return 3;
        printStatus(st);
        if (!st.fwOperational) {
            if (!runFirmwareBoot(cli, fwDir))
                return 4;
        } else {
            std::printf("Controller already operational; skipping firmware upload.\n");
        }
        if (!runHciTests(cli))
            return 5;
        if (cli.getStatus(st))
            printStatus(st);
        return 0;
    }

    if (cmd == "reset") {
        if (!cli.resetController())
            return 6;
        IntelPCIeBTStatus st {};
        if (cli.getStatus(st))
            printStatus(st);
        return 0;
    }

    if (cmd == "raw-cmd") {
        if (argc < 3) {
            usage(argv[0]);
            return 1;
        }
        uint16_t opcode = static_cast<uint16_t>(std::strtoul(argv[2], nullptr, 16));
        std::vector<uint8_t> params;
        for (int i = 3; i < argc; ++i) {
            params.push_back(static_cast<uint8_t>(std::strtoul(argv[i], nullptr, 16)));
        }
        std::vector<uint8_t> evt;
        if (!cli.sendHciCommandExpectComplete(opcode, params.data(),
                                              static_cast<uint8_t>(params.size()), evt))
            return 7;
        std::printf("Command Complete (opcode=0x%04x, len=%zu):\n  ", opcode, evt.size());
        printHex(evt.data(), evt.size());
        return 0;
    }

    usage(argv[0]);
    return 1;
}
