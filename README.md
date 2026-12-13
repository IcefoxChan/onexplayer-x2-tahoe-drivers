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
| **CPU / Boot** | Intel Arc G3 (Panther Lake 14C, `0x000C06C2`) | ✅ **Verified booting Tahoe 26.7.3**; OpenCanopy (OpenCore 1.0.8, GoldenGate theme) picker; Windows boot fixed | OpenCore 1.0.8 + Comet Lake spoof + 4 DSDT module-level patches + 7 custom SSDTs (`acpi/`, `EFI-TEMPLATE/`) |
| **NVMe SSD** | Phison E27T (`1987:5027`) | ✅ **Verified** | Native + `NVMeFix 1.1.3` |
| **Audio** | Intel PTL `8086:E428` + Realtek **ALC245** (`10EC:0245`) + `RT1318` | ✅ **Speakers verified on Tahoe 26.7.3!** | `SimpleHDA 1.0.3` + `AppleALC 1.9.8` (`device-id=51CA`, `alcid=12`, SSV sealed) + native `0xE428`/Layout 14 patch (`patches/audio-alc245-e428/`) |
| **GPU & Display** | **Intel Arc B370** (8086:B081, Xe3 Display 30.00) + HSX0A23 1600x2560 @ 120Hz portrait eDP | ✅ **MeowXE3 1.0.21 running on the device** (MeowXE3.kext 1.0.21 UUID 3CB31D5C, Accel 1.0.18, AGDC 1.0.15, MeowXE3Boot 1.0.1 in OpenCore); 270° rotation, HiDPI 2x modes (1920x1200 @ 2x desktop, 1280x800 @ 2x login window), Intel VideoToolbox HW decode, strict-sandbox NVMTLDriver | Patched cuadra8998/MeowXE3: base patches in build-kits/b370-gpu/, 1.0.17 unified in patches/meowxe3-unified/, 1.0.18 (MOVNTI, GGTT direct scan-out, GOP logo, HW decode, X2 Clean Mic) in patches/meowxe3-1.0.18/, **1.0.19-1.0.21** (GOP logo PTE fix, 0125 HiDPI, JOJ-43 display sleep/wake pipe fix, Retina-only modes; JOJ-40/41/42/44 NVMTLDriver sandbox, UI-hitch and YouTube Shorts fixes) in patches/meowxe3-1.0.21/ |
| **Wi-Fi 7** | **Intel Wi-Fi 7 BE201** (`8086:E440` / `00E4`, CNVio3 SC + FM) | ✅ **Running on the device** (AirportItlwm 2.4.0 E440 build from CI, UUID 20A07967, injected by OpenCore): en0 associated, 802.11ax, 5 GHz ch 153 / 80 MHz, RSSI -57 dBm, Tx 324 Mbps, WPA2 (2026-12-13). Wi-Fi 7 / 320 MHz / MLO not exercised (11ax AP) | Patched `Ersiter/Eric-AirportItlwm` with SC CSR/PRPH deltas, embedded PNVM TLV 74, Core 106–109 native MLD (`RLC v3`, `MAC_PM v3`, `115` ch, `SEC_KEY v1`), embedded `iwlwifi-sc-a0-fm-c0-c106.ucode` (`build-kits/wifi-be201-e440/`) |
| **PCIe Bluetooth** | **Intel Scorpius Peak PCIe BT** (8086:E476 / 000E, Class 0x0d1100) | ✅ **Working and boot-persistent** (verified on device: State On, address 9C:97:1B:9B:82:63, BLE scan receiving events; pairing/audio soak not yet tested) | Original XNU PCIe DMA/MSI-X kext (IntelPCIeBluetoothTransport, loaded from the approved AuxKC) + ibt-00a0-0291 firmware in /Library/Application Support/IntelPCIeBT/firmware + btintel-vhcid (IOUSBHostControllerInterface VHCI, LaunchDaemon com.oxpx2.btintel-vhcid) + BlueToolFixup 2.7.2 in OpenCore (build-kits/bt-pcie-e476/, section 6 of its README) |
| **Input & Touch** | Magnetic keyboard/touchpad (K2445; USB 1A86:1305 path), Built-in Xbox 360 (045E:028E), Novatek I2C touchscreen (NVTK0603 on E478 + INTC10BC GPI3 Pin 30) | ✅ Touchscreen, magnetic keyboard/touchpad and Xbox pad are in use on the device (confirmed by the owner; no automated test in this repo). Touchpad tap-to-click is a user default (enabled via defaults), not a driver feature | VoodooI2C 2.9.1 + VoodooI2CHID + Panther Lake VoodooI2C/VoodooGPIO (INTC10BC 264-pin, 3-bit PAD_OWN) patches (patches/i2c-gpio-pantherlake/) |
| **CardReader / Cam** | Realtek RTS525A (`10EC:525A`) / USB UVC Camera (`04F2:B7A3`) | ✅ Supported | `RealtekCardReader 0.9.8` + native UVC |
| **Sleep (S0ix)** | Modern Standby only (no ACPI S3) | ❌ Unsupported | Disable sleep via `pmset -a sleep 0 standby 0 autopoweroff 0 powernap 0 disablesleep 1` |


