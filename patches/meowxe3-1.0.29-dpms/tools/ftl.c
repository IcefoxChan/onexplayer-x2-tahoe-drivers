#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include <mach/mach_time.h>
static long long rd(const char *n) { long long v = 0; size_t l = sizeof v; int iv; if (sysctlbyname(n, &v, &l, NULL, 0)) return -1; if (l == 4) { memcpy(&iv, &v, 4); return iv; } return v; }
int main(int argc, char **argv) { double secs = argc > 1 ? atof(argv[1]) : 3; mach_timebase_info_data_t tb; mach_timebase_info(&tb);
  uint64_t t0 = mach_absolute_time(), end = t0 + (uint64_t)(secs * 1e9) * tb.denom / tb.numer, tl = t0, rs = 0; long long last = rd("debug.nmxfb_panel_ordered"); int run = 0;
  while (mach_absolute_time() < end) { long long v = rd("debug.nmxfb_panel_ordered"); uint64_t t = mach_absolute_time();
    if (v != last) { double gap = (double)(t - tl) * tb.numer / tb.denom / 1e6;
      if (gap > 25) { if (run) printf("run %d frames %.0f ms | ", run, (double)(tl - rs) * tb.numer / tb.denom / 1e6); printf("gap %.0f ms @%.3f\n", gap, (double)(tl - t0) * tb.numer / tb.denom / 1e9); run = 0; rs = t; }
      if (!run) rs = t; run += (int)(v - last); tl = t; last = v; }
    usleep(300); }
  return 0; }