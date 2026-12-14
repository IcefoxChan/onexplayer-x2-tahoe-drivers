// trails.m: do cursor moves leave stale pixels in WindowServer's panel surfaces or in the gpurot companions?
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <CoreGraphics/CoreGraphics.h>
#include <sys/sysctl.h>
typedef struct { uint32_t *px; size_t w, h, bpr; } snap_t;
#import <ImageIO/ImageIO.h>
static void crop_png(snap_t s, size_t x0, size_t y0, size_t x1, size_t y1, const char *path) {
    if (!s.px) return; if (x1 >= s.w) x1 = s.w - 1; if (y1 >= s.h) y1 = s.h - 1;
    size_t w = x1 - x0 + 1, h = y1 - y0 + 1;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate((char *)s.px + y0 * s.bpr + x0 * 4, w, h, 8, s.bpr, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGImageRef im = CGBitmapContextCreateImage(c);
    CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), false);
    CGImageDestinationRef d = CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1, NULL);
    CGImageDestinationAddImage(d, im, NULL); CGImageDestinationFinalize(d);
    CFRelease(d); CFRelease(u); CGImageRelease(im); CGContextRelease(c); CGColorSpaceRelease(cs);
}
static size_t gx0, gy0, gx1, gy1;

static snap_t take(uint32_t id) {
    snap_t s = {0};
    IOSurfaceRef r = IOSurfaceLookup(id); if (!r) return s;
    IOSurfaceLock(r, kIOSurfaceLockReadOnly, NULL);
    s.w = IOSurfaceGetWidth(r); s.h = IOSurfaceGetHeight(r); s.bpr = IOSurfaceGetBytesPerRow(r);
    s.px = malloc(s.bpr * s.h); memcpy(s.px, IOSurfaceGetBaseAddress(r), s.bpr * s.h);
    IOSurfaceUnlock(r, kIOSurfaceLockReadOnly, NULL); CFRelease(r); return s;
}
static void diff(const char *what, uint32_t id, snap_t a, snap_t b) {
    if (!a.px || !b.px || a.w != b.w || a.h != b.h) { printf("%s 0x%x: no data\n", what, id); return; }
    size_t n = 0, x0 = 1u << 30, y0 = 1u << 30, x1 = 0, y1 = 0;
    for (size_t y = 0; y < a.h; y++) { const uint32_t *ra = (const uint32_t *)((const char *)a.px + y * a.bpr), *rb = (const uint32_t *)((const char *)b.px + y * b.bpr);
        for (size_t x = 0; x < a.w; x++) if (ra[x] != rb[x]) { n++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; } }
    gx0=x0; gy0=y0; gx1=x1; gy1=y1; if (n) printf("%s 0x%x %zux%zu: %zu px differ, box (%zu,%zu)-(%zu,%zu)\n", what, id, a.w, a.h, n, x0, y0, x1, y1);
    else printf("%s 0x%x %zux%zu: identical\n", what, id, a.w, a.h);
}
static void info(unsigned v[12]) { char b[192] = {0}; size_t l = sizeof b; sysctlbyname("debug.nmxaccel_gpu_rotate_info", b, &l, NULL, 0);
    memset(v, 0, 12 * sizeof *v); sscanf(b, "v1 %u %u %u %u %u %u %u %u %u %u %u", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10]); }
int main(int argc, char **argv) { @autoreleasepool {
    // region in points (display is 1920x1200 points); argv: x y w h
    double rx = argc > 4 ? atof(argv[1]) : 1450, ry = argc > 4 ? atof(argv[2]) : 350, rw = argc > 4 ? atof(argv[3]) : 300, rh = argc > 4 ? atof(argv[4]) : 300;
    CGPoint away = CGPointMake(60, 600);
    unsigned v[12]; info(v);
    printf("gpu_rotate on=%u front companion 0x%x src %ux%u dst %ux%u rot %u panel surfaces 0x%x 0x%x 0x%x 0x%x\n", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10]);
    CGWarpMouseCursorPosition(away); usleep(600000);
    snap_t A[5], B[5], N[5]; uint32_t ids[5] = { v[7], v[8], v[9], v[10], v[1] };
    for (int i = 0; i < 5; i++) A[i] = take(ids[i]);
    usleep(400000);
    for (int i = 0; i < 5; i++) N[i] = take(ids[i]);
    printf("-- noise (no cursor motion, 0.4 s):\n");
    for (int i = 0; i < 5; i++) diff(i < 4 ? "panel" : "companion(front@start)", ids[i], A[i], N[i]);
    for (int k = 0; k < 90; k++) {   // zig-zag through the region at ~60 Hz
        double t = k / 89.0; double x = rx + rw * t, y = ry + rh * ((k % 10) / 9.0);
        CGWarpMouseCursorPosition(CGPointMake(x, y)); usleep(16000);
    }
    CGWarpMouseCursorPosition(away); usleep(800000);
    unsigned v2[12]; info(v2);
    for (int i = 0; i < 5; i++) B[i] = take(ids[i]);
    printf("-- after zig-zag through (%.0f,%.0f %.0fx%.0f pt) and 0.8 s idle (front companion now 0x%x):\n", rx, ry, rw, rh, v2[1]);
    for (int i = 0; i < 5; i++) diff(i < 4 ? "panel" : "companion(front@start)", ids[i], N[i], B[i]);
    { snap_t F0 = A[4], F1 = take(v2[1]); gx1=0; diff("FRONT companion now vs front at start (same scene, cursor parked at the same spot)", v2[1], F0, F1); if (gx1) { size_t a=gx0>20?gx0-20:0, b=gy0>20?gy0-20:0; crop_png(F0,a,b,gx1+20,gy1+20,"/tmp/tr-before.png"); crop_png(F1,a,b,gx1+20,gy1+20,"/tmp/tr-after.png"); crop_png(F1,0,0,F1.w-1,F1.h-1,"/tmp/tr-full.png"); } }
    return 0;
} }