## Current Status Snapshot / 当前状态快照 (2026-12-13)

- **PCIe Bluetooth (8086:E476) works and survives reboots.** The kext lives in the approved AuxKC, firmware in the permanent path above, and the VHCI daemon is started by a LaunchDaemon (RunAtLoad + KeepAlive). Verified live under launchd: State On, address 9C:97:1B:9B:82:63. Fix commit 517e221 (bluetoothd acceptance of the virtual controller); install steps: build-kits/bt-pcie-e476/ROUTE-C-README.md section 6 and install-persistent.sh. Not yet verified: pairing/A2DP/SCO soak, sleep/wake, and a cold-boot firmware upload from the permanent directory.
- **MeowXE3 1.0.21 is what runs on the device (2026-12-13)**: MeowXE3.kext 1.0.21 (3CB31D5C), MeowXE3Accel 1.0.18, MeowXE3AGDC 1.0.15, MeowXE3Boot 1.0.1, NVMTLDriver 1.0.19-joj40-42 + JOJ-44. On top of 1.0.18: 0121b GOP logo from the GOP's own GGTT PTEs (1.0.19), 0125 HiDPI panel size / Retina flags and the JOJ-43 display sleep/wake pipe fix (1.0.20), Retina-only programmed modes so the 2x modes show in the default list (1.0.21); NVMTLDriver strict sandbox (JOJ-40), descriptor-pool / shared cache UI-hitch fixes (JOJ-41/42), YouTube Shorts zero-copy + decoder linger (JOJ-44); login window pinned to 1280x800 @ 2x. Details: [patches/meowxe3-1.0.21/](patches/meowxe3-1.0.21/README.md). History: 1.0.16 (CI build of dd4b221) added ad-hoc signing of the GPUBundles Mach-O (Photos.app / AMFI fix).
- **MeowXE3 unified build (1.0.17, 2026-12-13, superseded by 1.0.18-1.0.21 and installed through them)**: one NVMTLDriver with the sandbox-storm fix and fc prune, zero-copy video planes and Safari WebGL Option A, plus Zink Phase 2; kernel 1.0.17 with S4 wake, external display hot-plug/mirror, HiDPI 0119, the logout-hang watchdog and the extended desktop (second head). Details: [patches/meowxe3-unified/](patches/meowxe3-unified/README.md).
- **MeowXE3 1.0.18 unified (2026-12-13)**: the 1.0.17 unified build plus MOVNTI non-temporal scan-out copies (270 deg rotation 6.9-11.5 ms -> 1.75-2.5 ms per frame), opt-in GGTT direct scan-out, the 0121 GOP Apple-logo preserve, Intel hardware video decode through VideoToolbox (H.264/HEVC/AV1/VP9 via Mesa 26.3.0 Vulkan Video) and the X2 Clean Mic RNNoise denoiser. Details: [patches/meowxe3-1.0.18/](patches/meowxe3-1.0.18/README.md).
- **Wi-Fi 7 BE201 runs on bare metal**: AirportItlwm 2.4.0 (E440 CI build, matches IOPCIMatch 0xe4408086, firmware iwlwifi-sc-a0-fm-c0-c106) is the X2's only network link (en0): 802.11ax 5 GHz ch 153/80 MHz, -57 dBm, Tx 324 Mbps. Not yet tested: a Wi-Fi 7 / 6 GHz / 320 MHz / MLO access point, sleep/wake.
- **X2 Clean Mic (RNNoise mic denoise) works live (2026-12-13)**: LaunchAgent local.x2.micdenoise runs /usr/local/bin/x2-mic-denoise (Built-in Input -> RNNoise -> X2 Clean Mic) and X2 Clean Mic is the default input. tccd cannot show the Microphone prompt on this configuration ("Policy disallows prompt"), so the grant is written into the user TCC.db (see the mic-denoise README). Measured: quiet room Built-in Input -72 dBFS RMS -> X2 Clean Mic -101 dBFS; speech from the speakers on X2 Clean Mic -15 dBFS RMS. Details: [patches/meowxe3-1.0.18/mic-denoise/](patches/meowxe3-1.0.18/mic-denoise/README.md).
- **Input**: Novatek touchscreen (NVTK0603), magnetic keyboard/touchpad (K2445) in use on the device.
- **K2445 hot-plug / shutdown panic fixed (2026-12-13)**: re-enumerating the magnetic keyboard/touchpad or restarting panicked in IOHIDDevice::didTerminate (VoodooI2C touchpad driver misdispatched into IOHIDFamily code). Fix = VoodooInput 1.1.12 + VoodooI2CHID dispatch overrides + new Lilu plugin HIDTerminateFix 1.0.1 (load right after Lilu). Verified: K2445 re-enumeration x2 and unassisted restarts with 0 panics. Display sleep/wake not re-tested yet. Details: [patches/k2445-reenum-terminate-panic/](patches/k2445-reenum-terminate-panic/README.md).
- **Boot**: OpenCanopy 1.0.8 picker (PickerMode External, GoldenGate). Windows boot repaired with PlatformInfo UpdateSMBIOSMode = Custom plus Kernel Quirks CustomSMBIOSGuid = true (EFI-TEMPLATE/OC/config.plist carries both settings; the template itself still uses the Builtin picker and does not ship OpenCanopy).
- Still open: sleep (S0ix unsupported); YouTube Shorts edge blocks / half-rendered widgets; Wi-Fi 7-specific features (6 GHz / 320 MHz / MLO) untested.

