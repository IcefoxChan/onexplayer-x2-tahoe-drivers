> **Status update (2026-12-13):** The picker is now OpenCanopy (OpenCore 1.0.8, GoldenGate theme, PickerMode External) on the device. Windows boot was repaired with PlatformInfo UpdateSMBIOSMode = Custom and Kernel Quirks CustomSMBIOSGuid = true (both are in EFI-TEMPLATE/OC/config.plist). The live config passes ocvalidate 1.0.8 with no issues.

# Track 1 Report — EFI, ACPI & Boot Lead (ONEXPLAYER X2 · macOS 26 Tahoe)

**Target Device:** ONEXPLAYER X2 — Intel Arc G3 (Panther Lake 14-core, CPUID `0x000C06C2`), Intel Arc B370 (`8086:B081`), Phison E27T NVMe (`1987:5027`), Realtek RTS525A PCIe CardReader (`10EC:525A`), Intel Wi-Fi 7 BE201 (`8086:E440`), Realtek ALC245 / Intel SST (`8086:E428`), 32 GB RAM, `1600×2560 @ 120 Hz` native portrait panel (`HSX0A23`).  
**Target OS:** macOS 26 Tahoe (x86_64, `26.7.3` Build `25G342`)  
**Bootloader:** Official OpenCore `1.0.8` RELEASE (with `1.0.8` DEBUG swap binaries saved in `tools\OpenCore-1.0.8-DEBUG\`)  
**Validation Status:** `ocvalidate.exe` (OpenCore 1.0.8) — **0 issues found**; all 7 custom SSDTs compiled with `iasl.exe 20260408` — **0 errors**; all 5 binary DSDT patches verified for **1 exact hit each** against `hardware-dump\acpi\DSDT.aml` and re-disassembled cleanly with `iasl.exe -d`; `download-tahoe.ps1 -DryRun` verified live HTTP 200 against both `osrecovery.apple.com` and `swcdn.apple.com`.

---

## 1. Exact Hardware & ACPI Findings (From Actual ONEXPLAYER X2 Firmware Dumps)

All ACPI tables were decompiled with ACPICA `iasl.exe 20260408` into `acpi-decompiled\`. Key findings strictly verified against our firmware:

| Subsystem | Firmware Table / Location | Exact Finding | Action Taken |
|---|---|---|---|
| **MADT / APIC** | `APIC.dsl` (194 bytes, `ALASKA A M I`) | Already exposes **14 classic Type-0 `Processor Local APIC` entries** (Processor IDs `0x00..0x0D`, Local APIC IDs `0x00, 0x08` [2 P-cores], `0x10..0x1E` [8 E-cores], `0x40..0x46` [4 LP-E cores]) + Type-1 IOAPIC + Type-4 Local APIC NMI. **No Type-9 x2APIC-only records** because VT-d is OFF (no DMAR table). | **Do NOT replace `APIC.aml`**. Keep VT-d OFF in BIOS; defensive `Drop DMAR` enabled in `ACPI > Delete` in case a BIOS reset ever enables VT-d. |
| **CPU Scope** | `DSDT.dsl` L24624–24908 (`_SB.PR00..PR47`), `FADT.dsl` PM1A `0x1800` | Firmware declares `PR00..PR47` only as `Device (ACPI0007)` — **no legacy `Processor` objects**. Panther Lake macOS requires legacy `Processor` objects matching MADT IDs for XNU & XCPM. | Created **`SSDT-PLUG-ALT.aml`** declaring exact 14 Darwin-only `Processor (CP00..CP13, 0x00..0x0D, 0x00001810, 0x06)` objects under `\_SB`, with `CP00` injecting `"plugin-type" = 1`. |
| **Embedded Controller & Battery** | `DSDT.dsl` L6105–6669 (`_SB.PC00.LPCB.H_EC`, `PNP0C09`) | Real EC is named **`H_EC`** (not `EC`), owning `BAT0` (`PNP0C0A`), `ADP1` (`ACPI0003`), `LID0` (`PNP0C0D`). **`ECF2` EmbeddedControl region contains 16-bit battery fields**: `B1DC`, `B1FV`, `B1FC`, `B1CR`, `B1RC`, `B1VT`, `TBUT`, `UFAN`, `FSPD`, `CHGR`. `BAT0._BIF` consistently uses unit `0` (mWh). | Left `H_EC` untouched; created **`SSDT-EC-USBX.aml`** with Darwin-only fake `\_SB.PC00.LPCB.EC` (`ACID0001`) + `\_SB.USBX` (prevents `AppleUSBHostResources` infinite wait). Added **`ECEnabler.kext 1.0.6`** + **`SMCBatteryManager.kext 1.3.8`** so 16-bit `ECF2` fields work without DSDT EC-split patches. |
| **AWAC & RTC** | `DSDT.dsl` L1743 (`STAS`), L5191 (`AWAC`), L37575 (`RTC`) | `\_SB.PC00.AWAC` (`ACPI000E`) active when `STAS == 0`; `\_SB.PC00.LPCB.RTC` (`PNP0B00`) active when `STAS == 1`. `STAS` is not written anywhere else in DSDT/SSDTs. | Created **`SSDT-AWAC.aml`** setting `STAS = One` under `_OSI ("Darwin")` in `\._INI`. |
| **ACPICA 20160930 Module-Level Bugs** | `DSDT.dsl` L8404–8410 (`XHCI`), L14769–14770 (`SBSC`), L8074–8075 (`XDCI`), L11826–11827 (`CNVW`) | **CRITICAL Panther Lake finding:** DSDT has 4 ACPI 6.x module-level `Name(X,0); X = \X` stores inside `Device` blocks (`XHCI` `DUWS/PU2C/PU3C`, `SBSC` `SBRG`, `XDCI` `PPDS`, `CNVW` `PU2C`). macOS's ancient ACPICA 20160930 fails to execute these before evaluating `If (One <= PU2C)` inside `XHCI.RHUB`, hiding all USB ports and breaking `SBSC.PCRR`. | Added **4 surgical OpenCore `ACPI > Patch` entries** converting all 4 module-level stores into `Method`s returning `\...` (padding `Noop`s placed *inside* each Method's `PkgLength` so zero `Noop`s exist at `Device` scope). Each matched **1 exact offset** (`0xDB21`, `0x15170`, `0xD589`, `0x112B8`) and disassembled with 0 errors. |
| **Shutdown / S5 Reboot** | `DSDT.dsl` L4532 (`Method (_PTS, 1)`), `SSDH.dsl` L785 (`TXHC.PMEE`), L1296 (`TDM0.PMEE`) | Unique 5-byte `_PTS` signature (`5F 50 54 53 01`) at `0x9715`. `TXHC` (`00:0D.0`) and `TDM0` (`00:0D.2`) expose `PMEE` at PCI offset `0x75` bit 0. | Added `_PTS -> ZPTS` patch + **`SSDT-FIXSHUTDOWN.aml`** clearing `PMEE` on `XHCI` (guarded by `DVID != 0xFFFF` & PCI PM Cap ID `0x01` at `0x70`), `TXHC`, and `TDM0` on Darwin S5 (`Arg0 == 5`). |
| **SMBus & Host Bridge** | `DSDT.dsl` L7749 (`SBUS` `0x001F0004`), L4553 (`MC` `0x00000000`) | `\_SB.PC00.SBUS` (`8086:E422`) lacks `BUS0`; `\_SB.PC00.MC` (`8086:B022`) already occupies `_ADR = 0`. | Created **`SSDT-SBUS.aml`** adding Darwin-only `\_SB.PC00.SBUS.BUS0` (`_CID = "smbus"`) without creating a conflicting `MCHC` device. |
| **Backlight (`PNLF`)** | `DSDT.dsl` L5058 (`GFX0`), `SSDF.dsl` (`IgfxSsdt` `DD1F`) | `\_SB.PC00.GFX0` (`8086:B081`) owns `DD1F` (`_BCL/_BCM/_BQC`), no `PNLF` exists. Legacy RehabMan `SSDT-PNLF` pokes Skylake/CFL `BAR1+0xC8250` MMIO registers that are invalid on Xe3. | Created minimal Xe3-safe **`SSDT-PNLF.aml`** (`\_SB.PC00.GFX0.PNLF`, `_HID = APP0002`, `_UID = 0x13`, zero MMIO writes). |
| **Display Rotation** | `BGRT.dsl` L26–28 (`Status = 0x03`), `display-edid.json` | Native `1600×2560 @ 120 Hz` portrait panel (`HSX0A23`). ACPI BGRT `Orientation Offset = 1` (**90° clockwise**). | Configured `NVRAM > Add > 7C436110-... > ForceDisplayRotationInEFI = 90` (and added to `NVRAM > Delete` so changing between `90` / `270` / `0` applies immediately). |
| **Power States / Sleep** | `FADT.dsl` L88 (`Low Power S0 Idle = 1`), `Reset Register = 0xCF9 / 0x06` | Panther Lake firmware supports **S0ix Modern Standby only** (no ACPI S3; S3 causes EFI wake failure `0x1f` as confirmed by MeowXE3 & Mubai). Reset register is native (`FadtEnableReset = false`). | Post-install: disable macOS sleep via `pmset -a sleep 0 standby 0 autopoweroff 0 powernap 0 disablesleep 1`. |
| **USB4 / Thunderbolt** | `SSDH.dsl` L1265–1864 (`_SB.PC00.TDM0`, `CHCM`, `SCME`, `SD3C`) | Identical Intel TCSS firmware CM switching structure to Mubai's Panther Lake system. | Created optional **`SSDT-TDM0-FWCM.aml`** (`Enabled = false` by default; enable if Type-C ports stay dead after rebooting from Windows). |
| **HPET / TIMR / IPIC** | `DSDT.dsl` L37477–37605, `HPET.dsl` (`0xFED00000`) | Standard modern APIC-mode timers (`HPET` memory-only, `IPIC` IRQ 2, `RTC` IRQ 8, `TIMR` IRQ 0). No legacy FixHPET patch applied (avoids interfering with dynamic GSI allocation noted by `lhl-hackintosh-docs` Attempts 56–59). | Keep unpatched for Track 1; Track 3 can audit GSI conflicts if I2C0 (`NVTK0603`) or audio needs it. |

---

## 2. Files Produced in `tracks\01-efi-boot\`

```text
tracks\01-efi-boot\
├── TRACK1-REPORT.md                    # This engineering report
├── download-tahoe.ps1                  # Pure PowerShell Tahoe 26 Recovery & FullInstaller downloader (no Python needed)
├── acpi-decompiled\                    # Decompiled reference .dsl dumps of ONEXPLAYER X2 DSDT/APIC/FADT/BGRT/HPET/SSD*
├── acpi-custom\                        # Custom ONEXPLAYER X2 ASL sources (.dsl) + compiled (.aml)
│   ├── SSDT-PLUG-ALT.dsl / .aml        # 14-core Processor objects (CP00..CP13) + XCPM plugin-type=1
│   ├── SSDT-EC-USBX.dsl / .aml         # Fake Darwin EC (ACID0001) + USBX (H_EC untouched)
│   ├── SSDT-AWAC.dsl / .aml            # STAS=1 (AWAC off, RTC on)
│   ├── SSDT-SBUS.dsl / .aml            # PC00.SBUS.BUS0 (no duplicate MCHC)
│   ├── SSDT-PNLF.dsl / .aml            # Minimal Xe3-safe APP0002 backlight nub
│   ├── SSDT-FIXSHUTDOWN.dsl / .aml     # S5 XHCI/TXHC/TDM0 PMEE clear (pairs with _PTS -> ZPTS)
│   └── SSDT-TDM0-FWCM.dsl / .aml       # Optional USB4 FW CM restoration (disabled by default)
├── tools\
│   ├── iasl.exe                        # ACPICA ASL compiler/disassembler 20260408 (Windows)
│   ├── ocvalidate.exe                  # Official OpenCore 1.0.8 config.plist validator (Windows)
│   ├── macrecovery.py + boards.json    # Official OpenCore 1.0.8 recovery utility (reference)
│   └── OpenCore-1.0.8-DEBUG\           # 1-file drop-in DEBUG BOOTx64.efi & OpenCore.efi for file logging
└── EFI\
    ├── BOOT\BOOTx64.efi                # OpenCore 1.0.8 RELEASE
    └── OC\
        ├── OpenCore.efi                # OpenCore 1.0.8 RELEASE
        ├── config.plist                # Validated (0 issues) ONEXPLAYER X2 + Panther Lake + Tahoe 26 config
        ├── ACPI\                       # All 7 compiled SSDT-*.aml tables
        ├── Drivers\
        │   ├── OpenRuntime.efi         # OpenCore 1.0.8 (Enabled)
        │   ├── HfsPlus.efi             # Acidanthera OcBinaryData (Enabled)
        │   ├── OpenHfsPlus.efi         # OpenCore 1.0.8 (Disabled fallback)
        │   ├── ResetNvramEntry.efi     # OpenCore 1.0.8 (Enabled)
        │   └── ToggleSipEntry.efi      # OpenCore 1.0.8 (Enabled)
        ├── Tools\
        │   ├── OpenShell.efi           # OpenCore 1.0.8 (Enabled)
        │   └── ControlMsrE2.efi        # OpenCore 1.0.8 (Enabled — verify CFG Lock)
        └── Kexts\
            ├── Lilu.kext               # 1.7.2 (Enabled)
            ├── VirtualSMC.kext         # 1.3.8 (Enabled)
            ├── SMCProcessor.kext       # 1.3.8 (Enabled)
            ├── SMCBatteryManager.kext  # 1.3.8 (Enabled)
            ├── ECEnabler.kext          # 1.0.6 (Enabled — required for 16-bit H_EC.ECF2)
            ├── RestrictEvents.kext     # 1.1.6 (Enabled — Intel(R) Arc(TM) G3 brand + Tahoe compat)
            ├── NVMeFix.kext            # 1.1.3 (Enabled — Phison E27T 1987:5027)
            ├── USBToolBox.kext         # 1.2.0 (Enabled)
            ├── UTBDefault.kext         # 1.2.0 (Enabled — temporary until custom UTBMap.kext)
            ├── RealtekCardReader.kext  # 0.9.8 (Enabled — RTS525A 10EC:525A)
            ├── RealtekCardReaderFriend.kext # 1.0.5 (Enabled)
            ├── VoodooPS2Controller.kext # 2.3.7 (Enabled: Controller + Keyboard ONLY; Mouse/Trackpad disabled)
            └── HybridPM.kext           # 0.1.8 from yusufklncc/intel-gpu-macos-driver (Disabled — see note below)
```

---

## 3. Key `config.plist` Settings Tailored for ONEXPLAYER X2 + Tahoe 26

- **CPU Emulation (`Kernel > Emulate`):** Comet Lake spoof `Cpuid1Data = 55060A00 00000000 00000000 00000000` (`VQYKAAAAAAAAAAAAAAAAAA==`), `Cpuid1Mask = FFFFFFFF 00000000 00000000 00000000` (`/////wAAAAAAAAAAAAAAAA==`), `ProvideCurrentCpuInfo = true`, `AppleXcpmCfgLock = true`, `DisableIoMapper = true`, `XhciPortLimit = false`.
- **Booter Quirks:** `AvoidRuntimeDefrag = true`, `DevirtualiseMmio = true`, `EnableSafeModeSlide = true`, `EnableWriteUnprotector = false`, `ProtectUefiServices = true`, `ProvideCustomSlide = true`, `RebuildAppleMemoryMap = true`, `ResizeAppleGpuBars = -1`, `SetupVirtualMap = true`, `SyncRuntimePermissions = true`.
- **UEFI Output:** `ProvideConsoleGop = true`, `ReconnectGraphicsOnConnect = false` (critical on RELEASE OpenCore to avoid missing GOP / `watchdogd` panic), `Resolution = Max`.
- **SIP & Security (MeowXE3-ready):** `SecureBootModel = Disabled`, `Vault = Optional`, `ScanPolicy = 0`, `csr-active-config = 430A0000` (`0x0A43`: allows unsigned kexts, unrestricted FS, unrestricted NVRAM, unauthenticated root — matches `MeowXE3` Tahoe 26.7 reference).
- **Boot Args:**
  ```text
  -v keepsyms=1 debug=0x100 amfi=0x80 amfi_get_out_of_my_way=0x1 ipc_control_port_options=0 -lilubetaall -vsmcbeta revcpu=1 revpatch=cpuname ps2rst=2
  ```
  *(Do NOT add `nmxintel=1` or `nullmoth-fbflags=1833` until Track 2 installs MeowXE3 into `/Library/Extensions`.)*
- **SMBIOS Template (`PlatformInfo > Generic` — REPLACE BEFORE SIGNING INTO APPLE ID / iCLOUD):**
  - `SystemProductName`: `MacBookPro16,2` (verified in Apple's Tahoe `26.7.3` `English.dist` as `Mac-5F9802EFE386AA28`)
  - `ProcessorType`: `3841` (`0x0F01`)
  - `SystemSerialNumber`: **`C02000000000`** *(PLACEHOLDER — replace via GenSMBIOS)*
  - `MLB`: **`C0200000000000000`** *(PLACEHOLDER — replace via GenSMBIOS)*
  - `SystemUUID`: **`00000000-0000-0000-0000-000000000000`** *(PLACEHOLDER — replace via GenSMBIOS)*
  - `ROM`: **`112233445566`** (`ESIzRFVm`) *(PLACEHOLDER — replace with 6-byte NIC MAC address)*
- **`HybridPM.kext` Note:** Downloaded from `yusufklncc/intel-gpu-macos-driver` v0.1.8 and staged in `EFI\OC\Kexts\HybridPM.kext` (`Enabled = false`). Source audit (`HybridPM.cpp`) confirms v0.1.8 explicitly leaves Panther Lake (`0xCC`) untouched until PTL HWP scaling factors are measured. Ready to enable once PTL support lands.

---

## 4. Exact BIOS / UEFI Settings Required Before Booting

> **Current machine state:** BitLocker is already OFF, VT-d / DMAR is already OFF (verified by absent DMAR & Type-0 `APIC.aml`), **Secure Boot is currently ON**.

1. **Secure Boot -> DISABLED** *(REQUIRED — OpenCore binaries are unsigned; cannot boot while Secure Boot is ON).*
2. **VT-d / Intel Virtualization for Directed I/O -> Keep DISABLED** *(CRITICAL — keeps firmware MADT in classic Type-0 Local APIC mode and prevents Panther Lake `EXITBS:START` hang).*
3. **Fast Boot -> DISABLED** *(if present, ensures full USB & GOP init before OpenCore).*
4. **Intel VMD / RAID / RST -> DISABLED (AHCI / NVMe native)** *(already native Phison E27T NVMe `1987:5027`, keep it that way).*
5. **CFG Lock (MSR 0xE2) -> DISABLED if exposed** *(not expected in consumer AMI handheld BIOS; `AppleXcpmCfgLock = true` already handles locked MSR 0xE2, and `ControlMsrE2.efi` is included in the OpenCore picker to check).*
6. **Above 4G Decoding -> ENABLED** *(default ON on Panther Lake; leave ON).*
7. **TPM 2.0 (`MSFT0101`) -> Leave as-is** *(macOS ignores TPM; leaving it ON preserves Windows 11 compatibility).*

---

## 5. macOS 26 Tahoe Recovery & Offline Installer Downloads (`download-tahoe.ps1`)

Verified live on `2026-12-12` against Apple's official servers (`index-26-...merged-1.sucatalog` & `osrecovery.apple.com`):

- **Online Recovery (`macrecovery` equivalent):**
  - Board ID: `Mac-5F9802EFE386AA28` (`MacBookPro16,2`) | MLB: `00000000000000000` | `-os latest`
  - Returns Product **`140-93589`** (`BaseSystem.dmg` + `BaseSystem.chunklist`)
  - Run: `powershell -ExecutionPolicy Bypass -File .\download-tahoe.ps1` (saves to `.\com.apple.recovery.boot\`)
- **Full Offline Installer (`InstallAssistant.pkg`, recommended since Intel Wi-Fi 7 BE201 has no Recovery driver):**
  - **macOS Tahoe 26.7.3 (Build `25G342`, Product `142-54128`, Posted `2026-11-16`, `18,388,869,343` bytes):**
    `https://swcdn.apple.com/content/downloads/02/21/142-54128-A_OWMUBNYT6S/xlorkwl2msc8dgn34ayr8dk2jm8xka68z3/InstallAssistant.pkg`
  - Also embedded in `download-tahoe.ps1`: `26.7.2` (`25G332`), `26.7.1` (`25G241`), `26.7` (`25G229`).
  - Run: `powershell -ExecutionPolicy Bypass -File .\download-tahoe.ps1 -Mode FullInstaller -Version 26.7.3`

---

## 6. Open Verification Items & First-Boot Troubleshooting Checklist

1. **First-boot `EXITBS:START` check:** If the boot stalls right after `EXITBS:START`:
   - Swap `EFI\BOOT\BOOTx64.efi` and `EFI\OC\OpenCore.efi` with `tools\OpenCore-1.0.8-DEBUG\` to capture `opencore-YYYY-MM-DD.txt`.
   - Test Mubai's alternate `Booter > Quirks` combo: `DevirtualiseMmio = false`, `SetupVirtualMap = false`, `ForceExitBootServices = true`.
   - If XCPM panics on an unsupported MSR, set `Kernel > Quirks > AppleXcpmExtraMsrs = true`.
2. **Portrait display rotation (`ForceDisplayRotationInEFI`):** Currently set to `90` (matching firmware `BGRT` Orientation Offset `1`). Verify on real screen: if upside-down, change to `270`; if garbled or unrotated preferred, set to `0`.
3. **USB port mapping (Handoff to Track 2/3):** `UTBDefault.kext` is enabled for initial bringup. Notice `DSDT.dsl` L8760–8826 defines `FCAM`/`IRCM` children under `XHCI.RHUB.HS03` (where `TOSHIBA Web Camera 04F2:B7A3` sits), and `USB\VID_1A86&PID_FE00` (magnetic keyboard/mouse) sits on `HS05`, Xbox gamepad `045E:028E` on `HS07`. Replace `UTBDefault.kext` with a Windows-generated custom `UTBMap.kext` (`MacBookPro16,2`) for full USB2/USB3 stability, and verify webcam enumeration under macOS.
4. **Type-C after Windows dual-boot:** If USB-C/USB4 ports fail to enumerate after rebooting from Windows, enable `SSDT-TDM0-FWCM.aml` in `config.plist`.
5. **GPU / Audio / Wi-Fi / I2C Touchscreen (Handoff to Tracks 2 & 3):** Track 1 intentionally omits GPU acceleration (`MeowXE3`), Wi-Fi (`8086:E440` BE201), Audio (`8086:E428` / ALC245 / SoundWire), and `VoodooI2C` (`NVTK0603` on `I2C0`) so base installation boots cleanly without kext conflicts.
6. **SMBIOS Serials:** Replace placeholder `SystemSerialNumber`, `MLB`, `SystemUUID`, and `ROM` in `EFI\OC\config.plist` via GenSMBIOS (`MacBookPro16,2`) before signing in to Apple services.
