#import <AVFoundation/AVFoundation.h>
#import <Metal/Metal.h>
#include <mach/mach_time.h>
int main(int argc, char **argv) { @autoreleasepool {
  int useMetal = argc > 3 && atoi(argv[3]);
  if (useMetal) (void)MTLCreateSystemDefaultDevice();
  NSString *codec = !strcmp(argv[1], "hevc") ? AVVideoCodecTypeHEVC : AVVideoCodecTypeH264;
  NSURL *u = [NSURL fileURLWithPath:@(argv[2])]; [[NSFileManager defaultManager] removeItemAtURL:u error:nil];
  NSError *e; AVAssetWriter *w = [AVAssetWriter assetWriterWithURL:u fileType:AVFileTypeQuickTimeMovie error:&e];
  AVAssetWriterInput *in = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:@{AVVideoCodecKey: codec, AVVideoWidthKey: @1920, AVVideoHeightKey: @1080,
     AVVideoCompressionPropertiesKey: @{AVVideoAverageBitRateKey: @6000000}}];
  in.expectsMediaDataInRealTime = NO; [w addInput:in];
  AVAssetWriterInputPixelBufferAdaptor *ad = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:in sourcePixelBufferAttributes:@{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange), (id)kCVPixelBufferWidthKey: @1920, (id)kCVPixelBufferHeightKey: @1080, (id)kCVPixelBufferIOSurfacePropertiesKey: @{}}];
  [w startWriting]; [w startSessionAtSourceTime:kCMTimeZero];
  uint64_t t0 = mach_absolute_time();
  for (int f = 0; f < 300; f++) {
    while (!in.readyForMoreMediaData) usleep(500);
    CVPixelBufferRef pb; CVPixelBufferPoolCreatePixelBuffer(NULL, ad.pixelBufferPool, &pb);
    CVPixelBufferLockBaseAddress(pb, 0);
    uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(pb, 0); size_t ys = CVPixelBufferGetBytesPerRowOfPlane(pb, 0);
    for (int r = 0; r < 1080; r++) for (int c = 0; c < 1920; c++) y[r*ys+c] = (uint8_t)((c + r + f*8) ^ (r*f));
    uint8_t *uv = CVPixelBufferGetBaseAddressOfPlane(pb, 1); size_t us = CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
    for (int r = 0; r < 540; r++) memset(uv + r*us, 128 + (r+f)%40, 1920);
    CVPixelBufferUnlockBaseAddress(pb, 0);
    [ad appendPixelBuffer:pb withPresentationTime:CMTimeMake(f, 60)]; CVPixelBufferRelease(pb);
  }
  [in markAsFinished]; dispatch_semaphore_t s = dispatch_semaphore_create(0);
  [w finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(s); }]; dispatch_semaphore_wait(s, DISPATCH_TIME_FOREVER);
  mach_timebase_info_data_t tb; mach_timebase_info(&tb); double sec = (mach_absolute_time() - t0) * tb.numer / tb.denom / 1e9;
  printf("status %ld err %s frames 300 %.2f s %.1f fps\n", (long)w.status, w.error ? w.error.description.UTF8String : "-", sec, 300 / sec);
} return 0; }