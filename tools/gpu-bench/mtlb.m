// mtlb.m: same micro-benchmarks as vkb.c, through Metal (NVMTL on X2). Timing: GPUStartTime/GPUEndTime if valid, else wall clock.
#import <Metal/Metal.h>
#include <stdio.h>
#import <IOSurface/IOSurface.h>
#include <mach/mach_time.h>
static const char *src = "#include <metal_stdlib>\nusing namespace metal;\n"
"kernel void fma8(device float4 *o [[buffer(0)]], constant uint &n [[buffer(1)]], constant float &k [[buffer(2)]], uint i [[thread_position_in_grid]]) {\n"
" float4 m = float4(k), e = float4(0.999f); float4 a0 = float4(i)*1e-6f, a1=a0+1, a2=a0+2, a3=a0+3, a4=a0+4, a5=a0+5, a6=a0+6, a7=a0+7;\n"
" for (uint j = 0; j < n; j++) { a0=fma(a0,m,e);a1=fma(a1,m,e);a2=fma(a2,m,e);a3=fma(a3,m,e);a4=fma(a4,m,e);a5=fma(a5,m,e);a6=fma(a6,m,e);a7=fma(a7,m,e); }\n"
" o[i & 1023] = a0+a1+a2+a3+a4+a5+a6+a7; }\n"
"kernel void copy4(device const float4 *a [[buffer(0)]], device float4 *b [[buffer(1)]], uint i [[thread_position_in_grid]]) { b[i] = a[i]; }\n"
"struct VO { float4 p [[position]]; };\n"
"vertex VO vs(uint v [[vertex_id]]) { VO o; float2 t = float2((v << 1) & 2, v & 2); o.p = float4(t * 2 - 1, 0, 1); return o; }\n"
"fragment float4 fs(VO in [[stage_in]]) { return float4(0.2, 0.4, 0.6, 1.0); }\n";
static mach_timebase_info_data_t tb;
static double now(void) { return (double)mach_absolute_time() * tb.numer / tb.denom / 1e9; }
static double run(id<MTLCommandBuffer> cb) { double a = now(); [cb commit]; [cb waitUntilCompleted]; double w = now() - a;
  double g = cb.GPUEndTime - cb.GPUStartTime; static int said; if (!said++) printf("timing: GPU %.3f ms wall %.3f ms\n", g * 1e3, w * 1e3); return (g > 1e-6 && g < w * 1.5) ? g : w; }
int main(int argc, char **argv) { @autoreleasepool {
  mach_timebase_info(&tb); id<MTLDevice> d = MTLCreateSystemDefaultDevice(); printf("device: %s\n", d.name.UTF8String);
  NSError *e = nil; id<MTLLibrary> lib = [d newLibraryWithSource:[NSString stringWithUTF8String:src] options:nil error:&e]; if (!lib) { printf("lib %s\n", e.description.UTF8String); return 1; }
  id<MTLCommandQueue> q = [d newCommandQueue];
  id<MTLComputePipelineState> pf = [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"fma8"] error:&e];
  id<MTLComputePipelineState> pc = [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"copy4"] error:&e];
  id<MTLBuffer> ob = [d newBufferWithLength:1 << 20 options:MTLResourceStorageModePrivate];
  uint32_t iters = 2048; float k = 0.9999f; const NSUInteger T = 4096 * 256; double best = 1e9;
  for (int r = 0; r < 100; r++) { id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
    [ce setComputePipelineState:pf]; [ce setBuffer:ob offset:0 atIndex:0]; [ce setBytes:&iters length:4 atIndex:1]; [ce setBytes:&k length:4 atIndex:2];
    [ce dispatchThreads:MTLSizeMake(T, 1, 1) threadsPerThreadgroup:MTLSizeMake(256, 1, 1)]; [ce endEncoding]; double s = run(cb); if (s < best) best = s; }
  printf("Metal FP32 FMA: %.3f TFLOPS (%.2f ms)\n", (double)T * iters * 8 * 4 * 2 / best / 1e12, best * 1e3);
  const NSUInteger SZ = 256u << 20; id<MTLBuffer> A = [d newBufferWithLength:SZ options:MTLResourceStorageModePrivate], B = [d newBufferWithLength:SZ options:MTLResourceStorageModePrivate];
  best = 1e9; for (int r = 0; r < 10; r++) { id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
    [ce setComputePipelineState:pc]; [ce setBuffer:A offset:0 atIndex:0]; [ce setBuffer:B offset:0 atIndex:1];
    [ce dispatchThreads:MTLSizeMake(SZ / 16, 1, 1) threadsPerThreadgroup:MTLSizeMake(256, 1, 1)]; [ce endEncoding]; double s = run(cb); if (s < best) best = s; }
  printf("Metal shader copy 256 MB: %.1f GB/s\n", 2.0 * SZ / best / 1e9);
  best = 1e9; for (int r = 0; r < 10; r++) { id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
    [be copyFromBuffer:A sourceOffset:0 toBuffer:B destinationOffset:0 size:SZ]; [be endEncoding]; double s = run(cb); if (s < best) best = s; }
  printf("Metal blit copy 256 MB: %.1f GB/s\n", 2.0 * SZ / best / 1e9);
  { id<MTLBuffer> tb1 = [d newBufferWithLength:4096 options:MTLResourceStorageModeShared]; double tot = 0, mx = 0; int N = 300;
    for (int r = 0; r < N; r++) { id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder]; [be fillBuffer:tb1 range:NSMakeRange(0, 4096) value:r]; [be endEncoding];
      double a = now(); [cb commit]; [cb waitUntilCompleted]; double w = now() - a; tot += w; if (w > mx) mx = w; }
    printf("Metal tiny command buffer commit->complete: avg %.3f ms max %.3f ms\n", tot / N * 1e3, mx * 1e3); }
  MTLRenderPipelineDescriptor *rd = [MTLRenderPipelineDescriptor new]; rd.vertexFunction = [lib newFunctionWithName:@"vs"]; rd.fragmentFunction = [lib newFunctionWithName:@"fs"];
  rd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm; id<MTLRenderPipelineState> rp = [d newRenderPipelineStateWithDescriptor:rd error:&e]; if (!rp) { printf("rp %s\n", e.description.UTF8String); return 1; }
  for (int pass = 0; pass < 6; pass++) { int W = 1024 << (pass % 3); int ios = pass >= 3;
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:W height:W mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget; td.storageMode = ios ? MTLStorageModeShared : MTLStorageModePrivate; id<MTLTexture> tx;
    if (ios) { IOSurfaceRef s = IOSurfaceCreate((__bridge CFDictionaryRef)@{ (id)kIOSurfaceWidth: @(W), (id)kIOSurfaceHeight: @(W), (id)kIOSurfaceBytesPerElement: @4, (id)kIOSurfacePixelFormat: @((uint32_t)'RGBA') });
      tx = [d newTextureWithDescriptor:td iosurface:s plane:0]; } else tx = [d newTextureWithDescriptor:td];
    best = 1e9; for (int r = 0; r < 10; r++) { MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
      p.colorAttachments[0].texture = tx; p.colorAttachments[0].loadAction = MTLLoadActionDontCare; p.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:p];
      [re setRenderPipelineState:rp]; [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3 instanceCount:64 * (4096 / W) * (4096 / W)]; [re endEncoding];
      double s = run(cb); if (s < best) best = s; }
    printf("Metal fill RGBA8 %s %dx%d: %.1f Gpix/s\n", ios ? "IOSurface" : "private", W, W, (double)W * W * 64 * (4096 / W) * (4096 / W) / best / 1e9); }
} return 0; }