---

## Repository Layout / 仓库结构

```text
.
├── .github/workflows/
│   ├── 01-build-b370-gpu.yml          # Cloud build: Patched MeowXE3 (B370 + 270° rotation + HiDPI; CI at 1.0.16, device runs 1.0.21)
│   ├── 02-build-wifi-e440.yml         # Cloud build: AirportItlwm-Tahoe-E440.kext (BE201 Wi-Fi 7)
│   └── 03-build-bt-e476.yml           # Cloud build: IntelPCIeBluetoothTransport.kext + btintel-ctl + btintel-vhcid
├── EFI-TEMPLATE/                      # Sanitized OpenCore 1.0.8 config.plist (generate own SMBIOS!) + compiled SSDTs
├── acpi/                              # Custom ONEXPLAYER X2 Panther Lake SSDT .dsl sources
├── build-kits/
│   ├── b370-gpu/                      # 6 verified B370/Xe3/270° rotation patches + HSX0A23 EDID override
│   ├── wifi-be201-e440/               # Complete Eric-AirportItlwm E440 Core 106 patch + diagnostic script
│   └── bt-pcie-e476/                  # XNU PCIe BT kext + CLI + VHCI daemon + firmware + install-persistent.sh (LaunchDaemon)
├── patches/
│   ├── audio-alc245-e428/             # AppleALC Panther Lake 0xE428 + ALC245 Layout 14 patch
│   ├── i2c-gpio-pantherlake/          # VoodooI2C (E450/E478-E47B) & VoodooGPIO (INTC10BC) patches
│   ├── voodoo-input-shutdown-panic/   # VoodooInput 1.1.8: no manual child stop/detach (didTerminate panic)
│   ├── k2445-reenum-terminate-panic/  # VoodooInput 1.1.12 + VoodooI2CHID dispatch fix + HIDTerminateFix 1.0.1 (K2445 hot-plug/shutdown panic)
│   ├── meowxe3-unified/               # 2026-12-13 unified MeowXE3 userspace + kernel patches, 16:10 override, install/rollback
│   ├── meowxe3-1.0.18/                # 1.0.18: MOVNTI + GGTT direct scan-out, 0121 GOP logo, VideoToolbox HW decode, X2 Clean Mic
│   └── meowxe3-1.0.21/                # 1.0.19-1.0.21 (live): GOP PTE fix, 0125 HiDPI, JOJ-43 sleep/wake pipe, Retina-only modes, JOJ-40/41/42/44 NVMTLDriver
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

## Audio: X2 Harman Speaker + AEC3 + DTLN-aec + RNNoise (v3, 2026-12-13)
Working: **X2 Harman Speaker** is output-only and **X2 Clean Mic** input-only in Sound Settings (hidden single-direction twins in the same HAL plug-in carry the loopback). Playback EQ/DRC/-1 dBFS limiter with a drift-locked resampler (0 slips, 0 reanchors); capture WebRTC AEC3 -> DTLN-aec 128 (ONNX Runtime) -> RNNoise: speech-playback echo -24 -> -76 dBFS at 0.45 and -16 -> -63 dBFS at 0.70, idle floor -43 -> -74 dBFS, 0 underruns. See patches/x2-unified-audio/README.md.
