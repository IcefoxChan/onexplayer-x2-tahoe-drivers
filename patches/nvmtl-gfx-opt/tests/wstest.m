#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#include <stdio.h>
// wstest: replicate WindowServer's composite pattern seen in the NVMTL trace (2026-12-14):
//  backing B (3840x2400, double-buffered IOSurfaces): pass1 TextureCopy(B_old, R_prev) ; pass2 erase+draw damage D_cur
//  panel   S (2560x1600, double-buffered IOSurfaces): CB_A pass GPUPass(B_cur -> S_cur, D_cur scaled) ; CB_B pass TextureCopy(S_old, R_prev - D_cur)
// A software-cursor-like black box moves horizontally; afterwards every pixel of the last S outside the final box must be background.
static NSString *src = @"#include <metal_stdlib>\nusing namespace metal;\n"
"struct VO { float4 pos [[position]]; float2 uv; };\n"
"struct V { float2 p; float2 uv; };\n"
"vertex VO vs(uint vid [[vertex_id]], const device V *v [[buffer(0)]], constant float2 &vp [[buffer(1)]]) { VO o; float2 p = v[vid].p; o.pos = float4(p.x / vp.x * 2 - 1, 1 - p.y / vp.y * 2, 0, 1); o.uv = v[vid].uv; return o; }\n"
"fragment float4 fs_tex(VO in [[stage_in]], texture2d<float> t [[texture(0)]]) { constexpr sampler s(coord::pixel, filter::nearest); return t.sample(s, in.uv); }\n"
"fragment float4 fs_col(VO in [[stage_in]], constant float4 &c [[buffer(0)]]) { return c; }\n";
typedef struct { float x0, y0, x1, y1; } R;
typedef struct { float p[2], uv[2]; } V;
static int quad(V *v, R d, R s) { V q[6] = { {{d.x0,d.y0},{s.x0,s.y0}}, {{d.x1,d.y0},{s.x1,s.y0}}, {{d.x0,d.y1},{s.x0,s.y1}},
                                             {{d.x1,d.y0},{s.x1,s.y0}}, {{d.x1,d.y1},{s.x1,s.y1}}, {{d.x0,d.y1},{s.x0,s.y1}} }; memcpy(v, q, sizeof q); return 6; }
