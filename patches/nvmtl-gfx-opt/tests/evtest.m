#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
#include <stdio.h>
static void clr(id<MTLCommandBuffer> cb, id<MTLTexture> t, MTLLoadAction la) { MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
  rp.colorAttachments[0].texture = t; rp.colorAttachments[0].loadAction = la; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
  rp.colorAttachments[0].clearColor = MTLClearColorMake(1,0,0,1); [[cb renderCommandEncoderWithDescriptor:rp] endEncoding]; }
int main(void) { @autoreleasepool { setvbuf(stdout, NULL, _IONBF, 0);
  id<MTLDevice> d = MTLCreateSystemDefaultDevice();
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:64 height:64 mipmapped:NO];
  td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate; id<MTLTexture> t = [d newTextureWithDescriptor:td];
  id<MTLCommandQueue> q1 = [d newCommandQueue], q2 = [d newCommandQueue];
  for (int mode = 0; mode < 3; mode++) {
    id<MTLSharedEvent> e = [d newSharedEvent];
    id<MTLCommandBuffer> x = [q1 commandBuffer]; [x encodeWaitForEvent:e value:1]; clr(x, t, MTLLoadActionClear); [x commit];
    id<MTLCommandBuffer> y = [q2 commandBuffer]; clr(y, t, MTLLoadActionLoad);
    if (mode == 0) [y encodeSignalEvent:e value:1];                 // later CB on another queue signals the earlier one's wait
    [y commit];
    if (mode == 1) { usleep(200000); e.signaledValue = 1; }          // CPU signals
    if (mode == 2) { id<MTLCommandBuffer> z = [q2 commandBuffer]; [z encodeSignalEvent:e value:1]; [z commit]; }  // signal in a third CB, after y
    NSDate *dl = [NSDate dateWithTimeIntervalSinceNow:5];
    while ((x.status < MTLCommandBufferStatusCompleted || y.status < MTLCommandBufferStatusCompleted) && [dl timeIntervalSinceNow] > 0) usleep(5000);
    printf("mode %d: x %ld y %ld %s\n", mode, (long)x.status, (long)y.status, (x.status >= 4 && y.status >= 4) ? "OK" : "HUNG");
  }
} }
