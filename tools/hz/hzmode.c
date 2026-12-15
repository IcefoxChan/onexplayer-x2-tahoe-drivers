#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
// hzmode list | hzmode set <ioModeID> <secs>   (set is app-only: reverts when this process exits)
int main(int argc, char **argv) {
    CGDirectDisplayID d = CGMainDisplayID();
    const void *k[] = { kCGDisplayShowDuplicateLowResolutionModes }; const void *v[] = { kCFBooleanTrue };
    CFDictionaryRef opt = CFDictionaryCreate(NULL, k, v, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef modes = CGDisplayCopyAllDisplayModes(d, opt);
    CGDisplayModeRef cur = CGDisplayCopyDisplayMode(d);
    printf("display %u current: %zux%zu px %zux%zu %.2f Hz id %d\n", d, CGDisplayModeGetWidth(cur), CGDisplayModeGetHeight(cur),
           CGDisplayModeGetPixelWidth(cur), CGDisplayModeGetPixelHeight(cur), CGDisplayModeGetRefreshRate(cur), CGDisplayModeGetIODisplayModeID(cur));
    if (argc >= 2 && !strcmp(argv[1], "list")) {
        for (CFIndex i = 0; i < CFArrayGetCount(modes); i++) {
            CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
            printf("  id %-11d %5zux%-5zu px %5zux%-5zu %6.2f Hz flags 0x%x%s\n", CGDisplayModeGetIODisplayModeID(m), CGDisplayModeGetWidth(m), CGDisplayModeGetHeight(m),
                   CGDisplayModeGetPixelWidth(m), CGDisplayModeGetPixelHeight(m), CGDisplayModeGetRefreshRate(m), CGDisplayModeGetIOFlags(m),
                   CGDisplayModeIsUsableForDesktopGUI(m) ? "" : " (not GUI)");
        }
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "set")) {
        int want = atoi(argv[2]); int secs = atoi(argv[3]);
        for (CFIndex i = 0; i < CFArrayGetCount(modes); i++) {
            CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
            if (CGDisplayModeGetIODisplayModeID(m) != want) continue;
            CGDisplayConfigRef cfg; CGBeginDisplayConfiguration(&cfg);
            CGConfigureDisplayWithDisplayMode(cfg, d, m, NULL);
            CGError e = CGCompleteDisplayConfiguration(cfg, kCGConfigureForAppOnly);
            CGDisplayModeRef now = CGDisplayCopyDisplayMode(d);
            printf("set id %d err %d -> now %.2f Hz id %d; holding %d s\n", want, e, CGDisplayModeGetRefreshRate(now), CGDisplayModeGetIODisplayModeID(now), secs);
            fflush(stdout); sleep(secs); return 0;
        }
        printf("no mode id %d\n", want); return 1;
    }
    return 0;
}
