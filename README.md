# ONEXPLAYER X2 (Intel Panther Lake / Arc B370) — macOS 26 Tahoe Open-Source Bring-Up & Driver Suite

[![Build B370 GPU + 270°](https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers/actions/workflows/01-build-b370-gpu.yml/badge.svg)](https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers/actions/workflows/01-build-b370-gpu.yml)
[![Build Wi-Fi 7 BE201 E440](https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers/actions/workflows/02-build-wifi-e440.yml/badge.svg)](https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers/actions/workflows/02-build-wifi-e440.yml)
[![Build PCIe BT E476](https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers/actions/workflows/03-build-bt-e476.yml/badge.svg)](https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers/actions/workflows/03-build-bt-e476.yml)

**English** / **简体中文**

Open-source Hackintosh EFI template, Panther Lake ACPI patches, custom macOS 26 Tahoe (`x86_64`) kernel drivers, and automated `macos-15` GitHub Actions cloud build pipelines for the **ONEXPLAYER X2** (Intel Panther Lake / Arc G3 14-core / Intel Arc B370 Xe3 iGPU).

本项目整理了 **壹号本 ONEXPLAYER X2（Intel Panther Lake 14 核 / Arc B370 Xe3 核显）** 运行 **macOS 26.7.3 Tahoe** 的完整开源适配方案、定制 ACPI 补丁、全套内核驱动补丁以及免费 GitHub Actions `macos-15` 云端自动编译流。

---

## Hardware Matrix / 本机硬件适配现状

| Subsystem | Hardware / PCI / ACPI ID | Status | Solution / Location |
|---|---|---|---|
| **CPU / Boot** | Intel Arc G3 (Panther Lake 14C, `0x000C06C2`) | ✅ **Verified booting Tahoe 26.7.3** | OpenCore 1.0.8 + Comet Lake spoof + 4 DSDT module-level patches + 7 custom SSDTs (`acpi/`, `EFI-TEMPLATE/`) |
| **NVMe SSD** | Phison E27T (`1987:5027`) | ✅ **Verified** | Native + `NVMeFix 1.1.3` |
| **Audio** | Intel PTL `8086:E428` + Realtek **ALC245** (`10EC:0245`) + `RT1318` | ✅ **Speakers verified on Tahoe 26.7.3!** | `SimpleHDA 1.0.3` + `AppleALC 1.9.8` (`device-id=51CA`, `alcid=12`, SSV sealed) + native `0xE428`/Layout 14 patch (`patches/audio-alc245-e428/`) |
| **GPU & Display** | **Intel Arc B370** (`8086:B081`, Xe3 Display 30.00) + `HSX0A23` `1600×2560 @ 120Hz` portrait eDP | 🔨 **Cloud-built & verified (`MeowXE3-1.0.14-b370`) — ready for bare-metal test** | Patched `cuadra8998/MeowXE3`: `i915/xe3lpd_dmc.bin`, Display 30.00 safe-display guard, sleepable SRCU, `idr_preload` fix, `1600×2560` DSM GOP guard, DDC EDID, **270° L1-tiled WC scanout rotation** (`build-kits/b370-gpu/`) |
| **Wi-Fi 7** | **Intel Wi-Fi 7 BE201** (`8086:E440` / `00E4`, CNVio3 SC + FM) | 🔨 **Cloud-built (`AirportItlwm-Tahoe-E440.kext`) — ready for bare-metal test** | Patched `Ersiter/Eric-AirportItlwm` with SC CSR/PRPH deltas, embedded PNVM TLV 74, Core 106–109 native MLD (`RLC v3`, `MAC_PM v3`, `115` ch, `SEC_KEY v1`), embedded `iwlwifi-sc-a0-fm-c0-c106.ucode` (`build-kits/wifi-be201-e440/`) |
| **PCIe Bluetooth** | **Intel Scorpius Peak PCIe BT** (`8086:E476` / `000E`, Class `0x0d1100`) | 🔨 **Cloud-built (`IntelPCIeBluetoothTransport.kext` + `btintel-ctl` + `btintel-vhcid`) — ready for test** | Original XNU PCIe DMA/MSI-X driver + 3-stage `ibt-00a0-0291-*` loader + public Apple `IOUSBHostControllerInterface` VHCI daemon + `BlueToolFixup 2.7.2` (`build-kits/bt-pcie-e476/`) |
| **Input & Touch** | Magnetic USB Keyboard/Touchpad (`1A86:1305`), Built-in Xbox 360 (`045E:028E`), Novatek I2C Touch (`NVTK0603` on `E478` + `INTC10BC` GPI3 Pin 30) | ✅ Keyboard / Xbox native · 🔨 Touchpad & I2C patches ready | `VoodooI2C 2.9.1 + VoodooI2CHID` for USB Precision Touchpad + Panther Lake `VoodooI2C`/`VoodooGPIO` (`INTC10BC` 264-pin, 3-bit PAD_OWN) patches (`patches/i2c-gpio-pantherlake/`) |
| **CardReader / Cam** | Realtek RTS525A (`10EC:525A`) / USB UVC Camera (`04F2:B7A3`) | ✅ Supported | `RealtekCardReader 0.9.8` + native UVC |
| **Sleep (S0ix)** | Modern Standby only (no ACPI S3) | ❌ Unsupported | Disable sleep via `pmset -a sleep 0 standby 0 autopoweroff 0 powernap 0 disablesleep 1` |

