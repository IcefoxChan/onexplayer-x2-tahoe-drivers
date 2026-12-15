#include <CoreVideo/CoreVideo.h>
#include <ApplicationServices/ApplicationServices.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <unistd.h>
static uint64_t ts[4096], vt[4096]; static int n;
static CVReturn cb(CVDisplayLinkRef l, const CVTimeStamp *now, const CVTimeStamp *out, CVOptionFlags fi, CVOptionFlags *fo, void *c) {
  if (n < 4096) { ts[n] = mach_absolute_time(); vt[n] = out->hostTime; n++; } return kCVReturnSuccess; }
int main(int argc, char **argv) {
  CVDisplayLinkRef l; CGDirectDisplayID d = CGMainDisplayID();
  if (CVDisplayLinkCreateWithCGDisplay(d, &l)) { printf("create failed\n"); return 1; }
  CVTime p = CVDisplayLinkGetNominalOutputVideoRefreshPeriod(l);
  printf("display %u nominal period %lld/%d = %.3f ms, actual %.3f ms\n", d, p.timeValue, p.timeScale, p.timeScale ? 1000.0 * p.timeValue / p.timeScale : 0, CVDisplayLinkGetActualOutputVideoRefreshPeriod(l) * 1000);
  CVDisplayLinkSetOutputCallback(l, cb, NULL); CVDisplayLinkStart(l);
  sleep(argc > 1 ? atoi(argv[1]) : 8); CVDisplayLinkStop(l);
  FILE *f = fopen("/tmp/cvdl.txt", "w"); for (int i = 0; i < n; i++) fprintf(f, "%llu %llu\n", ts[i], vt[i]); fclose(f);
  printf("callbacks %d\n", n); return 0; }

