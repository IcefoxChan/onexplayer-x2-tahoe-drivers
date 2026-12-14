// x2-audio-probe: list IsRunningSomewhere / client IO test
#include <CoreAudio/CoreAudio.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <mach/mach_time.h>
static AudioObjectID findDev(const char*sub,int wantIn){
  AudioObjectPropertyAddress pa={kAudioHardwarePropertyDevices,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  UInt32 sz=0; AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&pa,0,0,&sz); int n=sz/sizeof(AudioObjectID); AudioObjectID*ids=malloc(sz);
  AudioObjectGetPropertyData(kAudioObjectSystemObject,&pa,0,0,&sz,ids); AudioObjectID res=0;
  for(int i=0;i<n;i++){ CFStringRef nm=0; UInt32 s2=sizeof nm; AudioObjectPropertyAddress np={kAudioObjectPropertyName,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    if(AudioObjectGetPropertyData(ids[i],&np,0,0,&s2,&nm)||!nm)continue; char buf[256]; CFStringGetCString(nm,buf,256,kCFStringEncodingUTF8); CFRelease(nm);
    UInt32 rs=0,z=sizeof rs; AudioObjectPropertyAddress rp={kAudioDevicePropertyDeviceIsRunningSomewhere,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    AudioObjectGetPropertyData(ids[i],&rp,0,0,&z,&rs);
    if(!sub) printf("dev %u '%s' runningSomewhere=%u\n",(unsigned)ids[i],buf,(unsigned)rs);
    else if(strstr(buf,sub)){ AudioObjectPropertyAddress sp={kAudioDevicePropertyStreams,wantIn?kAudioObjectPropertyScopeInput:kAudioObjectPropertyScopeOutput,kAudioObjectPropertyElementMain}; UInt32 q=0; AudioObjectGetPropertyDataSize(ids[i],&sp,0,0,&q); if(q){res=ids[i];break;} } }
  free(ids); return res; }
static volatile double first_nz=-1, rms_acc=0; static volatile unsigned long ns=0; static uint64_t t0; static double tk;
static OSStatus outProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*x){
  for(UInt32 k=0;k<out->mNumberBuffers;k++) memset(out->mBuffers[k].mData,0,out->mBuffers[k].mDataByteSize); ns++; return 0; }
static OSStatus inProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*x){
  for(UInt32 k=0;k<in->mNumberBuffers;k++){ const float*p=in->mBuffers[k].mData; UInt32 n=in->mBuffers[k].mDataByteSize/4; for(UInt32 i=0;i<n;i++){ if(first_nz<0 && p[i]!=0) first_nz=(mach_absolute_time()-t0)*tk; rms_acc+=p[i]*p[i]; } ns+=n; break; }
  return 0; }
int main(int argc,char**argv){
  mach_timebase_info_data_t tb; mach_timebase_info(&tb); tk=(double)tb.numer/tb.denom/1e6;
  if(argc<2||!strcmp(argv[1],"list")){ findDev(NULL,0); return 0; }
  if(!strcmp(argv[1],"rec")&&argc>=4){ AudioObjectID d=findDev(argv[2],1); if(!d){printf("no dev\n");return 1;} double secs=atof(argv[3]);
    AudioDeviceIOProcID id; AudioDeviceCreateIOProcID(d,inProc,0,&id); t0=mach_absolute_time(); OSStatus e=AudioDeviceStart(d,id);
    double ts=(mach_absolute_time()-t0)*tk; printf("start rc=%d in %.1f ms\n",(int)e,ts); fflush(stdout);
    usleep((useconds_t)(secs*1e6)); AudioDeviceStop(d,id); AudioDeviceDestroyIOProcID(d,id);
    printf("samples=%lu first_nonzero=%.1f ms rms=%.1f dBFS\n",ns,first_nz,ns?10*log10(rms_acc/ns+1e-20):-999); return 0; }
  if(!strcmp(argv[1],"silence")&&argc>=4){ AudioObjectID d=findDev(argv[2],0); if(!d){printf("no dev\n");return 1;}
    AudioDeviceIOProcID id; AudioDeviceCreateIOProcID(d,outProc,0,&id); AudioDeviceStart(d,id); usleep((useconds_t)(atof(argv[3])*1e6)); AudioDeviceStop(d,id); printf("silence callbacks=%lu\n",ns); return 0; }
  return 1; }

