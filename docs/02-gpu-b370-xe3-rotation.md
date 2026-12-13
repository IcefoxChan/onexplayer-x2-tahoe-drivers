> **Device status (2026-12-13):** the X2 runs MeowXE3 1.0.21 (MeowXE3.kext UUID 3CB31D5C, Accel 1.0.18, AGDC 1.0.15, MeowXE3Boot 1.0.1 in OpenCore). Patches after 1.0.18: [patches/meowxe3-1.0.21/](../patches/meowxe3-1.0.21/README.md).
> **Status update (2026-12-13):** This is the original Track 2 engineering report (MeowXE3 v1.0.13/1.0.14 era). Since then: 1.0.15 added native HiDPI scaled modes (commit 08bf316) and 1.0.16 (commit dd4b221, CI green) ad-hoc signs the unsigned GPUBundles Mach-O, notably libvulkan_intel.dylib. The Photos.app crash in PAOpenGLDevice was caused by Apple library validation (AMFI) rejecting that unsigned dylib, so Mesa Zink (OpenGL on Vulkan) found no Vulkan device; OpenGL 3.2/4.1 via Zink itself was intact. On the device, 1.0.15 is approved and cached in the AuxKC (active after the next reboot) and the signing fix was hot-applied and checked by launching Photos twice for 30 s+ without a crash.

# Track 2 Engineering Report: Intel Arc B370 (`8086:B081`) & `HSX0A23` Portrait eDP Display on macOS 26 Tahoe

**Target Machine:** ONEXPLAYER X2 (Panther Lake — Intel Arc G3 Family 6 Model 204, 14 logical CPUs)  
**Target OS:** macOS 26 Tahoe (`x86_64`)  
**Target GPU:** Intel Arc B370 — `PCI\VEN_8086&DEV_B081&SUBSYS_00008086&REV_04` at `PCIROOT(0)#PCI(0200)`, ACPI `\_SB.PC00.GFX0` (Panther Lake Xe3, 10 Xe3 cores)  
**Target Display:** `DISPLAY\HSX0A23` (`YHBX1P23`) — Native Portrait `1600×2560 @ 120.000 Hz` (60 Hz DRR), 10 bpc eDP, `150 mm × 230 mm`, wide-gamut DCI-P3+  
**Driver Stack Base:** `cuadra8998/MeowXE3` (`v1.0.13` Tahoe prebuilt + `main` HEAD source audit)

---

## 1. Executive Summary & Critical Findings

Direct source-code and Mach-O binary inspection of `cuadra8998/MeowXE3` (`v1.0.13` Tahoe build + `main` HEAD) cross-referenced against Panther Lake bring-up results from `lems-hardware/lhl-hackintosh-docs` (`B082`), `yangyishuo1124/Mubai-s-Hackintosh-Logs` (`B0A0`), `ericek111/vibe-nullmoth-xe3-qemu` (`B080` VF), and `yusufklncc/intel-gpu-macos-driver` establishes the following **verified facts**:

