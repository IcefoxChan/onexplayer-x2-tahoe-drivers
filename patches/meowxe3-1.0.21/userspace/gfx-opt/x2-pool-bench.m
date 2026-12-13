
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdatomic.h>
static double nowms(void){ static mach_timebase_info_data_t tb; if(!tb.denom) mach_timebase_info(&tb); return (double)mach_absolute_time()*tb.numer/tb.denom/1e6; }
static int cmpd(const void*a,const void*b){ double x=*(double*)a,y=*(double*)b; return x<y?-1:x>y; }
static void st(const char*n,double*v,int c){ qsort(v,c,sizeof(double),cmpd); double s=0; for(int i=0;i<c;i++)s+=v[i]; printf("%-40s n=%4d mean=%7.3f p50=%7.3f p95=%7.3f p99=%7.3f max=%7.3f ms\n",n,c,s/c,v[c/2],v[(int)(c*0.95)],v[(int)(c*0.99)],v[c-1]); fflush(stdout); }
static double fp(void){ task_vm_info_data_t i; mach_msg_type_number_t c=TASK_VM_INFO_COUNT; task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&i,&c); return i.phys_footprint/1048576.0; }
static id<MTLDevice> D; static id<MTLCommandQueue> Q;
static void clearTo(id<MTLCommandBuffer> cb, id<MTLTexture> t, double r){ MTLRenderPassDescriptor*p=[MTLRenderPassDescriptor renderPassDescriptor]; p.colorAttachments[0].texture=t; p.colorAttachments[0].loadAction=MTLLoadActionClear; p.colorAttachments[0].clearColor=MTLClearColorMake(r,0.5,0.25,1); p.colorAttachments[0].storeAction=MTLStoreActionStore; [[cb renderCommandEncoderWithDescriptor:p] endEncoding]; }
static void texloop(int w,int h,int n){ double c[400],t[400]; MTLTextureDescriptor*d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO]; d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget; d.storageMode=MTLStorageModePrivate;
  for(int i=0;i<n;i++){ @autoreleasepool{ double a=nowms(); id<MTLTexture> x=[D newTextureWithDescriptor:d]; double b=nowms(); id<MTLCommandBuffer> cb=[Q commandBuffer]; clearTo(cb,x,i&1); [cb commit]; x=nil; c[i]=b-a; t[i]=nowms()-a; [cb waitUntilCompleted]; } }
  char s[64]; snprintf(s,64,"tex %dx%d create",w,h); st(s,c,n); snprintf(s,64,"tex %dx%d create+render+release",w,h); st(s,t,n); }
static id mksurf(int w,int h){ return (__bridge_transfer id)IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@(w),(id)kIOSurfaceHeight:@(h),(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfacePixelFormat:@((uint32_t)'BGRA')}); }
static void surfloop(int nsurf,int n){ NSMutableArray*S=[NSMutableArray new]; for(int i=0;i<nsurf;i++)[S addObject:mksurf(2560,1600)]; double c[400],t[400];
  MTLTextureDescriptor*d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:2560 height:1600 mipmapped:NO]; d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget; d.storageMode=MTLStorageModeShared;
  for(int i=0;i<n;i++){ @autoreleasepool{ double a=nowms(); id<MTLTexture> x=[D newTextureWithDescriptor:d iosurface:(__bridge IOSurfaceRef)S[i%nsurf] plane:0]; double b=nowms(); id<MTLCommandBuffer> cb=[Q commandBuffer]; clearTo(cb,x,i&1); [cb commit]; x=nil; c[i]=b-a; t[i]=nowms()-a; [cb waitUntilCompleted]; } }
  char s[64]; snprintf(s,64,"IOSurface x%d 2560x1600 wrap",nsurf); st(s,c,n); snprintf(s,64,"IOSurface x%d wrap+render+release",nsurf); st(s,t,n); }
static _Atomic long gBad, gChecked, gIters;
static void *stress(void *arg){ long seed=(long)arg; id<MTLCommandQueue> q=[D newCommandQueue]; int sizes[][2]={{512,512},{3840,256},{1024,768},{640,480},{256,256}}; double end=nowms()+ (double)(long)getenv("X")*0+ atof(getenv("STRESS_S")?:"15")*1000;
  while(nowms()<end){ @autoreleasepool{ NSMutableArray*pend=[NSMutableArray new];
    for(int k=0;k<8;k++){ int*s=sizes[(seed+k+gIters)%5]; uint8_t v=(uint8_t)((seed*37+k*11+gIters)&0xff);
      MTLTextureDescriptor*d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:s[0] height:s[1] mipmapped:NO]; d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget; d.storageMode=MTLStorageModePrivate;
      id<MTLTexture> x=[D newTextureWithDescriptor:d]; id<MTLBuffer> rb=[D newBufferWithLength:s[0]*4*4 options:MTLResourceStorageModeShared];
      id<MTLCommandBuffer> cb=[q commandBuffer]; clearTo(cb,x,v/255.0); id<MTLBlitCommandEncoder> be=[cb blitCommandEncoder];
      [be copyFromTexture:x sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,s[1]/2,0) sourceSize:MTLSizeMake(s[0],4,1) toBuffer:rb destinationOffset:0 destinationBytesPerRow:s[0]*4 destinationBytesPerImage:s[0]*16]; [be endEncoding]; [cb commit];
      [pend addObject:@[cb,rb,@(v),@(s[0]*16)]]; x=nil; atomic_fetch_add(&gIters,1); }
    for(NSArray*p in pend){ id<MTLCommandBuffer> cb=p[0]; [cb waitUntilCompleted]; id<MTLBuffer> rb=p[1]; uint8_t v=[p[2] intValue]; long n=[p[3] longValue]; uint8_t*b=rb.contents; long bad=0;
      for(long i=0;i<n;i+=4){ if(abs((int)b[i+2]-(int)v)>1 || abs((int)b[i+1]-128)>1) { bad++; } } if(bad) atomic_fetch_add(&gBad,1); atomic_fetch_add(&gChecked,1); } } }
  return NULL; }
int main(int argc,char**argv){ @autoreleasepool{ setvbuf(stdout,NULL,_IOLBF,0); D=MTLCreateSystemDefaultDevice(); Q=[D newCommandQueue]; printf("footprint start %.1f MB\n",fp());
  if(argc>1 && !strcmp(argv[1],"big")){ texloop(2560,1600,390); }
  if(argc>1 && !strcmp(argv[1],"loops")){ texloop(512,512,200); texloop(3840,256,200); texloop(1920,1200,120); texloop(2560,1600,120); surfloop(1,120); surfloop(4,120); printf("footprint after loops %.1f MB\n",fp()); sleep(9); printf("footprint 9s idle %.1f MB\n",fp()); }
  if(argc>1 && !strcmp(argv[1],"stress")){ pthread_t a,b; pthread_create(&a,0,stress,(void*)1); pthread_create(&b,0,stress,(void*)2); double pk=0; for(int i=0;i<200;i++){ usleep(100000); double f=fp(); if(f>pk)pk=f; void*r; if(pthread_kill(a,0)&&pthread_kill(b,0)) break; } pthread_join(a,0); pthread_join(b,0);
    printf("stress: iterations %ld, checked %ld, CORRUPT %ld, peak footprint %.1f MB, end %.1f MB\n",(long)gIters,(long)gChecked,(long)gBad,pk,fp()); sleep(9); printf("footprint 9s idle %.1f MB\n",fp()); }
 } return 0; }

