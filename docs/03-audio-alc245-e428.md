# Track 3 Report: ONEXPLAYER X2 Audio (`8086:E428` + Realtek `ALC245`) on macOS 26 Tahoe

**Target Platform:** ONE-NETBOOK `ONEXPLAYER X2` (Board `1002-B`, BIOS `4.08`, Intel Panther Lake)  
**Target OS:** macOS 26 Tahoe (`x86_64`, Darwin 25)  
**Audit Date:** 2026-12-12  
**Exclusive Deliverable Directory:** `C:\Users\CHEN\Documents\ONEXPLAYER-X2-Hackintosh\tracks\03-audio-alc245\`

---

## 1. Executive Summary

| Component / Finding | Verified Result |
|---|---|
| **Audio Controller** | Intel Panther Lake SST/HDA Controller: `PCI\VEN_8086&DEV_E428&SUBSYS_16021F75&REV_01`, PCI Class `0x040100` (`CC_040100`) |
| **PCI / ACPI Path** | `PciRoot(0x0)/Pci(0x1F,0x3)` (`Bus 0, Dev 31, Func 3`, `0x1F0003`) / `\_SB.PC00.HDAS` |
| **Audio Codec** | Realtek **ALC245**: `INTELAUDIO\FUNC_01&VEN_10EC&DEV_0245&SUBSYS_1F751602&REV_1000` (`0x10EC0245`, dec `283902533`) |
| **HDA vs. SoundWire / DMIC** | **Pure HDA link** for all speakers, headphones, and microphones. **Zero** SoundWire slave amps/codecs enumerated; **zero** Intel SST PDM DMICs in ACPI `NHLT`. Internal mic is wired directly to **ALC245 Pin `0x12`** (supported on macOS!). |
| **Hidden Smart Amp Caveat** | Windows `RTAIODAT.DAT` Blob `#2477` (`1F75_1602`) + live registry (`RTKAMPI=1`, `SmartAmpCMD`) reveal a **Realtek RT1318 (`0x1318`)** amp script behind ALC245's internal NID `0x20` COEF I2C bridge (7-bit slave `0x10`), tuned for 8 Ω speakers (`C1R0` 4.8–11.2 Ω). See §2.4 for cold-boot vs. warm-reboot diagnostics. |
| **Upstream `AppleALC` 1.9.8** | `0xE428` (`58408`) is **MISSING** from `Resources/Controllers.plist` (commit `ff01db21`). Workaround proven on real Panther Lake `8086:E428` hardware: spoof `device-id = <CA510000>` (`0x51CA`, Raptor Lake) in `DeviceProperties`, OR build `AppleALC` with our `applealc-ptl-e428.patch`. |
| **Best Stock Layout-ID** | **`alcid=12`** (`layout-id = <0C000000>`): matches `0x17` speaker / `0x21` HP / `0x12` internal mic / `0x19` headset mic. Fallback: `alcid=11` (if speakers are on `0x14`). Custom patched layout: **`layout-id = 14`** (explicit `0x12` DMIC + `0x14` NC + exact `0x21` green jack). |
| **macOS 26 Tahoe `AppleHDA`** | Apple removed `AppleHDA.kext` in macOS 26 Tahoe DP2+. **Recommended solution:** `laobamac/SimpleHDA` v1.0.3 (pure OpenCore+Lilu injection, no root patching, SSV stays sealed). **Root-patch alternatives:** `kgp-macPro/OCLP-CustoMac` v3.0.3 or `Mirone/MyKextInstaller` v1.9.1. |

---

## 2. Hardware Forensic Analysis (`1F75:1602`)

### 2.1 PCI Controller & ACPI Topology

Verified from `hardware-dump\pci-topology.json` (lines 191–199) and live Windows PnP device properties:

- **Instance ID:** `PCI\VEN_8086&DEV_E428&SUBSYS_16021F75&REV_01\3&11583659&0&FB`
- **Hardware IDs:** `PCI\VEN_8086&DEV_E428&SUBSYS_16021F75&REV_01`, `PCI\VEN_8086&DEV_E428&CC_040100`
- **PCI Location:** Bus `0`, Device `31` (`0x1F`), Function `3` (`0x3`) — OpenCore path **`PciRoot(0x0)/Pci(0x1F,0x3)`**
- **ACPI Path:** `\_SB.PC00.HDAS` (`AppleALC` automatically renames `HDAS` → `HDEF` at runtime via `WIOKit::renameDevice` in `AppleALC/kern_alc.cpp`)
- **PCI Class Code Note:** `0x040100` (Multimedia audio controller, Intel cAVS/SST mode) rather than `0x040300`. Both `lems-hardware` (`8086:E428`) and `Mubai` (`8086:E328`) verified that macOS `AppleHDAController.kext` matches both `0x040100` and `0x040300` natively—**no `class-code` spoof is required**.

