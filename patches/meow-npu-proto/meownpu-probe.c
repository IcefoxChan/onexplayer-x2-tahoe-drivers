// meownpu-probe: Milestone-1 read-only NPU probe via IOPCIFamily IOPCIDiagnosticsClient (no kext load, no reboot)
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#define kIOPCIDiagnosticsClientType 0x99000001
struct Params { uint32_t options, spaceType, bitWidth, _resv; uint64_t value;
  union { uint64_t addr64; struct { unsigned offset:16, function:3, device:5, bus:8, segment:16, reserved:16; } pci; } address; };
static io_connect_t c;
static int rd(uint32_t space, uint64_t addr, int bus, int dev, int fn, uint32_t w, uint64_t *out) {
  struct Params p; memset(&p, 0, sizeof p); p.spaceType = space; p.bitWidth = w;
  if (space == 0) { p.address.pci.offset = addr; p.address.pci.bus = bus; p.address.pci.device = dev; p.address.pci.function = fn; }
  else p.address.addr64 = addr;
  size_t sz = sizeof p; kern_return_t kr = IOConnectCallStructMethod(c, 0, &p, sizeof p, &p, &sz);
  if (kr) { fprintf(stderr, "read space=%u addr=0x%llx kr=0x%x\n", space, addr, kr); return -1; }
  *out = p.value; return 0;
}
static int wr16(uint32_t off, uint32_t val) { struct Params p; memset(&p,0,sizeof p); p.spaceType=0; p.bitWidth=16; p.value=val; p.address.pci.offset=off; p.address.pci.device=11; size_t sz=sizeof p; kern_return_t kr=IOConnectCallStructMethod(c,1,&p,sizeof p,&p,&sz); if(kr) fprintf(stderr,"cfg write kr=0x%x\n",kr); return kr; }
static uint32_t cfg(uint32_t off, uint32_t w) { uint64_t v = ~0ull; rd(0, off, 0, 11, 0, w, &v); return (uint32_t)v; }
struct R { uint32_t off; const char *n; };
int main(int argc, char **argv) {
  io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("AppleACPIPCI"));
  if (!s) { printf("no AppleACPIPCI\n"); return 1; }
  kern_return_t kr = IOServiceOpen(s, mach_task_self(), kIOPCIDiagnosticsClientType, &c);
  if (kr) { printf("IOServiceOpen diag kr=0x%x\n", kr); return 1; }
  uint32_t id = cfg(0, 32), cmd = cfg(4, 16), rev = cfg(8, 8);
  uint32_t b0l = cfg(0x10, 32), b0h = cfg(0x14, 32), b4l = cfg(0x20, 32), b4h = cfg(0x24, 32);
  uint64_t bar0 = ((uint64_t)b0h << 32) | (b0l & ~0xfu), bar4 = ((uint64_t)b4h << 32) | (b4l & ~0xfu);
  // walk caps for PM
  uint32_t pm = 0, ptr = cfg(0x34, 8) & 0xfc, pmcsr = 0xffff;
  for (int i = 0; ptr && i < 48; i++) { uint32_t h = cfg(ptr, 16); if ((h & 0xff) == 1) { pm = ptr; break; } ptr = (h >> 8) & 0xfc; }
  if (pm) pmcsr = cfg(pm + 4, 16);
  printf("PCI 0:11.0 id=0x%08x rev=0x%02x cmd=0x%04x (mem=%u bm=%u) pmcap=0x%02x pmcsr=0x%04x (D%u)\n", id, rev, cmd, cmd >> 1 & 1, cmd >> 2 & 1, pm, pmcsr, pmcsr & 3);
  printf("BAR0=0x%llx BAR4=0x%llx\n", bar0, bar4);
  uint32_t origcmd = cmd; int en = 0;
  for (int a = 1; a < argc; a++) if (!strcmp(argv[a], "--enable-mem")) en = 1;
  if (en && id == 0xb03e8086 && !(cmd & 2)) { wr16(4, cmd | 2); cmd = cfg(4, 16); printf("memory-space enabled: cmd=0x%04x\n", cmd); }
  if (id != 0xb03e8086 || !(cmd & 2) || (pm && (pmcsr & 3))) { printf("refusing MMIO (id/mem-decode/D-state)\n"); return 2; }
  static const struct R btrs[] = {
    {0x000,"BTRS_LNL_INTERRUPT_STAT"},{0x004,"BTRS_LNL_LOCAL_INT_MASK"},{0x008,"BTRS_LNL_GLOBAL_INT_MASK"},{0x00c,"BTRS_LNL_HM_ATS"},
    {0x010,"BTRS_LNL_ATS_ERR_LOG1"},{0x01c,"BTRS_LNL_CFI0_ERR_LOG"},{0x070,"BTRS_LNL_PCODE_MAILBOX_STATUS"},{0x074,"BTRS_LNL_PCODE_MAILBOX_SHADOW"},
    {0x130,"BTRS_LNL_WP_REQ_PAYLOAD0"},{0x134,"BTRS_LNL_WP_REQ_PAYLOAD1"},{0x138,"BTRS_LNL_WP_REQ_PAYLOAD2"},{0x13c,"BTRS_LNL_WP_REQ_CMD"},
    {0x148,"BTRS_LNL_PLL_FREQ"},{0x14c,"BTRS_LNL_CDYN"},{0x150,"BTRS_LNL_TILE_FUSE"},{0x154,"BTRS_LNL_VPU_STATUS"},{0x160,"BTRS_LNL_IP_RESET"},
    {0x164,"BTRS_LNL_D0I3_CONTROL"},{0x168,"BTRS_LNL_TELEMETRY_OFFSET"},{0x16c,"BTRS_LNL_TELEMETRY_SIZE"},{0x170,"BTRS_LNL_TELEMETRY_ENABLE"},
    {0x174,"BTRS_LNL_FMIN_FUSE"},{0x178,"BTRS_LNL_FMAX_FUSE"}};
  uint32_t v[0x200/4] = {0};
  for (unsigned i = 0; i < sizeof btrs / sizeof btrs[0]; i++) { uint64_t x = ~0ull; rd(3, bar4 + btrs[i].off, 0,0,0, 32, &x); v[btrs[i].off/4] = (uint32_t)x;
    printf("REGB[0x%03x] %-30s = 0x%08x\n", btrs[i].off, btrs[i].n, (uint32_t)x); }
  uint32_t st = v[0x154/4], fu = v[0x150/4], fmin = v[0x174/4], fmax = v[0x178/4];
  printf("decode: VPU_STATUS ready=%u idle=%u dpu_idle=%u clk_own=%u pwr_own=%u perf_clk=%u platform=%u | TILE_FUSE valid=%u cfg=0x%02x | FMIN min=%u pn=%u FMAX max=%u (ratio x50MHz) | PLL_FREQ ratio=%u | D0I3_CONTROL=0x%x\n",
    st&1, st>>1&1, st>>2&1, st>>6&1, st>>7&1, st>>11&1, st>>29, fu&1, fu>>1&0x7f, fmin&0xff, fmin>>8&0xff, fmax&0xff, v[0x148/4]&0xffff, v[0x164/4]);
  int regv = 0; for (int a = 1; a < argc; a++) if (!strcmp(argv[a], "--regv")) regv = 1; if (regv) {
    static const struct R ip[] = {{0x00080,"HOST_SS_CPR_CLK_EN"},{0x00090,"HOST_SS_CPR_RST_EN"},{0x00108,"HOST_SS_HW_VERSION"},{0x0010c,"HOST_SS_SW_VERSION"},
      {0x3002c,"HOST_SS_AON_PWR_ISLAND_STATUS0"},{0x3006c,"HOST_SS_AON_PWR_ISLAND_STATUS_DLY"},{0x30200,"HOST_SS_AON_VPU_IDLE_GEN"}};
    for (unsigned i = 0; i < sizeof ip / sizeof ip[0]; i++) { uint64_t x = ~0ull; rd(3, bar0 + ip[i].off, 0,0,0, 32, &x); printf("REGV[0x%05x] %-34s = 0x%08x\n", ip[i].off, ip[i].n, (uint32_t)x); }
  }
  if (en) { wr16(4, origcmd); printf("cmd restored: 0x%04x\n", cfg(4, 16)); }
  IOServiceClose(c); return 0;
}
