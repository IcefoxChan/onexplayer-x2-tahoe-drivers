#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>
#include <stdlib.h>
static long long val(IOSurfaceRef s, CFStringRef k){ CFTypeRef v=IOSurfaceCopyValue(s,k); long long x=0; if(v){CFNumberGetValue((CFNumberRef)v,kCFNumberLongLongType,&x);CFRelease(v);} return x; }
/* CPU reference = NMXAccel nmxCopyScaledT<SWAP, bilinear> */
typedef struct { unsigned i0,i1,f; } Tap;
static Tap tap(unsigned l, unsigned L, unsigned S){ unsigned long long step=((unsigned long long)S<<16)/L; long long p=(long long)(((unsigned long long)(2u*l+1u)*step)>>9)-128; long long mx=(long long)(S-1u)*256; if(p<0)p=0; if(p>mx)p=mx; Tap t; t.i0=(unsigned)(p>>8); t.f=(unsigned)(p&255); t.i1=t.i0+1u<S?t.i0+1u:t.i0; return t; }
static uint32_t lerp(uint32_t a,uint32_t b,unsigned f){ if(!f)return a; uint32_t g=256u-f; uint32_t rb=(((a&0x00FF00FFu)*g+(b&0x00FF00FFu)*f)>>8)&0x00FF00FFu; uint32_t ag=((((a>>8)&0x00FF00FFu)*g+((b>>8)&0x00FF00FFu)*f))&0xFF00FF00u; return rb|ag; }
static void ref(uint32_t *dst, unsigned dpr, unsigned DW, unsigned DH, const uint32_t *src, unsigned spr, unsigned SW, unsigned SH){
  unsigned LW=DH, LH=DW;
  for(unsigned dy=0;dy<DH;dy++){ Tap xt=tap((LW-1u)-dy,LW,SW); for(unsigned dx=0;dx<DW;dx++){ Tap yt=tap(dx,LH,SH);
    const uint32_t *r0=src+(size_t)yt.i0*spr,*r1=src+(size_t)yt.i1*spr;
    dst[(size_t)dy*dpr+dx]=lerp(lerp(r0[xt.i0],r0[xt.i1],xt.f),lerp(r1[xt.i0],r1[xt.i1],xt.f),yt.f); } } }
int main(int argc,char**argv){ @autoreleasepool{
  const unsigned SW=3840,SH=2400,DW=1600,DH=2560; int frames=argc>1?atoi(argv[1]):60;
  setenv("NVMTL_TEST_ORDERED","1",1); setenv("NVMTL_GPUROT","1",1);
  id<MTLDevice> dev=MTLCreateSystemDefaultDevice();
  IOSurfaceRef s=IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@(SW),(id)kIOSurfaceHeight:@(SH),(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfacePixelFormat:@((uint32_t)'BGRA')});
  unsigned spr=(unsigned)IOSurfaceGetBytesPerRow(s)/4;
  uint32_t *refsrc=malloc((size_t)spr*SH*4);
  IOSurfaceLock(s,0,NULL); uint32_t *p=IOSurfaceGetBaseAddress(s);
  srand(7); for(unsigned y=0;y<SH;y++) for(unsigned x=0;x<SW;x++){ uint32_t v=((x*255/SW)&255)|(((y*255/SH)&255)<<8)|((((x^y)&64)?200:30)<<16)|0xFF000000u; if((rand()&63)==0) v=(uint32_t)rand()|0xFF000000u; p[(size_t)y*spr+x]=v; }
  memcpy(refsrc,p,(size_t)spr*SH*4); IOSurfaceUnlock(s,0,NULL);
  MTLTextureDescriptor *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:SW height:SH mipmapped:NO];
  td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite; td.storageMode=MTLStorageModeShared;
  id<MTLTexture> tex=[dev newTextureWithDescriptor:td iosurface:s plane:0];
  // a 256x256 patch the GPU writes into the frame surface in the same command buffer, before the rotate pass
  const unsigned PW=256,PH=256,PX=1000,PY=700; id<MTLBuffer> patch=[dev newBufferWithLength:PW*PH*4 options:MTLResourceStorageModeShared];
  uint32_t *pp=patch.contents; for(unsigned i=0;i<PW*PH;i++) pp[i]=0xFF00FFFFu ^ (i*2654435761u & 0x00FFFFFFu);
  for(unsigned y=0;y<PH;y++) memcpy(refsrc+(size_t)(PY+y)*spr+PX, pp+(size_t)y*PW, PW*4);
  char info[160]; snprintf(info,sizeof info,"v1 1 0 %u %u %u %u 270 %u 0 0 0",SW,SH,DW,DH,IOSurfaceGetID(s)); setenv("NVMTL_GPUROT_INFO",info,1);
  id<MTLCommandQueue> q=[dev newCommandQueue];
  double gpuOn=0,gpuOff=0,wallOn=0,wallOff=0; int nOn=0,nOff=0, bad=0; unsigned seen[8]={0}; int nseen=0; unsigned lastSid=0;
  for(int pass=0;pass<2;pass++){
    setenv("NVMTL_GPUROT_INFO", pass==0?info:"v1 0", 1);
    for(int f=0;f<frames;f++){
      id<MTLCommandBuffer> cb=[q commandBuffer];
      id<MTLBlitCommandEncoder> b=[cb blitCommandEncoder];
      [b copyFromBuffer:patch sourceOffset:0 sourceBytesPerRow:PW*4 sourceBytesPerImage:PW*PH*4 sourceSize:MTLSizeMake(PW,PH,1) toTexture:tex destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(PX,PY,0)];
      [b endEncoding];
      double t0=CACurrentMediaTime(); [cb commit]; [cb waitUntilCompleted]; double t1=CACurrentMediaTime();
      double g=(cb.GPUEndTime-cb.GPUStartTime)*1000.0;
      if(pass==0){ gpuOn+=g; wallOn+=(t1-t0)*1000; nOn++; long long rd=val(s,CFSTR("NMXRotDone")), pub=val(s,CFSTR("NMXPublished"));
        if(((unsigned long long)rd>>32)!=((unsigned long long)pub&0xffffffffull)){ bad++; if(bad<5) printf("frame %d: NMXRotDone %llx does not match NMXPublished %lld\n",f,rd,pub); }
        lastSid=(unsigned)(rd&0xffffffff); int k; for(k=0;k<nseen;k++) if(seen[k]==lastSid) break; if(k==nseen&&nseen<8) seen[nseen++]=lastSid; }
      else { gpuOff+=g; wallOff+=(t1-t0)*1000; nOff++; }
    }
  }
  for(int pass=0;pass<2;pass++){ setenv("NVMTL_GPUROT_INFO", pass==0?info:"v1 0", 1); id<MTLCommandBuffer> last=nil; double t0=CACurrentMediaTime();
    for(int f=0;f<100;f++){ id<MTLCommandBuffer> cb=[q commandBuffer]; id<MTLBlitCommandEncoder> b=[cb blitCommandEncoder];
      [b copyFromBuffer:patch sourceOffset:0 sourceBytesPerRow:PW*4 sourceBytesPerImage:PW*PH*4 sourceSize:MTLSizeMake(PW,PH,1) toTexture:tex destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(PX,PY,0)];
      [b endEncoding]; [cb commit]; last=cb; }
    [last waitUntilCompleted]; printf("pipelined 100 frames, rotate %s: %.3f ms per frame""\n",pass==0?"on":"off",(CACurrentMediaTime()-t0)*1000/100); }
  printf("companions used:"); for(int k=0;k<nseen;k++) printf(" 0x%x",seen[k]); printf("\n");
  printf("GPU time per frame: rotate on %.3f ms, off %.3f ms (delta %.3f ms); commit->done wall on %.3f off %.3f ms; handshake mismatches %d\n",gpuOn/nOn,gpuOff/nOff,gpuOn/nOn-gpuOff/nOff,wallOn/nOn,wallOff/nOff,bad);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  IOSurfaceRef c=IOSurfaceLookup(lastSid);
