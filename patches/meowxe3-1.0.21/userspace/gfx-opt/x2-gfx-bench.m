
#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <IOSurface/IOSurface.h>
#include <mach/mach_time.h>
static double nowms(void){ static mach_timebase_info_data_t tb; if(!tb.denom) mach_timebase_info(&tb); return (double)mach_absolute_time()*tb.numer/tb.denom/1e6; }
static int cmpd(const void*a,const void*b){ double x=*(double*)a,y=*(double*)b; return x<y?-1:x>y; }
static void stats(const char*name,double*v,int n){ if(n<=0){printf("%s: n=0\n",name);return;} double*c=malloc(n*sizeof(double)); memcpy(c,v,n*sizeof(double)); qsort(c,n,sizeof(double),cmpd); double s=0; for(int i=0;i<n;i++)s+=c[i];
 printf("%-34s n=%5d mean=%8.3f p50=%8.3f p95=%8.3f p99=%8.3f max=%8.3f ms\n",name,n,s/n,c[n/2],c[(int)(n*0.95)],c[(int)(n*0.99)],c[n-1]); free(c); fflush(stdout);}
static NSString *shaderSrc(int salt){ return [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;\nstruct V{float4 p [[position]]; float2 uv;};\nvertex V vs(uint vid [[vertex_id]]){ float2 q=float2((vid<<1)&2, vid&2); V o; o.p=float4(q*2-1,0,1); o.uv=q; return o;}\nfragment float4 fs(V i [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant float &k [[buffer(0)]]){ float4 c=t.sample(s,i.uv); return float4(c.rgb*(%d.0/1000.0+k), 0.5);}\nkernel void ck(device float *b [[buffer(0)]], uint id [[thread_position_in_grid]]){ b[id]=b[id]*1.0001f+%d.0f; }\n",salt,salt]; }
static id<MTLRenderPipelineState> mkpipe(id<MTLDevice> d,id<MTLLibrary> L,MTLPixelFormat f){ MTLRenderPipelineDescriptor*p=[MTLRenderPipelineDescriptor new]; p.vertexFunction=[L newFunctionWithName:@"vs"]; p.fragmentFunction=[L newFunctionWithName:@"fs"]; p.colorAttachments[0].pixelFormat=f; p.colorAttachments[0].blendingEnabled=YES; p.colorAttachments[0].sourceRGBBlendFactor=MTLBlendFactorSourceAlpha; p.colorAttachments[0].destinationRGBBlendFactor=MTLBlendFactorOneMinusSourceAlpha; NSError*e=nil; id r=[d newRenderPipelineStateWithDescriptor:p error:&e]; if(!r) printf("pipe err %s\n",e.description.UTF8String); return r;}

static void offscreen(id<MTLDevice> d){
  id<MTLCommandQueue> q=[d newCommandQueue]; double v[2000]; int salt=(int)(arc4random()%100000)+1000;
  printf("device: %s\n", d.name.UTF8String);
  // empty cb latency
  for(int i=0;i<400;i++){ double a=nowms(); id<MTLCommandBuffer> cb=[q commandBuffer]; [cb commit]; [cb waitUntilCompleted]; v[i]=nowms()-a; } stats("empty commit+wait",v,400);
  // shader compile uncached
  for(int i=0;i<6;i++){ double a=nowms(); NSError*e=nil; id<MTLLibrary> L=[d newLibraryWithSource:shaderSrc(salt+i) options:nil error:&e]; double b=nowms(); id p=mkpipe(d,L,MTLPixelFormatBGRA8Unorm); v[i]=b-a; v[100+i]=nowms()-b; (void)p; }
  stats("newLibraryWithSource (new src)",v,6); stats("newRenderPipeline (new src)",v+100,6);
  for(int i=0;i<6;i++){ double a=nowms(); NSError*e=nil; id<MTLLibrary> L=[d newLibraryWithSource:shaderSrc(salt) options:nil error:&e]; double b=nowms(); id p=mkpipe(d,L,MTLPixelFormatBGRA8Unorm); v[i]=b-a; v[100+i]=nowms()-b; (void)p; }
  stats("newLibraryWithSource (same src)",v,6); stats("newRenderPipeline (same src)",v+100,6);
  id<MTLLibrary> L=[d newLibraryWithSource:shaderSrc(salt) options:nil error:nil];
  // compute pipeline
  for(int i=0;i<6;i++){ double a=nowms(); id cp=[d newComputePipelineStateWithFunction:[L newFunctionWithName:@"ck"] error:nil]; v[i]=nowms()-a; (void)cp;} stats("newComputePipeline (same fn)",v,6);
  // sampler creation
  MTLSamplerDescriptor*sd=[MTLSamplerDescriptor new]; sd.minFilter=sd.magFilter=MTLSamplerMinMagFilterLinear;
  for(int i=0;i<1000;i++){ double a=nowms(); id s=[d newSamplerStateWithDescriptor:sd]; v[i]=nowms()-a; (void)s; } stats("newSamplerState x1000",v,1000);
  // texture create
  MTLTextureDescriptor*td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:2560 height:1600 mipmapped:NO]; td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget; td.storageMode=MTLStorageModePrivate;
  for(int i=0;i<50;i++){ double a=nowms(); id t=[d newTextureWithDescriptor:td]; v[i]=nowms()-a; (void)t;} stats("newTexture 2560x1600 private",v,50);
  // upload/readback shared texture
  MTLTextureDescriptor*ts=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:2560 height:1600 mipmapped:NO]; ts.storageMode=MTLStorageModeShared; ts.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
  id<MTLTexture> tex=[d newTextureWithDescriptor:ts]; size_t bytes=2560*1600*4; void*buf=malloc(bytes); memset(buf,0x55,bytes);
  for(int i=0;i<20;i++){ double a=nowms(); [tex replaceRegion:MTLRegionMake2D(0,0,2560,1600) mipmapLevel:0 withBytes:buf bytesPerRow:2560*4]; v[i]=nowms()-a; } stats("replaceRegion 16MB",v,20); printf("   -> %.2f GB/s\n", bytes/1e6/v[10]);
  for(int i=0;i<20;i++){ double a=nowms(); [tex getBytes:buf bytesPerRow:2560*4 fromRegion:MTLRegionMake2D(0,0,2560,1600) mipmapLevel:0]; v[i]=nowms()-a; } stats("getBytes 16MB",v,20);
  // blit buffer copy
  id<MTLBuffer> b1=[d newBufferWithLength:64<<20 options:MTLResourceStorageModePrivate], b2=[d newBufferWithLength:64<<20 options:MTLResourceStorageModePrivate];
  for(int i=0;i<20;i++){ id<MTLCommandBuffer> cb=[q commandBuffer]; id<MTLBlitCommandEncoder> be=[cb blitCommandEncoder]; [be copyFromBuffer:b1 sourceOffset:0 toBuffer:b2 destinationOffset:0 size:64<<20]; [be endEncoding]; double a=nowms(); [cb commit]; [cb waitUntilCompleted]; v[i]=nowms()-a; v[100+i]=(cb.GPUEndTime-cb.GPUStartTime)*1000; }
  stats("blit 64MB wall",v,20); stats("blit 64MB GPU",v+100,20);
  // render: composite-like 8 full-screen blended quads into 2560x1600
  id<MTLRenderPipelineState> rp=mkpipe(d,L,MTLPixelFormatBGRA8Unorm); id<MTLTexture> rt=[d newTextureWithDescriptor:td]; id<MTLSamplerState> smp=[d newSamplerStateWithDescriptor:sd]; float k=0.1f;
  for(int i=0;i<300;i++){ id<MTLCommandBuffer> cb=[q commandBuffer]; MTLRenderPassDescriptor*pd=[MTLRenderPassDescriptor renderPassDescriptor]; pd.colorAttachments[0].texture=rt; pd.colorAttachments[0].loadAction=MTLLoadActionClear; pd.colorAttachments[0].storeAction=MTLStoreActionStore;
    id<MTLRenderCommandEncoder> re=[cb renderCommandEncoderWithDescriptor:pd]; [re setRenderPipelineState:rp]; [re setFragmentTexture:tex atIndex:0]; [re setFragmentSamplerState:smp atIndex:0]; [re setFragmentBytes:&k length:4 atIndex:0];
    for(int j=0;j<8;j++) [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [re endEncoding]; double a=nowms(); [cb commit]; [cb waitUntilCompleted]; v[i]=nowms()-a; v[1000+i]=(cb.GPUEndTime-cb.GPUStartTime)*1000; }
  stats("8x fullscreen blend wall",v,300); stats("8x fullscreen blend GPU",v+1000,300);
  // IOSurface-backed textures (odd row pitches like icons)
  int sizes[4][2]={{240,240},{97,97},{2560,1600},{1000,700}};
  for(int s=0;s<4;s++){ int w=sizes[s][0],h=sizes[s][1];
    for(int i=0;i<40;i++){ double a=nowms(); IOSurfaceRef sf=IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@(w),(id)kIOSurfaceHeight:@(h),(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfacePixelFormat:@((uint32_t)'BGRA')});
      MTLTextureDescriptor*id_=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO]; id_.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget; id_.storageMode=MTLStorageModeShared;
      id<MTLTexture> it=[d newTextureWithDescriptor:id_ iosurface:sf plane:0]; double b=nowms();
      id<MTLCommandBuffer> cb=[q commandBuffer]; MTLRenderPassDescriptor*pd=[MTLRenderPassDescriptor renderPassDescriptor]; pd.colorAttachments[0].texture=it; pd.colorAttachments[0].loadAction=MTLLoadActionClear; pd.colorAttachments[0].clearColor=MTLClearColorMake(1,0,0,1); pd.colorAttachments[0].storeAction=MTLStoreActionStore;
      id<MTLRenderCommandEncoder> re=[cb renderCommandEncoderWithDescriptor:pd]; [re setRenderPipelineState:rp]; [re setFragmentTexture:tex atIndex:0]; [re setFragmentSamplerState:smp atIndex:0]; [re setFragmentBytes:&k length:4 atIndex:0]; [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [re endEncoding]; [cb commit]; [cb waitUntilCompleted];
      double c=nowms(); IOSurfaceLock(sf,kIOSurfaceLockReadOnly,NULL); volatile uint8_t px=((uint8_t*)IOSurfaceGetBaseAddress(sf))[0]; (void)px; IOSurfaceUnlock(sf,kIOSurfaceLockReadOnly,NULL);
      v[i]=b-a; v[100+i]=c-b; v[200+i]=nowms()-c; CFRelease(sf); }
    char n[64]; printf("IOSurface %dx%d row=%zu:\n",w,h,(size_t)0); snprintf(n,64,"  create+tex %dx%d",w,h); stats(n,v,40); snprintf(n,64,"  render %dx%d",w,h); stats(n,v+100,40); snprintf(n,64,"  cpu lock %dx%d",w,h); stats(n,v+200,40); }
}


static double enc[2][40000], tot[2][40000]; static int cnt[2];
static void mtbench(id<MTLDevice> d, double secs){
  id<MTLLibrary> L=[d newLibraryWithSource:shaderSrc(11) options:nil error:nil]; id<MTLRenderPipelineState> rp=mkpipe(d,L,MTLPixelFormatBGRA8Unorm);
  MTLSamplerDescriptor*sd=[MTLSamplerDescriptor new]; id<MTLSamplerState> smp=[d newSamplerStateWithDescriptor:sd];
  id (^mksurf)(int,int)=^id(int w,int h){ IOSurfaceRef sf=IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@(w),(id)kIOSurfaceHeight:@(h),(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfacePixelFormat:@((uint32_t)'BGRA')});
    MTLTextureDescriptor*t=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO]; t.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget; t.storageMode=MTLStorageModeShared; id r=[d newTextureWithDescriptor:t iosurface:sf plane:0]; CFRelease(sf); return r; };
  const int NT=3;
  dispatch_group_t g=dispatch_group_create();
  for(int th=0;th<2;th++){
    dispatch_group_enter(g);
    [NSThread detachNewThreadWithBlock:^{ id<MTLCommandQueue> q=[d newCommandQueue]; NSMutableArray*T=[NSMutableArray new], *S=[NSMutableArray new];
      for(int i=0;i<NT;i++){ [T addObject:mksurf(th?1000:2560, th?700:1600)]; [S addObject:mksurf(240+i*16,240)]; }
      dispatch_semaphore_t inflight=dispatch_semaphore_create(3); double end=nowms()+secs*1000; float k=0; int f=0;
      while(nowms()<end && cnt[th]<40000){ @autoreleasepool{ dispatch_semaphore_wait(inflight,DISPATCH_TIME_FOREVER);
        double a=nowms(); id<MTLCommandBuffer> cb=[q commandBuffer]; MTLRenderPassDescriptor*pd=[MTLRenderPassDescriptor renderPassDescriptor]; pd.colorAttachments[0].texture=T[f%NT]; pd.colorAttachments[0].loadAction=MTLLoadActionClear; pd.colorAttachments[0].storeAction=MTLStoreActionStore;
        double b=nowms(); id<MTLRenderCommandEncoder> re=[cb renderCommandEncoderWithDescriptor:pd]; double c=nowms();
        [re setRenderPipelineState:rp]; [re setFragmentSamplerState:smp atIndex:0]; [re setFragmentBytes:&k length:4 atIndex:0];
        for(int j=0;j<6;j++){ [re setFragmentTexture:(j&1)?S[(f+j)%NT]:T[(f+1)%NT] atIndex:0]; [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; }
        [re endEncoding]; [cb addCompletedHandler:^(id<MTLCommandBuffer> x){ dispatch_semaphore_signal(inflight); }]; [cb commit];
        enc[th][cnt[th]]=c-b; tot[th][cnt[th]]=nowms()-a; cnt[th]++; f++; }}
      [q commandBuffer]; usleep(200000); dispatch_group_leave(g); }];
  }
  dispatch_group_wait(g,DISPATCH_TIME_FOREVER);
  stats("T0 renderEncoder create (2560 surf)",enc[0],cnt[0]); stats("T0 encode+commit CPU",tot[0],cnt[0]);
  stats("T1 renderEncoder create (1000 surf)",enc[1],cnt[1]); stats("T1 encode+commit CPU",tot[1],cnt[1]);
  printf("frames/s T0 %.1f T1 %.1f\n",cnt[0]/secs,cnt[1]/secs);
}

