// meownpu_uc.h - user client ABI shared by MeowNPU.kext and meownpu-ctl
#pragma once
#include <stdint.h>
enum { kMeowNPUStatus = 0, kMeowNPUBoot = 1, kMeowNPUPing = 2, kMeowNPUSleep = 3, kMeowNPUFlags = 4, kMeowNPUQuiesce = 5, kMeowNPUSleepWarm = 6, kMeowNPUWake = 7,
       kMeowNPUBoAlloc = 8, kMeowNPUBoFreeAll = 9, kMeowNPUSubmit = 10, kMeowNPUJobWait = 11, kMeowNPUDebug = 12, kMeowNPUMethodCount = 13 };
// 0.3.0 inference: BoAlloc(size, type 0=fw 1=shave 2=dma) -> (handle, npu va); map with IOConnectMapMemory64(type = handle).
// Submit(cmdbuf npu va of vpu_cmd_buffer_header) -> job id; JobWait(job id, timeout us) -> (job_status, wait ns, evtq_prod).
enum { kMeowBoFw = 0, kMeowBoShave = 1, kMeowBoDma = 2 };
#define MEOWNPU_USER_SSID 2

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
struct MeowNPUMsgLog { uint32_t chan, type, status, request_id, result, w[6]; };
struct MeowNPUDebug { int32_t last_ipc_rc; uint32_t last_ipc_type, last_resp_type, last_resp_result, db_reg, jobq_head, jobq_tail, done_id, done_status, jobs_done, jobs_submitted, msg_count, evtq_prod, evtq_cons, irq_count, ubo_count;
    uint64_t jobq_vpu; struct MeowNPUMsgLog msgs[8]; uint32_t evt[4][8]; };
struct MeowNPUPing { uint32_t result, resp_type; uint64_t heartbeat, latency_ns; };