static R sc(R r, float k) { R o = { r.x0*k, r.y0*k, r.x1*k, r.y1*k }; return o; }
static id<MTLTexture> mk(id<MTLDevice> d, int w, int h, IOSurfaceRef *out) {
  NSDictionary *p = @{ (id)kIOSurfaceWidth:@(w), (id)kIOSurfaceHeight:@(h), (id)kIOSurfaceBytesPerElement:@4, (id)kIOSurfacePixelFormat:@((uint32_t)'BGRA') };
  IOSurfaceRef s = IOSurfaceCreate((__bridge CFDictionaryRef)p); *out = s;
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
  td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModeShared;
  return [d newTextureWithDescriptor:td iosurface:s plane:0];
}
int main(int argc, char **argv) { @autoreleasepool {
  setvbuf(stdout, NULL, _IONBF, 0); int frames = argc > 1 ? atoi(argv[1]) : 300, nq = argc > 2 ? atoi(argv[2]) : 1, step = argc > 3 ? atoi(argv[3]) : 20, inflight = argc > 4 ? atoi(argv[4]) : 3;
  id<MTLDevice> d = MTLCreateSystemDefaultDevice(); printf("device %s queues %d step %d inflight %d\n", d.name.UTF8String, nq, step, inflight);
  NSError *e = nil; id<MTLLibrary> lib = [d newLibraryWithSource:src options:nil error:&e]; if (!lib) { printf("lib %s\n", e.description.UTF8String); return 1; }
  MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new]; pd.vertexFunction = [lib newFunctionWithName:@"vs"];
  pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
  pd.fragmentFunction = [lib newFunctionWithName:@"fs_tex"]; id<MTLRenderPipelineState> ptex = [d newRenderPipelineStateWithDescriptor:pd error:&e];
  pd.fragmentFunction = [lib newFunctionWithName:@"fs_col"]; id<MTLRenderPipelineState> pcol = [d newRenderPipelineStateWithDescriptor:pd error:&e];
  if (!ptex || !pcol) { printf("pso fail\n"); return 1; }
  IOSurfaceRef bs[2], ss[2]; id<MTLTexture> B[2] = { mk(d,3840,2400,&bs[0]), mk(d,3840,2400,&bs[1]) }, S[2] = { mk(d,2560,1600,&ss[0]), mk(d,2560,1600,&ss[1]) };
  id<MTLCommandQueue> q[3]; for (int i = 0; i < 3; i++) q[i] = (i < nq) ? [d newCommandQueue] : q[0];
  id<MTLCommandQueue> qB = q[0], qA = q[nq > 1 ? 1 : 0], qC = q[nq > 2 ? 2 : (nq > 1 ? 1 : 0)];
  float bg[4] = { 0.95f, 0.95f, 0.95f, 1 }, cur[4] = { 0, 0, 0, 1 };
  const float cw = 225, ch = 318, cy = 600; float vpB[2] = { 3840, 2400 }, vpS[2] = { 2560, 1600 };
  // frame 0: clear everything to background
  { id<MTLCommandBuffer> cb = [qB commandBuffer];
    for (int i = 0; i < 2; i++) for (int k = 0; k < 2; k++) { MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
      rp.colorAttachments[0].texture = k ? S[i] : B[i]; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      rp.colorAttachments[0].clearColor = MTLClearColorMake(bg[2], bg[1], bg[0], 1); [[cb renderCommandEncoderWithDescriptor:rp] endEncoding]; }
    [cb commit]; [cb waitUntilCompleted]; }
  dispatch_semaphore_t sem = dispatch_semaphore_create(inflight);
  float xprev2 = 99, xprev = 99, x = 99; int dir = 1;
  for (int f = 1; f <= frames; f++) {
    xprev2 = xprev; xprev = x; x += dir * step; if (x > 3400 || x < 99) { dir = -dir; x += 2 * dir * step; }
    const int c = f & 1, o = c ^ 1;
    R dcur = { fminf(xprev, x), cy, fmaxf(xprev, x) + cw, cy + ch };          // erase old + new box
    R rprev = { fminf(xprev2, xprev), cy, fmaxf(xprev2, xprev) + cw, cy + ch }; // last frame's damage
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    // CB backing
    id<MTLCommandBuffer> cb1 = [qB commandBuffer];
    { MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor]; rp.colorAttachments[0].texture = B[c];
      rp.colorAttachments[0].loadAction = MTLLoadActionLoad; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLRenderCommandEncoder> en = [cb1 renderCommandEncoderWithDescriptor:rp]; V v[6]; quad(v, rprev, rprev);
      [en setRenderPipelineState:ptex]; [en setVertexBytes:v length:sizeof v atIndex:0]; [en setVertexBytes:vpB length:8 atIndex:1];
      [en setFragmentTexture:B[o] atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6]; [en endEncoding]; }
    { MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor]; rp.colorAttachments[0].texture = B[c];
      rp.colorAttachments[0].loadAction = MTLLoadActionLoad; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLRenderCommandEncoder> en = [cb1 renderCommandEncoderWithDescriptor:rp]; [en setRenderPipelineState:pcol]; [en setVertexBytes:vpB length:8 atIndex:1];
      V v[6]; quad(v, dcur, dcur); [en setVertexBytes:v length:sizeof v atIndex:0]; [en setFragmentBytes:bg length:16 atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
      R box = { x, cy, x + cw, cy + ch }; quad(v, box, box); [en setVertexBytes:v length:sizeof v atIndex:0]; [en setFragmentBytes:cur length:16 atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
      [en endEncoding]; }
    [cb1 commit];
    // CB_A: scale B_cur -> S_cur over D_cur
    id<MTLCommandBuffer> cb2 = [qA commandBuffer];
    { MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor]; rp.colorAttachments[0].texture = S[c];
      rp.colorAttachments[0].loadAction = MTLLoadActionLoad; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLRenderCommandEncoder> en = [cb2 renderCommandEncoderWithDescriptor:rp]; V v[6]; quad(v, sc(dcur, 2.0f/3), dcur);
      [en setRenderPipelineState:ptex]; [en setVertexBytes:v length:sizeof v atIndex:0]; [en setVertexBytes:vpS length:8 atIndex:1];
      [en setFragmentTexture:B[c] atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6]; [en endEncoding]; }
    [cb2 commit];
    // CB_B: copy S_old -> S_cur over R_prev - D_cur (the strip left of D_cur, or right when moving left)
    R strip = dir > 0 || xprev2 < xprev ? (R){ rprev.x0, cy, dcur.x0, cy + ch } : (R){ dcur.x1, cy, rprev.x1, cy + ch };
    id<MTLCommandBuffer> cb3 = [qC commandBuffer];
    if (strip.x1 > strip.x0) { MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor]; rp.colorAttachments[0].texture = S[c];
      rp.colorAttachments[0].loadAction = MTLLoadActionLoad; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLRenderCommandEncoder> en = [cb3 renderCommandEncoderWithDescriptor:rp]; R s2 = sc(strip, 2.0f/3); V v[6]; quad(v, s2, s2);
      [en setRenderPipelineState:ptex]; [en setVertexBytes:v length:sizeof v atIndex:0]; [en setVertexBytes:vpS length:8 atIndex:1];
      [en setFragmentTexture:S[o] atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6]; [en endEncoding]; }
    [cb3 addCompletedHandler:^(id<MTLCommandBuffer> b) { dispatch_semaphore_signal(sem); }];
    [cb3 commit];
    if (f == frames) { [cb3 waitUntilCompleted]; [cb2 waitUntilCompleted]; [cb1 waitUntilCompleted]; }
  }
  for (int i = 0; i < inflight; i++) dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
  for (int i = 0; i < inflight; i++) dispatch_semaphore_signal(sem);
  // check last S and B
  const int last = frames & 1; long bad[2] = {0, 0}; int bx0 = 1<<20, bx1 = 0;
  for (int k = 0; k < 2; k++) {
    IOSurfaceRef s = k ? bs[last] : ss[last]; float kk = k ? 1.0f : 2.0f/3; IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL);
    const uint8_t *b = IOSurfaceGetBaseAddress(s); size_t bpr = IOSurfaceGetBytesPerRow(s), w = IOSurfaceGetWidth(s), h = IOSurfaceGetHeight(s);
    R box = sc((R){ x - 3, cy - 3, x + cw + 3, cy + ch + 3 }, kk);
    for (size_t yy = 0; yy < h; yy++) for (size_t xx = 0; xx < w; xx++) {
      if (xx >= box.x0 && xx <= box.x1 && yy >= box.y0 && yy <= box.y1) continue;
      const uint8_t *p = b + yy * bpr + xx * 4; if (abs(p[0] - 242) > 3 || abs(p[1] - 242) > 3 || abs(p[2] - 242) > 3) { bad[k]++; if (!k) { if ((int)xx < bx0) bx0 = (int)xx; if ((int)xx > bx1) bx1 = (int)xx; } } }
    IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL);
  }
  printf("RESULT frames %d: S stale px %ld (x %d..%d)  B stale px %ld  final box x %.0f\n", frames, bad[0], bad[0] ? bx0 : 0, bx1, bad[1], x);
  return bad[0] || bad[1] ? 3 : 0;
} }
