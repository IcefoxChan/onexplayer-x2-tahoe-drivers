// gstress.m: GPU load for the clock-policy check. usage: gstress <secs> <duty 0-100> [iters]
#import <Metal/Metal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <mach/mach_time.h>
static const char *src = "#include <metal_stdlib>\nusing namespace metal;\nkernel void k(device float *o [[buffer(0)]], constant uint &n [[buffer(1)]], uint i [[thread_position_in_grid]]) {\n float a = i * 0.001f, b = 1.0001f;\n for (uint j = 0; j < n; j++) { a = fma(a, b, 0.5f); b = fma(b, 0.99999f, 0.00001f); a = sin(a) * 0.5f + a * 0.5f; }\n o[i] = a + b;\n}\n";
int main(int argc, char **argv) {
  @autoreleasepool {
    double secs = argc > 1 ? atof(argv[1]) : 8; int duty = argc > 2 ? atoi(argv[2]) : 100; uint32_t n = argc > 3 ? atoi(argv[3]) : 2000;
    id<MTLDevice> d = MTLCreateSystemDefaultDevice(); if (!d) { printf("no device\n"); return 1; }
    NSError *e = nil; id<MTLLibrary> lib = [d newLibraryWithSource:[NSString stringWithUTF8String:src] options:nil error:&e];
    if (!lib) { printf("lib: %s\n", e.description.UTF8String); return 1; }
    id<MTLComputePipelineState> ps = [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"k"] error:&e];
    id<MTLCommandQueue> q = [d newCommandQueue]; const NSUInteger N = 1 << 20;
    id<MTLBuffer> ob = [d newBufferWithLength:N * 4 options:MTLResourceStorageModeShared];
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    uint64_t t0 = mach_absolute_time(); double el = 0; int cbs = 0; double busy = 0;
    while ((el = (double)(mach_absolute_time() - t0) * tb.numer / tb.denom / 1e9) < secs) {
      uint64_t a = mach_absolute_time();
      id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
      [ce setComputePipelineState:ps]; [ce setBuffer:ob offset:0 atIndex:0]; [ce setBytes:&n length:4 atIndex:1];
      [ce dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(256, 1, 1)]; [ce endEncoding];
      [cb commit]; [cb waitUntilCompleted]; cbs++;
      double dt = (double)(mach_absolute_time() - a) * tb.numer / tb.denom / 1e9; busy += dt;
      if (duty < 100 && duty > 0) usleep((useconds_t)(dt * (100 - duty) / duty * 1e6));
    }
    printf("gstress: %d command buffers in %.1f s, %.1f ms each, busy %.0f%%\n", cbs, el, busy / cbs * 1000, busy / el * 100);
  }
  return 0;
}
