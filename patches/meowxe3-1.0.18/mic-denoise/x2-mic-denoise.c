// x2-mic-denoise: system-wide real-time mic denoiser (RNNoise) for macOS.
// Captures an input device (default: Built-in Input), runs RNNoise @48k, plays cleaned mono to a virtual device
// (default: "X2 Clean Mic" loopback driver). Apps then pick "X2 Clean Mic" as their microphone.
// Also: --pipe  (stdin s16le 48k mono -> stdout) for offline tests.
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <math.h>
#include "rnnoise.h"

#define FS 480
#define RING 65536
static float ring[RING]; static volatile unsigned wr=0, rd=0;
static DenoiseState *st; static float acc[FS]; static int accn=0;
static float gain_lin=1.0f; static int chmode=0; // 0 avg, 1 left, 2 right
static float wet=1.0f; static unsigned long frames_in=0, underruns=0, overruns=0;
static volatile int running=1;

static void push(float v){ unsigned w=__atomic_load_n(&wr,__ATOMIC_RELAXED), r=__atomic_load_n(&rd,__ATOMIC_ACQUIRE);
  if(w-r>=RING){overruns++;return;} ring[w%RING]=v; __atomic_store_n(&wr,w+1,__ATOMIC_RELEASE);}
static int pop(float*v){ unsigned r=__atomic_load_n(&rd,__ATOMIC_RELAXED), w=__atomic_load_n(&wr,__ATOMIC_ACQUIRE);
  if(r==w) return 0; *v=ring[r%RING]; __atomic_store_n(&rd,r+1,__ATOMIC_RELEASE); return 1;}
static void feed(float s){ // s in [-1,1]
  acc[accn++]=s*32768.0f*gain_lin;
  if(accn==FS){ float out[FS]; float dry[FS]; memcpy(dry,acc,sizeof dry); rnnoise_process_frame(st,out,acc);
    for(int i=0;i<FS;i++){ float o=(wet*out[i]+(1-wet)*dry[i])/32768.0f; if(o>1)o=1; if(o<-1)o=-1; push(o);} accn=0; }
}
static OSStatus inProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  for(UInt32 k=0;k<in->mNumberBuffers;k++){ const AudioBuffer*ab=&in->mBuffers[k]; UInt32 ch=ab->mNumberChannels; if(!ch)continue;
    UInt32 n=ab->mDataByteSize/sizeof(float)/ch; const float*p=ab->mData;
    for(UInt32 i=0;i<n;i++){ float s; if(chmode==1||ch==1) s=p[i*ch]; else if(chmode==2) s=p[i*ch+1]; else {s=0;for(UInt32 j=0;j<ch;j++)s+=p[i*ch+j]; s/=ch;} feed(s); frames_in++; }
    break; }
  return 0; }
static OSStatus outProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  for(UInt32 k=0;k<out->mNumberBuffers;k++){ AudioBuffer*ab=&out->mBuffers[k]; UInt32 ch=ab->mNumberChannels; if(!ch)continue; UInt32 n=ab->mDataByteSize/sizeof(float)/ch; float*p=ab->mData;
    for(UInt32 i=0;i<n;i++){ float v; if(!pop(&v)){v=0;underruns++;} for(UInt32 j=0;j<ch;j++)p[i*ch+j]=v; } }
  return 0; }

