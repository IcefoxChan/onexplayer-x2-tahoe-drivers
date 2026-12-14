#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
#include <stdio.h>
#import <IOSurface/IOSurface.h>
static NSString *src = @"#include <metal_stdlib>\nusing namespace metal;\n"
"struct VO { float4 pos [[position]]; };\n"
"vertex VO vs(uint vid [[vertex_id]], const device float2 *v [[buffer(0)]]) { VO o; o.pos = float4(v[vid], 0, 1); return o; }\n"
"fragment float4 fs_add(VO in [[stage_in]], float4 dst [[color(0)]]) { return dst + float4(0.25, 0.125, 0, 0); }\n"
"fragment float4 fs_solid(VO in [[stage_in]]) { return float4(0.0, 0.5, 0.0, 1.0); }\n"
"fragment float4 fs3(VO in [[stage_in]], float4 c0 [[color(0)]], float4 c1 [[color(1)]], float4 c2 [[color(2)]]) { return c0 + float4(0.25, 0.125, 0, 0) + clamp(c1 + c2, 0.0, 1.0) * 0.001; }\n";
static void px(id<MTLTexture> t, int x, int y, const char *what) {
  uint8_t b[4]; [t getBytes:b bytesPerRow:64*4 fromRegion:MTLRegionMake2D(x,y,1,1) mipmapLevel:0];
  printf("  %-28s (%2d,%2d) = %3u %3u %3u %3u\n", what, x, y, b[0], b[1], b[2], b[3]);
}
int main(void) { @autoreleasepool {
  id<MTLDevice> d = MTLCreateSystemDefaultDevice(); printf("device %s\n", d.name.UTF8String);
  NSError *e = nil; id<MTLLibrary> lib = [d newLibraryWithSource:src options:nil error:&e];
  if (!lib) { printf("library FAILED: %s\n", e.description.UTF8String); return 1; }
  MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
  pd.vertexFunction = [lib newFunctionWithName:@"vs"]; pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
  pd.fragmentFunction = [lib newFunctionWithName:@"fs_add"]; id<MTLRenderPipelineState> padd = [d newRenderPipelineStateWithDescriptor:pd error:&e];
  if (!padd) { printf("fetch pipeline FAILED: %s\n", e.description.UTF8String); return 1; }
  pd.fragmentFunction = [lib newFunctionWithName:@"fs_solid"]; id<MTLRenderPipelineState> psol = [d newRenderPipelineStateWithDescriptor:pd error:&e];
  if (!psol) { printf("solid pipeline FAILED\n"); return 1; }
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:64 height:64 mipmapped:NO];
  td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModeManaged;
  id<MTLTexture> t = [d newTextureWithDescriptor:td];
  float left[12] = { -1,-1, 0,-1, -1,1,  0,-1, 0,1, -1,1 };
  float full[24] = { -1,-1, 1,-1, -1,1,  1,-1, 1,1, -1,1,  -1,-1, 1,-1, -1,1,  1,-1, 1,1, -1,1 };
  id<MTLCommandQueue> q = [d newCommandQueue];
  for (int test = 0; test < 2; test++) {
    id<MTLCommandBuffer> cb = [q commandBuffer];
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = t; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0.25, 0, 0, 1);
    id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
    if (test == 0) {   // A: solid left half, then one fetch draw (2 triangles, no overlap)
      [en setRenderPipelineState:psol]; [en setVertexBytes:left length:sizeof left atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
      [en setRenderPipelineState:padd]; [en setVertexBytes:full length:48 atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
    } else {           // B: one fetch draw covering every pixel twice (4 triangles)
      [en setRenderPipelineState:padd]; [en setVertexBytes:full length:sizeof full atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:12];
    }
    [en endEncoding];
    id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder]; [bl synchronizeResource:t]; [bl endEncoding];
    [cb commit]; [cb waitUntilCompleted];
    printf("test %c status %ld%s\n", 'A' + test, (long)cb.status, cb.error ? cb.error.description.UTF8String : "");
    if (test == 0) { px(t, 10, 32, "left  expect 64 159 0 255"); px(t, 50, 32, "right expect 128 32 0 255"); }
    else { px(t, 10, 10, "twice expect 191 64 0 255"); px(t, 50, 50, "twice expect 191 64 0 255"); }
  }
  {   // C: CA-style shader reading color(0..2) in a one-attachment pass (1 and 2 read the dummy view)
    pd.fragmentFunction = [lib newFunctionWithName:@"fs3"]; id<MTLRenderPipelineState> p3 = [d newRenderPipelineStateWithDescriptor:pd error:&e];
    if (!p3) { printf("test C pipeline FAILED: %s\n", e.description.UTF8String); }
    else { id<MTLCommandBuffer> cb = [q commandBuffer];
      MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
      rp.colorAttachments[0].texture = t; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      rp.colorAttachments[0].clearColor = MTLClearColorMake(0.25, 0, 0, 1);
      id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
      [en setRenderPipelineState:p3]; [en setVertexBytes:full length:48 atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6]; [en endEncoding];
      id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder]; [bl synchronizeResource:t]; [bl endEncoding]; [cb commit]; [cb waitUntilCompleted];
      printf("test C status %ld\n", (long)cb.status); px(t, 32, 32, "c0..2 expect 128 32 0 255"); }
  }
  {   // D: IOSurface-backed BGRA target (as WindowServer renders), fetch draw
    NSDictionary *props = @{ (id)kIOSurfaceWidth: @64, (id)kIOSurfaceHeight: @64, (id)kIOSurfaceBytesPerElement: @4, (id)kIOSurfacePixelFormat: @(0x42475241) };
    IOSurfaceRef s = IOSurfaceCreate((__bridge CFDictionaryRef)props);
    MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:64 height:64 mipmapped:NO];
    sd.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; sd.storageMode = MTLStorageModeManaged;
    id<MTLTexture> st = [d newTextureWithDescriptor:sd iosurface:s plane:0];
    pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm; pd.fragmentFunction = [lib newFunctionWithName:@"fs_add"];
    id<MTLRenderPipelineState> pb = [d newRenderPipelineStateWithDescriptor:pd error:&e];
    if (!st || !pb) printf("test D setup FAILED (tex %p pipe %p)\n", st, pb);
    else { id<MTLCommandBuffer> cb = [q commandBuffer];
      MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
      rp.colorAttachments[0].texture = st; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      rp.colorAttachments[0].clearColor = MTLClearColorMake(0.25, 0, 0, 1);
      id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
      [en setRenderPipelineState:pb]; [en setVertexBytes:full length:sizeof full atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:12]; [en endEncoding];
      id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder]; [bl synchronizeResource:st]; [bl endEncoding]; [cb commit]; [cb waitUntilCompleted];
      IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL); uint8_t *b = (uint8_t *)IOSurfaceGetBaseAddress(s) + 32 * IOSurfaceGetBytesPerRow(s) + 32 * 4;
      printf("test D status %ld  iosurface BGRA (32,32) = %u %u %u %u  expect B0 G64 R191 A255\n", (long)cb.status, b[0], b[1], b[2], b[3]);
      IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL); }
  }
  fflush(stdout);
  return 0;
} }

