// anim.m: frame source for flip timing. Accessory (non-activating) borderless window with a Core Animation
// rotation, rendered by WindowServer every display frame. usage: anim <secs> [w h]
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
int main(int argc, char **argv) {
  @autoreleasepool {
    double secs = argc > 1 ? atof(argv[1]) : 10; double W = argc > 2 ? atof(argv[2]) : 1400, H = argc > 3 ? atof(argv[3]) : 900;
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
    NSRect sf = [[NSScreen mainScreen] frame];
    NSRect r = NSMakeRect(sf.origin.x + (sf.size.width - W) / 2, sf.origin.y + (sf.size.height - H) / 2, W, H);
    NSWindow *w = [[NSWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    w.level = NSScreenSaverWindowLevel; w.opaque = YES; w.ignoresMouseEvents = YES;
    w.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary;
    NSView *v = w.contentView; v.wantsLayer = YES; v.layer.backgroundColor = CGColorCreateGenericRGB(0.1, 0.1, 0.15, 1);
    int NL = argc > 4 ? atoi(argv[4]) : 6; double SH = argc > 5 ? atof(argv[5]) : 0;
    for (int i = 0; i < NL; i++) {
      CAGradientLayer *g = [CAGradientLayer layer];
      double s = H * (0.9 - (i % 6) * 0.13);
      g.frame = CGRectMake((W - s) / 2, (H - s) / 2, s, s);
      g.colors = @[(id)CGColorCreateGenericRGB(1, 0.2 * (i % 6), 0.3, 1), (id)CGColorCreateGenericRGB(0.1, 0.5, 1 - 0.15 * (i % 6), 1)];
      CABasicAnimation *a = [CABasicAnimation animationWithKeyPath:@"transform.rotation.z"];
      a.fromValue = @0; a.toValue = @((i & 1 ? -2 : 2) * M_PI); a.duration = 1.5 + i * 0.4; a.repeatCount = HUGE_VALF;
      if (SH > 0) { g.shadowOpacity = 0.8; g.shadowRadius = SH; g.shadowOffset = CGSizeMake(0, -8); g.opacity = 0.85; }
      [g addAnimation:a forKey:@"r"]; [v.layer addSublayer:g];
    }
    [w orderFrontRegardless];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(secs * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [w orderOut:nil]; exit(0); });
    [app run];
  }
  return 0;
}
