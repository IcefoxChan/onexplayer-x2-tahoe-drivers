// npu-dtln-test: milestone 1/2 - run DTLN-aec 128 blobs on the NPU against CPU reference vectors.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/resource.h>
#include "meownpu_rt.h"
static float *rd(const char *dir, const char *n, size_t *cnt) { char p[512]; snprintf(p, sizeof p, "%s/%s.f32", dir, n); FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); } fseek(f, 0, SEEK_END); long s = ftell(f); fseek(f, 0, SEEK_SET); float *b = malloc(s); fread(b, 1, s, f); fclose(f); *cnt = s / 4; return b; }
static double cpu_s(void) { struct rusage u; getrusage(RUSAGE_SELF, &u); return u.ru_utime.tv_sec + u.ru_stime.tv_sec + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6; }
typedef struct { double maxabs, se, sr; } Err;
static void acc(Err *e, const float *a, const float *r, int n) { for (int i = 0; i < n; i++) { double d = fabs(a[i] - r[i]); if (d > e->maxabs) e->maxabs = d; e->se += d * d; e->sr += (double)r[i] * r[i]; } }
static void pe(const char *k, Err *e) { printf("  %-10s maxabs %.3g  SNR %.1f dB\n", k, e->maxabs, 10 * log10(e->sr / (e->se + 1e-30))); }
int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "ref", *b1 = argc > 2 ? argv[2] : "model_128_1_5010.blob", *b2 = argc > 3 ? argv[3] : "model_128_2_5010.blob";
    int iters = argc > 4 ? atoi(argv[4]) : 0;
    if (mrt_open()) return 1;
    uint32_t bc = 0; int st = mrt_state(&bc); printf("npu state %d boots %u\n", st, bc);
    if (st == 4) { int r = mrt_wake(); printf("wake rc %d\n", r); }
    if (mrt_state(NULL) != 2) { printf("NPU not booted\n"); return 3; }
    mrt_model *m1 = mrt_load(b1, 0xb000d, 1), *m2 = mrt_load(b2, 0xb000d, 2);
    if (!m1 || !m2) return 4;
    size_t n; float *i3 = rd(dir, "m1_in3", &n), *i4 = rd(dir, "m1_in4", &n), *i5 = rd(dir, "m1_in5", &n), *o0 = rd(dir, "m1_out0", &n), *o1 = rd(dir, "m1_out1", &n);
    float *i6 = rd(dir, "m2_in6", &n), *i7 = rd(dir, "m2_in7", &n), *i8 = rd(dir, "m2_in8", &n), *p0 = rd(dir, "m2_out0", &n), *p1 = rd(dir, "m2_out1", &n);
    int B = (int)(n / 512);
    // input order follows blob metadata: m1 {input_3, input_5, input_4}, m2 {input_6, input_8, input_7}
    float *a0 = mrt_io(m1, 0, 0, 0), *a1 = mrt_io(m1, 0, 1, 0), *a2 = mrt_io(m1, 0, 2, 0), *y0 = mrt_io(m1, 1, 0, 0), *y1 = mrt_io(m1, 1, 1, 0);
    float *c0 = mrt_io(m2, 0, 0, 0), *c1 = mrt_io(m2, 0, 1, 0), *c2 = mrt_io(m2, 0, 2, 0), *z0 = mrt_io(m2, 1, 0, 0), *z1 = mrt_io(m2, 1, 1, 0);
    Err e1a = {0}, e1b = {0}, e2a = {0}, e2b = {0}; uint64_t ns, t1 = 0, t2 = 0, tmax = 0; int fails = 0;
    float out0[257], out1[512], q0[512], q1[512];
    for (int b = 0; b < B; b++) {
        memcpy(a0, i3 + b * 257, 1028); memcpy(a1, i5 + b * 512, 2048); memcpy(a2, i4 + b * 257, 1028);
        int r = mrt_run(m1, 50000, &ns); t1 += ns; if (ns > tmax) tmax = ns; if (r) { fails++; printf("m1 block %d rc %d\n", b, r); fflush(stdout); mrt_debug_dump(); if (fails > 3) return 5; continue; }
        memcpy(out0, y0, 1028); memcpy(out1, y1, 2048); acc(&e1a, out0, o0 + b * 257, 257); acc(&e1b, out1, o1 + b * 512, 512);
        memcpy(c0, i6 + b * 512, 2048); memcpy(c1, i8 + b * 512, 2048); memcpy(c2, i7 + b * 512, 2048);
        r = mrt_run(m2, 50000, &ns); t2 += ns; if (ns > tmax) tmax = ns; if (r) { fails++; printf("m2 block %d rc %d\n", b, r); fflush(stdout); mrt_debug_dump(); if (fails > 3) return 5; continue; }
        memcpy(q0, z0, 2048); memcpy(q1, z1, 2048); acc(&e2a, q0, p0 + b * 512, 512); acc(&e2b, q1, p1 + b * 512, 512);
        if (b == 0) printf("block0 mask[0..3] npu %.5f %.5f %.5f %.5f ref %.5f %.5f %.5f %.5f\n", out0[0], out0[1], out0[2], out0[3], o0[0], o0[1], o0[2], o0[3]);
    }
    printf("milestone1: %d blocks, %d fails (open loop, reference states)\n", B, fails);
    pe("m1 mask", &e1a); pe("m1 state", &e1b); pe("m2 out", &e2a); pe("m2 state", &e2b);
    printf("latency: m1 avg %.1f us, m2 avg %.1f us, per 8 ms hop %.1f us, max single %.1f us\n", t1 / 1e3 / B, t2 / 1e3 / B, (t1 + t2) / 1e3 / B, tmax / 1e3);
    if (iters > 0) { // milestone 2: steady-state hop loop at real time (one hop per 8 ms) for CPU cost
        struct timespec ts = {0, 8000000}; double c0s = cpu_s(); uint64_t sum = 0, mx = 0; int f = 0;
        struct timespec w0; clock_gettime(CLOCK_MONOTONIC, &w0);
        for (int k = 0; k < iters; k++) {
            int b = k % B; memcpy(a0, i3 + b * 257, 1028); memcpy(a1, i5 + b * 512, 2048); memcpy(a2, i4 + b * 257, 1028);
            uint64_t n1, n2; f += mrt_run(m1, 50000, &n1) != 0; memcpy(out0, y0, 1028);
            memcpy(c0, i6 + b * 512, 2048); memcpy(c1, i8 + b * 512, 2048); memcpy(c2, i7 + b * 512, 2048);
            f += mrt_run(m2, 50000, &n2) != 0; memcpy(q0, z0, 2048);
            sum += n1 + n2; if (n1 + n2 > mx) mx = n1 + n2; nanosleep(&ts, NULL);
        }
        struct timespec w1; clock_gettime(CLOCK_MONOTONIC, &w1); double wall = (w1.tv_sec - w0.tv_sec) + (w1.tv_nsec - w0.tv_nsec) / 1e9;
        printf("milestone2: %d hops in %.2f s, fails %d, hop avg %.1f us max %.1f us, process CPU %.2f%% of a core\n", iters, wall, f, sum / 1e3 / iters, mx / 1e3, 100 * (cpu_s() - c0s) / wall);
    }
    mrt_unload(m1); mrt_unload(m2); mrt_close();
    return fails ? 6 : 0;
}

