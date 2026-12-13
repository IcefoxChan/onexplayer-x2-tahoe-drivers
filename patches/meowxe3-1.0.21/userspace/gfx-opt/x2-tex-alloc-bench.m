
#import <Metal/Metal.h>
#include <mach/mach_time.h>
static double nowms(void){ static mach_timebase_info_data_t tb; if(!tb.denom) mach_timebase_info(&tb); return (double)mach_absolute_time()*tb.numer/tb.denom/1e6; }
int main(){ @autoreleasepool{ id<MTLDevice> d=MTLCreateSystemDefaultDevice(); int sz[][2]={{3840,256},{1920,1200},{2560,1600},{512,512}};
 for(int s=0;s<4;s++){ double v[200]; MTLTextureDescriptor*t=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:sz[s][0] height:sz[s][1] mipmapped:NO]; t.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget; t.storageMode=MTLStorageModePrivate;
  for(int i=0;i<100;i++){ double a=nowms(); @autoreleasepool{ id x=[d newTextureWithDescriptor:t]; (void)x; } v[i]=nowms()-a; }
  double s2=0,mx=0; for(int i=0;i<100;i++){s2+=v[i]; if(v[i]>mx)mx=v[i];} 
  for(int i=0;i<100;i++) for(int j=i+1;j<100;j++) if(v[j]<v[i]){double q=v[i];v[i]=v[j];v[j]=q;}
  printf("newTexture+release %dx%d: mean %.3f p50 %.3f p95 %.3f max %.3f ms\n",sz[s][0],sz[s][1],s2/100,v[50],v[95],mx); } } }

