// fmeas.c: frame timing from MeowXE3Accel counters. usage: fmeas <secs> [label]
// polls debug.nmxfb_panel_ordered every 0.5 ms; reports panel frames/s, frame-interval percentiles, per-frame
// flip/flush/ord-wait means, and the async-flip / gpu sampler sysctls when present.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include <mach/mach_time.h>
static long long rd(const char *n) { long long v = 0; size_t l = sizeof v; int iv; if (sysctlbyname(n, &v, &l, NULL, 0)) return -1; if (l == 4) { memcpy(&iv, &v, 4); return iv; } return v; }
static const char *ctr[] = { "debug.nmxfb_panel_ordered", "debug.nmxaccel_gpu_rotate_flips", "debug.nmxaccel_gpu_rotate_flip_us",
  "debug.nmxaccel_gpu_rotate_flush_us", "debug.nmxfb_ord_wait_us", "debug.nmxfb_ord_waited", "debug.nmxfb_panel_slow",
  "debug.nmxaccel_gpu_rotate_refused", "debug.nmxaccel_gpu_rotate_stale", "debug.nmxaccel_gpu_rotate_nocomp",
  "debug.nmxfb_async_flips", "debug.nmxfb_async_wait_us", "debug.nmxfb_async_fallbacks", "debug.nmxfb_async_submit_us", 0 };
static int cmpd(const void *a, const void *b) { double x = *(double *)a, y = *(double *)b; return x < y ? -1 : x > y; }
int main(int argc, char **argv) {
  double secs = argc > 1 ? atof(argv[1]) : 10; const char *lab = argc > 2 ? argv[2] : "run";
  int nc = 0; while (ctr[nc]) nc++;
  long long a[32], b[32]; for (int i = 0; i < nc; i++) a[i] = rd(ctr[i]);
  mach_timebase_info_data_t tb; mach_timebase_info(&tb);
  uint64_t t0 = mach_absolute_time(), end = t0 + (uint64_t)(secs * 1e9) * tb.denom / tb.numer;
  static double iv[200000]; int n = 0; long long last = rd(ctr[0]); uint64_t tl = 0;
  while (mach_absolute_time() < end) {
    long long v = rd(ctr[0]); uint64_t t = mach_absolute_time();
    if (v > last) { if (tl && n < 200000) iv[n++] = (double)(t - tl) * tb.numer / tb.denom / 1e6 / (double)(v - last); tl = t; last = v; }
    usleep(500);
  }
  double el = (double)(mach_absolute_time() - t0) * tb.numer / tb.denom / 1e9;
  for (int i = 0; i < nc; i++) b[i] = rd(ctr[i]);
  long long fr = b[0] - a[0], rf = b[1] - a[1];
  qsort(iv, n, sizeof(double), cmpd);
  double sum = 0, stall = 0; int over12 = 0, over17 = 0, nst = 0; for (int i = 0; i < n; i++) { sum += iv[i]; if (iv[i] > 12.5) over12++; if (iv[i] > 17) over17++; if (iv[i] > 100) { nst++; stall += iv[i]; } }
  printf("[%s] %.1fs panel frames %lld (%.1f fps), gpurot flips %lld\n", lab, el, fr, fr / el, rf);
  if (n) printf("  stalls >100ms: %d (%.0f ms); fps outside stalls %.1f\n", nst, stall, (fr - nst) / (el - stall / 1000.0));
  if (n) printf("  interval ms: mean %.2f p50 %.2f p90 %.2f p99 %.2f max %.2f | >12.5ms %d (%.1f%%) >17ms %d\n", sum / n, iv[n / 2], iv[n * 9 / 10], iv[n * 99 / 100], iv[n - 1], over12, 100.0 * over12 / n, over17);
  if (rf > 0) printf("  per flip: flip(commit) %.2f ms, flush %.2f ms\n", (b[2] - a[2]) / 1000.0 / rf, (b[3] - a[3]) / 1000.0 / rf);
  if (b[5] - a[5] > 0) printf("  ord wait (GPU publish): %.2f ms avg over %lld waited frames; slow(>16ms) %lld\n", (b[4] - a[4]) / 1000.0 / (b[5] - a[5]), b[5] - a[5], b[6] - a[6]);
  printf("  refused %lld stale %lld nocomp %lld\n", b[7] - a[7], b[8] - a[8], b[9] - a[9]);
  if (a[10] >= 0) { long long af = b[10] - a[10]; printf("  async flips %lld, fallbacks %lld, wait-prev %.2f ms/flip, submit %.3f ms/flip\n", af, b[12] - a[12], af ? (b[11] - a[11]) / 1000.0 / af : 0, af ? (b[13] - a[13]) / 1000.0 / af : 0); }
  return 0;
}
