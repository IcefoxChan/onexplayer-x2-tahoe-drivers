# MeowNPU prototype — Intel Panther Lake NPU (pci8086,b03e, vpu_50xx / NPU5010) on macOS 26.7.3 (X2)

Status (2026-12-13): **Milestone 1 PASSED** (read-only BTRS probe, real register values) ·
**Milestone 2 NOT attempted** · **Offline NPU5010 blob compilation on N5 Linux PASSED**.

## Why Milestone 1 used a userspace probe, not the kext
X2 loads third-party kexts only from the AuxKC (MeowXE3, AGDC, Accel, BT transport live there).
\`kmutil load\` of a new kext would rebuild the AuxKC and only take effect after a reboot, which breaks the
"no reboot / no persistent change" rule. So \`MeowNPU.kext\` was **built and verified, but not loaded**.
The same reads were done from userspace through IOPCIFamily's \`IOPCIDiagnosticsClient\`
(\`kIOPCIDiagnosticsClientType 0x99000001\` on \`AppleACPIPCI\`, x86_64 enables it): config read/write + 64-bit MMIO read.
Nothing gets loaded into the kernel and nothing persists.

Files:
- \`meownpu-probe.c\`: userspace M1 probe. \`sudo /tmp/meownpu-probe --enable-mem [--regv]\`. It sets PCI CMD.MEM only for the reads, then puts CMD back to its original value (0x0000).
- \`MeowNPU.kext\` source (\`MeowNPU.cpp\`, \`Info.plist\`, \`build-meownpu.sh\`): the same probe as an IOService on \`IOPCIMatch 0xb03e8086\`.
  Build result on the Mac build host: UUID 740FF814-3E66-3D34-B986-5783945D71B7, \`_kmod_info\` present, \`nindirectsyms 0\` (ld_classic), 0 warnings.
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
  "Plugin compiler is absent". The fix is the public npu_compiler release \`npu_ud_2026_44_rc1\`
  (l_vpux_compiler_l0_linux_ubuntu_24_04-7_10_1): copy \`libopenvino_intel_npu_compiler{,_loader}.so\` + \`libopenvino_intel_npu_vm_runtime.so\` into openvino/libs.
- \`core.compile_model(m, "NPU", {"NPU_PLATFORM": "NPU5010"})\` + \`export_model\`:
  - tiny MatMul+ReLU: 65,665 B
  - DTLN-aec model_128_1.onnx (in [1,1,257]x2 + state [1,2,128,2], out [1,1,257] + state): **1,462,422 B**
  - DTLN-aec model_128_2.onnx (in [1,1,512]x2 + state, out [1,1,512] + state): **3,059,862 B**
  - The blobs are ELF64 (\`\x7fELF\`, VPUX ELF). On Linux they load through zeGraphCreate (Level Zero graph ext, ZE_GRAPH_FORMAT_NATIVE);
    the UMD turns them into JSM command buffers that run through ivpu job submission (doorbell + JOB_QUEUE).
- \`NPU_PLATFORM=5010\` without the NPU prefix is rejected. \`NPU_COMPILER_TYPE=DRIVER\` needs a real device.

## What remains (M2 and later)
1. Boot (kext, reboot needed to load it): BTRS workpoint request -> host_ss reset/clock/NOC enable -> AON power island -> IP MMU (SMMUv3-like, ivpu_mmu.c) page tables -> load vpu_50xx_v1.bin (Feb 19 2026 build f693e2c0dc3) + boot params -> MSI -> JSM ping / heartbeat. That is about 3-5k lines of C++.
2. Runtime: a VPUX ELF loader (relocations, shave/DMA tasks; this is what the npu UMD's vpux_elf does), command-list/JOB_QUEUE submit, and a user client. Another 2-4k lines.
3. Expected saving: DTLN-aec today costs about 29-34% of one core while playing. AEC3+RNNoise idle is 12-16%. Moving DTLN to the NPU would take back about 15-20 points of one core during playback, roughly 1-2 W.
   But each DTLN frame is tiny (8 ms hop), so per-inference submit latency/IRQ cost matters. Mic-on-demand gating (no app using the mic means the pipeline sleeps) saves more, sooner, with zero kernel risk.
