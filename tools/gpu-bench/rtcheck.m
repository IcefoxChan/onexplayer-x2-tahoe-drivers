// rtcheck.m: correctness + cost of IOSurface render passes (gfx-opt 0017 render twins)
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include <stdio.h>
#include <mach/mach_time.h>
static const char *src = "#include <metal_stdlib>\nusing namespace metal;\nstruct VO { float4 p [[position]]; };\n"
"vertex VO vs(uint v [[vertex_id]], constant float4 &r [[buffer(0)]]) { VO o; float2 t = float2((v << 1) & 2, v & 2); o.p = float4(r.xy + t * r.zw, 0, 1); return o; }\n"
"fragment float4 fs(VO in [[stage_in]], constant float4 &c [[buffer(0)]]) { return c; }\n";
static mach_timebase_info_data_t tb; static double now(void) { return (double)mach_absolute_time() * tb.numer / tb.denom / 1e9; }
int main(void) { @autoreleasepool {
  mach_timebase_info(&tb); id<MTLDevice> d = MTLCreateSystemDefaultDevice(); NSError *e = nil;
  id<MTLLibrary> lib = [d newLibraryWithSource:[NSString stringWithUTF8String:src] options:nil error:&e]; if (!lib) { printf("lib %s\n", e.description.UTF8String); return 1; }
  MTLRenderPipelineDescriptor *rd = [MTLRenderPipelineDescriptor new]; rd.vertexFunction = [lib newFunctionWithName:@"vs"]; rd.fragmentFunction = [lib newFunctionWithName:@"fs"];
  rd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm; rd.colorAttachments[0].blendingEnabled = YES;
  rd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha; rd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
  id<MTLRenderPipelineState> rp = [d newRenderPipelineStateWithDescriptor:rd error:&e];
  id<MTLCommandQueue> q = [d newCommandQueue]; const int W = 2560, H = 1600;
  IOSurfaceRef s = IOSurfaceCreate((__bridge CFDictionaryRef)@{ (id)kIOSurfaceWidth: @(W), (id)kIOSurfaceHeight: @(H), (id)kIOSurfaceBytesPerElement: @4, (id)kIOSurfacePixelFormat: @((uint32_t)'BGRA') });
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
  td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModeShared; id<MTLTexture> tx = [d newTextureWithDescriptor:td iosurface:s plane:0];
  // CPU writes a pattern first: left half blue
  IOSurfaceLock(s, 0, NULL); uint32_t *px = IOSurfaceGetBaseAddress(s); size_t rw = IOSurfaceGetBytesPerRow(s) / 4;
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) px[y * rw + x] = x < W / 2 ? 0xff0000ffu : 0xff000000u; IOSurfaceUnlock(s, 0, NULL);
  double (^pass)(MTLLoadAction, int, float*, float*) = ^double(MTLLoadAction la, int n, float *rect, float *col) {
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor]; p.colorAttachments[0].texture = tx; p.colorAttachments[0].loadAction = la;
    p.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1); p.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:p];
    if (n) { [re setRenderPipelineState:rp]; [re setVertexBytes:rect length:16 atIndex:0]; [re setFragmentBytes:col length:16 atIndex:0];
      [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3 instanceCount:n]; }
    [re endEncoding]; double a = now(); [cb commit]; [cb waitUntilCompleted]; return now() - a; };
  uint32_t (^at)(int, int) = ^uint32_t(int x, int y) { IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL); uint32_t v = ((uint32_t *)IOSurfaceGetBaseAddress(s))[y * rw + x]; IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL); return v; };
  float small[4] = { -1, -1, 0.2f, 0.2f }, full[4] = { -1, -1, 4, 4 }, red[4] = { 1, 0, 0, 1 }, half[4] = { 0, 0, 1, 0.5f };
  { uint32_t s0 = IOSurfaceGetSeed(s); pass(MTLLoadActionLoad, 1, small, red); uint32_t s1 = IOSurfaceGetSeed(s); pass(MTLLoadActionLoad, 1, small, red); uint32_t s2 = IOSurfaceGetSeed(s);
    IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL); IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL); uint32_t s3 = IOSurfaceGetSeed(s);
    printf("seed: start %u, after GPU pass %u, after 2nd pass %u, after CPU read lock %u\n", s0, s1, s2, s3); }
  pass(MTLLoadActionLoad, 1, small, red);   // small red triangle at bottom-left corner (NDC -1,-1 = bottom-left in Metal => top-left? check both)
  printf("load+small draw: corner (2,H-3) %08x (2,2) %08x  centre-left (600,800) %08x [want blue ff0000ff kept]  right (2000,800) %08x [want black ff000000]\n", at(2, H - 3), at(2, 2), at(600, 800), at(2000, 800));
  pass(MTLLoadActionClear, 0, small, red);
  printf("clear-only pass: (600,800) %08x [want green ff00ff00]\n", at(600, 800));
  pass(MTLLoadActionClear, 1, small, red);
  printf("clear+small draw: (600,800) %08x [want green]  corner %08x %08x [one red ffff0000]\n", at(600, 800), at(2, H - 3), at(2, 2));
  pass(MTLLoadActionLoad, 1, full, half);
  printf("load+full blend 50%% blue over green: (600,800) %08x [want ~ff7f8000-ish: b=0x7f g=0x7f]\n", at(600, 800));
  { // scissor + keep tests
    id<MTLCommandBuffer> (^spass)(MTLScissorRect *, float *, float *) = ^id<MTLCommandBuffer>(MTLScissorRect *sc, float *rect, float *col) {
      MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor]; p.colorAttachments[0].texture = tx; p.colorAttachments[0].loadAction = MTLLoadActionLoad; p.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:p];
      if (sc) [re setScissorRect:*sc]; [re setRenderPipelineState:rp]; [re setVertexBytes:rect length:16 atIndex:0]; [re setFragmentBytes:col length:16 atIndex:0];
      [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [re endEncoding]; [cb commit]; [cb waitUntilCompleted]; return cb; };
    float wht[4] = { 1, 1, 1, 1 }, blk[4] = { 0, 0, 0, 1 };
    pass(MTLLoadActionClear, 0, small, red);   // all green
    MTLScissorRect sc = { 100, 100, 50, 50 }; spass(&sc, full, wht);
    printf("scissor draw: in (120,120) %08x [want ffffffff] out (300,300) %08x [want ff00ff00] edge (99,120) %08x [want green]\n", at(120, 120), at(300, 300), at(99, 120));
    IOSurfaceLock(s, 0, NULL); ((uint32_t *)IOSurfaceGetBaseAddress(s))[800 * rw + 1800] = 0xff123456u; IOSurfaceUnlock(s, 0, NULL);
    spass(NULL, small, blk);  // unscissored: full copy-out; a stale twin would erase the CPU pixel
    printf("after CPU write + unscissored GPU pass: cpu pixel %08x [want ff123456] scissor square (120,120) %08x [want ffffffff]\n", at(1800, 800), at(120, 120));
    MTLScissorRect sc2 = { 2000, 1000, 20, 20 }; spass(&sc2, full, red); spass(&sc2, full, wht);
    printf("two scissored passes: (2010,1010) %08x [want ffffffff] cpu pixel %08x [want ff123456]\n", at(2010, 1010), at(1800, 800));
    double tb1 = 1e9; for (int r = 0; r < 20; r++) { double a = now(); spass(&sc2, full, red); double b = now() - a; if (b < tb1) tb1 = b; }
    printf("Load + 20x20 scissored draw, best of 20: %.2f ms\n", tb1 * 1e3); }
  for (int k = 0; k < 3; k++) {
    double t1 = 1e9, tN = 1e9, tS = 1e9; for (int r = 0; r < 20; r++) { double a = pass(MTLLoadActionLoad, 1, full, half); if (a < t1) t1 = a; double b = pass(MTLLoadActionLoad, 12, full, half); if (b < tN) tN = b; double c = pass(MTLLoadActionLoad, 1, small, red); if (c < tS) tS = c; }
    if (k == 2) printf("2560x1600 IOSurface, best of 20 (commit->complete): Load+1 full layer %.2f ms, Load+12 full blended layers %.2f ms, Load+tiny draw %.2f ms\n", t1 * 1e3, tN * 1e3, tS * 1e3); }
} return 0; }