@interface App:NSObject<NSApplicationDelegate>{ @public double secs; int move; } @end
static double gi[20000], gw[20000], gp[20000]; static int gn=0, gpn=0;
@implementation App
-(void)applicationDidFinishLaunching:(NSNotification*)n{
  NSRect r=NSMakeRect(100,100,1000,700); NSWindow*w=[[NSWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO]; w.title=@"x2-gfx-bench";
  NSView*v=[[NSView alloc] initWithFrame:r]; v.wantsLayer=YES; CAMetalLayer*ml=[CAMetalLayer layer]; id<MTLDevice> d=MTLCreateSystemDefaultDevice(); ml.device=d; ml.pixelFormat=MTLPixelFormatBGRA8Unorm; ml.contentsScale=w.backingScaleFactor; ml.drawableSize=CGSizeMake(1000*w.backingScaleFactor,700*w.backingScaleFactor); v.layer=ml; w.contentView=v; [w makeKeyAndOrderFront:nil]; [NSApp activateIgnoringOtherApps:YES];
  printf("present: drawable %.0fx%.0f scale %.1f refresh %.1f Hz\n",ml.drawableSize.width,ml.drawableSize.height,w.backingScaleFactor, w.screen.maximumFramesPerSecond*1.0); fflush(stdout);
  id<MTLLibrary> L=[d newLibraryWithSource:shaderSrc(7) options:nil error:nil]; id<MTLRenderPipelineState> rp=mkpipe(d,L,MTLPixelFormatBGRA8Unorm); id<MTLCommandQueue> q=[d newCommandQueue];
  MTLTextureDescriptor*ts=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:512 height:512 mipmapped:NO]; id<MTLTexture> tex=[d newTextureWithDescriptor:ts]; MTLSamplerDescriptor*sd=[MTLSamplerDescriptor new]; id<MTLSamplerState> smp=[d newSamplerStateWithDescriptor:sd];
  double secs_=secs; int mv=move;
  [NSThread detachNewThreadWithBlock:^{ double end=nowms()+secs_*1000, last=0; float k=0; int f=0;
    while(nowms()<end){ @autoreleasepool{ double a=nowms(); id<CAMetalDrawable> dr=[ml nextDrawable]; double b=nowms(); if(!dr) continue;
      id<MTLCommandBuffer> cb=[q commandBuffer]; MTLRenderPassDescriptor*pd=[MTLRenderPassDescriptor renderPassDescriptor]; pd.colorAttachments[0].texture=dr.texture; pd.colorAttachments[0].loadAction=MTLLoadActionClear; k+=0.01f; pd.colorAttachments[0].clearColor=MTLClearColorMake(fmod(k,1),0.3,0.5,1); pd.colorAttachments[0].storeAction=MTLStoreActionStore;
      id<MTLRenderCommandEncoder> re=[cb renderCommandEncoderWithDescriptor:pd]; [re setRenderPipelineState:rp]; [re setFragmentTexture:tex atIndex:0]; [re setFragmentSamplerState:smp atIndex:0]; [re setFragmentBytes:&k length:4 atIndex:0]; for(int j=0;j<4;j++)[re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [re endEncoding];
      [dr addPresentedHandler:^(id<MTLDrawable> x){ if(x.presentedTime>0 && gpn<20000) gp[gpn++]=x.presentedTime*1000; }];
      [cb presentDrawable:dr]; [cb commit];
      if(last>0 && gn<20000){ gi[gn]=a-last; gw[gn]=b-a; gn++; } last=a; f++;
      if(mv){ dispatch_async(dispatch_get_main_queue(),^{ NSRect fr=w.frame; fr.origin.x=100+ (f%120<60? f%60 : 60-f%60)*6; [w setFrame:fr display:NO]; }); }
    }}
    usleep(300000);
    stats("frame interval (CPU loop)",gi,gn); stats("nextDrawable wait",gw,gn);
    double pi[20000]; int m=0; for(int i=1;i<gpn;i++) pi[m++]=gp[i]-gp[i-1]; stats("presentedTime interval",pi,m);
    int late=0; for(int i=0;i<m;i++) if(pi[i]>16.667*1.5) late++; printf("presented frames %d, intervals >25ms: %d (%.2f%%), effective fps %.1f\n",gpn,late,m?100.0*late/m:0, m? 1000.0*m/(gp[gpn-1]-gp[0]):0);
    exit(0); }];
}
@end
int main(int argc,char**argv){ @autoreleasepool{ setvbuf(stdout,NULL,_IOLBF,0);
  if(argc>1 && !strcmp(argv[1],"mt")){ mtbench(MTLCreateSystemDefaultDevice(), argc>2?atof(argv[2]):8); return 0; }
  if(argc>1 && !strcmp(argv[1],"off")){ offscreen(MTLCreateSystemDefaultDevice()); return 0; }
  [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular]; App*a=[App new]; a->secs=argc>2?atof(argv[2]):10; a->move=argc>3?atoi(argv[3]):0; NSApp.delegate=a; [NSApp run]; } return 0; }
