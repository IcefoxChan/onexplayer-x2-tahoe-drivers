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
int main(int argc, char **argv) { @autoreleasepool {
  float want = argc > 1 ? atof(argv[1]) : 4; const char *tag = argc > 2 ? argv[2] : "cs";
  if (!finderFront()) { printf("ABORT: front not Finder\n"); return 2; }
  int cid = SLSMainConnectionID(); float old = 0; SLSGetCursorScale(cid, &old); printf("scale old %.2f\n", old);
  CGEventRef ce = CGEventCreate(NULL); CGPoint orig = CGEventGetLocation(ce); CFRelease(ce);
  if (want > 0) SLSSetCursorScale(cid, want); float now = 0; SLSGetCursorScale(cid, &now); printf("scale now %.2f\n", now);
  mv(CGPointMake(700, 500)); usleep(800000);
  char p[256]; snprintf(p, sizeof p, "/tmp/cs-%s-still.png", tag); snap(p);
  // sweep right in steps (like a normal drag across the desktop), then stop
  for (int i = 0; i <= 60 && finderFront(); i++) { mv(CGPointMake(700 + i * 10, 500 + (i % 2) * 3)); usleep(16000); }
  usleep(60000); snprintf(p, sizeof p, "/tmp/cs-%s-60ms.png", tag); snap(p);
  usleep(1500000); snprintf(p, sizeof p, "/tmp/cs-%s-1500ms.png", tag); snap(p);
  if (want > 0) SLSSetCursorScale(cid, old); mv(orig); SLSGetCursorScale(cid, &now); printf("scale restored %.2f\n", now);
} }