---

## Repository Layout / 仓库结构

```text
.
├── .github/workflows/
│   ├── 01-build-b370-gpu.yml          # Cloud build: Patched MeowXE3-1.0.14-b370 (B370 + 270° rotation)
│   ├── 02-build-wifi-e440.yml         # Cloud build: AirportItlwm-Tahoe-E440.kext (BE201 Wi-Fi 7)
│   └── 03-build-bt-e476.yml           # Cloud build: IntelPCIeBluetoothTransport.kext + btintel-ctl + btintel-vhcid
├── EFI-TEMPLATE/                      # Sanitized OpenCore 1.0.8 config.plist (generate own SMBIOS!) + compiled SSDTs
├── acpi/                              # Custom ONEXPLAYER X2 Panther Lake SSDT .dsl sources
├── build-kits/
│   ├── b370-gpu/                      # 6 verified B370/Xe3/270° rotation patches + HSX0A23 EDID override
│   ├── wifi-be201-e440/               # Complete Eric-AirportItlwm E440 Core 106 patch + diagnostic script
│   └── bt-pcie-e476/                  # Full XNU PCIe BT kext + CLI + VHCI daemon + official firmware
├── patches/
│   ├── audio-alc245-e428/             # AppleALC Panther Lake 0xE428 + ALC245 Layout 14 patch
│   └── i2c-gpio-pantherlake/          # VoodooI2C (E450/E478-E47B) & VoodooGPIO (INTC10BC) patches
├── scripts/
│   ├── download-tahoe.ps1             # Pure PowerShell macOS 26 Tahoe Recovery & FullInstaller downloader
│   └── test-all-tahoe.sh              # Unified safe staged macOS bring-up & log collection script
└── docs/                              # Deep-dive engineering reports (Tracks 1–5)
```

---

## Important Safety Notes / 使用前必读

1. **Generate your own SMBIOS**: `EFI-TEMPLATE/OC/config.plist` intentionally uses placeholder serials (`REPLACE_WITH_GENSMBIOS_*`). Always generate unique `MacBookPro16,2` values with GenSMBIOS before signing in to Apple services.
2. **Always keep `NullMothSafe.efi` in OpenCore Tools** and test GPU drivers with one-shot `nullmoth-gpu-once=1` before making activation permanent.
3. **BIOS settings**: Disable **Secure Boot** and keep **VT-d Disabled** (keeps MADT in classic Type-0 LAPIC mode without DMAR). Keep `Display Policy` at its default `Left Rotation`.

---

## Credits & Upstream Projects / 致谢

This project builds on extraordinary work from the open-source Hackintosh & Linux communities:
- [Acidanthera](https://github.com/acidanthera) (`OpenCorePkg`, `Lilu`, `VirtualSMC`, `AppleALC`, `BrcmPatchRAM`, `MacKernelSDK`)
- [cuadra8998/MeowXE3](https://github.com/cuadra8998/MeowXE3), [nullmoth/nvidia-macos-driver](https://github.com/nullmoth/nvidia-macos-driver), [ericek111/vibe-nullmoth-xe3-qemu](https://github.com/ericek111/vibe-nullmoth-xe3-qemu), [watchthelight-labs/WTLIntelGfx](https://github.com/watchthelight-labs/WTLIntelGfx), [yusufklncc/intel-gpu-macos-driver](https://github.com/yusufklncc/intel-gpu-macos-driver)
- [lems-hardware/lhl-hackintosh-docs](https://github.com/lems-hardware/lhl-hackintosh-docs) & [yangyishuo1124/Mubai-s-Hackintosh-Logs](https://github.com/yangyishuo1124/Mubai-s-Hackintosh-Logs) (Panther Lake real-hardware pioneering research)
- [Ersiter/Eric-AirportItlwm](https://github.com/Ersiter/Eric-AirportItlwm) & [OpenIntelWireless/itlwm](https://github.com/OpenIntelWireless/itlwm)
- [laobamac/SimpleHDA](https://github.com/laobamac/SimpleHDA), [VoodooI2C](https://github.com/VoodooI2C/VoodooI2C), [corpnewt/UnPlugged](https://github.com/corpnewt/UnPlugged)
- Linux `iwlwifi`, `btintel_pcie`, `xe`/`i915`, `pinctrl-intel`, and `linux-firmware` contributors

## License

Original glue scripts, ACPI SSDTs, and PCIe Bluetooth transport code are provided for educational/research use; patches targeting upstream GPL/BSD/PolyForm projects remain under their respective upstream licenses. No Apple proprietary binaries are redistributed in this repository.