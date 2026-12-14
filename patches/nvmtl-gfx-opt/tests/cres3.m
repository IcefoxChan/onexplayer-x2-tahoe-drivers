#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <ImageIO/ImageIO.h>
#include <sys/sysctl.h>
extern int SLSMainConnectionID(void);
extern int SLSGetCursorScale(int cid, float *s);
extern int SLSSetCursorScale(int cid, float s);
static int finderFront(void) { return [NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier isEqualToString:@"com.apple.finder"]; }
static void mv(CGPoint p) { CGEventRef e = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, p, kCGMouseButtonLeft); CGEventPost(kCGHIDEventTap, e); CFRelease(e); }
static uint32_t frontId(void) { char b[192] = {0}; size_t l = sizeof b; sysctlbyname("debug.nmxaccel_gpu_rotate_info", b, &l, NULL, 0); unsigned v[12]={0};
  sscanf(b, "v1 %u %u", &v[0], &v[1]); return v[1]; }
static void snap(const char *path) { IOSurfaceRef r = IOSurfaceLookup(frontId()); if (!r) { printf("no surface\n"); return; }
  IOSurfaceLock(r, kIOSurfaceLockReadOnly, NULL); size_t w = IOSurfaceGetWidth(r), h = IOSurfaceGetHeight(r), bpr = IOSurfaceGetBytesPerRow(r);
  void *px = malloc(bpr*h); memcpy(px, IOSurfaceGetBaseAddress(r), bpr*h); IOSurfaceUnlock(r, kIOSurfaceLockReadOnly, NULL); CFRelease(r);
  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB(); CGContextRef c = CGBitmapContextCreate(px, w, h, 8, bpr, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
  CGImageRef im = CGBitmapContextCreateImage(c); CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), false);
  CGImageDestinationRef d = CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1, NULL); CGImageDestinationAddImage(d, im, NULL); CGImageDestinationFinalize(d);
  CFRelease(d); CFRelease(u); CGImageRelease(im); CGContextRelease(c); CGColorSpaceRelease(cs); free(px); printf("snap %s %zux%zu\n", path, w, h); }

typedef struct { uint32_t *px; size_t w,h,bpr; } snap_t;
static snap_t take(void) { snap_t s={0}; IOSurfaceRef r = IOSurfaceLookup(frontId()); if (!r) return s; IOSurfaceLock(r, kIOSurfaceLockReadOnly, NULL);
  s.w=IOSurfaceGetWidth(r); s.h=IOSurfaceGetHeight(r); s.bpr=IOSurfaceGetBytesPerRow(r); s.px=malloc(s.bpr*s.h); memcpy(s.px, IOSurfaceGetBaseAddress(r), s.bpr*s.h);
  IOSurfaceUnlock(r, kIOSurfaceLockReadOnly, NULL); CFRelease(r); return s; }
static uint32_t at(snap_t s, int sx, int sy) { int cx = sy, cy = 2559 - sx; return ((uint32_t*)((char*)s.px + cy*s.bpr))[cx]; }
static int bx0,by0,bx1,by1;
static int cmp(snap_t a, snap_t b) { int n=0; bx0=by0=1<<20; bx1=by1=0; for (int y = 640; y < 900; y++) for (int x = 900; x < 1100; x++) if (at(a,x,y) != at(b,x,y)) { n++; if(x<bx0)bx0=x; if(x>bx1)bx1=x; if(y<by0)by0=y; if(y>by1)by1=y; } return n; }
int main(int argc, char **argv) { @autoreleasepool {
  int iters = argc > 1 ? atoi(argv[1]) : 10; float want = argc > 2 ? atof(argv[2]) : 4; int step = argc > 3 ? atoi(argv[3]) : 10;
  if (!finderFront()) { printf("ABORT: front not Finder\n"); return 2; }
  int cid = SLSMainConnectionID(); float old = 0; SLSGetCursorScale(cid, &old);
  CGEventRef ce = CGEventCreate(NULL); CGPoint orig = CGEventGetLocation(ce); CFRelease(ce);
  int rc = 0, hits = 0;
  for (int it = 0; it < iters && finderFront(); it++) {
    { FILE *f = fopen("/tmp/cres.iter","w"); if (f) fclose(f); } usleep(450000);
    SLSSetCursorScale(cid, want); mv(CGPointMake(1500, 900)); usleep(600000);
    snap_t base = take();
    mv(CGPointMake(700, 500)); usleep(500000);
    for (int i = 0; i <= 600/step; i++) { mv(CGPointMake(700 + i*step, 500 + (i%2)*3)); usleep(16000); }
    usleep(400000);
    snap_t aft = take(); int n = cmp(base, aft);
    printf("iter %d: residue %d px box S(%d,%d)-(%d,%d)\n", it, n, n?bx0:0, n?by0:0, bx1, by1);
    if (n > 20) { hits++; char p[64]; snprintf(p, sizeof p, "/tmp/cs-res-%d.png", it); snap(p);
      FILE *f = fopen("/tmp/cres.flag","w"); if (f) fclose(f); usleep(2500000);
      snap_t a2 = take(); printf("  after +2.5s still: %d px\n", cmp(base, a2)); free(a2.px); rc = 3;
      if (argc > 4 && hits >= atoi(argv[4])) { free(base.px); free(aft.px); break; } }
    free(base.px); free(aft.px);
  }
  SLSSetCursorScale(cid, old); mv(orig); float now=0; SLSGetCursorScale(cid, &now); printf("hits %d scale restored %.2f\n", hits, now);
  return rc;
} }
