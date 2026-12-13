# Route B — Intel Wi-Fi 7 BE201 (`8086:E440` / `00E4`) Native MLD Driver Build Kit for macOS 26.7.3 Tahoe

> **Bare-metal status (2026-12-13):** the CI-built AirportItlwm 2.4.0 E440 kext (UUID 20A07967-A1D9-3EC0-84C1-D749275E2C98, sha256 de06e9a4...cb829) runs on the ONEXPLAYER X2 from OpenCore and is its only network link: en0 associated, 802.11ax, 5 GHz ch 153 / 80 MHz, RSSI -57 dBm, Tx 324 Mbps, WPA2. Wi-Fi 7 (6 GHz, 320 MHz, MLO) and sleep/wake are not tested yet.

> **Hardware**: ONEXPLAYER X2 — `PCI\VEN_8086&DEV_E440&SUBSYS_00E48086&REV_01` (`PCI 00:14.3` / `ACPI(_SB_.PC00.CNVW)`)  
> **Architecture**: Intel Panther Lake SC (`0x48`, A0) CNVio3 MAC + Filmore Peak 2 (`0x112`, C0) BE201 320 MHz RF  
> **Target OS**: macOS 26.7.3 Tahoe (`x86_64`, Darwin `25.7.x` -> `26.4-and-later` WCL ABI)  
> **Upstream Driver Baseline**: `Ersiter/Eric-AirportItlwm@f821a0a2d3fea46a0ed015abf73eb571115098c1`  
> **Embedded Firmware**: Official `linux-firmware` `intel/iwlwifi/iwlwifi-sc-a0-fm-c0-c106.ucode` (embedded PNVM TLV 74)

---

## 1. Kit Contents

| Path | Description |
|---|---|
| `src/` | Complete, patched, compile-ready `Eric-AirportItlwm` source tree with `iwlwifi-sc-a0-fm-c0-c106.ucode` already placed in `src/itlwm/firmware/` and `.github/workflows/build-tahoe-e440.yml` ready to push |
| `e440-be201-complete.patch` | Clean LF unified diff (`git apply`-ready, round-trip SHA-256 verified against untouched `Eric-AirportItlwm@f821a0a`, 13 files, `+1051/-123`, zero `TODO` stubs) |
| `build-tahoe-e440.yml` | Copy of `src/.github/workflows/build-tahoe-e440.yml` (runs on `macos-15`, auto-verifies/fetches firmware SHA-256, builds `AirportItlwm-Tahoe` x86_64, verifies `0xe4408086` + embedded `.ucode`, uploads `AirportItlwm-Tahoe-E440.kext` artifact) |
| `firmware/iwlwifi-sc-a0-fm-c0-c106.ucode` | Official `linux-firmware` Core 106 firmware (`2,226,844` bytes, SHA-256 `7a4b428edf7dfc5ec1573bc1b8f98804b52e3a469aeec8187cae9aae66b583fd`) — **primary embedded firmware** |
| `firmware/iwlwifi-sc-a0-fm-c0-c109.ucode` | Official `linux-firmware` Core 109 firmware (`2,241,720` bytes, SHA-256 `ebed8bd69f4fdd408e407704a98f9d79d92679607387cdd4a87d20d942c0d6e4`) — optional swap-in supported by our Core 106–109 code |
| `build-local-macos.sh` | One-command local macOS build script (requires Xcode; clones pinned `MacKernelSDK`, patches Tahoe MSI-X header, builds & verifies `AirportItlwm-Tahoe-E440.kext`) |
| `test-wifi-e440.sh` | Safe read-only macOS diagnostic collector writing `ioreg`, `dmesg`, `log show`, `kextstat`, `ifconfig`, and `SPAirPortDataType` into `/Volumes/UNPLUGGED/logs/wifi-e440/<timestamp>/` |

---

## 2. What Was Implemented & Verified Against Real Firmware + Linux `iwlwifi`