#pragma clang diagnostic pop
  if(!c){ printf("RESULT FAIL: companion 0x%x not found\n",lastSid); return 1; }
  unsigned dpr=(unsigned)IOSurfaceGetBytesPerRow(c)/4; printf("companion 0x%x %zux%zu bpr %zu\n",lastSid,IOSurfaceGetWidth(c),IOSurfaceGetHeight(c),IOSurfaceGetBytesPerRow(c));
  uint32_t *want=malloc((size_t)dpr*DH*4); ref(want,dpr,DW,DH,refsrc,spr,SW,SH);
  IOSurfaceLock(c,kIOSurfaceLockReadOnly,NULL); const uint32_t *got=IOSurfaceGetBaseAddress(c);
  unsigned long off1=0,off3=0; int maxd=0; unsigned long patchBad=0;
  for(unsigned y=0;y<DH;y++) for(unsigned x=0;x<DW;x++){ uint32_t a=got[(size_t)y*dpr+x], w=want[(size_t)y*dpr+x]; int d=0;
    for(int ch=0;ch<3;ch++){ int da=abs((int)((a>>(ch*8))&255)-(int)((w>>(ch*8))&255)); if(da>d)d=da; }
    if(d>maxd)maxd=d; if(d>1)off1++; if(d>3)off3++;
    // patch area in panel space: lx = LW-1-y in [PX,PX+PW), ly = x in [PY,PY+PH)
    unsigned lx=DH-1-y, ly=x; if(lx>=PX+2&&lx<PX+PW-2&&ly>=PY+2&&ly<PY+PH-2&&d>3) patchBad++; }
  for(int k=0;k<6;k++){ unsigned yy=(k*977)%DH, xx=(k*331)%DW; printf("px (%u,%u) got %08x want %08x\n",xx,yy,got[(size_t)yy*dpr+xx],want[(size_t)yy*dpr+xx]); }
  { unsigned long nz=0; for(size_t i=0;i<(size_t)dpr*DH;i++) if(got[i]) nz++; printf("nonzero %lu\n",nz); }
  IOSurfaceUnlock(c,kIOSurfaceLockReadOnly,NULL);
  printf("vs CPU reference: max channel diff %d, pixels >1: %lu, >3: %lu of %u; patch (GPU-written in the same command buffer) pixels >3: %lu\n",maxd,off1,off3,DW*DH,patchBad);
  int ok = bad==0 && off3 < (DW*DH)/1000 && patchBad==0 && nseen>=3;
  printf("RESULT %s\n", ok?"PASS":"FAIL"); return !ok; } }
