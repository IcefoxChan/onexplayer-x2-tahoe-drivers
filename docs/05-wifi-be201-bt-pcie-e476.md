> **Wi-Fi status (2026-12-13):** the BE201 (8086:E440) runs on the device with the CI-built AirportItlwm 2.4.0 E440 kext: 802.11ax 5 GHz ch 153/80 MHz, -57 dBm, Tx 324 Mbps. Wi-Fi 7 features untested.
> **Status update (2026-12-13):** This report is the original Track 5 plan. The PCIe Bluetooth (Boss B, 8086:E476) part has since been implemented and verified on the device: State On, address 9C:97:1B:9B:82:63, BLE scan working, and installed boot-persistently via LaunchDaemon (see build-kits/bt-pcie-e476/ROUTE-C-README.md, sections 5-6). The estimates, risks and the staged roadmap below are kept as the historical plan; the Wi-Fi BE201 part is unchanged by this update.

# Track 5 Executive Report — Hardcore Wireless & PCIe Bluetooth Engineering Plan

> **Device**: ONEXPLAYER X2 (Intel Panther Lake, Arc B370 `8086:B081`, Phison NVMe `1987:5027`)  
> **Target OS**: macOS 26 Tahoe (`x86_64`, Darwin 25.x)  
> **Hardware Bosses Tackled**:
> - **Boss A (Wi-Fi 7)**: Intel Wi-Fi 7 BE201 320MHz — `PCI\VEN_8086&DEV_E440&SUBSYS_00E48086&REV_01` (`PCI 00:14.3`, `PC00.CNVW`, CNVio3 / SC A0 + Filmore Peak 2 C0)
> - **Boss B (PCIe Bluetooth)**: Intel Scorpius Peak PCIe Bluetooth — `PCI\VEN_8086&DEV_E476&SUBSYS_000E8086&REV_01` (`PCI 00:14.7`, `PC00.BTPC`, Class `0x0d1100`, **NO USB Bluetooth exists in `usb-topology.json`**)

---

## 1. Key Source-Verified Breakthroughs

1. **ONEXPLAYER X2 Is BE201 (`FM-C0`), NOT BE211 (`WH-B0`)**:
   - Unlike `lems-hardware`'s Framework 13 Pro (`8086:E440` + `0114`, Whale Peak `WH-B0`, `iwlwifi-sc-a0-wh-b0-c106.ucode`), our ONEXPLAYER X2 is **`8086:E440` + `00E4` = Filmore Peak 2 (`FM-C0`, 320 MHz BE201)**.
   - Exact Linux `linux-firmware` Wi-Fi image: **`intel/iwlwifi/iwlwifi-sc-a0-fm-c0-c106.ucode`** (up to `c109.ucode`), with **PNVM embedded inside `.ucode` TLV 74 (`IWL_UCODE_TLV_PNVM_DATA`)** — there is NO external `.pnvm` file.
   - Exact Linux `linux-firmware` Bluetooth images (verified via `btintel.h` swab encoding `0xA00/0 -> 00a0`, `0x910/2 -> 0291`, `WHENCE`, and real Panther Lake BE201 Linux boot logs): **`intel/ibt-00a0-0291-iml.sfi`** (Stage 1 IML) -> **`intel/ibt-00a0-0291-pci.sfi`** (Stage 2 OPFW) -> **`intel/ibt-00a0-0291-pci.ddc`** (Stage 3 DDC).

