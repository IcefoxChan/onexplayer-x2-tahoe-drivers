> **Status update (2026-12-13):** The Novatek touchscreen (NVTK0603) and the magnetic keyboard/touchpad (K2445) are now in use on the device with the VoodooI2C/VoodooI2CHID stack described below (confirmed by the owner; this document remains the analysis, not a test log). Touchpad tap-to-click was enabled as a macOS user default.

> **Update (2026-12-13):** The K2445 re-enumeration / shutdown panic in IOHIDDevice::didTerminate is fixed by VoodooInput 1.1.12 + the VoodooI2CHID dispatch fix + HIDTerminateFix 1.0.1; see [patches/k2445-reenum-terminate-panic/](../patches/k2445-reenum-terminate-panic/README.md). Load order: `Lilu.kext` -> `HIDTerminateFix.kext` -> ... -> `VoodooI2CHID.kext`.

# Track 4 Report — Input, I2C/GPIO, USB & Peripherals (ONEXPLAYER X2 / macOS 26 Tahoe)

**Role:** Track 4 Lead (Input, I2C/GPIO, USB & Peripherals)  
**Target Machine:** ONEXPLAYER X2 — Intel Panther Lake-P (`PTL-P`, `8086:E4xx` PCH/LPSS, `ACPI\INTC10BC` GPIO, `8086:B081` Arc B370)  
**Target OS:** macOS 26 Tahoe (`x86_64` / Darwin 25.x)  
**Hardware Evidence Used (read-only):** `hardware-dump\usb-topology.json`, `pci-topology.json`, `acpi-hid-audio.json`, `acpi-manifest.txt`, `display-edid.json`, and disassembled `hardware-dump\acpi\{DSDT,SSD*}.aml` (29 tables).

---

## 1. Executive Summary & Critical Findings

1. **Upstream `VoodooI2C` and `VoodooGPIO` do NOT support Panther Lake (`8086:E4xx` / `INTC10BC`)**:
   - `VoodooI2C/VoodooI2C` (`master` `1b660b65`, Dec 4, 2026; latest release `v2.9.1`, Nov 6, 2024) stops at Alder Lake (`51e8`/`51c5`/`7acc`/`54e8`) and Raptor Lake (`7a4c`). None of the Panther Lake-P I2C PCI IDs (`8086:E478`–`E47B`, `8086:E450`) exist upstream.
   - `VoodooI2C/VoodooGPIO` (`master` `fa247b01`, Dec 4, 2026) stops at Alder Lake-S/N (`INTC1056`/`INTC1057`/`INTC1085`). Neither `INTC10BC` (PTL-P) nor `INTC10BB` (PTL-H) nor `INTC105F` is implemented.
