# MeowNPU prototype — Intel Panther Lake NPU (pci8086,b03e, vpu_50xx / NPU5010) on macOS 26.7.3 (X2)

Status (2026-12-13): **Milestone 1 PASSED** (read-only BTRS probe, real register values) ·
**Milestone 2 NOT attempted** · **Offline NPU5010 blob compilation on N5 Linux PASSED**.

## Why Milestone 1 used a userspace probe, not the kext
X2 loads third-party kexts only from the AuxKC (MeowXE3, AGDC, Accel, BT transport live there).
`kmutil load` of a new kext would rebuild the AuxKC and only take effect after a reboot, which breaks the
"no reboot / no persistent change" rule. So `MeowNPU.kext` was **built and verified, but not loaded**.
The same reads were done from userspace through IOPCIFamily's `IOPCIDiagnosticsClient`
(`kIOPCIDiagnosticsClientType 0x99000001` on `AppleACPIPCI`, x86_64 enables it): config read/write + 64-bit MMIO read.
Nothing gets loaded into the kernel and nothing persists.

Files:
- `meownpu-probe.c`: userspace M1 probe. `sudo /tmp/meownpu-probe --enable-mem [--regv]`. It sets PCI CMD.MEM only for the reads, then puts CMD back to its original value (0x0000).
- `MeowNPU.kext` source (`MeowNPU.cpp`, `Info.plist`, `build-meownpu.sh`): the same probe as an IOService on `IOPCIMatch 0xb03e8086`.
  Build result on the Mac build host: UUID 740FF814-3E66-3D34-B986-5783945D71B7, `_kmod_info` present, `nindirectsyms 0` (ld_classic), 0 warnings.
  It refuses MMIO unless the device is in D0, and stop() restores CMD and unmaps the BARs. Use it as the base for M2 when a reboot window is allowed.

## Milestone 1 result (X2, BAR4 = REGB = BTRS, offsets from Linux ivpu_hw_btrs_reg.h, LNL generation)
PCI 0:11.0 id=0xb03e8086 rev=0x04, CMD=0x0000 at boot (no driver: memory decode off), PMCSR=0x0008 (D0, NoSoftReset)
BAR0=0x80_1000_0000 (32 MiB) BAR4=0x80_1332_B000 (4 KiB)

| off | reg | value |
|---|---|---|
| 0x000 | INTERRUPT_STAT | 0x00000000 |
| 0x008 | GLOBAL_INT_MASK | 0x00000001 |
| 0x150 | TILE_FUSE | 0x00000001 (valid=1, config=0 -> no tiles disabled) |
| 0x154 | VPU_STATUS | 0x00000084 (ready=0, idle=0, dpu_idle=1, power_resource_own_ack=1, clk_own=0) |
| 0x148 | PLL_FREQ | 0x00000000 (PLL off, no workpoint requested) |
| 0x164 | D0I3_CONTROL | 0x00000000 |
| 0x168/16c/170 | TELEMETRY off/size/en | 0x00008f00 / 0x00000100 / 0x00000001 |
| 0x174 | FMIN_FUSE | 0x0000261a (min ratio 26, PN ratio 38) |
| 0x178 | FMAX_FUSE | 0x0000004c (max ratio 76) |
| others (WP_REQ*, CDYN, PCODE mbox, ATS/CFI err) | | 0x00000000 |

No 0xFFFFFFFF, valid fuse, coherent power-off idle state. CMD restored to 0x0000 afterwards.
REGV (BAR0, IP block) was deliberately **not** read: the IP is clock- and power-gated until the BTRS workpoint request.

## Offline compile on N5 (no NPU hardware)
- venv (uv, py3.12) with openvino 2026.5.1. The pip wheel ships only the NPU plugin; offline compile fails with
  "Plugin compiler is absent". The fix is the public npu_compiler release `npu_ud_2026_44_rc1`
  (l_vpux_compiler_l0_linux_ubuntu_24_04-7_10_1): copy `libopenvino_intel_npu_compiler{,_loader}.so` + `libopenvino_intel_npu_vm_runtime.so` into openvino/libs.
- `core.compile_model(m, "NPU", {"NPU_PLATFORM": "NPU5010"})` + `export_model`:
  - tiny MatMul+ReLU: 65,665 B
  - DTLN-aec model_128_1.onnx (in [1,1,257]x2 + state [1,2,128,2], out [1,1,257] + state): **1,462,422 B**
  - DTLN-aec model_128_2.onnx (in [1,1,512]x2 + state, out [1,1,512] + state): **3,059,862 B**
  - The blobs are ELF64 (`\x7fELF`, VPUX ELF). On Linux they load through zeGraphCreate (Level Zero graph ext, ZE_GRAPH_FORMAT_NATIVE);
    the UMD turns them into JSM command buffers that run through ivpu job submission (doorbell + JOB_QUEUE).