2. **Why `Ersiter/Eric-AirportItlwm` Can Unlock Full WPA2/WPA3/5GHz/6GHz on `8086:E440`**:
   - `Ersiter/Eric-AirportItlwm` (`main` @ `f821a0a`) already has Tahoe WCL builds (`26.0–26.3` and `26.4+`), working 6 GHz / 320 MHz MLD, WPA2/WPA3-SAE (H2E)/WPA3-Enterprise, and GCMP-256/BIP-GMAC.
   - `lems-hardware` only achieved open 2.4 GHz because Attempt 101 built an isolated `be211_bsd_bridge` bypass instead of wiring Core 106 into `ItlIwxMld.cpp` + `net80211`.
   - **Critical Linux upstream verification**: `SEC_KEY_CMD (0x18)` is **STILL API v1** in Core 106–109 (`torvalds/linux/drivers/net/wireless/intel/iwlwifi/fw/api/datapath.h` & `mld/key.c`). Updating `Eric-AirportItlwm`'s MLD command layer for Core 106 (`ALIVE v8`, `NVM v5`, `SCAN v18`, `PHY v6`, `MAC v4`, `LINK v8`, `STA v3`, embedded PNVM TLV 74, dynamic low-qid TX ring guard, and SC `WFPM_RSRCS_4PHS` 50 ms wait) brings up **full secured Wi-Fi 7** without rewriting `net80211` crypto!
   - `kgp-macPro/OCLP-CustoMac` already recognizes `8086:E440` natively under Experimental/Development (no Broadcom `IOName` spoof needed).

3. **Why PCIe Bluetooth (`8086:E476`) Requires a VHCI Bridge on macOS 26 Tahoe**:
   - In macOS 12–26, Apple emptied `IOBluetoothHostController{Transport,PCIeTransport,USBTransport,UARTTransport}.kext` into 159 KB no-op stubs and moved the entire Bluetooth stack to userspace `/usr/sbin/bluetoothd`.
   - Subclassing `IOBluetoothHostControllerPCIeTransport` will **not** attach to Tahoe's `bluetoothd`.
   - The cleanest, SDK-supported Tahoe design is a two-part architecture:
     1. **`IntelPCIeBluetoothTransport.kext`** (scaffold delivered in `bt-pcie-e476/`): Real XNU IOKit PCIe driver implementing Linux `btintel_pcie` BAR0 MMIO, 1-vector MSI-X, 128B-aligned DMA rings, 2-stage IML/OPFW/D0/DDC boot, 4-byte PCIe HCI framing, built-in LE Random Address injection (`0x2005` before `0x200B`), and an `IOUserClient` IPC bridge.
     2. **`btintel-vhcid`** (userspace LaunchDaemon): Uses Apple's official **`IOUSBHostControllerInterface`** (`IOUSBHost.framework` -> `AppleUSBUserHCIResources`, admitted via `AMFIAnchor` or `amfi_get_out_of_my_way=1`) to publish a standard Virtual USB Bluetooth HCI device (`0xE0/0x01/0x01`), which Tahoe's `/usr/sbin/bluetoothd` + `BlueToolFixup.kext` (`-btlfxboardid -btlfxallowanyaddr -btlfxa2dpcheck`) drives natively!

---

## 2. Effort, Risk & Milestone Comparison (`8086:E440` vs `8086:E476`)

