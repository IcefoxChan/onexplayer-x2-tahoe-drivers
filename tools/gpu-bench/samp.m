// samp.m: sampling cost, IOSurface (linear) vs private (tiled) source texture, drawing into a private target
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include <stdio.h>
#include <mach/mach_time.h>
static const char *src = "#include <metal_stdlib>\nusing namespace metal;\nstruct VO { float4 p [[position]]; float2 uv; };\n"
"vertex VO vs(uint v [[vertex_id]]) { VO o; float2 t = float2((v << 1) & 2, v & 2); o.p = float4(t * 2 - 1, 0, 1); o.uv = float2(t.x, 1 - t.y); return o; }\n"
"fragment float4 fs(VO in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s, in.uv); }\n";
static mach_timebase_info_data_t tb; static double now(void) { return (double)mach_absolute_time() * tb.numer / tb.denom / 1e9; }
int main(int argc, char **argv) { @autoreleasepool {
  mach_timebase_info(&tb); id<MTLDevice> d = MTLCreateSystemDefaultDevice(); NSError *e = nil;
  id<MTLLibrary> lib = [d newLibraryWithSource:[NSString stringWithUTF8String:src] options:nil error:&e];
  MTLRenderPipelineDescriptor *rd = [MTLRenderPipelineDescriptor new]; rd.vertexFunction = [lib newFunctionWithName:@"vs"]; rd.fragmentFunction = [lib newFunctionWithName:@"fs"];
  rd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm; rd.colorAttachments[0].blendingEnabled = YES;
  rd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne; rd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
  id<MTLRenderPipelineState> rp = [d newRenderPipelineStateWithDescriptor:rd error:&e];
  MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new]; sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear; id<MTLSamplerState> ss = [d newSamplerStateWithDescriptor:sd];
  id<MTLCommandQueue> q = [d newCommandQueue]; const int W = 2560, H = 1600;
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
  td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate; id<MTLTexture> dst = [d newTextureWithDescriptor:td], priv = [d newTextureWithDescriptor:td];
  IOSurfaceRef s = IOSurfaceCreate((__bridge CFDictionaryRef)@{ (id)kIOSurfaceWidth: @(W), (id)kIOSurfaceHeight: @(H), (id)kIOSurfaceBytesPerElement: @4, (id)kIOSurfacePixelFormat: @((uint32_t)'BGRA') });
  td.storageMode = MTLStorageModeShared; id<MTLTexture> ios = [d newTextureWithDescriptor:td iosurface:s plane:0];
  for (int k = 0; k < 2; k++) { id<MTLTexture> srcT = k ? ios : priv; double best = 1e9;
    for (int r = 0; r < 15; r++) { MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor]; p.colorAttachments[0].texture = dst; p.colorAttachments[0].loadAction = MTLLoadActionClear; p.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:p];
      [re setRenderPipelineState:rp]; [re setFragmentTexture:srcT atIndex:0]; [re setFragmentSamplerState:ss atIndex:0];
      [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3 instanceCount:12]; [re endEncoding];
      double a = now(); [cb commit]; [cb waitUntilCompleted]; double t = now() - a; if (t < best) best = t; }
    printf("12 full-screen layers sampling a %s 2560x1600 texture into a private target: %.2f ms (%.1f Gpix/s)\n", k ? "IOSurface(linear)" : "private(tiled)", best * 1e3, 12.0 * W * H / best / 1e9); }
} return 0; }