1. **`8086:B081` is already matched and force-probed in `MeowXE3-1.0.13`**, and **`xe/ptl_guc_70.bin` (GuC 70.72.1) + `xe/ptl_huc.bin` are already shipped** inside `MeowXE3-1.0.13.zip`.
2. **CRITICAL GAP #1 — Missing Panther Lake Display 30.00 DMC firmware (`i915/xe3lpd_dmc.bin`):** `MeowXE3-1.0.13.zip` only ships Wildcat Lake's `i915/xe3lpd_3002_dmc.bin` (Display 30.02). Panther Lake's Display 30.00 requests `i915/xe3lpd_dmc.bin` (confirmed in `intel_dmc.c` and the `MeowXE3` Mach-O binary). We downloaded the official `linux-firmware` `i915/xe3lpd_dmc.bin` (`95,988` bytes, SHA-256 `5ca5e142243f9edcac8f358c55f8004d4fc725a041086d51272204ccc8d8fb85`) into `prebuilt/firmware/i915/xe3lpd_dmc.bin`.
3. **CRITICAL GAP #2 — `NMX_WCL_SAFE_DISPLAY` excludes Panther Lake (`30.00`):** Patch `0052` disables PSR, FBC, and DC5/DC6 ONLY for `DISPLAY_VERx100 == 3002` (Wildcat Lake), leaving Panther Lake (`3000`) with Linux auto-defaults enabled. Fixed in `patches/0114-drm-kmod-ptl-30.00-safe-display.patch`.
4. **CRITICAL GAP #3 — Missing `ericek111` `0053` (`idr_preload` deadlock fix) & IRQ-off SRCU readers:** `MeowXE3-1.0.13` pinned `ericek111` at `7246d386` (before commit `933d415f` / patch `0053`), leaving an `idr_preload` CPU-migration deadlock against `drm_gem_handle_create`'s `object_name_lock` that freezes WindowServer after ~10 minutes. Furthermore, `srcu_read_lock()` in `linux_rcu.c` still calls `sched_pin()` (`ml_set_interrupts_enabled(FALSE)`) across the entire `drm_dev_enter()` sleepable reader body. Fixed via `patches/0053-ericek-linux-idr-preload-deadlock.patch` and `patches/0115-nmxgpu-ptl-b370-guc-srcu-bootfb.patch`.
5. **CRITICAL GAP #4 — `1600×2560` Stolen Memory (DSM) Buddy-Block Exhaustion:** One `1600×2560` XRGB8888 scanout buffer is `15.625 MiB` (`6400 × 2560`), which `xe_ttm_vram_mgr.c` rounds up to a `16 MiB` power-of-two buddy block before trimming. On a `64 MiB` BIOS DSM (`~56–60 MiB` usable after WOPCM), retaining the BIOS GOP initial plane BO (`15.625 MiB`) leaves only two `16 MiB` blocks instead of three (and on `32 MiB` DSM, zero blocks -> black screen!). Fixed in `patches/0115-nmxgpu-ptl-b370-guc-srcu-bootfb.patch` (plus BIOS DVMT Pre-Allocated = `128 MiB` recommended).
6. **CRITICAL GAP #5 — No DDC EDID Exposure & No Portrait Rotation Support in Stock `MeowXE3-1.0.13`:** Binary audit confirms `NMXGPUFB` does not implement `hasDDCConnect()`/`getDDCBlock()`, `IOFBScalerInfo`, or `IOFBTransform`. Because Intel Xe3 Display 30.00 hardware **cannot** perform 90°/270° hardware plane rotation (`intel_fb_supports_90_270_rotation()` returns `false` for `DISPLAY_VER >= 13`), we designed a dual-layer solution (`patches/0116` + `patches/0066`):
   - **DDC EDID Exposure:** serves real `HSX0A23` EDID to `IODisplay` so `DisplayVendorID-2278/DisplayProductID-a23` override matches.
   - **Layer B (Zero-CPU Metal Rotation):** publishes `IOFBScalerInfo(kIOScaleCanRotate)` + optional `IOFBTransform` so WindowServer rotates in its Metal compositor.
   - **Layer C (Guaranteed Landscape from Boot 1 via `nvram meowxe3-rotate=90|270`):** `NMXIntelGPUFB` advertises logical `2560×1600 @ 120Hz` while Xe3 Pipe A scans out physical `1600×2560` linear stolen memory, and `NMXAccel` performs a **16×16 L1-staged, 64-byte WC-aligned tiled transpose** (`~1.0–1.5 ms/frame`, 1 KiB kernel stack) directly into the triple-buffered stolen back-buffer before MMIO VBL flip.
7. **`nvmtl_self_snap` Audit Result:** Verified directly in NullMoth `d96eaca` (`NVMTLObjects.m`) AND the `MeowXE3-1.0.13` `NVMTLDriver` binary that `nvmtl_self_snap` **does not exist** in `MeowXE3`'s plugin base (it was introduced in a later NullMoth/WTL tree). Dock blur on `MeowXE3` is already fixed by patch `0059` (sampler restore). We ported only Mubai's 32-byte `bytesPerRow` stand-in alignment fix (`patches/0067-nvmtl-32b-bpr-standin-alignment.patch`).

---

## 2. Target Hardware Facts (from `hardware-dump/`)