| Dimension | Boss A: Wi-Fi 7 BE201 (`8086:E440` / `00E4`) | Boss B: Scorpius Peak PCIe BT (`8086:E476` / `000E`) |
|---|---|---|
| **Upstream Base Available** | **High** — `Eric-AirportItlwm` (Tahoe MLD/BZ) + `lhl-be211-wireless` (SC Core 106 proved on PTL macOS) | **Greenfield on macOS** — Zero existing Intel PCIe BT kext for macOS; ported directly from Linux `btintel_pcie.c` |
| **Estimated Engineering Effort** | **Medium-High (2–4 focused weeks)** — Patching `Eric-AirportItlwm` for SC + Core 106 ABI + debugging MLD/TX/RX edge cases | **High (4–8 focused weeks)** — Bringing up PCIe DMA + 2-stage SFI/DDC + building `IOUSBHostControllerInterface` VHCI daemon + Isoch/SCO audio |
| **Technical Risk** | **Moderate** — Core 106 SC boot, MSI-X, PNVM TLV 74, and HTTPS traffic are already hardware-proven on Panther Lake; main risks are Tahoe 26.x WCL vtable drift and MLD link/queue edge cases | **High** — First-of-its-kind macOS PCIe BT + VHCI bridge; risks include MSI-X/DMA coherence bugs, `IOUSBHostControllerInterface` entitlement/AMFI admission on Tahoe 26, SCO isochronous timing, and sleep/wake D3 resets |
| **Tahoe ABI Fragility** | **Medium** — Tied to Darwin 25.0–25.3 vs 25.4+ `IO80211`/`IOSkywalk` WCL vtables (`Eric-AirportItlwm` tracks these actively) | **Low once working** — `IOPCIDevice` + `IOUSBHostControllerInterface` are stable Apple APIs; only `BlueToolFixup` patterns track `bluetoothd` updates |
| **Cross-Device Coupling** | Shares CNVio3 TOP FSM with `E476` (`CSR_IPC_STATE_RESET_TOP_FOLLOWER` needed once BT runs) | Issuing FLR/PLDR resets `CNVW` Wi-Fi too unless coordinated |
| **Deliverables Produced** | `wifi-be201-e440/E440-AUDIT-AND-FIRMWARE-GUIDE.md`<br>`wifi-be201-e440/0001-iwx-sc-e440-be201-core106-skeleton.patch` | `bt-pcie-e476/Info.plist`, `btintel_pcie_regs.h`<br>`bt-pcie-e476/IntelPCIeBluetoothTransport.{hpp,cpp}`<br>`bt-pcie-e476/PORTING-PLAN.md` |

### Recommended Staged Execution Roadmap (After Base macOS 26 Tahoe Boots)
- **Stage 1–3 (Base Bring-Up, GPU, Audio, USB Mapping)**: Keep `E440` and `E476` unbound (or disabled via OpenCore/SSDT if either causes boot hangs) and rely on **temporary USB fallbacks** (Section 3 below).
- **Stage 4 (Boss A — BE201 Wi-Fi 7 First)**: Highest value-per-week. Apply `0001-iwx-sc-e440-be201-core106-skeleton.patch` to `Eric-AirportItlwm`, embed `iwlwifi-sc-a0-fm-c0-c106.ucode`, verify Stages A1 -> A4 (CSR probe -> ALIVE v8 + TLV 74 PNVM -> Scan v18 -> Native WPA2/WPA3 MLD join).
- **Stage 5 (Boss B — Scorpius Peak PCIe BT Second)**: Build `IntelPCIeBluetoothTransport.kext`, validate Stages B1–B2 (ROM -> IML -> OPFW -> D0 -> `HCI_Read_BD_ADDR`) via CLI before enabling `btintel-vhcid` + `BlueToolFixup` (Stages B3–B4).
- **Stage 6 (Coexistence & Sleep/Wake)**: Wire `CSR_IPC_STATE` TOP-reset coordination between `E440` and `E476` and D0/D3 power transitions.

---

## 3. Recommended Temporary USB Dongle Fallbacks (Stages 1–3)

During initial macOS 26 Tahoe installation, OpenCore debugging, GPU B370 bring-up, and Track 5 driver development, **do NOT block on internal `E440`/`E476`**. ONEXPLAYER X2 has working Panther Lake XHCI (`8086:E47D`) and TXHC/USB4 (`8086:E431`/`E433`) ports once USB port mapping (Track 3/4) is active:

