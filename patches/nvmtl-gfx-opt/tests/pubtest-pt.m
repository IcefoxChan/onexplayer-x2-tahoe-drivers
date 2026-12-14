#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
static long long val(IOSurfaceRef s, CFStringRef k){ CFTypeRef v=IOSurfaceCopyValue(s,k); long long x=-1; if(v){CFNumberGetValue((CFNumberRef)v,kCFNumberLongLongType,&x);CFRelease(v);} return x; }
static void pass(id<MTLCommandBuffer> cb, id<MTLTexture> t, float r){ MTLRenderPassDescriptor *d=[MTLRenderPassDescriptor renderPassDescriptor];
  d.colorAttachments[0].texture=t; d.colorAttachments[0].loadAction=MTLLoadActionClear; d.colorAttachments[0].storeAction=MTLStoreActionStore;
  d.colorAttachments[0].clearColor=MTLClearColorMake(r,0,0,1); [[cb renderCommandEncoderWithDescriptor:d] endEncoding]; }
int main(int argc,char**argv){ @autoreleasepool{
  id<MTLDevice> dev=MTLCreateSystemDefaultDevice(); printf("device %s\n", dev.name.UTF8String);
  IOSurfaceRef s=IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@512,(id)kIOSurfaceHeight:@512,(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfacePixelFormat:@((uint32_t)'BGRA')});
  MTLTextureDescriptor *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:512 height:512 mipmapped:NO];
  td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead; td.storageMode=MTLStorageModeShared;
  id<MTLTexture> t=[dev newTextureWithDescriptor:td iosurface:s plane:0];
  id<MTLCommandQueue> q=[dev newCommandQueue]; id<MTLSharedEvent> ev=[dev newSharedEvent];
  int fails=0;
  for(int mode=0; mode<4; mode++){ for(int it=0; it<50; it++){
    id<MTLCommandBuffer> cb=[q commandBuffer];
    pass(cb,t,0.1);
    if(mode>=1){ [cb encodeSignalEvent:ev value:(uint64_t)(mode*1000+it*2+1)]; pass(cb,t,0.5); }      // 2 parts
    if(mode>=2){ [cb encodeSignalEvent:ev value:(uint64_t)(mode*1000+it*2+2)]; pass(cb,t,0.9); }      // 3 parts
    __block long long pubAtDone=-2; if(mode==3) [cb addCompletedHandler:^(id<MTLCommandBuffer> c){ pubAtDone=val(s,CFSTR("NMXPublished")); }];
    [cb commit]; long long pend=val(s,CFSTR("NMXPending")); long long early=val(s,CFSTR("NMXPublished"));
    [cb waitUntilCompleted]; usleep(mode==3?2000:0);
    long long pub=val(s,CFSTR("NMXPublished"));
    if(pub<pend || cb.status!=MTLCommandBufferStatusCompleted || (mode==3 && pubAtDone<pend)){ fails++; if(fails<6) printf("FAIL mode %d it %d pending %lld published %lld (right after commit %lld) atDone %lld status %ld\n",mode,it,pend,pub,early,pubAtDone,(long)cb.status); }
    if(it==49) printf("mode %d (%d parts%s): pending %lld published %lld\n",mode,mode==0?1:mode+(mode==3?-1:1),mode==3?", handler check":"",pend,pub);
  }}
  // back-to-back without waiting: last must publish
  id<MTLCommandBuffer> last=nil; for(int i=0;i<40;i++){ last=[q commandBuffer]; pass(last,t,0.3); [last encodeSignalEvent:ev value:100000+i]; pass(last,t,0.6); [last commit]; }
  long long pend=val(s,CFSTR("NMXPending")); [last waitUntilCompleted]; usleep(1000);
  printf("pipelined 40: pending %lld published %lld %s\n",pend,val(s,CFSTR("NMXPublished")), val(s,CFSTR("NMXPublished"))>=pend?"OK":"FAIL");
  if(val(s,CFSTR("NMXPublished"))<pend) fails++;
  printf("RESULT %s (%d failures)\n", fails?"FAIL":"PASS", fails);
  return fails!=0; } }