- `NPU_PLATFORM=5010` without the NPU prefix is rejected. `NPU_COMPILER_TYPE=DRIVER` needs a real device.

## What remains (M2 and later)
1. Boot (kext, reboot needed to load it): BTRS workpoint request -> host_ss reset/clock/NOC enable -> AON power island -> IP MMU (SMMUv3-like, ivpu_mmu.c) page tables -> load vpu_50xx_v1.bin (Feb 19 2026 build f693e2c0dc3) + boot params -> MSI -> JSM ping / heartbeat. That is about 3-5k lines of C++.
2. Runtime: a VPUX ELF loader (relocations, shave/DMA tasks; this is what the npu UMD's vpux_elf does), command-list/JOB_QUEUE submit, and a user client. Another 2-4k lines.
3. Expected saving: DTLN-aec today costs about 29-34% of one core while playing. AEC3+RNNoise idle is 12-16%. Moving DTLN to the NPU would take back about 15-20 points of one core during playback, roughly 1-2 W.
   But each DTLN frame is tiny (8 ms hop), so per-inference submit latency/IRQ cost matters. Mic-on-demand gating (no app using the mic means the pipeline sleeps) saves more, sooner, with zero kernel risk.


---

# Milestone 2: MeowNPU.kext 0.2.0 (staged, not yet loaded)

Source: `m2/`. Build it with `m2/build-meownpu-m2.sh` on the Mac build host (192.168.50.244); the output goes to `/tmp/meow-build-npu2/out`.

## Safety design: firmware boot only happens when userspace asks
- At boot, `start()` only does a few things. It matches `0xb03e8086`, maps BAR0 and BAR4, and reads the BTRS fuses (read-only). It also registers the MSI and a command gate, then stays idle.
  It does **not** power the NPU, enable bus master, allocate DMA memory, or touch the firmware.
- So if any part of power-up, MMU setup or firmware boot is wrong, X2 still boots to the desktop exactly as before. Nothing happens until someone runs
  `sudo meownpu-ctl boot` after login.
- If a boot fails, the kext calls `cmdSleep()`. That does IP reset, workpoint disable and D0i3, clears bus master and frees all DMA memory. The service then stays in the `failed` state.
- `stop()` (kextunload) powers the NPU down first, then frees memory and restores PCI CMD.
- The user client requires an administrator, and every command is serialized through an IOCommandGate.

## Bring-up sequence (ported from Linux drivers/accel/ivpu, LNL buttress + 40xx/50xx IP path)
| stage | Linux function | what it does |
|---|---|---|
| 10 | ivpu_hw_btrs_d0i3_disable | D0I3_CONTROL.I3=0, poll INPROGRESS |
| 11 | ivpu_hw_btrs_wp_drive(true) | WP_REQ_PAYLOAD0/1/2 (min/max/PN ratio, EPP 0x80, CDYN 0x80) + WP_REQ_CMD.SEND, then poll VPU_STATUS.READY |
| 12 | host_ss_configure + idle_gen_disable | NOC QREQN/QACCEPTN/QDENY checks, AON_VPU_IDLE_GEN.EN=0 |
| 13 | wait_for_clock_res_own_ack | VPU_STATUS.CLOCK_RESOURCE_OWN_ACK |
| 14 | pwr_domain_enable | 50XX AON_PWR_ISLAND_EN_POST_DLY=0 / STATUS_DLY=3, trickle, then island EN, poll STATUS0.MSS_CPU, CPR_CLK_EN, ISO_EN0 clear, CPR_RST_EN |
| 15 | host_ss_axi_enable + LNL port arbitration weights | TOP_SOCMMIO QREQN; weights 0xf711f711 / 0x0000f711 |
| 16 | top_noc_enable | TOP_NOC CPU_CTRL + HOSTIF_L2CACHE |
| 20-21 | ivpu_mmu_global/reserved ctx + ivpu_mmu_init/reset/enable | CDTAB (256x64 B), STRTAB (SID 0 and 3), CMDQ/EVTQ (16 entries), CR1, CR0 CMDQEN, CFGI_ALL+TLBI_NSNH_ALL+SYNC, EVTQEN, ATSCHK, IRQ_CTRL, SMMUEN, CD for SSID 0 and 1 (4-level 48-bit tables, PTE = AF\|USER\|NG\|valid) |
| 30 | ivpu_fw_parse + fw_mem_init + fw_load + boot_params_setup | header v1 checks, boot params/version/runtime at their fixed VAs, RO section, crit 512K and verbose 1M logs, shave-NN, IPC TX/RX 16K each, cold-boot vpu_boot_params (OS scheduling) |
| 40 | ivpu_hw_boot_fw | TCU snoop override, TBU MMUSSIDV, CPU_SS NOC TOP_MMIO, VERIFICATION_ADDRESS_LO = entry point + DONE |
| 41 | ivpu_wait_for_ready | polls the IPC FIFO for channel 0x3ff with data_addr 0x424f4f54 ("BOOT"), timeout 1 s |
| ping | ivpu_jsm_get_heartbeat | JSM QUERY_ENGINE_HB (0x1104) on ASYNC channel 0 -> expects HB_DONE (0x2204), measures latency |
| sleep | ivpu_hw_power_down | IP reset, then workpoint disable (wait CDYN=0), then D0I3 enable, bus master off, free DMA |

Not ported yet: warm boot (D0i3 save/restore, which would make waking faster), HWS priority bands, DCT, FW log reader, job submit (doorbell/JOB_QUEUE), user BO contexts.
DMA buffers are `IOBufferMemoryDescriptor::inTaskWithPhysicalMask` with a 40-bit mask and write-combined, so no clflush is needed. Page tables are 4K contiguous pages.

## Static verification (2026-12-13)
- Compile: 0 errors, 0 compiler warnings (`-Wall -Wextra`). The only notes are 3 `ld:` notes: ld_classic deprecated, plus libkmodc++ being built for 26.5. Both also show up on the existing MeowXE3 builds.
- Binary: UUID F69E862E-DB42-3FE0-A244-C2495ED253EC, 74,080 B, `_kmod_info` present, `nindirectsyms 0`, 354 undefined symbols.
- On X2 (read-only checks): `kmutil libraries -p MeowNPU.kext --undef-symbols` resolves **all 354 symbols** against the BootKC.
  They come from IOPCIFamily 2.9 (5), kpi.iokit 25.6.0 (284), kpi.libkern (61) and kpi.mach (4). `kmutil print-diagnostics`: "Dependencies: OK".
  The only diagnostics are ownership (501:20, because it sits in the staging dir) and the ad-hoc signature, which is the same as the other AuxKC kexts. Installing it fixes ownership.

## Staged on X2: ~/meowxe3-backups/meownpu-m2-20261213/
MeowNPU.kext, meownpu-ctl, vpu_50xx_v1.bin (725,040 B, linux-firmware, build f693e2c0dc3, 2026-02-19), undef.txt

## Install for the reboot window (adds MeowNPU to the AuxKC; it will not power anything at boot)
```
cd ~/meowxe3-backups/meownpu-m2-20261213
sudo cp -R MeowNPU.kext /Library/Extensions/ && sudo chown -R root:wheel /Library/Extensions/MeowNPU.kext && sudo chmod -R 755 /Library/Extensions/MeowNPU.kext
sudo mkdir -p /usr/local/share/meownpu /usr/local/bin && sudo cp vpu_50xx_v1.bin /usr/local/share/meownpu/ && sudo cp meownpu-ctl /usr/local/bin/
sudo kmutil load -p /Library/Extensions/MeowNPU.kext     # rebuilds AuxKC (keeps MeowXE3/AGDC/Accel/BT); approve if asked
sudo reboot
```
## Test after login
```
sudo meownpu-ctl status                 # state=off, fuses
sudo meownpu-ctl boot                   # power-up + MMU + fw boot; prints kr and ms
sudo meownpu-ctl status                 # state=booted, fw version, MMU CR0ACK=0x0d (CMDQEN|EVTQEN|SMMUEN)+ATSCHK
sudo meownpu-ctl ping 10                # JSM heartbeat + latency
sudo meownpu-ctl sleep                  # D0i3 power-down
log show --last 2m --predicate 'eventMessage CONTAINS "MeowNPU"'     # filtered only
```
## Rollback (no EFI change involved)
`sudo rm -rf /Library/Extensions/MeowNPU.kext && sudo kmutil load -p /Library/Extensions/MeowXE3.kext && sudo reboot` rebuilds the AuxKC without it.


---

# M2 hardware test + v0.2.1 shutdown quiesce (2026-12-13)

## Hardware result (X2, MeowNPU 0.2.0 loaded from AuxKC after a cold boot)
- `meownpu-ctl boot vpu_50xx_v1.bin` (725,040 B): **OK in 167.6 ms** (2nd boot after sleep: 426 ms). err_stage 0.
  fw = `Feb 19 2026*NPU50xx*build/ci/npu-fw-ci-ci_branch_UD202608_npu_release_26ww05-20260206_112046-32`.
  BTRS VPU_STATUS 0x84 -> 0x87, PLL_FREQ 0x26 (ratio 38 = PN), MMU CR0ACK 0x1d, GERROR 0.
- `ping 10`: 10/10 JSM QUERY_ENGINE_HB -> HB_DONE (0x2204), result 0, latency 74-334 us (steady ~75-100 us).
  heartbeat = 0 (expected: no compute job has run yet). MSI works: irq_count 10 after 10 pings.
- `sleep`: OK, VPU_STATUS 0x04, D0I3_CONTROL 0x04 (in D0i3), PLL 0. boot -> ping -> sleep cycle repeated OK. WindowServer unaffected.

## Warm-reboot hang (first boot with 0.2.0 in the AuxKC)
- `last`: many warm reboots succeeded earlier the same day (07:58->07:59, 08:00->08:01). The 10:25 shutdown -> hang -> cold boot 10:29 was the
  **first** boot with MeowNPU in the AuxKC. The 10:26 shutdownStall spindump comes from the old session (8682 s uptime, MeowNPU not loaded) and
  is the usual 1 s userspace stall seen on earlier reboots. No new .panic report was written.
- So the shutdown side cannot be blamed for that hang (the old kernel never loaded MeowNPU). The suspect is 0.2.0's start() at boot:
  it enabled PCI MEM decode and registered + enabled MSI on the NPU during early boot, then left CMD.MEM and MSI on for the whole session and
  across the next reset (no systemWillShutdown/PM). One sample each (warm hang, cold OK) is not proof; it needs a warm-reboot test with 0.2.1.

## v0.2.1 changes
- start(): only maps BARs, reads fuses with MEM on, then **restores PCI CMD to the firmware value (0x0000)**. No MSI at boot.
- MSI IOInterruptEventSource is attached in cmdBoot and detached in cmdSleep. cmdSleep also restores CMD (MEM+BME off).
- cmdStatus turns MEM on just for its reads when the device is off.
- systemWillShutdown() + PM (PMinit/joinPMtree/registerPowerDriver, 2 states): setPowerState(0)/shutdown/restart/stop -> quiesce =
  NPU sleep (IP reset + WP off + D0i3) if booted, MSI disabled + removed, CMD restored.
- Built UUID DAB631C3-C25F-3D92-B7DF-151A38ECD3F2, 0 warnings, nindirectsyms 0. AuxKC rebuilt with `kmutil load -z` keeping
  MeowXE3 1.0.21, Accel 1.0.18, AGDC 1.0.15, IntelPCIeBT 0.2.0, HighPointIOP/RR + MeowNPU 0.2.1. Takes effect on next boot.



---

# MeowNPU 0.2.2: sleep path fix (2026-12-13/14)

## Finding on 0.2.1
Isolated test (graphics idle, MeowXE3 1.0.21): boot 157 ms OK, ping 10/10 OK, then `meownpu-ctl sleep` -> X2 hard reset in the same second
(23:42:39 ET; no panic report, no shutdown-stall, "Previous shutdown cause: 5"). 0.2.0 sleep (same powerDown) never reset. The only sleep-path
differences in 0.2.1 were irqDetach() (MSI removal) and cmdRestore() (CMD <- 0x0000) at the end of cmdSleep.

## 0.2.2
- cmdSleep = 0.2.0 device-state behaviour by default: power down (IP reset, WP off, D0i3), BME off, free DMA memory, **MSI stays attached, CMD left as is**
  (CMD after sleep reads 0x0402 = MEM on, BME off, INTx-disable on).
- Test switches (default 0): `meownpu-ctl flags [n]` bit0 = sleep also detaches MSI, bit1 = sleep also restores CMD (0x0000). `flags 3` = 0.2.1 behaviour.
  Runtime only, not persistent.
- MSI detach + CMD restore remain in quiesce() = systemWillShutdown, setPowerState(0), stop(). `meownpu-ctl quiesce` runs the same function for testing.
- start() still restores CMD to 0x0000 and defers MSI to boot (the 0.2.1 warm-reboot fix).

## Results on X2 (flags 0)
- AuxKC rebuilt (kmutil load -z, all kexts, 1 "requires reboot" rc 28, no approval prompt), warm reboot OK (up in ~40 s).
- 1 isolated cycle, then 10 cycles with 4 s gaps (per-step sync'd logs in meownpu-m2-20261213/iso-v022-*.log): 11/11 boot OK
  (boot 109-371 ms, typically 120-300), 110/110 pings OK (first ~540 us, steady 60-120 us), sleep OK every time, no reset.
  CMD: 0x0000 -> 0x0406 booted -> 0x0402 after sleep.
- Warm reboot right after a cycle (state off, MSI attached, CMD 0x0402): OK, came back with state off and CMD restored to 0x0000 in the attach log.


## Open item (0.2.2)
`meownpu-ctl quiesce` run at runtime (boot, ping, sleep, quiesce-from-off sequence, started ~23:53 ET) was followed by X2 becoming unreachable (no route to host for 8+ min, i.e. hung or stuck at boot).
Per-step log: meownpu-m2-20261213/iso-v022-quiesce-*.log on X2 shows the last step reached. The same quiesce work during a real warm reboot completed fine, so
the runtime `quiesce` ioctl (MSI detach + CMD restore while the system is running) is the suspect, not sleep.

## Conclusion after the cold power-cycle (read-only, 2026-12-14 00:42 ET)
- `iso-v022-quiesce-20261213-205205.log`: boot 116.7 ms OK, ping 3/3 OK, sleep OK (CMD 0x0402), then `quiesce` (NPU already off, MSI still attached,
  CMD 0x0402) returned **kr=0x0 at 23:52:06 ET**. The next line, the CMD read after quiesce, was never written. So the hang came right after the
  runtime quiesce returned, i.e. after MSI detach + CMD 0x0402 -> 0x0000 on an idle NPU.
- No new .panic (newest is still 07:46 PST) and no new shutdown-stall report for this event. The unified log of that session ends at 20:52:05 PST,
  with no MeowNPU message around the hang. The next boot (21:24 PST = 00:24 ET, the user's cold power-cycle) logged "Previous shutdown cause: 5".
- Verdict: runtime quiesce is the culprit, strongly indicated by one event, not proven by repetition. It is the same pair of operations 0.2.1 did at the
  end of sleep, which reset X2. The same quiesce during a real shutdown/warm reboot is fine, so the problem is doing it while the OS keeps running.
- Guard (ctl side only, kext unchanged and not reinstalled): `meownpu-ctl quiesce` and `meownpu-ctl flags n` with bit 0 or bit 1 set now refuse
  (exit 3) unless `MEOWNPU_UNSAFE_RUNTIME_QUIESCE=1` is set. `flags` with no argument (read) and `flags 0` are still allowed.
  Built on the Mac host, 0 errors; not installed on X2. The installed /usr/local/bin/meownpu-ctl still has the unguarded commands, so don't run them.
  The kext still accepts the ioctls; a kext-side refusal would need an AuxKC rebuild.


## 0.2.3 — warm D0i3 sleep/wake (2026-12-14, live on X2)

New selectors: kMeowNPUSleepWarm=6 / kMeowNPUWake=7; ctl commands sleepwarm / wake. State 4 = warm-sleep.

- sleepwarm: JSM PWR_D0I3_ENTER (0x1202, send_response=1) on GEN_CMD (chan 10), expects 0x2302, polls VPU_STATUS IDLE, masks IRQs, powerDown() (IP reset + WP off + D0i3), BME off. All memory is kept (fw image, boot params, MMU tables). warm entry = boot_params.save_restore_ret_address; if it is 0 or anything fails -> free all, state off (next boot cold).
- wake: BME on, powerUp(), mmuInit() (now idempotent: only reprograms registers when the tables already exist), boot params d0i3_residency_time_us / save_restore_ret_address=0 / boot_type=WARMBOOT, bootFw(warm entry), waitBootMsg, IRQs enabled. On failure: full cold power down + free, state off, rc != 0 -> caller cold boots. cmdBoot from warm-sleep tries wake first.
- sleep from warm-sleep just drops memory. quiesce (shutdown only) still works from any state. PCI CMD / MSI are never touched at runtime (the 0.2.2 rule).
- REGV status reads and IRQ handling only in powered/booted state (IP is gated in warm sleep).

X2 measurements (21 cycles, 0 failures, 63/63 pings OK after wakes):

| | time |
|---|---|
| cold boot (fw load + boot) | 140 ms |
| sleepwarm | 0.43–0.66 ms |
| warm wake | 1.35–1.55 ms |

Test script: warm-run.sh <log> <cycles>.

## NPU offload of the X2 audio processing — not done yet (keep CPU path)

The mic denoise (DTLN), AEC3 and speaker EQ stay on the CPU. Running DTLN on the NPU needs a VPUX ELF loader + command buffer / job submission runtime (JSM job queue, doorbells, VPU-side buffer mapping) on top of MeowNPU, estimated 2–4k lines. The DTLN blobs are already compiled offline for NPU5010 (model_128_{1,2}_5010.blob on N5). The EQ (a few biquads) is not worth moving. With x2-mic-denoise 3.1 on-demand gating the idle cost is already 0.12% of a core; capture-active ~9% (AEC3 + RNNoise). The --npu-wake hook in x2-mic-denoise stays off until there is inference to run; with 0.2.3 it can use wake/sleepwarm (1.4 ms) instead of a 140 ms cold boot.



## 0.3.x — NPU inference runtime (2026-12-14, MeowNPU 0.3.2 live on X2)

DTLN-aec 128 now runs on the NPU5010 under macOS: kext job submission + userland ELF loader.

Kernel (MeowNPU 0.3.2, m2/):
- user MMU context SSID 2 (own page table, CD without the A bit, like ivpu user contexts)
- BoAlloc(size, type) -> handle + NPU VA (fw -> 0x1_0000_0000, shave -> 0x8000_0000, dma -> 0x2_0000_0000, as ivpu_gem ranges for 50xx), mapped to the client with IOConnectMapMemory64(type = handle), write-combined; BoFreeAll / client close unmaps + TLBI_NH_ASID
- OS-scheduler job queue (ivpu_job.c): 4 KiB global jobq, JSM REGISTER_DB (db 1, ssid 2) on first submit, Submit pushes vpu_job_queue_entry + doorbell; JobWait drains the IPC FIFO for JOB_DONE (JOB_RET channel), sleeping on the command gate until the MSI (2 ms poll tick fallback)
- Debug selector (last IPC rc/resp, last 8 IPC messages, jobq head/tail, MMU event queue)
- user client type 1 = unprivileged inference client (no boot/cold sleep/flags/quiesce)
- 0.3.1 fix: ipcSendRecv copied only 8 payload bytes (register_db lost jobq_base/size/ssid)

Userland (rt/): meownpu-rt = npu_compiler_elf HostParsedInference (from intel/linux-npu-driver third_party, built for macOS) + BufferManager over BoAlloc + UMD command buffer layout (CommandHeader: ctx save area, fence, vpu_cmd_buffer_header, VPU_CMD_INFERENCE_EXECUTE + VPU_CMD_FENCE_SIGNAL, job cmd API 4.15 = fw), NNRT/MI 11.13 from the fw header. C API in meownpu_rt.h.

Measurements on X2 (blobs model_128_{1,2}_5010.blob, compat "npu=5010;t=3;mi=11.13"):

| | result |
|---|---|
| milestone 1, 64 blocks vs OpenVINO CPU fp32, reference states | 0 fails; mask SNR 39.5 dB (maxabs 0.053), m1 state 52.4 dB, m2 output 44.6 dB (maxabs 3.5e-4), m2 state 69.8 dB |
| latency per 8 ms hop (2 jobs), spin wait (0.3.1) | 0.50 ms avg, CPU 7.65 % of a core |
| latency per 8 ms hop, irq wait (0.3.2) | 0.81 ms avg (single job ~0.4 ms), 1.1 ms in the paced loop, max 1.8 ms; CPU 2.19 % of a core (test loop) |
| CPU path (ORT 1.20.1, 1 thread), same pacing | 0.71 ms compute per hop, 6.8 % of a core (dtln-cpu-bench) |
| dtln.c closed loop 20 s, CPU vs NPU (dtln-npu-ab) | CPU 16.4 % vs NPU 4.5 % of a core; 5000 jobs 0 fails, 3 warm sleep/wake cycles; output SNR 33.2 dB vs CPU (max diff 0.0028, -51 dBFS) |
| fallback: NPU cold-slept mid-stream | job error -> NPU disabled, CPU continues seamlessly (853 blocks on ORT, output still 34 dB vs CPU) |

Known: the first cold boot right after a host reboot failed once (stage 41 boot-msg timeout); a retry boots. x2-mic-denoise retries 3x.