| Role | Recommended Temporary Hardware | Chipset / VID:PID | macOS 26 Tahoe Driver Status | Notes |
|---|---|---|---|---|
| **Primary Network (Most Reliable)** | **USB-C Gigabit / 2.5GbE Ethernet** | Realtek **RTL8153** (`0BDA:8153`) or **RTL8156B** (`0BDA:8156`) / ASIX **AX88179A** (`0B95:1790`) | **100% Native** (Apple `AppleUSBECM` / `AppleUSBRealtek8153Patcher` / CDC-NCM in-box) | Zero kexts, works in macOS Recovery & installer; ideal for SSH/kernel debugging! |
| **Zero-Cost Tether Fallback** | **iPhone USB Tethering** or **Android USB Tethering** | Apple iPhone (`AppleUSBEthernetHost`) or Android RNDIS (`HoRNDIS` / `NCM`) | **iPhone: 100% Native** (including Recovery/desktop); Android CDC-NCM native on modern Android 11+ | Zero extra hardware to buy; keep a USB-C cable handy during EFI bring-up |
| **Temporary USB Wi-Fi** | **USB Wi-Fi Dongle** (if Ethernet unavailable) | Realtek **RTL8811AU / RTL8812AU / RTL8821CU / RTL8188EU** via `chris1111/Wireless-USB-Big-Sur-Adapter` (or `RtWlanU` dext/kext) | **Requires SIP disabled** + driver pkg; note macOS 26 Tahoe may need latest chris1111 update | Use Ethernet or iPhone tethering first; USB Wi-Fi dongles do not provide native `en0` AirDrop/Continuity |
| **Temporary USB Bluetooth (Highly Recommended)** | **ASUS USB-BT400** or **IOGEAR GBU521** (**Broadcom BCM20702A0**) | Broadcom **BCM20702A0** (`0B05:17CB` / `0A5C:21E8`) | **Works natively on Tahoe** with `BrcmPatchRAM3.kext` + `BrcmFirmwareData.kext` + `BlueToolFixup.kext` (`-btlfxboardid -btlfxallowanyaddr`) | Gold-standard Hackintosh USB BT fallback — reliable HID + A2DP + BLE while building `bt-pcie-e476` |
| **Budget USB Bluetooth Alt** | **CSR8510 A10** nano dongle (authentic Cambridge Silicon Radio chip — avoid counterfeit Barrot chips!) | CSR **8510 A10** (`0A12:0001`) | Works with `BlueToolFixup.kext` (`-btlfxboardid -btlfxallowanyaddr`) | Cheap and requires no firmware upload, but **many 2025–2026 AliExpress/Amazon `0A12:0001` dongles are fake Barrot/Realtek chips** — verify `BCM20702A0` (ASUS USB-BT400) if buying new |

---

## 4. Deliverables Index

All files written exclusively inside `C:\Users\CHEN\Documents\ONEXPLAYER-X2-Hackintosh\tracks\05-wifi-bt-hardcore\`:

- `TRACK5-REPORT.md` — This executive engineering comparison & fallback guide.
- `wifi-be201-e440/E440-AUDIT-AND-FIRMWARE-GUIDE.md` — Full upstream Linux + Eric-AirportItlwm + OCLP-CustoMac + lhl-be211-wireless audit, SC vs BZ register diff table, Core 92 vs Core 106–109 firmware ABI matrix, and Tahoe build/firmware guide.
- `wifi-be201-e440/0001-iwx-sc-e440-be201-core106-skeleton.patch` — Unified diff patch skeleton targeting `Ersiter/Eric-AirportItlwm` `main` for `8086:E440` (`00E4`) BE201 Core 106+ native MLD support.
- `bt-pcie-e476/Info.plist` — XNU KEXT Info.plist matching `IOPCIDevice` `0xE4768086` (class `0x0d1100`).
- `bt-pcie-e476/btintel_pcie_regs.h` — Linux-accurate BAR0 CSR/MSIX/DMA descriptor header with `static_assert` wire-size verification (`ctx_info=152`, `tfd=16`, `urbd0=4`, `frbd=16`, `urbd1=4`, `rfh_hdr=8`).
- `bt-pcie-e476/IntelPCIeBluetoothTransport.hpp` — XNU IOKit C++ driver & `IOUserClient` header.
- `bt-pcie-e476/IntelPCIeBluetoothTransport.cpp` — Core PCIe DMA ring engine, 1-vector MSI-X + IVAR + W1C automask handler, 2-stage IML/OPFW/D0/DDC boot loader, 4-byte PCIe HCI framing, built-in LE Random Address injection, and UserClient IPC bridge.
- `bt-pcie-e476/PORTING-PLAN.md` — Full Scorpius Peak PCIe protocol spec, macOS 26 Tahoe `IOUSBHostControllerInterface` VHCI architecture, ACPI coexistence notes, and staged testing milestones.