Every command/notification version was verified directly by parsing TLV 48 (`CMD_VERSIONS`), TLV 19 (`SEC_RT`), TLV 29 (`API_CHANGES_SET`), TLV 30 (`ENABLED_CAPABILITIES`), and TLV 74 (`PNVM_DATA`) from the downloaded `iwlwifi-sc-a0-fm-c0-c106.ucode` binary and cross-checking against `torvalds/linux` `drivers/net/wireless/intel/iwlwifi/`.

### 2.1 PCI / Hardware / Register Layer
- **WCL `Info.plist` Matchers**: Added `0xe4408086` to `AirportItlwm/WCL/{Info.plist,Sequoia-Info.plist,GoldenGate-Info.plist}` (genuine Intel PCI ID — **do NOT spoof Broadcom**).
- **`IwxBE::SC` Family (`iwx_be_config.h`, `if_iwxvar.h`, `ItlIwx.cpp`)**:
  - `IWX_DEVICE_FAMILY_SC = 4`, `IWL_CFG_MAC_TYPE_SC = 0x48` (`SC2 = 0x49`, `SC2F = 0x4A`), `IWL_CFG_RF_TYPE_WH = 0x113` (`FM = 0x112` already present).
  - PCI table entries for `0xE440` (and SC siblings `0xE340`, `0xD340`, `0x6E70`, `0xD240`), `iwl_sc_trans_cfg` (`integrated=1`, `low_latency_xtal=true`, `ltr_delay=2`, `xtal_latency=12000`), `iwl_be_sc_cfg`, and optional `itlwm_sc_api=106..109` boot-arg.
- **All 4 SC CSR/PRPH Hardware Deltas vs BZ**:
  1. **CNVR Readiness Gate (`iwx_read_firmware`)**: Checks `IWX_WFPM_RSRCS_4PHS_REQ_STTS` (`0xA033F8`) bit 6 and polls `IWX_WFPM_RSRCS_4PHS_ACK_STTS` (`0xA033FC`) bit 6 up to 50 ms before accessing `CNVI_AUX_MISC_CHIP` / `SD_REG_VER_GEN2`.
  2. **MAC Step Direct From `CSR_HW_REV`**: SC keeps step directly from `CSR_HW_REV` (`0x480` -> step `A0`) without applying the BZ `CNVI_AUX_MISC_CHIP` step override.
  3. **PMU Step Flow (`iwx_post_alive`)**: Reads `IWX_CNVI_PMU_STEP_FLOW_SC` (`0xA2D688`) bit 2 (`FORCE_URM`) into `sc_step_urm` (masking 320 MHz MCS 11/13 if set, matching `iwl-nvm-parse.c`).
  4. **TOP Reset & BT Co-Reset IPC (`iwx_start_fw`, `iwx_ctxt_info_gen3_init`, `iwx_enable_fwload_interrupt`, `iwx_intr_msix`)**: Handles `IWX_CSR_IPC_STATE` (`0x110`) `TOP_RESET_REQ` (bit 6), sets `IWX_PRPH_SCRATCH_TOP_RESET` (bit 30), unmasks `RESET_DONE`, waits up to 250 ms for `TOP_READY`, reinitializes hardware, and handles BT-initiated `TOP_FOLLOWER` resets cleanly.

### 2.2 Firmware Container & Embedded PNVM TLV 74
- **`IWX_UCODE_SECT_MAX` raised `73 -> 80`** (`iwlwifi-sc-a0-fm-c0-c106.ucode` contains **74** `SEC_RT` sections: 29 LMAC + sep + 20 UMAC + sep + 23 paging).
- **`IWX_NUM_UCODE_TLV_CAPA` raised `128 -> 192`** (`c106` sets capability bits up to bit **131**, `c107`–`c109` up to **132**; previously `idx == 4` silently exited TLV parsing early!).
- **Core 101+ Naming & Embedded PNVM (`IWX_UCODE_TLV_PNVM_DATA = 74`)**: `IwxBE::candidate()` emits `iwlwifi-sc-a0-fm-c0-c106.ucode` without requiring an external `.pnvm`; `iwx_read_firmware_file()` captures the 295,636-byte TLV 74 payload (containing 16 SKU sections matching `mac_type=0x0048, rf_id=0x0112`), and `iwx_read_pnvm()` feeds it directly into `iwx_pnvm_handle_section()` with fragmented PNVM DMA enabled.