static AudioObjectID findDev(const char*sub,Boolean wantIn,Boolean wantOut){
  AudioObjectPropertyAddress pa={kAudioHardwarePropertyDevices,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  UInt32 sz=0; AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&pa,0,0,&sz); int n=sz/sizeof(AudioObjectID); AudioObjectID*ids=malloc(sz);
  AudioObjectGetPropertyData(kAudioObjectSystemObject,&pa,0,0,&sz,ids); AudioObjectID res=0;
  for(int i=0;i<n;i++){ CFStringRef nm=0; UInt32 s2=sizeof nm; AudioObjectPropertyAddress np={kAudioObjectPropertyName,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    if(AudioObjectGetPropertyData(ids[i],&np,0,0,&s2,&nm)||!nm)continue; char buf[256]; CFStringGetCString(nm,buf,256,kCFStringEncodingUTF8); CFRelease(nm);
    for(int sc=0;sc<2;sc++){ if((sc==0&&!wantIn)||(sc==1&&!wantOut))continue; AudioObjectPropertyAddress sp={kAudioDevicePropertyStreams,sc==0?kAudioObjectPropertyScopeInput:kAudioObjectPropertyScopeOutput,kAudioObjectPropertyElementMain}; UInt32 z=0; AudioObjectGetPropertyDataSize(ids[i],&sp,0,0,&z);
      if(z>0 && strstr(buf,sub)){ res=ids[i]; fprintf(stderr,"found %s device: %s (id %u)\n",sc==0?"input":"output",buf,(unsigned)res); } } }
  free(ids); return res; }
static void setRate(AudioObjectID d,Float64 r){ AudioObjectPropertyAddress p={kAudioDevicePropertyNominalSampleRate,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  OSStatus e=AudioObjectSetPropertyData(d,&p,0,0,sizeof r,&r); if(e) fprintf(stderr,"warn: set 48k on dev %u failed %d\n",(unsigned)d,(int)e); }
static void onsig(int s){running=0;}
int main(int argc,char**argv){
  const char*in="Built-in Input",*out="X2 Clean Mic"; int pipe_=0,verbose=0; 
  for(int i=1;i<argc;i++){ if(!strcmp(argv[i],"--in")&&i+1<argc)in=argv[++i]; else if(!strcmp(argv[i],"--out")&&i+1<argc)out=argv[++i];
    else if(!strcmp(argv[i],"--gain")&&i+1<argc)gain_lin=powf(10,atof(argv[++i])/20); else if(!strcmp(argv[i],"--wet")&&i+1<argc)wet=atof(argv[++i]);
    else if(!strcmp(argv[i],"--ch")&&i+1<argc){const char*c=argv[++i]; chmode=!strcmp(c,"left")?1:!strcmp(c,"right")?2:0;}
    else if(!strcmp(argv[i],"--pipe"))pipe_=1; else if(!strcmp(argv[i],"-v"))verbose=1;
    else {fprintf(stderr,"usage: %s [--in NAME] [--out NAME] [--gain dB] [--wet 0..1] [--ch avg|left|right] [-v] | --pipe\n",argv[0]);return 1;} }
  st=rnnoise_create(NULL);
  if(pipe_){ short b[FS]; while(fread(b,sizeof(short),FS,stdin)==FS){ float f[FS],o[FS]; for(int i=0;i<FS;i++)f[i]=b[i]*gain_lin; rnnoise_process_frame(st,o,f); for(int i=0;i<FS;i++){float v=wet*o[i]+(1-wet)*f[i]; if(v>32767)v=32767; if(v<-32768)v=-32768; b[i]=(short)v;} fwrite(b,sizeof(short),FS,stdout);} return 0; }
  signal(SIGINT,onsig); signal(SIGTERM,onsig);
  AudioObjectID di=findDev(in,1,0), dout=findDev(out,0,1);
  if(!di){fprintf(stderr,"input device '%s' not found\n",in);return 2;} if(!dout){fprintf(stderr,"output device '%s' not found (install the X2 Clean Mic driver)\n",out);return 3;}
  setRate(di,48000); setRate(dout,48000);
  AudioDeviceIOProcID pi,po; 
  if(AudioDeviceCreateIOProcID(di,inProc,0,&pi)||AudioDeviceCreateIOProcID(dout,outProc,0,&po)){fprintf(stderr,"IOProc create failed\n");return 4;}
  for(int i=0;i<960;i++)push(0); // 20 ms prebuffer
  if(AudioDeviceStart(dout,po)){fprintf(stderr,"start out failed\n");return 5;}
  if(AudioDeviceStart(di,pi)){fprintf(stderr,"start in failed (mic permission?)\n");return 6;}
  fprintf(stderr,"running: %s -> RNNoise -> %s (gain x%.2f wet %.2f)\n",in,out,gain_lin,wet);
  while(running){ sleep(verbose?2:1); if(verbose)fprintf(stderr,"frames_in=%lu underruns=%lu overruns=%lu\n",frames_in,underruns,overruns); }
  AudioDeviceStop(di,pi); AudioDeviceStop(dout,po); rnnoise_destroy(st); return 0; }

