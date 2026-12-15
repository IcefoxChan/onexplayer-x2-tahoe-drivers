/* nmxdrops: read the MeowXE3 1.0.37 drop tracer (NMXAccel 1.0.26 sysctls).
   nmxdrops [N]        last N drop snapshots (default 10): per-stage breakdown + cause guess
   nmxdrops -v [N]     same, plus each drop's timeline from the previous flip
   nmxdrops -r MS      the ring's last MS ms, raw
   nmxdrops -c         drop counter only (for polling)
   build: clang -O2 -o nmxdrops nmxdrops.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/sysctl.h>
#include <libproc.h>
struct ev { uint64_t t; uint32_t type, pid; uint64_t a; uint32_t b; uint16_t mhz; uint8_t wb, rsv; };
struct hdr { uint32_t magic, version, n, slots, sev, on; uint64_t idx, drops, now; };
struct slot { uint64_t t, gap, idx; uint32_t n, seq; struct ev ev[]; };
static const char *tn(uint32_t t) {
  switch (t) { case 1: return "exec"; case 2: return "gpu-done"; case 3: return "wait"; case 4: return "woke"; case 5: return "vblank";
  case 6: return "FLIP"; case 7: return "aflip-start"; case 8: return "aflip-queued"; case 9: return "clock-set"; case 10: return "boost";
  case 11: return "agpm-attr"; case 12: return "DROP"; case 20: return "ws-txn"; case 21: return "frame-ready"; case 22: return "rot-start";
  case 23: return "rot-done"; case 24: return "frame-SKIPPED"; case 25: return "txn-blocked"; case 30: return "commit"; case 31: return "cb-done"; }
  return "?"; }
static char names[8][40]; static int npid[8], nn;
static const char *pn(uint32_t pid) {
  for (int i = 0; i < nn; i++) if (npid[i] == (int)pid) return names[i];
  int k = nn < 8 ? nn++ : 7; npid[k] = pid; char b[64] = ""; proc_name(pid, b, sizeof b);
  if (!strncmp(b, "Google Chrome He", 16)) { char path[1024] = ""; proc_pidpath(pid, path, sizeof path); snprintf(names[k], 40, "chrome-%s", strstr(path, "(GPU)") ? "gpu" : strstr(path, "(Renderer)") ? "rend" : "helper"); }
  else snprintf(names[k], 40, "%s", b[0] ? b : pid == 0 ? "kernel" : "?");
  return names[k]; }
static void *rd(const char *name, size_t *len) {
  size_t l = 0; if (sysctlbyname(name, NULL, &l, NULL, 0) || !l) { perror(name); exit(1); }
  void *b = malloc(l); if (sysctlbyname(name, b, &l, NULL, 0)) { perror(name); exit(1); } *len = l; return b; }
static int isws(uint32_t pid) { const char *n = pn(pid); return !strcmp(n, "WindowServer"); }
static void drop(struct slot *s, int verbose, uint64_t ws_pid_hint) {
  const struct ev *e = s->ev; const uint32_t n = s->n; const uint64_t T1 = s->t, T0 = T1 - s->gap;
  #define MS(x) ((double)((int64_t)((x) - T0)) / 1e6)
  /* exec pid per fence */
  uint32_t mn = 99999, mx = 0, wbn = 0, cnt = 0, clk = 0, agp = 0, boostch = 0, skipped = 0, blocked = 0;
  int64_t lastAQE = -1, lastPub = -1, lastTxn = -1, lastRot = -1;
  double wsCommits[16]; int nwc = 0; double maxWake = 0; const char *maxWakeWho = "";
  double chromeDone[64]; int ncd = 0; double decDone[64]; int ndd = 0;
  for (uint32_t i = 0; i < n; i++) {
    const struct ev *x = &e[i]; if (x->t < T0 - 60000000ull || x->t > T1) continue;
    if (x->t >= T0) { cnt++; if (x->mhz < mn) mn = x->mhz; if (x->mhz > mx) mx = x->mhz; wbn += x->wb;
      if (x->type == 9) clk++; if (x->type == 11) agp++; if (x->type == 10) boostch++; if (x->type == 24) skipped++; if (x->type == 25) blocked++;
      if (x->type == 4 && x->a / 1e6 > maxWake) { maxWake = x->a / 1e6; maxWakeWho = pn(x->pid); }
      if (x->type == 30 && isws(x->pid) && nwc < 16) wsCommits[nwc++] = MS(x->t); }
    if (x->type == 8) lastAQE = i; if (x->type == 21) lastPub = i; if (x->type == 20) lastTxn = i; if (x->type == 22) lastRot = i;
    if (x->type == 2) { /* attribute by exec */ uint32_t who = 0; for (int64_t j = (int64_t)i - 1; j >= 0 && j > (int64_t)i - 600; j--) if (e[j].type == 1 && e[j].a == x->a) { who = e[j].pid; break; }
      if (who) { const char *w = pn(who); if (!strncmp(w, "chrome-gpu", 10) && ncd < 64) chromeDone[ncd++] = MS(x->t); else if (strstr(w, "VTDecoder") && ndd < 64) decDone[ndd++] = MS(x->t); } }
  }
  /* the late frame: last aflip-queued before T1, the frame-ready before it, its transaction */
  double tq = lastAQE >= 0 ? MS(e[lastAQE].t) : -1, latch = lastAQE >= 0 ? (T1 - e[lastAQE].t) / 1e6 : -1, aw = lastAQE >= 0 ? e[lastAQE].a / 1e6 : -1;
  double tp = -1, gw = -1, tt = -1; if (lastPub >= 0) { tp = MS(e[lastPub].t); gw = e[lastPub].a / 1e6; tt = tp - gw; }
  double rot = lastRot >= 0 ? MS(e[lastRot].t) : -1;
  /* chrome frame gaps around the window */
  double cgap = 0, clast = -1; for (int i = 0; i < ncd; i++) { if (i && chromeDone[i] - chromeDone[i - 1] > cgap) cgap = chromeDone[i] - chromeDone[i - 1]; if (chromeDone[i] <= tt) clast = chromeDone[i]; }
  double dgap = 0; for (int i = 1; i < ndd; i++) if (decDone[i] - decDone[i - 1] > dgap) dgap = decDone[i] - decDone[i - 1];
  const char *why = "?";
  double dlast = -1; for (int i = 0; i < ndd; i++) if (decDone[i] <= tt) dlast = decDone[i];
  if (skipped) why = "frame not ready in time -> skipped";
  else if (latch > 12.5) why = "flip latched a vblank late (aflip/vblank)";
  else if (gw > 12) why = "WS GPU work slow";
  else if (blocked) why = "WS transaction blocked behind previous flip";
  else if (tt >= 0 && dgap > 40 && dlast >= 0 && tt - dlast < 12) why = "decoder output late";
  else if (tt >= 0 && dlast >= 0 && tt - dlast >= 12) why = "handoff late: decoder done -> WS composite (Chrome/CA/WS scheduling)";
  else if (tt >= 0 && cgap > 40 && clast >= 0 && tt - clast < 8) why = "Chrome delivered late";
  else if (tt >= 0 && clast >= 0 && tt - clast >= 8) why = "WS late after Chrome frame (CPU scheduling)";
  else if (clk || agp) why = "clock change in window";
  printf("drop #%u  gap %.1f ms  | WS txn @%.1f  ready @%.1f (GPU wait %.1f)  rot @%.1f  aflip queued @%.1f (waited prev %.1f)  latched +%.1f | WS commits %d",
         s->seq, s->gap / 1e6, tt, tp, gw, rot, tq, aw, latch, nwc);
  for (int i = 0; i < nwc && i < 4; i++) printf(" %.1f", wsCommits[i]);
  printf(" | chrome-gpu done n%d maxgap %.1f last-before-txn %.1f | dec n%d maxgap %.1f last-before-txn %.1f | clk %u-%u MHz boost %.0f%% sets %u agpm %u bst %u | maxwake %.2f ms (%s) | => %s\n",
         ncd, cgap, clast, ndd, dgap, dlast, mn, mx, cnt ? 100.0 * wbn / cnt : 0, clk, agp, boostch, maxWake, maxWakeWho, why);
  if (verbose) for (uint32_t i = 0; i < n; i++) { const struct ev *x = &e[i]; if (x->t < T0 - 40000000ull || x->t > T1 + 1) continue; if (x->type == 1 || x->type == 2 || x->type == 3) { if (verbose < 2) continue; }
      printf("   %8.2f %-13s %-14s a=%llu b=%u %uMHz%s\n", MS(x->t), tn(x->type), (x->type==2||x->type==5||x->type==6)?"":pn(x->pid), (unsigned long long)x->a, x->b, x->mhz, x->wb ? " wb" : ""); }
}
int main(int c, char **v) {
  int verbose = 0, raw = 0, cnt = 0; int N = 10;
  for (int i = 1; i < c; i++) { if (!strcmp(v[i], "-v")) verbose = 1; else if (!strcmp(v[i], "-vv")) verbose = 2; else if (!strcmp(v[i], "-r")) raw = 1; else if (!strcmp(v[i], "-c")) cnt = 1; else N = atoi(v[i]); }
  size_t l; struct hdr *h;
  if (raw) { h = rd("debug.nmxtrace_ring", &l); struct ev *r = (struct ev *)(h + 1); uint64_t end = h->idx, n = end < h->n ? end : h->n;
    for (uint64_t k = end - n; k < end; k++) { struct ev *x = &r[k % h->n]; if (h->now - x->t > (uint64_t)N * 1000000ull) continue;
      printf("%10.3f %-13s %-14s a=%llu b=%u %uMHz%s\n", -(double)(h->now - x->t) / 1e6, tn(x->type), pn(x->pid), (unsigned long long)x->a, x->b, x->mhz, x->wb ? " wb" : ""); } return 0; }
  h = rd("debug.nmxtrace_drops", &l);
  if (h->magic != 0x544d584eu) { fprintf(stderr, "bad magic\n"); return 1; }
  printf("tracer %s, %llu records, %llu drops since boot\n", h->on ? "on" : "OFF", (unsigned long long)h->idx, (unsigned long long)h->drops);
  if (cnt) return 0;
  const size_t ss = sizeof(struct slot) + (size_t)h->sev * sizeof(struct ev); char *base = (char *)(h + 1);
  uint64_t d = h->drops, first = d > (uint64_t)N ? d - N : 0; if (d > h->slots && first < d - h->slots) first = d - h->slots;
  for (uint64_t k = first; k < d; k++) { struct slot *s = (struct slot *)(base + (k % h->slots) * ss); if (s->seq != k + 1) continue; drop(s, verbose, 0); }
  return 0; }