### 2.3 Core 106–109 Native MLD Command/Notification ABI (Wired Into Native `net80211`)
| Command / Notification | Core 106 Version | Implementation Summary |
|---|---|---|
| `ALIVE` (`0:0x01`) | v8 | `struct iwx_alive_resp_v8` (`+8 B platform_id`), parses `sku_id[0..2]` + error tables |
| `NVM_GET_INFO` (`12:0x02`) | v5 (488 B) | `struct iwx_nvm_get_info_rsp_v5` (`IWX_NUM_CHANNELS_V3 = 115`), maps 2.4/5/6 GHz channels + MAC from CSR `0x30` |
| `SHARED_MEM_CFG` (`2:0x00`) | v4 (260 B) | `struct iwx_shared_mem_cfg_v4` (`lmac_smem[3]` + `rxfifo2_control_{addr,size}`) |
| `MCC_UPDATE_CMD` (`1:0xC8`) | v9 / v10 | `iwx_validate_mcc_profile()` accepts up to `IWX_NUM_CHANNELS_V3` (115) channels |
| `SCAN_REQ_UMAC` (`1:0x0D`) | v18 (1948 B) | `struct iwx_api106_scan_req` (68 channel slots, `periodic_params` @ offset 592) templated over `iwx_umac_scan_api86_impl` (full 2.4/5/6 GHz + PSC/RNR/WCL support) |
| `PHY_CONTEXT_CMD` (`1:0x08`) | v6 / v7 (32 B) | `puncture_mask` @ offset 22 populated from `ni_eht_puncture` |
| `RLC_CONFIG_CMD` (`5:0x08`) | **v3 (offloaded)** | **Real `.ucode` audit catch**: Core 106 offloads RLC to FW (`v3`); accepted in `IwxBE::compatible()` and skipped on send (matching Linux `mvm/phy-ctxt.c:162`) |
| `MAC_CONFIG_CMD` (`3:0x08`) | v4 (56 B) | `struct iwx_mld_mac_config_cmd_v4` (`u8 he/he_ap/eht/uhr`, 20 B union) across STA + AWDL/P2P helpers |
| `LINK_CONFIG_CMD` (`3:0x09`) | v8 / v9 (208 B) | `struct iwx_mld_link_config_cmd_v8`; strips retired `MODIFY_EHT_PARAMS`, clears retired `puncture_mask`/`flags_mask`, sets `ul_mu_data_disable`, safe `bi`/`ofdm_rates` fallbacks, v9 deprecated-field guard |
| `STA_CONFIG_CMD` (`3:0x0A`) | v3 / v4 (112 B) | `struct iwx_mld_sta_cfg_cmd_v3` using `link_mask = BIT(link_slot)` across STA + AWDL helpers |
| `MAC_PM_POWER_TABLE` (`1:0xA9`) | **v3 (20 B)** | **Real `.ucode` audit catch**: Core 106 shrinks `MAC_PM_POWER_TABLE` from 40 B (v1/v2) to 20 B (`struct iwx_mac_power_cmd_v3`, matching Linux `mld/power.c:408`) |
| `MISSED_BEACONS_NOTIF` (`3:0xF6`) | v5 | Routed to `iwx_rx_bmiss()` alongside legacy `0:0xA2` v4 |
| `SCD_QUEUE_CONFIG_CMD` (`5:0x17`) | v3 | Only `qid=0` (CMD) pre-allocated; dynamic `qid >= 1` guarded against `qid <= 0` collision |
| `SEC_KEY_CMD` (`5:0x18`) | **v1 (unchanged)** | Native WPA2-PSK, WPA3-SAE (H2E), GCMP-256, BIP-CMAC/GMAC work unchanged via `iwx_mld_set_key()` |
| `TLC_MNG_CONFIG_CMD` / `UPDATE` | v6 / notif v4 | Already supported in `iwx_rs_init()` / `iwx_rs_update()` |
| `TX_CMD` / `TX_RSP` / `RX_MPDU` | v12 / v9 / v8 | Wire-compatible structs verified against `torvalds/linux` `fw/api/{tx,rx}.h` |

