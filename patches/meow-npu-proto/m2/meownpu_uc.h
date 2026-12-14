// meownpu_uc.h - user client ABI shared by MeowNPU.kext and meownpu-ctl
#pragma once
#include <stdint.h>
enum { kMeowNPUStatus = 0, kMeowNPUBoot = 1, kMeowNPUPing = 2, kMeowNPUSleep = 3, kMeowNPUFlags = 4, kMeowNPUQuiesce = 5, kMeowNPUSleepWarm = 6, kMeowNPUWake = 7, kMeowNPUMethodCount = 8 };
// kMeowNPUFlags (scalar in: new flags, scalar out: previous flags). Default 0 = safe: sleep leaves MSI attached and PCI CMD as is (0.2.0 behaviour).
enum { kMeowFlagSleepDetachMsi = 1, kMeowFlagSleepRestoreCmd = 2 };
enum { kMeowStateOff = 0, kMeowStatePowered = 1, kMeowStateBooted = 2, kMeowStateFailed = 3, kMeowStateWarmSleep = 4 }; // WarmSleep: fw state saved by PWR_D0I3_ENTER, IP in D0i3, memory kept
struct MeowNPUStatus {
    uint32_t state, last_err_stage, last_err;
    uint32_t vpu_status, tile_fuse, fmin_fuse, fmax_fuse, pll_freq, d0i3_ctrl, btrs_int_stat;
    uint32_t mmu_cr0ack, mmu_gerror, mmu_cmdq_cons, mmu_evtq_prod, icb_status0, ipc_fifo_stat;
    uint32_t irq_count, boot_count;
    uint64_t last_boot_ns, last_ping_ns, last_heartbeat;
    char fw_version[96];
};
struct MeowNPUPing { uint32_t result, resp_type; uint64_t heartbeat, latency_ns; };