### 2.2 SoundWire, Intel SST, and ACPI `NHLT` Audit

To verify whether speakers or microphones depend on unsupported Intel SoundWire or SST DMIC links, we audited:

1. **ACPI `NHLT` table** (read directly via Win32 `GetSystemFirmwareTable('ACPI', 'NHLT')`, 1,339 bytes, `OEM=ALASKA`, `Table=A M I`):
   - `EndpointCount = 2`:
     - `Endpoint[0]`: `LinkType=3 (SSP/I2S)`, `Inst=0`, `VID=0x8086`, `DID=0xAE30`, `Dir=0 (Render)`, `VBus=2` → Bluetooth HFP/SCO audio offload
     - `Endpoint[1]`: `LinkType=3 (SSP/I2S)`, `Inst=0`, `VID=0x8086`, `DID=0xAE30`, `Dir=1 (Capture)`, `VBus=2` → Bluetooth HFP/SCO audio offload
   - **Zero PDM/DMIC endpoints (`LinkType=2`)** — the built-in microphone is **NOT** an Intel SST DMIC.
   - **Zero SoundWire endpoints (`LinkType=5`)** and **zero I2S/SSP speaker-amp endpoints** in `NHLT`.
2. **Windows PnP & Registry (`acpi-hid-audio.json` + `HKLM\SYSTEM\CurrentControlSet\Enum`)**:
   - Intel SST enumerates generic Panther Lake host stubs (`SDW_CTLR_DEV_E428&VEN_8086&DEV_0333`, `LINKTYPE_05&DEV_AE35`, `LINKTYPE_03&DEV_AE30/AE33`, `LINKTYPE_06&DEV_AE50`), **but `Enum\SOUNDWIRE` does not exist and zero SoundWire slave devices (no RT711/RT721/RT1316-SDW/CS42L45/CS35L56) are present**.
   - Every active Windows `MMDevices` endpoint (`Speakers`, `Headphones`, `Microphone`, `Stereo Mix`) binds exclusively to **`INTELAUDIO\FUNC_01&VEN_10EC&DEV_0245&SUBSYS_1F751602&REV_1000`**.
