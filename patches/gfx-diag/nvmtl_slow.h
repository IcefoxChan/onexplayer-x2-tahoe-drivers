/* nvmtl_slow.h -- gfx-opt 0011: log API calls that block the caller (allocation, surface import, pipeline/library creation,
 * command-buffer waits) for longer than a threshold. Inert unless a call is slow: one clock read on entry and exit.
 * NVMTL_SLOW_MS (default 4) sets the threshold for allocations/pipelines; waits use max(20, that). NVMTL_SLOW=0 or
 * /var/db/nvmtl-slow-off turns it off. At most 3000 lines per process. */
#ifndef NVMTL_SLOW_H
#define NVMTL_SLOW_H
#include <time.h>
#include <pthread.h>
#include <unistd.h>
void nvlog(const char *fmt, ...);
typedef struct { unsigned long long t0; const char *what; unsigned long a, b; unsigned minms; } nvslow_t;
static unsigned long long nvslow_thresh_ns(unsigned minms) {
    static long long th = -2;
    if (th == -2) { const char *e = getenv("NVMTL_SLOW"); const char *m = getenv("NVMTL_SLOW_MS");
        th = ((e && e[0] == '0') || access("/var/db/nvmtl-slow-off", F_OK) == 0) ? -1 : (m ? atoll(m) : 4) * 1000000ll; }
    if (th < 0) return ~0ull;
    unsigned long long w = (unsigned long long)minms * 1000000ull;
    return (unsigned long long)th > w ? (unsigned long long)th : w;
}
static void nvslow_end(nvslow_t *s) {
    if (!s->t0) return;
    unsigned long long ns = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) - s->t0;
    if (ns < nvslow_thresh_ns(s->minms)) return;
    static volatile int n; if (__sync_add_and_fetch(&n, 1) > 3000) return;
    nvlog("slow: %s %lux%lu took %.1f ms on %s thread (t=%.3f)", s->what, s->a, s->b, ns / 1e6,
          pthread_main_np() ? "main" : "a worker", (double)s->t0 / 1e9);
}
#define NVSLOWT(w, x, y, ms) __attribute__((cleanup(nvslow_end), unused)) nvslow_t _nvslow = { nvslow_thresh_ns(ms) == ~0ull ? 0 : clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW), w, (unsigned long)(x), (unsigned long)(y), ms };
#define NVSLOW(w, x, y) NVSLOWT(w, x, y, 0)
#endif
