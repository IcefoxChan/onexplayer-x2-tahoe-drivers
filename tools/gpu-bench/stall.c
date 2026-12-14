// stall.c: what moved during a >100 ms gap in panel frames
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include <mach/mach_time.h>
static long long rd(const char *n) { long long v = 0; size_t l = sizeof v; int iv; if (sysctlbyname(n, &v, &l, NULL, 0)) return -1; if (l == 4) { memcpy(&iv, &v, 4); return iv; } return v; }
static const char *c[] = { "debug.nmxfb_panel_ordered", "debug.nmxfb_ord_wait_us", "debug.nmxfb_ord_waited", "debug.nmxaccel_gpu_rotate_flip_us",
 "debug.nmxaccel_gpu_rotate_flush_us", "debug.nmxaccel_gpu_rotate_flips", "debug.nmxfb_follow_ticks", "debug.nmxfb_settle_checks", "debug.nmxgpu_awake_samples", "debug.nmxgpu_samples", 0 };
int main(int argc, char **argv) {
  double secs = argc > 1 ? atof(argv[1]) : 5; int nc = 0; while (c[nc]) nc++;
  mach_timebase_info_data_t tb; mach_timebase_info(&tb);
  uint64_t t0 = mach_absolute_time(), end = t0 + (uint64_t)(secs * 1e9) * tb.denom / tb.numer;
  long long last[16], atlast[16]; for (int i = 0; i < nc; i++) last[i] = atlast[i] = rd(c[i]); uint64_t tl = t0; int shown = 0;
  while (mach_absolute_time() < end) {
    long long v[16]; for (int i = 0; i < nc; i++) v[i] = rd(c[i]); uint64_t t = mach_absolute_time();
    if (v[0] != last[0]) {
      double gap = (double)(t - tl) * tb.numer / tb.denom / 1e6;
      if (gap > 100 && shown < 8) { shown++; printf("gap %.1f ms at +%.3f s:", gap, (double)(tl - t0) * tb.numer / tb.denom / 1e9);
        for (int i = 1; i < nc; i++) printf(" %s+%lld", c[i] + 6, v[i] - atlast[i]); printf("\n"); }
      tl = t; for (int i = 0; i < nc; i++) atlast[i] = v[i];
    }
    for (int i = 0; i < nc; i++) last[i] = v[i];
    usleep(300);
  }
  return 0; }