3. **Dumped ACPI AML Audit (`hardware-dump\acpi\`)**:
   - `DSDT.aml`: Six `10EC1308` (`HDC1`) nodes under `I2C0`–`I2C5` are AMI Panther Lake reference-BIOS template nodes gated by `_STA` (all disabled in Windows PnP).
   - `SSDP.aml` (`I2C_DEVT`): `ACPI\10EC5280` on `I2C1` (`SPBA`) is the **Bosch accelerometer/IMU** (BMI260 mislabeled as `10EC5280`), not an audio codec.
   - `SSD1.aml` (`MiCaTabl`): `MAX96724` is a MIPI camera serializer/deserializer, not a MAX983xx audio amplifier.

### 2.3 Verified Endpoint & ALC245 Pin Routing

From live CoreAudio `IDeviceTopology` / `IKsJackDescription` queries, Windows registry (`Settings\Drv9632_DevType_0245_SS1f751602`), and cross-referenced Linux HDA codec dumps for the identical ONE-NETBOOK Panther Lake `1002-B` / `1F75:1602` ALC245 platform (`ZeroSegFault/CachyOS-OneXPlayer3`):

| Function | Windows Endpoint / Registry Evidence | ALC245 Pin NID | Codec Path (`Platforms12.xml`) | Jack / Hardware Properties |
|---|---|---|---|---|
| **Internal Speakers** | `Speakers (Realtek(R) Audio)`, `\rearlineoutwavesst`, `GeoLoc=14` Internal, `PortConn=1` Fixed, Stereo `0x3` | **`0x17`** (dec `23`) | `Pin 0x17 ← DAC 0x03` | Integrated stereo (8 Ω / 1 W per side), EAPD `0x02` required |
| **3.5mm Headphones** | `Headphones (Realtek(R) Audio)`, `\rearlineoutwavesst3`, `GeoLoc=4` Right, `Color=0x00FF00` Green, `ConnType=1` 1/8", `JackCaps=0x1` JD | **`0x21`** (dec `33`) | `Pin 0x21 ← DAC 0x02` | Right-side 3.5mm jack, Green, presence-detect supported, EAPD `0x02` |
| **Internal Microphone** | `Microphone (Realtek(R) Audio)`, `\rtmicinwave`, `GeoLoc=14` Internal, `ConnType=6` Digital, `Pin12 = 01 00 00 00` | **`0x12`** (dec `18`) | `ADC 0x08 ← Mux 0x23 ← Pin 0x12` | Digital mic wired to ALC245 HDA codec (works natively in AppleHDA!) |
| **3.5mm Headset Mic** | `Vol0/1_FrontMicInGreenWave` in `Drv9632_DevType_0245_SS1f751602` | **`0x19`** (dec `25`) | `ADC 0x09 ← Mux 0x22 ← Pin 0x19` | 3.5mm TRRS combo jack mic (mapped as `LineIn` with `MuteGPIO=0x50010019`) |

> **Harman AudioEFX Note:** `oem13.inf` (`HDX_WhiteExt_Harman_RTK.inf`) only registers Windows user-mode software APO CLSIDs (`HARMAN_RenSFX/MFX/EFX`, `RealtekAPO`). It does not indicate separate speaker DSP hardware on PCI/I2C/SoundWire.

### 2.4 Critical Smart-Amp Caveat: Hidden Realtek `RT1318` Behind ALC245 COEF Bridge

Deep inspection of the ONEXPLAYER X2 Windows driver store (`C:\Windows\System32\DriverStore\FileRepository\hdxsstwhite.inf_amd64_96a2eb698eedccce\RTAIODAT.DAT`, referenced by `alc245-registry.json` `AIODatTableIndex = 2477`) and live registry revealed an important hardware nuance that must be watched during macOS bring-up:

1. **Direct decode of `RTAIODAT.DAT` Blob `#2477` (`name='1F75_1602'`, 6,308 bytes):**
   - Contains a single `RTKAMPI` modern smart-amp script (`VID=0x10EC`, **`AmpType=0x1318` [Realtek ALC1318/RT1318]**, `Variant=0x0002`, `AmpCount=1`, 8-bit I2C slave **`0x20`** = 7-bit **`0x10`**) accessed via **ALC245's internal vendor COEF I2C bridge on NID `0x20`** (`COEF 0x24` slave, `0x25` reg_hi, `0x26` reg_lo, `0x27/0x28` wdata, `0x29` ctrl, `0x2A/0x2B` rdata).
   - `C1R0` calibration window record (`op=0x80`, `reg=0x70307030`) encodes **4.8 Ω – 11.2 Ω** (`0x30` = 4.8 Ω, `0x70` = 11.2 Ω), matching the ONEXPLAYER X2's **8 Ω / 1 W** stereo speakers.
   - Contains `INIT` (326 register writes + one `100 ms` delay), `PWON` (10 writes: `0xEA00=0x43`, `0xC121=0x0B`, `0xF102..0xF10B`), and `PWOF` (10 writes).
   - Live Windows registry corroborates `RTKAMPInfo\RTKAMPI = 1`, `HKLM\SOFTWARE\Realtek\SmartAmpCMD` (`UNMUTE=1`, `POWERON=0`), `Settings\Drv9632_DevType_0245_SS1f751602\RtkSmartAmpCMD_Retry = 1`, and `WhDbgInfo` entries `CWhDePop::RtkSmartAmpCMD_Post,sac==eINIT`.
   - On the AMD OneXPlayer 2 Pro (which shares the exact same `1F75:1602` SSID and `HDXSSTWHITE.inf`), Linux users confirmed (`AcidApple1996/onexplayer2pro-linux`, `fortime2024`) that internal speakers on `0x17` were **silent on cold boot** (working only after warm-reboot from Windows) until this exact NID `0x20` COEF I2C sequence was replayed to slave `0x10`.
2. **Counter-evidence on Panther Lake `1002-B` (`ONEXPLAYER 3`, also `1F75:1602`):**
   - On the sister Panther Lake `1002-B` handheld (`ZeroSegFault/CachyOS-OneXPlayer3`, `modules/70-audio.sh`), Linux speakers on ALC245 Pin `0x17` worked via plain `snd_hda_codec_alc269` without an RT1318 quirk (only requiring ALSA/PipeWire unmute). Also note that ONEXPLAYER X2's registry records `SettingsEx\ClassD_offset_L = 339`, `ClassD_offset_R = 573`, and `RSA0_R0_L/R = 0`.
3. **Practical Impact on macOS:**
   - **Headphones (`0x21`) and Internal Mic (`0x12`)** do **not** go through any external speaker amp and will work independently.
   - **Internal Speakers (`0x17`)**:
     - If Panther Lake BIOS `4.08` initializes the speaker amp (or drives analog speakers directly), **Layout 12 / Layout 14 will work on both cold and warm boots**.
     - If speakers **work after warm-rebooting from Windows into macOS, but are silent after a full cold power-on (or after macOS sleep/wake)**, that confirms an uninitialized `RT1318` behind ALC245 NID `0x20`. See **§5.4** for the exact `alc-verb` diagnostic probe and recovery test.
     - Note: We intentionally did **not** embed the 326-write `RT1318` I2C-bridge script blindly inside `PinConfigs.kext` `ConfigData`, because `AppleHDACodecGeneric` fires `ConfigData` verbs back-to-back without COEF `BUSY` polling or the required `100 ms` (`0x64`) delay, and without first confirming on live hardware whether `RT1318` responds at `0xF010`/`0xF012` on BIOS `4.08`.

---

## 3. Upstream `acidanthera/AppleALC` Audit & Panther Lake `0xE428` Patch

Audited against `acidanthera/AppleALC` `master` at commit `ff01db21749271916d44605503499ceaa61d94b2` (**v1.9.8**, released 2026-09-27).

### 3.1 `Resources/Controllers.plist` — `0xE428` Is Missing

- **`0xE428` (`58408` decimal) is NOT present** in `Resources/Controllers.plist`.
- The newest Intel entries currently in upstream `Controllers.plist` are:
  - `20936` (`0x51C8`): Alder Lake PCH-P HD Audio
  - `20938` (`0x51CA`): Raptor Lake-P/U/H cAVS Audio Controller
  - `31312` (`0x7A50`): 700 Series PCH HD Audio
  - `32592` (`0x7F50`): 800 Series PCH HD Audio
- **What `AppleALC`'s Intel controller patch does:**
  - `Find` (`DgAAvgIAAABIid8=`): `0E 00 00 BE 02 00 00 00 48 89 DF` (`mov esi, 2; mov rdi, rbx` before `IOPCIDevice::configRead16(0x02)` in `AppleHDAController`)
  - `Replace` (`DgAAuEijAADrBpA=`): `0E 00 00 B8 48 A3 00 00 EB 06 90` (`mov eax, 0x0000A348; jmp +6; nop` — forces `AppleHDAController` to see Cannon Lake `0xA348`, which Apple's driver supports natively).
- **Real-Hardware Panther Lake Proof (`lems-hardware` & `Mubai`):**
  - **`lems-hardware/lhl-hackintosh-docs` (Framework Laptop 13 Pro, Panther Lake `8086:E428` — exact same controller PCI ID as ONEXPLAYER X2):**
    - *Attempt 102:* Stock `AppleALC 1.9.8` renamed `HDAS` → `HDEF` but found no controller mod for `8086:E428`; `AppleHDAController` probe failed with no attached codec.
    - *Attempt 103:* Adding only `device-id = <CA510000>` (`8086:51CA`) at `PciRoot(0x0)/Pci(0x1F,0x3)` caused stock `AppleALC 1.9.8` to apply the `0x51CA` `AppleHDAController` patch; `AppleHDAController` attached, discovered the Realtek HDA codec, and speakers, microphone, wired headphones, volume/mute, and automatic jack switching all worked across reboots.
  - **`yangyishuo1124/Mubai-s-Hackintosh-Logs` (ASUS Vivobook S16, Panther Lake `8086:E328`):**
    - Confirmed the same `device-id = <CA510000>` fix on **macOS 26 Tahoe** using **`SimpleHDA` + `AppleALC 1.9.8`**, enumerating `IOHDACodecDevice` and `AppleHDADriver` cleanly without root patching.

### 3.2 `Resources/ALC245/Info.plist` & Existing Layouts

Upstream `AppleALC 1.9.8` ships three `ALC245` layouts (`CodecID = 581` / `0x10EC0245` = `283902533`):

| Layout ID | Speaker Pin → DAC | Headphone Pin → DAC | Internal Mic Path | External / Jack Mic Path | Fit for ONEXPLAYER X2 (`1F75:1602`) |
|---|---|---|---|---|---|
| **`11`** (Lenovo) | `0x14` → `0x02` | `0x21` → `0x03` | `0x12` → `0x23` → `0x08` | `0x19` → `0x22` → `0x09` | Fallback only (use if X2 speakers are wired to `0x14` instead of `0x17`) |
| **`12`** (Lenovo) | **`0x17` → `0x03`** | **`0x21` → `0x02`** | **`0x12` → `0x23` → `0x08`** | **`0x19` → `0x22` → `0x09`** | **Best stock layout for prebuilt `AppleALC 1.9.8` / `SimpleHDA 1.0.3`** |
| **`13`** (HP Omen) | `0x17` → `0x03` | `0x21` → `0x02` | `0x19` → `0x23` → `0x08` | `0x19` → `0x22` → `0x09` | Missing `0x12` internal mic path |
| **`14`** (**Our Patch**) | **`0x17` → `0x03`** | **`0x21` → `0x02`** | **`0x12` → `0x23` → `0x08`** | **`0x19` → `0x22` → `0x09`** | **Custom X2 layout** (explicit `0x12` DMIC `0x90A60130`, `0x14` NC `0x411111F0`, exact `0x21` right/green jack `0x04214020`, `WakeVerbReinit=true`) |

### 3.3 Summary of `applealc-ptl-e428.patch`

Our git patch (`tracks\03-audio-alc245\applealc-ptl-e428.patch`, validated cleanly against `acidanthera/AppleALC@ff01db21`) modifies three files:
1. `Resources/Controllers.plist`: Adds native `Device = 58408` (`0xE428`, Intel Panther Lake-H/U/P SST Audio Controller) with the verified `AppleHDAController` `0xA348` patch (`MinKernel = 19`), removing the need to spoof `device-id = <CA510000>`.
2. `Resources/ALC245/Info.plist`: Registers Layout `14` (`ONEXPLAYER X2 (1F75:1602)`) referencing `layout12.xml.zlib` and `Platforms12.xml.zlib`.
3. `Resources/PinConfigs.kext/Contents/Info.plist`: Adds `CodecID = 283902533`, `LayoutID = 14` with explicit pin-configuration verbs for `0x12`, `0x14` (disabled), `0x17` (+EAPD), `0x19`, and `0x21` (+EAPD), plus `WakeConfigData` (`01770C02 02170C02`) and `WakeVerbReinit = true`.

---

## 4. macOS 26 Tahoe `AppleHDA.kext` Removal & Restoration Solutions

Starting in **macOS 26 Tahoe Developer Beta 2**, Apple permanently deleted `/System/Library/Extensions/AppleHDA.kext` (every Intel Mac officially supported by Tahoe uses a T2 audio controller). Because `AppleALC.kext` patches `AppleHDA.kext` in memory rather than replacing it, analog HDA audio fails on Tahoe unless `AppleHDA` is restored.

### Comparison of Late-2026 macOS 26 Tahoe Audio Restoration Options

| Option | Mechanism | SIP / SSV Impact | Survives macOS Updates? | Required OpenCore Settings | Recommendation |
|---|---|---|---|---|---|
| **1. `laobamac/SimpleHDA` v1.0.3** *(downloaded in `prebuilt\`)* | Dynamically links & registers Apple's `AppleHDA` stack in kernel memory via OpenCore + Lilu (Darwin 25–27). Embeds `AppleALC 1.9.8` AND automatically cooperates with external `AppleALC.kext` if loaded before it. | **None!** No root patching; Sealed System Volume (SSV) remains intact; SIP can stay enabled. | **Yes** (pure EFI kext, persists across Tahoe point updates). | `Lilu >= 1.7.1`, `Kernel → Quirks → DisableLinkeditJettison = true`. Load order: `Lilu` → `AppleALC` → `SimpleHDA` (or `Lilu` → `SimpleHDA` alone). | **PRIMARY RECOMMENDED** (already verified on Panther Lake + Tahoe by Mubai) |
| **2. `kgp-macPro/OCLP-CustoMac` v3.0.3** | Focused Hackintosh OCLP derivative (Modern Wi-Fi & Modern Audio only). Installs preserved Tahoe-DP1/Sequoia `AppleHDA.kext` into `/S/L/E` via APFS root snapshot patching. Runtime-validated on Tahoe 26.6.2. | Unseals SSV (creates patched APFS root snapshot). | **No** (must re-run Root Patch after every macOS update). | `AMFIPass.kext 1.4.1` + `-amfipassbeta`, `csr-active-config = 03080000`, `SecureBootModel = Disabled`, `DisableIoMapper = true`, matching Darwin 25 KDK. | **Best Root-Patch Option** (especially if Track 4 Wi-Fi also uses OCLP-CustoMac Modern Wireless) |
| **3. `Mirone/MyKextInstaller` v1.9.1** | Lightweight universal GUI app that merges matching KDK + Sequoia/Tahoe-DP1 `AppleHDA.kext` into `/S/L/E` and rebuilds kernel collection. | Unseals SSV; requires lowered SIP & Privacy approval. | **No** (must reinstall `AppleHDA.kext` after every macOS update). | `csr-active-config = 03080000`, `SecureBootModel = Disabled`, matching Tahoe KDK, `AppleALC.kext` in EFI. | **Alternative Root-Patch Option** (simple standalone audio-only tool) |
| **4. `VoodooHDA` 3.6.8 / `SimpleHDA -shdavd`** | Generic open-source HDA driver (`VoodooHDA` in `/L/E` or `SimpleHDA`'s built-in generic backend via `-shdavd` boot-arg). | `SimpleHDA -shdavd`: none. External `VoodooHDA`: `csr-active-config = 03000000`. | `SimpleHDA -shdavd`: yes. | Do NOT mix external `VoodooHDA` with `SimpleHDA` or `AppleALC`. | **Diagnostic Fallback Only** (lower audio quality, no native AppleHDA jack switching) |

> **Critical Conflict Warning:** Never combine `SimpleHDA.kext` with OCLP-CustoMac's Modern Audio root patch, `MyKextInstaller` `AppleHDA.kext`, or external `VoodooHDA.kext`. (`SimpleHDA` explicitly detects an existing `AppleHDA` stack or `VoodooHDA` and disables itself to prevent panics.) If Track 4 uses `OCLP-CustoMac` for Modern Wi-Fi, either uncheck **Modern Audio** in OCLP-CustoMac (and use `SimpleHDA`), OR enable **Modern Audio** in OCLP-CustoMac and remove `SimpleHDA.kext` (keeping `AppleALC.kext`).

---

## 5. Exact Deployment & Testing Steps on macOS 26 Tahoe

### 5.1 Fast Path: Prebuilt `AppleALC 1.9.8` + `SimpleHDA 1.0.3` (No Xcode Build Needed)

1. **Copy Kexts into `EFI/OC/Kexts/`:**
   - `Lilu.kext` (≥ 1.7.1, from Track 1 / base EFI)
   - `AppleALC.kext` from `prebuilt\AppleALC-1.9.8-RELEASE\AppleALC.kext` (use `AppleALC-1.9.8-DEBUG.zip` during initial bring-up if you want `-alcdbg` kernel logs)
   - `SimpleHDA.kext` from `prebuilt\SimpleHDA-Tahoe-v1.0.3-RELEASE.zip` (`SimpleHDA-Tahoe-v1.0.3-RELEASE/SimpleHDA.kext`)
2. **OpenCore `config.plist` → `Kernel → Add` (exact load order matters!):**
   - `1.` `Lilu.kext`
   - `2.` `AppleALC.kext`
   - `3.` `SimpleHDA.kext` (`MinKernel = 25.0.0`, `Arch = x86_64`, `ExecutablePath = Contents/MacOS/SimpleHDA`, `PlistPath = Contents/Info.plist`)
   - *Why `AppleALC` before `SimpleHDA`?* `SimpleHDA`'s `selectALCProvider()` checks if `as.vit9696.AppleALC` is already loaded/started; when present, `SimpleHDA` restores `AppleHDA` and delegates patching to external `AppleALC.kext` (allowing instant drop-in replacement with our patched `AppleALC.kext` later). *(Alternatively, you may omit external `AppleALC.kext` and use `Lilu → SimpleHDA` alone with `shdaid=12`, since `SimpleHDA 1.0.3` embeds upstream `AppleALC 1.9.8`.)*
3. **OpenCore `config.plist` → `Kernel → Quirks`:**
   - Set **`DisableLinkeditJettison = true`** (required by `SimpleHDA`).
4. **OpenCore `config.plist` → `DeviceProperties → Add`:**
   - Merge `tracks\03-audio-alc245\device-properties-audio.plist` (`PciRoot(0x0)/Pci(0x1F,0x3)` with `device-id = <CA510000>` and `layout-id = <0C000000>`).
5. **OpenCore `config.plist` → `NVRAM → Add → 7C436110-AB2A-4BBB-A880-FE41995C9F82 → boot-args`:**
   - For initial bring-up & diagnostics: append `alcid=12 alcverbs=1` (and `-alcdbg` if using DEBUG kext).
   - Once verified, remove `alcverbs=1` / `-alcdbg` (keep `layout-id` in `DeviceProperties`).
6. *(Optional)* **SimpleHDA HAL Plug-In:** After audio is confirmed working, you may install `SimpleHDA-HAL-1.0.3.pkg` from `SimpleHDA-Tahoe-v1.0.3-RELEASE.zip` (installs `/Library/Audio/Plug-Ins/SimpleHDA/AppleHDAHALPlugIn.bundle`) and reboot for native AppleHDA CoreAudio controls.

### 5.2 Verification Commands on macOS Tahoe Terminal

Run these read-only checks after booting macOS 26 Tahoe:

```zsh
# 1. Verify SimpleHDA state (should show stack-registered / native)
ioreg -r -d1 -l | grep -E "SimpleHDA(Version|State|Detail|ALCProvider|CodecID)"

# 2. Verify HDEF controller, AppleHDAController attachment, and ALC245 codec (0x10ec0245)
ioreg -rxn HDEF | grep -E "device-id|layout-id|alc-layout-id|IOHDACodecVendorID|IOHDACodecRevisionID|AppleHDAController|AppleHDADriver"

# 3. Check macOS CoreAudio devices published to userspace
system_profiler SPAudioDataType

# 4. Check kernel logs for AppleALC / SimpleHDA / AppleHDA errors
log show --last boot --predicate 'eventMessage CONTAINS "alc:" OR eventMessage CONTAINS "SimpleHDA" OR eventMessage CONTAINS "AppleHDA"' --style compact | tail -n 80
```

**Expected passing output:**
- `HDEF` exists at `PciRoot(0x0)/Pci(0x1F,0x3)` (`HDAS` renamed to `HDEF`).
- `IOHDACodecVendorID = 0x10ec0245` (`283902533`).
- `SPAudioDataType` lists **Internal Speakers**, **Headphones** (on plug-in), **Internal Microphone** (`0x12`), and **External Microphone / Line In** (`0x19`).

### 5.3 Functional Audio Test Checklist

Test each path separately (start at low volume, ~25%):
1. **Wired 3.5mm Headphones (`0x21`)**: Plug in headphones → verify System Settings switches automatically from Internal Speakers to Headphones → play audio → verify L/R stereo and volume/mute keys → unplug and verify switch back to Internal Speakers.
2. **Internal Microphone (`0x12`)**: Open Voice Memos or System Settings → Sound → Input → verify input level meter responds to speech (confirms ALC245 Pin `0x12` DMIC works natively without Intel SST!).
3. **Internal Speakers (`0x17`) — Warm Boot vs. Cold Boot**:
   - First test after a **warm reboot from Windows** (with volume unmuted).
   - Next, **fully power off** the ONEXPLAYER X2 (shut down, wait 30 seconds), then **cold-boot directly into macOS Tahoe** and test Internal Speakers again.
   - If speakers are silent on `alcid=12`, test `alcid=11` (routes speakers to `0x14` instead of `0x17`).
   - If speakers work on `alcid=12` after warm-reboot from Windows, **or** headphones work while speakers stay silent on cold boot, run the `RT1318` COEF probe in §5.4!

### 5.4 `RT1318` Hidden Smart-Amp Diagnostic Probe (Using `alc-verb`)

If cold-boot speakers on Pin `0x17` are silent while headphones (`0x21`) work, boot with `alcverbs=1` and copy `prebuilt\AppleALC-1.9.8-RELEASE\alc-verb` to macOS, then run:

```zsh
chmod +x ./alc-verb

# Step 1: Verify Pin 0x17 state (pin widget control should be 0x40 OUT_EN; EAPD should have bit 1 = 0x02)
./alc-verb 0x17 GET_PIN_WIDGET_CONTROL 0
./alc-verb 0x17 GET_EAPD_BTLENABLE 0
./alc-verb 0x17 GET_AMP_GAIN_MUTE 0x8000

# Step 2: Check ALC245 COEF 0x10 (I2S/Speaker mode bit 9)
./alc-verb 0x20 SET_COEF_INDEX 0x10
./alc-verb 0x20 GET_PROC_COEF 0

# Step 3: Read-only probe for RT1318 at 7-bit I2C slave 0x10 (reg 0xF010 = Vendor 0x10EC, reg 0xF012 = Dev 0x1318)
# (Uses ALC225/ALC245 COEF bridge: 0x24=slave7, 0x25=reg_hi, 0x26=reg_lo, 0x29=ctrl 0xB037=read 4B-addr 2B-data, 0x2B=rdata_lo)
./alc-verb 0x20 SET_COEF_INDEX 0x24 && ./alc-verb 0x20 SET_PROC_COEF 0x0010
./alc-verb 0x20 SET_COEF_INDEX 0x25 && ./alc-verb 0x20 SET_PROC_COEF 0x0000
./alc-verb 0x20 SET_COEF_INDEX 0x26 && ./alc-verb 0x20 SET_PROC_COEF 0xF010
./alc-verb 0x20 SET_COEF_INDEX 0x29 && ./alc-verb 0x20 SET_PROC_COEF 0xB037
sleep 0.1
./alc-verb 0x20 SET_COEF_INDEX 0x2B && ./alc-verb 0x20 GET_PROC_COEF 0
# Expected if RT1318 is physically present: 0x10ec (or 0xec10); 0xffff means no amp at 0x10.
```

- If Step 3 returns `0x10ec` (confirming physical `RT1318`) and cold-boot speakers were silent, the `RTAIODAT.DAT` Blob `#2477` `INIT` + `PWON` sequence (identical to `AcidApple1996/onexplayer2pro-linux/audio/data/coef-init-arp23h-8840.verbs`) can be replayed via a tiny macOS `LaunchDaemon` calling `alc-verb` at boot and wake (matching `RT1318` init + `PWON` with proper delays).

### 5.5 Building Custom `AppleALC.kext` With `applealc-ptl-e428.patch` (macOS + Xcode)

Once you have a macOS host with Xcode installed and want native `0xE428` controller support + custom `ALC245` Layout `14` (eliminating the `device-id = <CA510000>` spoof):

```zsh
git clone https://github.com/acidanthera/AppleALC.git
cd AppleALC
git checkout ff01db21749271916d44605503499ceaa61d94b2   # v1.9.8 baseline
git apply /path/to/applealc-ptl-e428.patch

# Download matching Lilu.kext (DEBUG) and MacKernelSDK as required by acidanthera/AppleALC README:
git clone https://github.com/acidanthera/MacKernelSDK.git
# Place Lilu.kext (DEBUG) in the AppleALC root directory, then build:
xcodebuild -configuration Release -arch x86_64
```

Then deploy the built `build/Release/AppleALC.kext` to `EFI/OC/Kexts/`, **remove `device-id`** from `PciRoot(0x0)/Pci(0x1F,0x3)` in `config.plist`, and set `layout-id = <0E000000>` (`14`) or boot-arg `alcid=14`.

---

## 6. Deliverables Inventory

All deliverables are stored exclusively under `C:\Users\CHEN\Documents\ONEXPLAYER-X2-Hackintosh\tracks\03-audio-alc245\`:

| File / Directory | Purpose |
|---|---|
| `TRACK3-REPORT.md` | This engineering report (hardware forensics, AppleALC audit, Tahoe AppleHDA restoration matrix, testing & smart-amp debug guide) |
| `applealc-ptl-e428.patch` | Validated unified git patch for `acidanthera/AppleALC` (`ff01db21` / v1.9.8) adding native Panther Lake `0xE428` (`58408`) + ONEXPLAYER X2 `ALC245` Layout `14` |
| `device-properties-audio.plist` | Valid OpenCore `DeviceProperties` XML snippet for `PciRoot(0x0)/Pci(0x1F,0x3)` (`device-id = <CA510000>`, `layout-id = <0C000000>` + boot-arg/patched-mode notes) |
| `prebuilt/AppleALC-1.9.8-RELEASE.zip` | Official `acidanthera/AppleALC` v1.9.8 Release (SHA-256 verified) |
| `prebuilt/AppleALC-1.9.8-RELEASE/` | Extracted `AppleALC.kext`, `AppleALCU.kext`, and `alc-verb` ready for EFI deployment |
| `prebuilt/AppleALC-1.9.8-DEBUG.zip` | Official `acidanthera/AppleALC` v1.9.8 Debug (SHA-256 verified, for `-alcdbg` bring-up) |
| `prebuilt/SimpleHDA-Tahoe-v1.0.3-RELEASE.zip` | Official `laobamac/SimpleHDA` v1.0.3 Release (SHA-256 verified, pure-EFI macOS 26 Tahoe `AppleHDA` restoration) |
| `prebuilt/SHA256SUMS.txt` | Recorded SHA-256 hashes & upstream URLs for all prebuilt archives |