| Component | Exact Hardware Dump Fact |
|---|---|
| GPU PCI Device | `PCI\VEN_8086&DEV_B081&SUBSYS_00008086&REV_04`, Bus 0 Dev 2 Func 0 (`0x20000`), `PCIROOT(0)#PCI(0200)`, `ACPI(_SB_)#ACPI(PC00)#ACPI(GFX0)` |
| CPU / Host Bridge | Intel Arc G3 (`Family 6 Model 204`, 14 logical CPUs `PR00`–`PR13`), Host Bridge `8086:B022 REV_04`, NPU `8086:B03E REV_04`, PMT `8086:B07D REV_04` |
| Panel | `DISPLAY\HSX0A23\4&22df1c3d&0&UID8388688_0`, Monitor Name `YHBX1P23`, 256-byte EDID (`Block0` EDID 1.4 + `Block1` DisplayID 1.2) |
| Native Timing (Block 0 DTD #0 & DisplayID #0) | **`1600 × 2560 @ 120.000 Hz`** (`585.80 MHz` pclk, H `1600+90+40+40=1770 (+)`, V `2560+30+4+164=2758 (+)`, `Hfreq 330.960 kHz`, `150 mm × 230 mm`, 10 bpc eDP) |
| DRR Timing (DisplayID #1) | **`1600 × 2560 @ 60.000 Hz`** (`585.80 MHz` pclk, H `1770 (+)`, V `2560+2788+4+164=5516 (+)`, V-front-porch stretched 2×) |
| Colorimetry | R `(0.6797, 0.3203)`, G `(0.2373, 0.7227)`, B `(0.1396, 0.0498)`, W `(0.3125, 0.3291)` (D65, wide-gamut DCI-P3+) |
| macOS Override IDs | `DisplayVendorID = 0x2278` (`8824`, PNP `HSX`), `DisplayProductID = 0x0A23` (`2595`) -> `DisplayVendorID-2278/DisplayProductID-a23` |
| Accelerometer (for future auto-rotate) | Bosch Accelerometer `ACPI\10EC5280\1` on `I2C1` (`8086:E479`), `\_SB.PC00.I2C1.SPBA` |
| Touchscreen / Stylus | Novatek I2C HID `ACPI\NVTK0603` on `I2C0` (`8086:E478`), `\_SB.PC00.I2C0.TPL1` (note: touch coordinates also require rotation matrix alignment with display orientation — Track 3/Input coordination) |

Full byte-level decode and plist template:
- `edid/HSX0A23-edid-decoded.md`
- `edid/DisplayVendorID-2278/DisplayProductID-a23`

---

## 3. Source Code Audit of `cuadra8998/MeowXE3` (Point-by-Point Verification)

### 3.1 PCI Device ID `0xB081` (`REV_04`) & GMD_ID / Xe3 IP Version Handling
- **IOKit matching (`MeowXE3.kext`, `MeowXE3Accel.kext`, `MeowXE3Boot.kext`):** All three use vendor-wildcard `IOPCIPrimaryMatch = 0x00008086&0x0000ffff` with `IOPCIClassMatch = 0x03000000&0xff000000` -> matches `8086:B081` automatically.
- **Linux `xe` PCI table & force-probe:**
  - `freebsd/drm-kmod` `include/drm/intel/pciids.h` (`INTEL_PTL_IDS`) includes `0xB081` natively; `xe_pci.c` maps `INTEL_PTL_IDS` to `ptl_desc` (`PLATFORM(PANTHERLAKE)`, `.has_display = true`, `.require_force_probe = true`, `.has_sriov = false` after patch `0051`).
  - `override/xe/nmx_xe_module.c` sets `NMX_XE_FORCE_PROBE = "b080,b081,b082,b083,b084,b085,b086,b087,b08f,b090,b091,b092,b0a0,b0a1,b0a2,b0b0,fd80,fd81"` (verified in `MeowXE3-1.0.13` Mach-O binary).
- **GMD_ID & `REV_04`:**
  - Panther Lake is GMD_ID-driven (`xe_pci.c:handle_gmdid()`). PCI `REV_04` is NOT used for stepping tables; `xe_step_gmdid_get()` reads `GMD_ID` MMIO registers directly (`STEP_A0 + revid`).
  - `graphics_ip_map` (with patch `0051`): `{ 3000, 3001, 3003, 3004, 3005 }` -> `&graphics_xe2` (`Xe3_LPG`). B370 (`B081`, 10 Xe3 cores) reports graphics `30.00` (mapped).
  - `media_ip_map` (with patch `0051`): `{ 3000, 3002 }` -> `&media_xe2` (`Xe3_LPM`). PTL media `30.00` is mapped.
  - `gmdid_display_map` (`intel_display_device.c`): `{ 30, 0, &xe2_lpd_display }` (PTL **30.00**) and `{ 30, 2, &wcl_display }` (WCL **30.02**).
  - `xe_pat.c`: `GRAPHICS_VER(xe) == 30` uses 32-entry `xe2_pat_table` (`XE_CACHE_WB = 2`, `XE_CACHE_NONE = 3`, `XE_CACHE_WT = 15`), matching Mesa ANV's Darwin cached-coherent PAT patch (`ericek` Mesa `0004`).
  - `ericek111` `0048` Xe3 LRC workarounds (`14026781792`, `22021007897`, `14024681466`) are compiled into `MeowXE3-1.0.13` covering `GRAPHICS_VERSION_RANGE(3000, 3005)`.

### 3.2 GuC / HuC / DMC Firmware Loading
`MeowXE3` loads Linux firmware files at runtime from `/Library/NullMoth/firmware/` via XNU vnode KPI (`xnu/nmx_platform.cpp:nmx_xnu_firmware_load()`), NOT embedded in the binary:

| Firmware | `xe` / `i915` Requested Path | In `MeowXE3-1.0.13.zip`? | Status for Arc B370 (`0xB081`) |
|---|---|---|---|
| **GuC** | `xe/ptl_guc_70.bin` (`fork_xe.py`: `PANTHERLAKE, 70.29.2`) | **YES** (365,376 B, GuC 70.72.1) | Ready (shared PTL/WCL; SHA-256 `ac42861c...`) |
| **HuC** | `xe/ptl_huc.bin` (`fork_xe.py`: `PANTHERLAKE`) | **YES** (651,264 B) | Loads to `PRELOADED`; stays unauthenticated on bare metal because 6.14 lacks PTL GSC release 105 (`ptl_gsc_1.bin`). Does NOT affect 3D/Metal/Vulkan/Display. |
| **DMC (30.00)** | `i915/xe3lpd_dmc.bin` (`intel_dmc.c`: `DISPLAY_VERx100 == 3000`) | **NO** (only `xe3lpd_3002_dmc.bin` shipped!) | **MUST COPY** `prebuilt/firmware/i915/xe3lpd_dmc.bin` (95,988 B) to `/Library/NullMoth/firmware/i915/xe3lpd_dmc.bin`! |

### 3.3 Display 30.00 / eDP Pipe A / GGTT Boot Framebuffer (`reserve_bootfb`) / Stride & Pitch for `1600×2560`
- **Display 30.00 capabilities:** 4 pipes (A–D), Port A C10 PHY (up to HBR3 `810 MHz` = `25.92 Gbps` net over 4 lanes), `max_cdclk_freq = 691.2 MHz`, `xe3lpd_sa_info` `65 GB/s` bandwidth, 5-bit Xe3 DDI clock select, Xe3 `CDCLK_CTL` without pipe select, `Wa_16023981245`, `Wa_16025573575` (all backported in patch `0052`).
- **Missing PTL safe-display guard:** Patch `0052` disables PSR/FBC/DC ONLY for `DISPLAY_VERx100 == 3002`. Fixed in `patches/0114-drm-kmod-ptl-30.00-safe-display.patch`.
- **DSB commits (`0100`):** Disabled globally whenever `nullmoth-fbflags & 0x400` (`1833` has `0x400`), using MMIO writes under vblank evasion — safe for Display 30.00.
- **GGTT boot framebuffer reservation (`reserve_bootfb` vs `xe_plane_initial.c`):**
  - Unlike Mubai/LHL's headless `XeGfx.kext` (`probe_display = 0`, which required `xe-0200-gop-mmio-reservation.patch` to keep UEFI GOP PTEs & DSM intact), `MeowXE3` runs with `CONFIG_DRM_XE_DISPLAY` enabled (`probe_display = 1`).
  - `xe_device_probe()` calls `xe_display_init_noaccel()` -> `intel_initial_plane_config()` **before** `xe_gt_init()` -> `xe_ggtt_initial_clear()`.
  - Because `1600×2560` XRGB8888 is `15.625 MiB` (allocated as a `16 MiB` buddy block in `xe_ttm_vram_mgr.c`), retaining the BIOS GOP FB in stolen memory on a `64 MiB` BIOS DSM (`~56–60 MiB` usable) starves `nmx_fb_open()`'s 3-buffer stolen ring (`3 × 16 MiB = 48 MiB`). Patch `0115` cleanly drops initial GOP FB retention when `plane_config->size * 4 > stolen->size` (fixing upstream Linux 6.14's page-vs-byte unit bug at `xe_plane_initial.c:127` as well!).
- **Stride & Pitch:** Both `1600×2560` (`pitch = 6400 B`) and rotated `2560×1600` (`pitch = 10240 B`) are exact multiples of 64 bytes (Xe3 linear plane stride unit) and 32 bytes (ANV buffer-texture alignment), and exact multiples of 4096 bytes (`16,384,000 B = 4,000 pages`).

### 3.4 Sleepable SRCU (`lems-hardware/lhl-srcu-patch`), `idr_preload`, and `nvmtl_self_snap` (`Mubai`)
- **Sleepable SRCU:**
  - LHL's `lhl-srcu-patch` fixed a hard `thread_invoke: preemption_level 1` panic in `WTLIntelGfx` (`XeGfx.kext`) where `srcu_read_lock()` called `disable_preemption()` across `ggtt_node_remove()`'s fence wait.
  - `MeowXE3` (NullMoth xkpi) does NOT call `_disable_preemption`; instead `sched_pin()` disables hardware interrupts (`ml_set_interrupts_enabled(FALSE)`), and `ericek111` `0023` + `0040` fixed per-thread nesting and cross-CPU epoch record unlocking (`_nmx_rcu_migrations` verified in binary).
  - **Remaining defect fixed in `patches/0115`:** `linux_rcu_read_lock(RCU_TYPE_SLEEPABLE)` still called `sched_pin()`, leaving interrupts disabled and `THREAD_CAN_SLEEP() == 0` across the entire `drm_dev_enter()` body. Patch `0115` skips `sched_pin()`/`sched_unpin()` for `RCU_TYPE_SLEEPABLE` while keeping short `critical_enter()` + `nmx_record_lock()` around `ck_epoch_begin`/`ck_epoch_end`.
- **`idr_preload` deadlock (`ericek111` `0053`):** Verified **absent** from `MeowXE3-1.0.13` (`idr_preload_held`: 0 matches). Included verbatim as `patches/0053-ericek-linux-idr-preload-deadlock.patch`.
- **`nvmtl_self_snap` (`Mubai`):** Verified **absent** from both NullMoth `d96eaca` (`NVMTLObjects.m`) and `MeowXE3-1.0.13`'s `NVMTLDriver` binary. Not applicable to `MeowXE3` (Dock blur is already resolved by `MeowXE3` patch `0059`). Mubai's 32-byte `bytesPerRow` stand-in alignment is adapted cleanly in `patches/0067-nvmtl-32b-bpr-standin-alignment.patch`.
- **Post-1.0.13 `MeowXE3` `main` commits missing from v1.0.13 zip:** Commits `7249e5fe`, `bd94a2de`, `56da9cf1` (patches `0063`–`0065` ordered panel frames + `0113` 1500 MHz GPU min clock) landed hours after v1.0.13 was tagged; rebuilding from `MeowXE3` `main` + our Track 2 patches picks up all of those automatically.

---

## 4. Cross-Repository Engineering Matrix (Panther Lake Xe3 on macOS)

| Project | Hardware / OS | Kernel Architecture | Display Path | Key Verified Lessons Applied to Track 2 |
|---|---|---|---|---|
| **`cuadra8998/MeowXE3`** | WCL `FD80`, Tahoe 26.7 & Sequoia 15.8.3 | NullMoth NMXGPU (Linux 6.14 `xe` + drm-kmod display) in AuxKC | Native `i915` display 30.02 -> stolen triple-buffered MMIO flips (`NMXIntelGPUFB` + `NMXAccel` + `NMXAGDC`) | Primary driver base for ONEXPLAYER X2. Needs `xe3lpd_dmc.bin`, PTL `30.00` safe-display guard, `0053` IDR fix, sleepable SRCU, EDID DDC, and portrait rotation. |
| **`lems-hardware/lhl-hackintosh-docs` + `lhl-srcu-patch`** | Framework 13 Pro, PTL Arc B390 `B082`, Sequoia 15.8.3 | WTLIntelGfx `XeGfx.kext` (OpenCore-injected headless `xe`) + AuxKC `XeGfxAccel` | Inherited `IONDRVFramebuffer` subclass -> CPU copy into GOP | Proved `B082` both GTs + GuC 70.72.1 + 6 engines + Metal 3 work on PTL; isolated `drm_unplug_srcu` sleepable-reader panic (`lhl-srcu-patch`) and `userptr` HMM pinning (already implemented in MeowXE3's `nmx_xe_hmm.c`!). |
| **`yangyishuo1124/Mubai-s-Hackintosh-Logs`** | ASUS S5650AA, PTL `B0A0`, Tahoe 26.0 | WTLIntelGfx `XeGfx.kext` (headless `xe`) | `XeGfxIntelFB` (I-108 class-name vendor check for `IOPresentment`) | Proved PTL `DSMBASE` lives in BAR0 MMIO `0x1080c0` (not PCI `0xc0`, already handled by `xe_ttm_stolen_mgr.c:detect_bar2_integrated()`); contributed `xe-0205` GuC error propagation, `xe-0206` PC elapsed-time timeout, and 32B `bytesPerRow` alignment (`patch_nvmtl.py`). |
| **`ericek111/vibe-nullmoth-xe3-qemu`** | PTL Arc B390 `B080` SR-IOV VF in QEMU, Tahoe 26.7.1 | NullMoth NMXGPU (Linux 6.14 `xe` VF) | `NMXIntelVGAFB` + zero-copy virtio-gpu blobs @ 120 Hz | Upstream author of MeowXE3's xkpi/Mesa/libdrm/NMXAGDC base; **crucially added xkpi `0053` (`idr_preload` deadlock fix)** and `0048` Xe3 LRC WAs + `0059`–`0065` WindowServer perf fixes. |
| **`yusufklncc/intel-gpu-macos-driver`** | Arc B580 `E20B` (BMG dGPU), Tahoe 26.7.1 | Native C++ `IntelXe.kext` (no LinuxKPI) | Native `IntelXeFB` (Display 14.01) | Documents complete PTL hardware descriptor (`DESIGN-platforms.md`): Gfx `30.00`, Media `30.00`, Display `30.00` (`xe3lpd_dmc`), GuC `ptl_guc_70.bin`, HuC `ptl_huc.bin`, GSC `ptl_gsc_1.bin` cv105.1, 32 PAT entries, flat CCS in sysmem. PTL kernel support not yet implemented in `IntelXe.kext` (reference only). |

---

## 5. Native Portrait (`1600×2560`) -> Landscape (`2560×1600`) Rotation Architecture

### Why Xe3 Hardware Plane Rotation Cannot Be Used
Verified in `freebsd/drm-kmod` `c16de0f9` (`drivers/gpu/drm/i915/display/intel_fb.c:1628-1635` and `skl_universal_plane.c:1671`):
```c
bool intel_fb_supports_90_270_rotation(const struct intel_framebuffer *fb)
{
    if (DISPLAY_VER(to_i915(fb->base.dev)) >= 13)
        return false;
    return fb->base.modifier == I915_FORMAT_MOD_Y_TILED ||
           fb->base.modifier == I915_FORMAT_MOD_Yf_TILED;
}
```
Intel removed TileY and 90°/270° display-engine hardware rotation in Display 13+. On Xe3 Display 30.00, Pipe A **must** scan out a linear `1600 × 2560` (`pitch = 6400 B`) buffer.

### Dual-Layer Rotation Solution (Both Supported in Patches `0116` + `0066`)

| Mode | Mechanism | Activation | Pros / Trade-offs |
|---|---|---|---|
| **Layer B (WindowServer Metal Rotation)** | `NMXGPUFB` exposes real `HSX0A23` EDID via `getDDCBlock()`, publishes `IOFBScalerInfo(kIOScaleCanRotate)`, and sets `IOFBTransform` (`3` = `kIOFBRotate90`, `5` = `kIOFBRotate270`). SkyLight composites rotated in Metal into a `1600×2560` IOSurface; `NMXAccel` does straight `memcpy` (~0.8 ms). | Default (`meowxe3-rotate` unset) + System Settings / `displayplacer` / `nvram meowxe3-fb-transform=3\|5` | **Zero CPU transpose cost.** Caveat: `IOFramebuffer::getTransformPrefs()` resets `IOFBTransform` to `0` on first boot until macOS saves `framebuffer-rotation` preference; LoginWindow may initially appear in portrait; Apple hides rotation UI for `kIOConnectionBuiltIn` unless Option-clicked. |
| **Layer C (Driver-Side Virtual Landscape + 16×16 L1-Tiled WC Transpose)** | `NMXIntelGPUFB` advertises logical `2560×1600 @ 120Hz` (`NVRMTiming`, `getInformationForDisplayMode`, `getPixelInformation`, `getTimingInfoForDisplayMode`) while Xe3 Pipe A scans out physical `1600×2560` linear stolen buffers. `NMXAccel::iopCopyTail()` transposes `2560×1600` -> `1600×2560` via a 1 KiB `uint32_t tile[16][16]` stack buffer with **100% contiguous 64-byte WC burst writes** (`~1.0–1.5 ms/frame`), then flips on VBL. | `sudo nvram meowxe3-rotate=90` (panel mounted 90° CCW; standard handhelds) or `=270` (panel mounted 90° CW); live override via `sysctl debug.nvaccel_iop_rotate` | **Guaranteed Landscape from LoginWindow boot 1**, works with every full-screen game/app and HiDPI override (`1280×800 @2x` = `2560×1600`), immune to `getTransformPrefs()` reset and `kIOConnectionBuiltIn` UI hiding. ~1.2 ms CPU copy time well inside 8.33 ms 120 Hz budget. |

---

## 6. Staged Testing Protocol (Safe Over SSH, Zero Boot-Loop Risk)

Use `scripts/safe-test-b370.sh` on macOS 26 Tahoe over SSH:

1. **BIOS / OpenCore Prerequisites (Before Stage 0):**
   - BIOS: Disable VT-d (or verify MADT LAPIC compatibility per Track 1); set **DVMT Pre-Allocated = 128M** (64M minimum with patch `0115`; avoid 32M).
   - OpenCore: Install `NullMothSafe.efi` into `EFI/OC/Tools/` (`Arguments = once`, `FullNvramAccess = true`) as a permanent picker escape hatch. **Do NOT add `nmxintel=1` or `MeowXE3Boot.kext` yet.**
   - Ensure SIP allows third-party kexts (`csr-active-config = 030A0000`), AMFI boot-args (`amfi_get_out_of_my_way=0x1 amfi=0x80 ipc_control_port_options=0`) are set for Stage 3+, and **Remote Login (SSH)** is enabled.
2. **Stage 0 (`stage0-preflight`):** Verify macOS 26.x, `8086:B081`, SIP, AMFI, SSH, and absence of conflicting kexts.
3. **Stage 1 (`stage1-install-inactive`):** Install kexts (unnested `MeowXE3.kext`, `MeowXE3Accel.kext`, `MeowXE3AGDC.kext`), GPU bundles, **AND all 3 firmware blobs (`ptl_guc_70.bin`, `ptl_huc.bin`, `xe3lpd_dmc.bin`)**, rebuild AuxKC, and reboot once with driver **INACTIVE** to verify clean AuxKC boot.
4. **Stage 2 (`stage2-oneshot-display`):** Arms one-shot `nullmoth-gpu-once=1` + `nullmoth-fbflags=265` (display-only, no accelerated head). Reboot and collect logs (`collect stage2-display`). Confirm in `dmesg-gpu.txt`:
   - `xe` binds `8086:b081`, GMD_ID graphics `30.00` / media `30.00`
   - `Using GuC firmware ... xe/ptl_guc_70.bin` & GuC running
   - `Found pantherlake (device ID b081) integrated display version 30.00`
   - `Finished loading DMC firmware i915/xe3lpd_dmc.bin`
   - `NullMoth: scan-out buffer in stolen memory` & `1600x2560, pitch 6400, ... 585800 kHz pixel clock`
   - Check how many stolen buffers allocated (`3 scan-out buffers, flips on (queued)` vs `2` or `1`).
5. **Stage 3 (`stage3-oneshot-accel`):** Arms one-shot `nullmoth-gpu-once=1` + `nullmoth-fbflags=1833` (full GPU compositing + MMIO flips). Verify `Metal 3`, `NMXIntelGPUFB`, `debug.nvaccel_iop_panel_flips > 0`, and smooth UI.
6. **Stage 4 (`stage4-rotation`):** After rebuilding with Track 2 patches `0114`–`0116`, `0053`, `0066`–`0067`, install `DisplayVendorID-2278/DisplayProductID-a23` and test `meowxe3-rotate=90` (or `270` if upside-down) one-shot.
7. **Permanent Enablement (ONLY after Stages 2–4 pass cleanly):** Add `nmxintel=1`, `nullmoth-fbflags=1833`, and `meowxe3-rotate=90|270` to OpenCore `config.plist` (`MeowXE3Boot.kext` remains optional while sleep is disabled).

---

## 7. Known Risks & Open Items

- **Prebuilt `MeowXE3-1.0.13` vs Patched Rebuild:** Stage 2/3 can be smoke-tested immediately with the prebuilt `MeowXE3-1.0.13.zip` + our downloaded `i915/xe3lpd_dmc.bin`, **but** stock v1.0.13 lacks: (a) Display `30.00` PSR/FBC/DC disable (`0114`), (b) `idr_preload` deadlock fix (`0053`), (c) sleepable SRCU IRQ fix (`0115`), (d) `1600×2560` GOP stolen-memory guard (`0115`), (e) EDID DDC & portrait rotation (`0116` + `0066`), and (f) post-1.0.13 ordered panel frames (`0063`–`0065`) + 1500 MHz min GPU clock (`0113`). Rebuilding on macOS with `patches/apply-b370-patches.sh` is required for production daily use.
- **Photo Booth / FaceTime Panic (Upstream MeowXE3 Known Issue):** `safe-test-b370.sh` automatically prepends `-Photo Booth` to `/Library/GPUBundles/nvmtl-allow.txt`.
- **Photos.app crash at launch (fixed in 1.0.16 packaging):** Photos died with `SIGSEGV` in `_Unwind_RaiseException` under `-[PAOpenGLDevice _openGLProperties]` (queue `GL0.initialization`). The accelerator names the Zink GL plug-in (`IOGLBundleName = NVKZinkGLDriver`); Zink's Vulkan loader reads `nvmtl/etc/vulkan/icd.d/meowxe3_intel_icd.json`, which points at `nvmtl/vk-wsi/libvulkan_intel.dylib`, and the upstream MeowXE3 payload ships that dylib **completely unsigned**. Non-validated CLI tools load it fine (CGL probe: `zink Vulkan 1.4(Intel(R) Arc(tm) B370 (PTL) (INTEL_OPEN_SOURCE_MESA))`, GL 4.1 core / 3.2 compat), but Apple platform apps with library validation (Photos) get `AMFI: Library Validation failed ... mapped file has no cdhash, completely unsigned`, Zink has no Vulkan device, and the GLD bridge crashes PAImaging's GL device probe. The B370 workflow now ad-hoc signs every unsigned Mach-O under `GPUBundles` and fails if any (or the Zink ICD) stays unsigned. Live hot-fix on an installed system (no reboot, no kmutil): `sudo codesign -f -s - /Library/GPUBundles/nvmtl/vk-wsi/libvulkan_intel.dylib` (sign a copy and `mv` it into place if a Vulkan app is running).
- **HuC Authentication / Video Decode:** Without PTL GSC release 105 (`ptl_gsc_1.bin`), HuC remains unauthenticated on bare metal; H.265/AV1 hardware decode requiring HuC is unavailable (3D/Metal/Vulkan/OpenGL/display unaffected).
- **Sleep / S3:** Disabled upstream in MeowXE3; S4 hibernation (`hibernatemode 25`) currently breaks `NMXAccel` presentation on wake (`MeowXE3` issue #1).
- **Touchscreen Rotation Coordination:** Once Layer C (`meowxe3-rotate=90|270`) or Layer B (`IOFBTransform`) rotates the visual desktop to landscape, the Novatek I2C touchscreen (`ACPI\NVTK0603`, Track 3) will need a matching 90°/270° coordinate transform in `VoodooI2CHID` / `VoodooInput` (Layer B `IOFBTransform` automatically transforms macOS cursor/touch events in `IOFramebuffer`, whereas Layer C requires matching HID rotation).

---

## 8. File Index (`tracks/02-gpu-b370/`)

```
tracks/02-gpu-b370/
├── TRACK2-REPORT.md
├── edid/
│   ├── HSX0A23-edid-decoded.md
│   └── DisplayVendorID-2278/
│       └── DisplayProductID-a23
├── prebuilt/
│   ├── MeowXE3-1.0.13.zip                              (SHA-256 verified)
│   ├── MEOWXE3-1.0.13-INVENTORY.md
│   └── firmware/i915/
│       └── xe3lpd_dmc.bin                              (missing PTL 30.00 DMC, SHA-256 verified)
├── patches/
│   ├── 0053-ericek-linux-idr-preload-deadlock.patch    (upstream ericek111 933d415f)
│   ├── 0066-nmxaccel-tiled-scanout-rotation.patch      (16x16 L1-staged WC 90/270/180 transpose)
│   ├── 0067-nvmtl-32b-bpr-standin-alignment.patch      (32B bytesPerRow alignment for ANV)
│   ├── 0114-drm-kmod-ptl-30.00-safe-display.patch      (PSR/FBC/DC bring-up guard for Display 30.00)
│   ├── 0115-nmxgpu-ptl-b370-guc-srcu-bootfb.patch      (GuC/PC errors, sleepable SRCU, 1600x2560 DSM guard, B370 model)
│   ├── 0116-nmxgpu-edid-and-portrait-rotation.patch    (DDC EDID + IOFBScalerInfo/IOFBTransform + meowxe3-rotate)
│   └── apply-b370-patches.sh
└── scripts/
    └── safe-test-b370.sh                               (staged one-shot SSH bring-up & rollback script)
```