---

## 3. How to Build `AirportItlwm-Tahoe-E440.kext`

### Option A — GitHub Actions Cloud Build (No Local Xcode Required!)
1. Create a new GitHub repository (private or public) and push the contents of `src/` (or fork `Ersiter/Eric-AirportItlwm`, apply `e440-be201-complete.patch`, copy `firmware/iwlwifi-sc-a0-fm-c0-c106.ucode` into `itlwm/firmware/`, and push to `main`).
   - *Note*: Even if you only apply `e440-be201-complete.patch` without committing the 2.1 MB `.ucode` binary, `.github/workflows/build-tahoe-e440.yml` automatically downloads `iwlwifi-sc-a0-fm-c0-c106.ucode` from `linux-firmware` and verifies its SHA-256!
2. Go to **Actions -> Build AirportItlwm Tahoe (8086:E440 BE201) -> Run workflow**:
   - `configuration`: `Debug` (recommended for initial bring-up) or `Release`
   - `tahoe_abi`: `26.4-and-later` (exact match for **macOS 26.7.3 Tahoe**)
3. Download the uploaded artifact **`AirportItlwm-Tahoe-26.4-and-later-E440-Debug-<sha>`** containing `AirportItlwm.kext` and `AirportItlwm-Tahoe-E440.kext`.

### Option B — Local Build on macOS 26.7.3 Tahoe (Once Xcode Is Installed)
From macOS Terminal (using the mirrored shared disk `/Volumes/UNPLUGGED`):
```bash
cd /Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/build-kits/wifi-be201-e440
chmod +x build-local-macos.sh test-wifi-e440.sh
./build-local-macos.sh Debug 26.4-and-later
```
Outputs land in `out/AirportItlwm.kext` and `out/AirportItlwm-Tahoe-E440.kext`.

---

## 4. OpenCore Injection & Safe Bring-Up Checklist (macOS 26.7.3 Tahoe)

> **Safety**: Never modify `O:\EFI` without backing up your working EFI first. Test on a USB EFI or verified backup!

1. **OpenCore `Kernel -> Add`**:
   - Copy built `AirportItlwm.kext` into `EFI/OC/Kexts/`.
   - Set `MinKernel = 25.4.0`, `MaxKernel = 25.99.99` (for `26.4-and-later` build on macOS 26.7.3).
   - **Do NOT spoof** `IOName` or `pci14e4,*` on `PC00.CNVW`. Keep genuine `8086:E440`.
2. **Recommended Bring-Up `boot-args`**:
   - `keepsyms=1 debug=0x100`
   - Optional country code override if needed after first scan: `itlwm_cc=CN` or `itlwm_cc=US`
   - Do NOT enable `-itlawdl` until basic STA WPA2/WPA3 association is verified.
3. **Collect Diagnostics on First Boot**:
   ```bash
   sudo /Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/build-kits/wifi-be201-e440/test-wifi-e440.sh
   ```
   Logs are written to `/Volumes/UNPLUGGED/logs/wifi-e440/<timestamp>/`.
4. **Expected Bring-Up Milestones (`00-SUMMARY.txt` / `02-ioreg-cnvw.txt`)**:
   - `AirportItlwm-FirmwarePrefix` = `"iwlwifi-sc-a0-fm-c0"`
   - `AirportItlwm-FirmwareAPI` = `106`
   - `AirportItlwm-PNVMName` = `"embedded TLV74"`
   - `AirportItlwm-StartupStage` = `"post-alive"` (progressing through `read-nvm`)
   - `AirportItlwm-FirmwareErrorCount` = `0`
