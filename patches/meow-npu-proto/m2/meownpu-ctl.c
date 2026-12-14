// meownpu-ctl: userspace control for MeowNPU.kext (status | boot <fw> | ping [n] | sleep)
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mach/mach_time.h>
#include <time.h>
#include "meownpu_uc.h"
static const char *stname(uint32_t s) { return s == 0 ? "off" : s == 1 ? "powered" : s == 2 ? "booted" : s == 4 ? "warm-sleep" : "failed"; }
static int unsafe_ok(const char *what) {
  const char *e = getenv("MEOWNPU_UNSAFE_RUNTIME_QUIESCE");
  if (e && !strcmp(e, "1")) return 1;
  fprintf(stderr, "refused: %s detaches the NPU MSI and writes PCI CMD=0x0000 while macOS is running; this hung X2 at 23:52 ET on 2026-12-13.\n"
                  "Debug only: set MEOWNPU_UNSAFE_RUNTIME_QUIESCE=1 to allow it.\n", what);
  return 0;
}
int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: meownpu-ctl status|boot <fw>|ping [n]|sleep|sleepwarm|wake|flags [n]|quiesce\n"); return 64; }
  io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("MeowNPU"));
  if (!s) { fprintf(stderr, "MeowNPU service not found (kext not loaded?)\n"); return 1; }
  io_connect_t c; kern_return_t kr = IOServiceOpen(s, mach_task_self(), 0, &c);
  if (kr) { fprintf(stderr, "IOServiceOpen 0x%x (run with sudo)\n", kr); return 1; }
  const char *cmd = argv[1];
  if (!strcmp(cmd, "status")) {
    struct MeowNPUStatus st; size_t sz = sizeof st;
    kr = IOConnectCallStructMethod(c, kMeowNPUStatus, NULL, 0, &st, &sz);
    if (kr) { fprintf(stderr, "status kr=0x%x\n", kr); return 1; }
    printf("state=%s err_stage=%u err=%d boots=%u irqs=%u\n", stname(st.state), st.last_err_stage, (int)st.last_err, st.boot_count, st.irq_count);
    printf("BTRS VPU_STATUS=0x%08x TILE_FUSE=0x%08x FMIN=0x%08x FMAX=0x%08x PLL_FREQ=0x%08x D0I3=0x%08x INT_STAT=0x%08x\n", st.vpu_status, st.tile_fuse, st.fmin_fuse, st.fmax_fuse, st.pll_freq, st.d0i3_ctrl, st.btrs_int_stat);
    printf("MMU CR0ACK=0x%08x GERROR=0x%08x CMDQ_CONS=0x%08x EVTQ_PROD=0x%08x | ICB0=0x%08x IPC_FIFO_STAT=0x%08x\n", st.mmu_cr0ack, st.mmu_gerror, st.mmu_cmdq_cons, st.mmu_evtq_prod, st.icb_status0, st.ipc_fifo_stat);
    printf("fw='%s' last_boot=%.3f ms last_ping=%.1f us heartbeat=%llu\n", st.fw_version, st.last_boot_ns / 1e6, st.last_ping_ns / 1e3, (unsigned long long)st.last_heartbeat);
  } else if (!strcmp(cmd, "boot")) {
    const char *p = argc > 2 ? argv[2] : "/usr/local/share/meownpu/vpu_50xx_v1.bin";
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *buf = malloc(n); if (fread(buf, 1, n, f) != (size_t)n) { perror("read"); return 1; } fclose(f);
    uint64_t in[2] = { (uint64_t)(uintptr_t)buf, (uint64_t)n }; uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    kr = IOConnectCallScalarMethod(c, kMeowNPUBoot, in, 2, NULL, NULL);
    printf("boot %s (%ld bytes): kr=0x%x in %.2f ms\n", p, n, kr, (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1e6);
    free(buf); if (kr) return 2;
  } else if (!strcmp(cmd, "ping")) {
    int cnt = argc > 2 ? atoi(argv[2]) : 1;
    for (int i = 0; i < cnt; i++) {
      struct MeowNPUPing pg; size_t sz = sizeof pg;
      kr = IOConnectCallStructMethod(c, kMeowNPUPing, NULL, 0, &pg, &sz);
      printf("ping %d: kr=0x%x resp=0x%x result=0x%x heartbeat=%llu latency=%.1f us\n", i, kr, pg.resp_type, pg.result, (unsigned long long)pg.heartbeat, pg.latency_ns / 1e3);
      if (kr) return 2;
    }
  } else if (!strcmp(cmd, "sleep")) {
    kr = IOConnectCallScalarMethod(c, kMeowNPUSleep, NULL, 0, NULL, NULL);
    printf("sleep: kr=0x%x\n", kr); if (kr) return 2;
  } else if (!strcmp(cmd, "sleepwarm") || !strcmp(cmd, "wake")) {
    uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    kr = IOConnectCallScalarMethod(c, !strcmp(cmd, "wake") ? kMeowNPUWake : kMeowNPUSleepWarm, NULL, 0, NULL, NULL);
    printf("%s: kr=0x%x in %.2f ms\n", cmd, kr, (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1e6); if (kr) return 2;
  } else if (!strcmp(cmd, "flags")) {
    if (argc > 2 && (strtoull(argv[2], NULL, 0) & 3) && !unsafe_ok("flags bit 0/1")) return 3;
    uint64_t in = argc > 2 ? strtoull(argv[2], NULL, 0) : 0, out = 0; uint32_t oc = 1;
    kr = IOConnectCallScalarMethod(c, kMeowNPUFlags, &in, argc > 2 ? 1 : 0, &out, &oc);
    printf("flags: kr=0x%x previous=%llu (1=sleep detaches MSI, 2=sleep restores CMD)%s\n", kr, (unsigned long long)out, argc > 2 ? " new set" : ""); if (kr) return 2;
  } else if (!strcmp(cmd, "quiesce")) {
    if (!unsafe_ok("quiesce")) return 3;
    kr = IOConnectCallScalarMethod(c, kMeowNPUQuiesce, NULL, 0, NULL, NULL);
    printf("quiesce: kr=0x%x\n", kr); if (kr) return 2;
  } else { fprintf(stderr, "unknown command\n"); return 64; }
  IOServiceClose(c); return 0;
}