2. **Exact Hardware Discovery from ONEXPLAYER X2 `DSDT.aml` & `SSDP.aml` (`I2C_DEVT`)**:
   - **I2C Touchscreen `ACPI\NVTK0603` (`\_SB.PC00.I2C0.TPL1`, `_CID = "PNP0C50"`)** sits on `I2C0` (`8086:E478`, PCI `00:15.0`, **GSI `0x1B` = 27**, safely outside `AppleHPET`'s GSI 20–23 conflict range!).
   - Bus config: 7-bit I2C address **`0x01`**, **400 kHz** (`0x61A80`), HID Descriptor Register **`0x0000`** (`HID2 = Zero`).
   - GPIO interrupt: `GPLI = 0x001A088F` → `\_SB.GPI3` (`INTC10BC`, `_UID = 3`), Group 1 (`GPP_H`), Pad 15 (**`GPP_H15`**), **`GNUM = 0x1E` (30)**, trigger `Level, ActiveHigh, Exclusive`.
3. **Three Panther Lake-Specific Architecture Traps Found & Solved in Our Patches**:
   - **Trap 1 (I2C Clock & PCI Mask):** Upstream Linux `drivers/mfd/intel-lpss-pci.c` assigns Panther Lake-P (`0xe450`, `0xe451`, `0xe478`–`0xe47b`) and Panther Lake-H (`0xe350`, `0xe351`, `0xe378`–`0xe37b`) to `ehl_i2c_info` (**100 MHz** clock, NOT 133 MHz; SDA hold 42 ns, SDA fall 171 ns, SCL fall 208 ns). Device ID **`0xe452` is UART2**, so `0xe450` MUST be masked with `0xFFFEFFFF` (matching only `0xe450`–`0xe451`), NEVER `0xFFFCFFFF`.
   - **Trap 2 (Multi-Community GPIO + `QWordMemory` BAR + `REVID >= 0x110` `PAD_OWN`):**
     - Upstream Linux has **no** `pinctrl-pantherlake.c` (HTTP 404 verified); Linux uses `drivers/pinctrl/intel/pinctrl-intel-platform.c` (matching `_CID = "INTC105F"`) + `drivers/pinctrl/intel/pinctrl-intel.c`.
     - Panther Lake exposes **5 separate ACPI GPIO devices** (`GPI0` `_UID 0`, `GPI1` `_UID 1`, `GPI3` `_UID 3`, `GPI4` `_UID 4`, `GPI5` `_UID 5`), each owning 1 community with **contiguous** per-community `gpio_base == base` (264 total pads, verified 100% across Coreboot `gpio_soc_defs.h`, Zephyr `panther_lake_h.dtsi`, and ONEXPLAYER X2 `DSDT.dsl` `GPCS`).
     - macOS `AppleACPIPlatform` does not publish ACPI `QWordMemory` (`0x8A`) as `IODeviceMemory` (`getDeviceMemoryCount() == 0`, proven on hardware in `Mubai-s-Hackintosh-Logs/TOUCHPAD_GPIO.md`), so `VoodooGPIOPantherLake` parses `_CRS` and installs the validated 64 KiB MMIO window.
     - Panther Lake (`REVID >= 0x110`) switches `PAD_OWN` to **one 32-bit register per pad** (`padown_offset + padno * 4`, mask `0x7` — Linux `PINCTRL_FEATURE_3BIT_PAD_OWN`, confirmed in ONEXPLAYER X2 `DSDT.dsl` `GGPO` lines 13893–13913). Our `VoodooGPIO` patch adds `PINCTRL_FEATURE_3BIT_PAD_OWN` to `VoodooGPIOIntel`.
     - Stock `VoodooI2CDeviceNub::getGPIOController()` grabs the *first* `VoodooGPIO` service instead of the `GpioInt` ResourceSource (`\_SB.GPI3`). Our `VoodooI2C` patch extracts `controller_name` (`"GPI3"`) in `VoodooI2CACPIResourcesParser` and matches via `IOParentMatch` (`IOService::nameMatching("GPI3")`), while `VoodooGPIOPantherLake` also supports a fallback `ptl-gpio-uid=3` boot-arg.
   - **Trap 3 (Panther Lake xHCI `EC` Stall + macOS 26 Tahoe USB Key Rename + USB4 Dual-Boot):**
     - ONEXPLAYER X2 names its real EC `H_EC` (not `EC`), which causes `AppleUSBHostResources` to stall both xHCI controllers (`8086:E47D` & `8086:E431`) unless a Darwin-only fake `EC` stub is injected (`patches/SSDT-EC-USBX-OXPX2.dsl`).
     - macOS 26 Tahoe requires **`USBToolBox.kext` v1.2.0** (runtime translation to `usb-port-number`/`usb-port-type` + ACPI RHUB bypass).
     - `8086:E476` is **PCIe-enumerated Intel BE201 Bluetooth** (no USB Bluetooth port exists).

---

## 2. Complete ONEXPLAYER X2 Peripheral Map

### 2.1 PCI Controllers (Input, I2C, SPI, USB, CardReader)

| PCI BDF | PCI ID | ACPI Path | GSI (`_PRT`) | Device / Role | macOS 26 Tahoe Driver Strategy |
|---|---|---|---|---|---|
| `00:0D.0` | `8086:E431` (rev 01) | `\_SB.PC00.TXHC` | MSI | TCSS USB4/Type-C xHCI (`HS01`, `SS01`–`SS04`) | Native `AppleUSBXHCIPCI` + `SSDT-EC-USBX-OXPX2` + `USBToolBox` 1.2.0 + `UTBMap` |
| `00:0D.2` | `8086:E433` (rev 01) | `\_SB.PC00.TDM0` | MSI | USB4 Host Router (Windows uses `USB4_MS_CM`) | `SSDT-EC-USBX-OXPX2` (`TBFX`: `TDM0.CHCM(0)` + `SD3C=1`) for FW CM |
| `00:14.0` | `8086:E47D` (rev 01) | `\_SB.PC00.XHCI` | MSI | PCH USB 3.20 xHCI (`HS01`–`HS08`, `SS01`–`SS02`) | Native `AppleUSBXHCIPCI` + `SSDT-EC-USBX-OXPX2` + `USBToolBox` 1.2.0 + `UTBMap` |
| `00:14.7` | `8086:E476` (rev 01) | `\_SB.PC00.BTPC` | — | Intel BE201 Bluetooth PCI Enumerator (**PCIe, not USB**) | Track 3 (Wireless/BT); **not** mapped in USBToolBox |
| `00:15.0` | `8086:E478` (rev 01) | `\_SB.PC00.I2C0` | `0x1B` (27) | Serial IO I2C0 — hosts **`TPL1` (`NVTK0603` Touchscreen/Stylus)** | Patched `VoodooI2C` + `VoodooGPIO` + `VoodooI2CHID` |
| `00:15.1` | `8086:E479` (rev 01) | `\_SB.PC00.I2C1` | `0x1C` (28) | Serial IO I2C1 — hosts **`SPBA` (`10EC5280` Bosch IMU @ `0x68`)** | Matched by `VoodooI2C`; `SPBA` has no `PNP0C50` (harmlessly skipped) |
| `00:15.2` | `8086:E47A` (rev 01) | `\_SB.PC00.I2C2` | `0x21` (33) | Serial IO I2C2 (no ACPI child devices) | Matched by `VoodooI2C` |
| `00:15.3` | `8086:E47B` (rev 01) | `\_SB.PC00.I2C3` | `0x1E` (30) | Serial IO I2C3 (no ACPI child devices) | Matched by `VoodooI2C` |
| `00:19.0` | `8086:E450` (rev 01) | `\_SB.PC00.I2C4` | `0x14` (20) | Serial IO I2C4 (no child devices; GSI 20 collides w/ `AppleHPET`) | Harmless if IRQ reg fails (no children attached) |
| `00:1E.0` | `8086:E425` (rev 01) | `\_SB.PC00.UA00` | — | Serial IO UART0 | Unused in macOS |
| `00:1E.3` | `8086:E430` (rev 01) | `\_SB.PC00.SPI1` | — | Serial IO SPI1 — hosts **`FPRT` (`FTE3600` Fingerprint)** | Unsupported in macOS (no Touch ID) |
| `56:00.0` | `10EC:525A` (rev 01) | `\_SB.PC00.RP03.PXSX` | MSI | Realtek RTS525A PCIe CardReader | `RealtekCardReader.kext` v0.9.8 + `RealtekCardReaderFriend.kext` v1.0.5 |

### 2.2 Internal USB, HID, PS/2 & ACPI Devices

| Bus / Parent | Device / Instance | ACPI Path | Details | macOS 26 Tahoe Status |
|---|---|---|---|---|
| `XHCI` `HS03` | `04F2:B7A3` (`MI_00`, `MI_02`) | `\_SB.PC00.XHCI.RHUB.HS03` (`FCAM`/`IRCM`) | Chicony/TOSHIBA HD UVC RGB + IR Camera | Native UVC (RGB) once mapped (`UsbConnector = 255`) |
| `XHCI` `HS05` | `1A86:FE00` (`MI_00`–`MI_02`) | `\_SB.PC00.XHCI.RHUB.HS05` | OXP Gen2 Controller MCU (HID Kbd + Mouse/Consumer + Vendor `0xFF00`) | `MI_00`/`MI_01` native `IOHIDFamily` (`UsbConnector = 255`); `MI_02` RGB/remap needs userspace `hidapi` |
| `XHCI` `HS07` | `045E:028E` (`IG_00`) | `\_SB.PC00.XHCI.RHUB.HS07` | OXP Built-in Gamepad (Xbox 360 Wired XInput) | Native `XboxUSBDevice` / `GameController.framework` (`UsbConnector = 255`) |
| `I2C0` (`8086:E478`) | `ACPI\NVTK0603` (`COL01`–`COL06`) | `\_SB.PC00.I2C0.TPL1` | Novatek I2C-HID Touchscreen (`COL01`) + Stylus (`COL02`), `0x01` @ 400 kHz, `GPI3` pin `0x1E` | Patched `VoodooI2C` + `VoodooGPIO` + `VoodooI2CHID` (note portrait 1600×2560 EDID `HSX0A23`) |
| `I2C1` (`8086:E479`) | `ACPI\10EC5280` | `\_SB.PC00.I2C1.SPBA` | Bosch Accelerometer @ `0x68` (100 kHz, `ROMS` matrix) | No macOS driver (ignored) |
| `SPI1` (`8086:E430`) | `ACPI\FTE3600` | `\_SB.PC00.SPI1.FPRT` | FocalTech SPI Fingerprint (`GPI1` `GPP_F18`/`F16`) | Unsupported in macOS |
| `LPCB` (`8086:E402`) | `ACPI\MSFT0001` (`PNP0303`) | `\_SB.PC00.LPCB.PS2K` | PS/2 EC Keyboard (I/O `0x60`/`0x64`, IRQ 1; volume/EC keys) | `VoodooPS2Controller` + `VoodooPS2Keyboard` only (disable Mouse/Trackpad/duplicate VoodooInput) |
| `LPCB` (`8086:E402`) | `ACPI\PNP0C09` | `\_SB.PC00.LPCB.H_EC` | Embedded Controller (I/O `0x62`/`0x66`, 16-bit battery fields) | `ECEnabler.kext` + `SMCBatteryManager.kext` + fake `EC` stub (`SSDT-EC-USBX-OXPX2`) |
| `H_EC` | `PNP0C0A` / `ACPI0003` / `PNP0C0D` | `H_EC.{BAT0,ADP1,LID0}` | Control-Method Battery, AC Adapter, Lid Switch | `SMCBatteryManager` + `ECEnabler` |
| `\_SB` | `ACPI\INTC10BC` (`_CID INTC105F`) | `\_SB.GPI{0,1,3,4,5}` | 5 Panther Lake-P GPIO Community Controllers (IRQ 14, 64 KiB `QWordMemory` each) | Patched `VoodooGPIO` (`VoodooGPIOPantherLake`) |

---

## 3. Upstream Audit & Exact Panther Lake-P (`INTC10BC`) GPIO Tables

### 3.1 Upstream Audit Summary

| Repository / Reference | Audited Ref | Findings |
|---|---|---|
| `VoodooI2C/VoodooI2C` | `master` `1b660b65` (Dec 4, 2026) vs Release `v2.9.1` (Nov 6, 2024) | No Panther Lake IDs (`E478`–`E47B`, `E450`). `v2.9.1` uses legacy `VoodooI2CPCILakeController` class; `master` unified into `VoodooI2CPCIController` with `I2CClkRate` AND added critical macOS 26 fixes PR `#589` (`metaCast("VoodooGPIO")` crash fix) & PR `#595` (level-IRQ `getInterruptType` fix). Still lacks multi-community `GpioInt` ResourceSource matching (fixed by our patch). |
| `VoodooI2C/VoodooGPIO` | `master` `fa247b01` (Dec 4, 2026) | No `INTC10BC`/`INTC10BB`/`INTC105F` support. Includes PR `#23` (`7c086e21`, level-IRQ mask-before-clear fix). Lacks `VoodooGPIOPantherLake`, `_CRS` `QWordMemory` installer, and `PINCTRL_FEATURE_3BIT_PAD_OWN` (all added by our patch). |
| `yangyishuo1124/Mubai-s-Hackintosh-Logs` | `TOUCHPAD_GPIO.md` & `patches/voodoogpio-pantherlake.patch` | Hardware-validated Panther Lake (`INTC10BB` PTL-H) GPIO interrupt mode (`PADBAR = 0x800`, `PTLMemoryFromCRS = Yes` solving `mapDeviceMemoryWithIndex(0) == NULL`, `GPI_IS = 0x300`, `GPI_IE = 0x310`, `HOSTSW_OWN = 0x2C0`, `PADCFGLOCK = 0x290`, `PAD_OWN = 0x130`). Also documented `TDM0.CHCM(0)`/`SD3C=1` USB4 FW-CM fix. |
| `lems-hardware/lhl-hackintosh-docs` | `TECHNICAL-FINDINGS.md` & `logs/usb-power-evidence.md` | Hardware-validated Panther Lake-P (`8086:E4xx`, Framework 13 Pro): (a) confirmed 100 MHz I2C reference clock; (b) exposed `AppleHPET` GSI 20–23 collision (does NOT affect ONEXPLAYER X2's `I2C0` on GSI 27); (c) exposed `AppleUSBHostResources` stall without ACPI `EC` stub; (d) confirmed `USBToolBox` 1.2.0 fixes missing USB 2 ports on `XHCI`/`TXHC`. |
| `torvalds/linux` | `drivers/mfd/intel-lpss-pci.c`, `drivers/pinctrl/intel/pinctrl-intel-platform.c`, `pinctrl-intel.c` | `pinctrl-pantherlake.c` does not exist (404); Linux uses generic ACPI `_DSD` driver `pinctrl-intel-platform.c` (`INTC105F`, contiguous `gpio_base == base`) + `PINCTRL_FEATURE_3BIT_PAD_OWN` (`REVID >= 0x110`). `intel-lpss-pci.c` confirms PTL-P I2C = `0xe450/e451/e478-e47b` with `ehl_i2c_info` (100 MHz, 42/171/208 ns) and `0xe452` = UART2. |
| `coreboot/coreboot` & `zephyr` | `src/soc/intel/pantherlake/gpio*.{c,h}` & `dts/x86/intel/panther_lake_h.dtsi` | Independently verify all 5 communities (`UID 0, 1, 3, 4, 5`), all 264 pad names/counts, register offsets (`0x130`/`0x290`/`0x2C0`/`0x300`/`0x310`/`0x800`), and `INTC10BC` HID. |

### 3.2 Verified Panther Lake-P (`ACPI\INTC10BC`) Community & Register Map

All 5 communities share identical base register offsets (`REVID >= 0x110`, `PADBAR = 0x800`, pad stride `0x10`, `PAD_OWN = 0x130` [32-bit per pad, mask `0x7`], `PADCFGLOCK = 0x290`, `HOSTSW_OWN = 0x2C0`, `GPI_IS = 0x300`, `GPI_IE = 0x310`):

| ACPI Node | `_UID` | SBREG Offset (64 KiB) | Groups (`reg_num`, Name, Pads, `PAD_CFG` Offset, Local Pin Range) | Total Pads |
|---|---|---|---|---|
| `\_SB.GPI0` | `0` | `+0x00590000` | `0: GPP_V` (`24`, `0x0800`, `0..23`) · `1: GPP_C` (`24`, `0x0980`, `24..47`) | **48** |
| `\_SB.GPI1` | `1` | `+0x005A0000` | `0: GPP_F` (`26`, `0x0800`, `0..25`) · `1: GPP_E` (`25`, `0x09A0`, `26..50`) | **51** |
| `\_SB.GPI3` | `3` | `+0x005B0000` | `0: CPUJTAG` (`15`, `0x0800`, `0..14`) · `1: GPP_H` (`28`, `0x08F0`, `15..42`, **`NVTK0603` = pin 30 `GPP_H15`**) · `2: GPPASPI0` (`28`, `0x0AB0`, `43..70`) · `3: vGPIO_3` (`14`, `0x0C70`, `71..84`) | **85** |
| `\_SB.GPI4` | `4` | `+0x005C0000` | `0: GPP_S` (`8`, `0x0800`, `0..7`) | **8** |
| `\_SB.GPI5` | `5` | `+0x005D0000` | `0: GPP_B` (`27`, `0x0800`, `0..26`) · `1: GPP_D` (`27`, `0x09B0`, `27..53`) · `2: vGPIO` (`18`, `0x0B60`, `54..71`) | **72** |

---

## 4. Deliverables & Build Instructions

All outputs are exclusively inside `tracks\04-input-usb\`:

### 4.1 Patches & ACPI SSDTs (`patches\`)
- `patches\voodooi2c-pantherlake-pci.patch` — Verified **10/10 hunks, 0 errors** against `VoodooI2C/VoodooI2C` commit `1b660b65a9d82965c07df7be49c9ab468fb666b9`. Adds `VoodooI2CPCIPantherLakeController` (100 MHz `ehl_i2c_info`, `E478–E47B`/`E450–E451`/`E378–E37B`/`E350–E351`) and multi-community `GpioInt` ResourceSource matching (`\_SB.GPI3` → `"GPI3"`).
- `patches\voodoogpio-pantherlake-intc10bc.patch` — Verified **12/12 hunks, 0 errors** against `VoodooI2C/VoodooGPIO` commit `fa247b01d4bd581638b7da556a82d6449052d578`. Adds `VoodooGPIOPantherLake` (`INTC10BC`/`INTC10BB`, per-instance `_UID` community tables, `_CRS` `QWordMemory` BAR fallback, `PADBAR == 0x800` check, optional `ptl-gpio-uid` boot-arg), `PINCTRL_FEATURE_3BIT_PAD_OWN` in `VoodooGPIOIntel`, and Xcode project wiring.
- `patches\SSDT-XOSI.dsl` (+ compiled `SSDT-XOSI.aml`, 0 errors / 0 warnings via ACPICA `iasl 20260408`) — Pairs with OpenCore `_OSI` → `XOSI` rename (`5F4F5349` → `584F5349`).
- `patches\SSDT-GPI0.dsl` (+ compiled `SSDT-GPI0.aml`, 0 errors / 0 warnings) — Forces `\GPHD = Zero` under Darwin so `GPI0..GPI5` always report `INTC10BC` and `_STA = 0x0F`.
- `patches\SSDT-EC-USBX-OXPX2.dsl` (+ compiled `SSDT-EC-USBX-OXPX2.aml`, 0 errors / 0 warnings) — Adds Darwin-only `\_SB.PC00.LPCB.EC` stub (leaving `H_EC` active), `\_SB.USBX`, and `\_SB.PC00.TBFX` (`TDM0.CHCM(Zero)` + `SD3C=1`).

### 4.2 Building Patched `VoodooI2C` + `VoodooGPIO` on macOS (or GitHub Actions `macos-15`/`macos-latest`)
```bash
git clone --recursive https://github.com/VoodooI2C/VoodooI2C.git
cd VoodooI2C
git checkout 1b660b65a9d82965c07df7be49c9ab468fb666b9
git submodule update --init --recursive
git apply /path/to/voodooi2c-pantherlake-pci.patch
git -C Dependencies/VoodooGPIO checkout fa247b01d4bd581638b7da556a82d6449052d578
git -C Dependencies/VoodooGPIO apply /path/to/voodoogpio-pantherlake-intc10bc.patch
git clone --depth 1 https://github.com/acidanthera/MacKernelSDK.git
xcodebuild -workspace VoodooI2C.xcworkspace -scheme VoodooI2C -configuration Release -derivedDataPath build
```

### 4.3 Prebuilt Artifacts (`prebuilt\`)

| File | Version | Size (bytes) | SHA-256 |
|---|---|---|---|
| `VoodooI2C-2.9.1-RELEASE.zip` | `v2.9.1` (contains `VoodooI2C`, `VoodooI2CHID`, `VoodooGPIO`, `VoodooInput`, `VoodooI2CServices`) | 1,338,392 | `368E5EB60794583C340764813BD7E8244E94D3D3C06EA5B67034ADDD539487F4` |
| `VoodooPS2Controller-2.3.7-RELEASE.zip` | `2.3.7` | 632,757 | `D5483298736BA4B3B82C7203D9A46968C668FB7AF732B8B22C2096DEB0ACF83F` |
| `USBToolBox-tool-0.2-Windows.zip` | `0.2` (Windows mapper) | 11,836,574 | `B528378E4D383B1AC7AA796F22245221343A4CA9AE03443B8BCE80C90EAEA8AF` |
| `USBToolBox-kext-1.2.0-RELEASE.zip` | `1.2.0` (macOS 26 Tahoe) | 60,756 | `C315A3A5ACFD496DD97D0D19B4FBD1D487103D2FD541C5651583D4C9CEBCFE07` |
| `RealtekCardReader_0.9.8_380819f_RELEASE.zip` | `v0.9.8` (macOS 26 Tahoe, RTS525A) | 135,928 | `46C8BCCDB1FAD730B3DFD06AC1B0B986DF04C3B0B5A83BD9505D7C8C927026E1` |
| `RealtekCardReaderFriend_1.0.5_fd3ac4b_RELEASE.zip` | `v1.0.5` (macOS 26 Tahoe) | 11,428 | `A9916A0D68DE8CEAA7BCAD7D3911F7966FE2B3E514E535279CFC6F8694906C10` |

### 4.4 OpenCore `Kernel -> Add` Load Order (Track 4 Kexts)
1. `Lilu.kext` → `VirtualSMC.kext` → `SMCBatteryManager.kext` → `ECEnabler.kext`
2. `USBToolBox.kext` (1.2.0) → `UTBMap.kext` (generated on Windows; remove `UTBDefault.kext`)
3. `VoodooPS2Controller.kext` → `VoodooPS2Controller.kext/Contents/PlugIns/VoodooPS2Keyboard.kext` *(disable Mouse, Trackpad, and VoodooPS2's bundled VoodooInput)*
4. `VoodooI2C.kext/Contents/PlugIns/VoodooI2CServices.kext` → `VoodooI2C.kext/Contents/PlugIns/VoodooGPIO.kext` → `VoodooI2C.kext/Contents/PlugIns/VoodooInput.kext` → `VoodooI2C.kext` → `VoodooI2CHID.kext`
5. `RealtekCardReader.kext` → `RealtekCardReaderFriend.kext`

*(See `USB-PERIPHERALS-CHECKLIST.md` for complete Windows USB mapping steps, gamepad/MCU notes, touchscreen rotation caveat, and post-boot `ioreg` verification commands.)*
