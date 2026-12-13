// x2-mic-denoise 2.0 -- full-duplex X2 audio daemon (playback DSP + AEC + RNNoise).
// Playback: "X2 Harman Speaker" (loopback, its volume/mute applied by the driver) -> HPF/PEQ/DRC/limiter -> Built-in Output.
// Capture:  Built-in Input -> SpeexDSP AEC (ref = post-DSP playback actually sent to the speaker) -> residual echo
//           suppression -> RNNoise -> "X2 Clean Mic".
// Same binary path as 1.x so the existing TCC Microphone grant keeps working.
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <math.h>
#include <sys/resource.h>
#include <mach/mach_time.h>
#include "rnnoise.h"
#include <speex/speex_echo.h>
#include <speex/speex_preprocess.h>

#define FS 480
#define SR 48000.0

// ---------- lock-free SPSC ring ----------
typedef struct { float *b; unsigned cap; unsigned w, r; } Ring;
static void rinit(Ring*q,unsigned cap){ q->b=calloc(cap,sizeof(float)); q->cap=cap; q->w=q->r=0; }
static unsigned rfill(Ring*q){ return __atomic_load_n(&q->w,__ATOMIC_ACQUIRE)-__atomic_load_n(&q->r,__ATOMIC_ACQUIRE); }
static int rpush(Ring*q,const float*x,unsigned n){ unsigned w=__atomic_load_n(&q->w,__ATOMIC_RELAXED), r=__atomic_load_n(&q->r,__ATOMIC_ACQUIRE);
  if(q->cap-(w-r)<n) return 0; for(unsigned i=0;i<n;i++) q->b[(w+i)&(q->cap-1)]=x[i]; __atomic_store_n(&q->w,w+n,__ATOMIC_RELEASE); return 1; }
static unsigned rpop(Ring*q,float*x,unsigned n){ unsigned r=__atomic_load_n(&q->r,__ATOMIC_RELAXED), w=__atomic_load_n(&q->w,__ATOMIC_ACQUIRE);
  unsigned a=w-r; if(n>a)n=a; if(x) for(unsigned i=0;i<n;i++) x[i]=q->b[(r+i)&(q->cap-1)]; __atomic_store_n(&q->r,r+n,__ATOMIC_RELEASE); return n; }

// ---------- biquads (RBJ) ----------
typedef struct { double b0,b1,b2,a1,a2; double z1[2],z2[2]; } BQ;
enum { BQ_HPF=0, BQ_PEAK=1, BQ_HSHELF=2, BQ_LSHELF=3 };
static void bq_design(BQ*f,int t,double fc,double gdb,double q){
  double A=pow(10,gdb/40), w=2*M_PI*fc/SR, c=cos(w), s=sin(w), al=s/(2*q), sq=2*sqrt(A)*al, b0,b1,b2,a0,a1,a2;
  switch(t){
  case BQ_HPF: b0=(1+c)/2; b1=-(1+c); b2=(1+c)/2; a0=1+al; a1=-2*c; a2=1-al; break;
  case BQ_PEAK: b0=1+al*A; b1=-2*c; b2=1-al*A; a0=1+al/A; a1=-2*c; a2=1-al/A; break;
  case BQ_HSHELF: b0=A*((A+1)+(A-1)*c+sq); b1=-2*A*((A-1)+(A+1)*c); b2=A*((A+1)+(A-1)*c-sq); a0=(A+1)-(A-1)*c+sq; a1=2*((A-1)-(A+1)*c); a2=(A+1)-(A-1)*c-sq; break;
  default: b0=A*((A+1)-(A-1)*c+sq); b1=2*A*((A-1)-(A+1)*c); b2=A*((A+1)-(A-1)*c-sq); a0=(A+1)+(A-1)*c+sq; a1=-2*((A-1)+(A+1)*c); a2=(A+1)+(A-1)*c-sq; }
  f->b0=b0/a0; f->b1=b1/a0; f->b2=b2/a0; f->a1=a1/a0; f->a2=a2/a0; memset(f->z1,0,sizeof f->z1); memset(f->z2,0,sizeof f->z2); }
static inline double bq_run(BQ*f,int ch,double x){ double y=f->b0*x+f->z1[ch]; f->z1[ch]=f->b1*x-f->a1*y+f->z2[ch]; f->z2[ch]=f->b2*x-f->a2*y; return y; }

#define MAXBQ 12
static BQ bqs[MAXBQ]; static int nbq=0;
static void add_bq(int t,double f,double g,double q){ if(nbq<MAXBQ) bq_design(&bqs[nbq++],t,f,g,q); }

// ---------- DRC + limiter ----------
static float drc_thr=-14, drc_ratio=2.5f, drc_knee=8, makeup=4.5f, ceil_db=-1.0f;
static float drc_env=0, drc_att, drc_rel, lim_rel, lim_g=1, ceil_lin;
#define LA 96   // 2 ms lookahead
static float lim_dl[2][LA+1], lim_gq[LA+1]; static int lim_pos=0;
static int dsp_bypass=0;
static float drc_gain_db(float xdb){ float d=xdb-drc_thr;
  if(2*d < -drc_knee) return makeup;
  if(2*fabsf(d) <= drc_knee){ float t=d+drc_knee/2; return (1/drc_ratio-1)*t*t/(2*drc_knee)+makeup; }
  return (drc_thr+d/drc_ratio)-xdb+makeup; }
static float play_peak=0; static unsigned long lim_hits=0;
static void dsp_frame(float*x,int n){ // interleaved stereo in place
  for(int i=0;i<n;i++){
    float l=x[2*i], r=x[2*i+1];
    if(!dsp_bypass){
      double L=l,R=r; for(int k=0;k<nbq;k++){ L=bq_run(&bqs[k],0,L); R=bq_run(&bqs[k],1,R); }
      float a=fmaxf(fabsf((float)L),fabsf((float)R));
      drc_env += (a>drc_env ? drc_att : drc_rel)*(a-drc_env);
      static float g=1.f; static int gc=0; if((gc++&7)==0) g=powf(10.f,drc_gain_db(20.f*log10f(drc_env+1e-9f))/20.f); // gain update every 8 samples
      l=(float)L*g; r=(float)R*g;
    }
    // lookahead limiter
    float a=fmaxf(fabsf(l),fabsf(r)); float gq = a>ceil_lin ? ceil_lin/a : 1.f;
    static float gmin=1.f; float gout=lim_gq[lim_pos]; // value leaving the window
    lim_dl[0][lim_pos]=l; lim_dl[1][lim_pos]=r; lim_gq[lim_pos]=gq;
    if(gq<gmin) gmin=gq; else if(gout<=gmin && gout<1.f){ gmin=1.f; for(int k=0;k<=LA;k++) if(lim_gq[k]<gmin) gmin=lim_gq[k]; }
    if(gmin<lim_g){ lim_g=gmin; lim_hits++; } else lim_g += lim_rel*(gmin-lim_g);
    int op=(lim_pos+1)%(LA+1); // oldest = output
    float ol=lim_dl[0][op]*lim_g, orr=lim_dl[1][op]*lim_g;
    lim_pos=op;
    if(ol>ceil_lin)ol=ceil_lin; if(ol<-ceil_lin)ol=-ceil_lin; if(orr>ceil_lin)orr=ceil_lin; if(orr<-ceil_lin)orr=-ceil_lin;
    x[2*i]=ol; x[2*i+1]=orr;
    float p=fmaxf(fabsf(ol),fabsf(orr)); if(p>play_peak) play_peak=p;
  } }

// ---------- state ----------
static Ring playRing, refRing, cleanRing;
static float pacc[FS*2]; static int paccn=0; static int spk_silent_frames=1000;
static unsigned long play_underruns=0, play_overruns=0, play_trims=0, play_slips=0, clean_underruns=0, clean_overruns=0, frames_in=0;
static int playing=0;
static volatile int running=1;
static int chmode=0; static float gain_lin=1.0f, wet=1.0f;
static DenoiseState *rn; static SpeexEchoState *ec; static SpeexPreprocessState *pp;
static float macc[FS]; static int maccn=0; static int aec_hold=0, aec_enabled=1; static int tail_ms=180;
// echo reference history indexed by absolute 48k frame derived from host time (output time of each sample)
#define RH 65536
static float refHist[RH]; static uint64_t refEnd=0; static double tick2frame=0; static int ref_lead=240;
static inline uint64_t host2frame(UInt64 h){ return (uint64_t)((double)h*tick2frame); }
static uint64_t mic_base=0; static int mic_base_valid=0; static unsigned long reanchors=0;
// continuous sample counters anchored to host time once (re-anchored only on >10 ms disagreement) -> jitter-free alignment
static inline uint64_t anchor(uint64_t*ctr,int*valid,uint64_t hostf){ int64_t d=(int64_t)(hostf-*ctr); if(!*valid || d>480 || d<-480){ *ctr=hostf; if(*valid) reanchors++; *valid=1; } return *ctr; }
// SIGUSR1: estimate speaker->mic delay by cross-correlation (diagnostic)
#define DG 96000
static float dg_mic[DG]; static volatile int dg_state=0; static int dg_n=0; static uint64_t dg_base=0;
static void onusr1(int s){ if(dg_state==0) dg_state=1; }
static void diag_xcorr(void){
  // mic[t] ~ ref[t-d]; search d in [-50ms, +250ms], decimate by 4
  int D=4, n=DG/D, best=0; double bv=-1, e1=0, e2=0; static float m[DG/4], r[DG/4+3600];
  int dmin=-600/1, dmax=3000; // in decimated samples (12 kHz): -50..250 ms
  for(int i=0;i<n;i++){ float a=0; for(int k=0;k<D;k++) a+=dg_mic[i*D+k]; m[i]=a; e1+=a*a; }
  for(int i=-dmax;i<n-dmin;i++){ float a=0; for(int k=0;k<D;k++){ uint64_t idx=dg_base+(int64_t)(i*D+k); a+=refHist[idx&(RH-1)]; } r[i+dmax]=a; }
  for(int d=dmin; d<=dmax; d++){ double c=0, er=0; for(int i=0;i<n;i++){ float x=r[i-d+dmax]; c+=m[i]*x; er+=x*x; } double v=c*c/(er+1e-12); if(v>bv){bv=v;best=d;} }
  fprintf(stderr,"diag: echo delay d=%.1f ms (mic vs ref host-time), corr=%.3f, current lead=%d (%.1f ms)\n", best*D/48.0, sqrt(bv/(e1+1e-12)), ref_lead, ref_lead/48.0); }
static volatile int stats_now=0; static void onusr2(int s){ stats_now=1; }
static double st_mic=0, st_clean=0; static unsigned long st_n=0;
static double erle_mic=0, erle_out=0; static unsigned long aec_frames=0;

// Harman Speaker input (loopback of what apps play, volume/mute applied by driver)
static OSStatus spkProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  if(!in||!in->mNumberBuffers) return 0;
  const AudioBuffer*b0=&in->mBuffers[0]; UInt32 ch=b0->mNumberChannels; if(!ch) return 0;
  UInt32 n=b0->mDataByteSize/sizeof(float)/ch; const float*p0=b0->mData; const float*p1=NULL;
  if(ch==1 && in->mNumberBuffers>1) p1=in->mBuffers[1].mData;
  for(UInt32 i=0;i<n;i++){
    float l=p0[i*ch], r = ch>=2 ? p0[i*ch+1] : (p1? p1[i] : l);
    pacc[2*paccn]=l; pacc[2*paccn+1]=r;
    if(++paccn==FS){
      float e=0; for(int k=0;k<FS*2;k++) e+=pacc[k]*pacc[k];
      if(e<1e-10f){ if(spk_silent_frames<100000) spk_silent_frames++; } else spk_silent_frames=0;
      if(spk_silent_frames>100) memset(pacc,0,sizeof pacc); // idle: >1 s of silence, skip DSP
      else dsp_frame(pacc,FS);
      if(!rpush(&playRing,pacc,FS*2)) play_overruns++;
      paccn=0; } }
  return 0; }

// Built-in Output: play processed audio, produce the echo reference
static OSStatus outProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  if(!out||!out->mNumberBuffers) return 0;
  AudioBuffer*b0=&out->mBuffers[0]; UInt32 ch=b0->mNumberChannels; if(!ch) return 0;
  UInt32 n=b0->mDataByteSize/sizeof(float)/ch; if(n>4096) n=4096;
  static float tmp[4096*2+4]; static float ref[4096];
  unsigned fill=rfill(&playRing)/2;
  if(fill>4800){ rpop(&playRing,NULL,(fill-1440)*2); play_trims++; fill=1440; }
  if(!playing && fill>=960) playing=1;
  UInt32 got=0;
  if(playing){
    UInt32 want=n;
    if(fill>1440+960 && fill>n+1){ rpop(&playRing,NULL,2); play_slips++; }           // drop 1 frame (clock drift)
    else if(fill<1440-960 && n>1 && spk_silent_frames==0){ want=n-1; play_slips++; } // repeat 1 frame
    got=rpop(&playRing,tmp,want*2)/2;
    if(want==n-1 && got==want){ memmove(tmp+2,tmp,got*2*sizeof(float)); got++; }
    if(got<n){ if(spk_silent_frames==0) play_underruns++; playing=0; }
  }
  for(UInt32 i=got;i<n;i++){ tmp[2*i]=0; tmp[2*i+1]=0; }
  for(UInt32 k=0;k<out->mNumberBuffers;k++){ AudioBuffer*ab=&out->mBuffers[k]; UInt32 c2=ab->mNumberChannels; float*p=ab->mData; if(!c2||!p) continue;
    UInt32 m=ab->mDataByteSize/sizeof(float)/c2; if(m>n) m=n;
    for(UInt32 i=0;i<m;i++) for(UInt32 j=0;j<c2;j++){ UInt32 cj = out->mNumberBuffers>1 ? k : j; p[i*c2+j] = cj==0 ? tmp[2*i] : cj==1 ? tmp[2*i+1] : 0.5f*(tmp[2*i]+tmp[2*i+1]); } }
  for(UInt32 i=0;i<n;i++) ref[i]=0.5f*(tmp[2*i]+tmp[2*i+1]);
  if(c && (c->mFlags&kAudioTimeStampHostTimeValid)){ static uint64_t oc=0; static int ov=0; uint64_t f0=anchor(&oc,&ov,host2frame(c->mHostTime)); oc+=n;
    for(UInt32 i=0;i<n;i++) refHist[(f0+i)&(RH-1)]=ref[i];
    __atomic_store_n(&refEnd,f0+n,__ATOMIC_RELEASE); }
  return 0; }

static inline short s16(float v){ if(v>32767)v=32767; if(v<-32768)v=-32768; return (short)lrintf(v); }
static void mic_frame(void){
  static float ref[FS]; short m16[FS], r16[FS], e16[FS];
  { uint64_t end=__atomic_load_n(&refEnd,__ATOMIC_ACQUIRE); uint64_t s0=mic_base-ref_lead;
    for(int i=0;i<FS;i++){ uint64_t k=s0+i; ref[i] = (mic_base_valid && k<end && end-k<RH-4096) ? refHist[k&(RH-1)] : 0; } }
  float re=0; for(int i=0;i<FS;i++){ m16[i]=s16(macc[i]*32768.f*gain_lin); r16[i]=s16(ref[i]*32768.f); re+=(float)r16[i]*r16[i]; }
  if(re/FS>1.0f) aec_hold=200; else if(aec_hold>0) aec_hold--;   // active while playback non-silent (+2 s hold)
  if(aec_enabled && aec_hold>0){
    speex_echo_cancellation(ec,m16,r16,e16); speex_preprocess_run(pp,e16);
    if(re/FS>1e4f){ double em=0,eo=0; for(int i=0;i<FS;i++){ em+=(double)m16[i]*m16[i]; eo+=(double)e16[i]*e16[i]; } erle_mic+=em; erle_out+=eo; aec_frames++; }
  } else memcpy(e16,m16,sizeof e16);
  float in[FS], dn[FS], o[FS]; for(int i=0;i<FS;i++) in[i]=e16[i];
  memcpy(dn,in,sizeof dn); rnnoise_process_frame(rn,o,dn);
  for(int i=0;i<FS;i++){ float v=(wet*o[i]+(1-wet)*in[i])/32768.f; if(v>1)v=1; if(v<-1)v=-1; o[i]=v; st_clean+=(double)v*v; st_mic+=(double)m16[i]*m16[i]/(32768.0*32768.0); }
  st_n+=FS;
  if(!rpush(&cleanRing,o,FS)) clean_overruns++; }
static OSStatus micProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  for(UInt32 k=0;k<in->mNumberBuffers;k++){ const AudioBuffer*ab=&in->mBuffers[k]; UInt32 ch=ab->mNumberChannels; if(!ch)continue;
    UInt32 n=ab->mDataByteSize/sizeof(float)/ch; const float*p=ab->mData;
    static uint64_t mc=0; static int mv=0; uint64_t cb0 = (b && (b->mFlags&kAudioTimeStampHostTimeValid)) ? anchor(&mc,&mv,host2frame(b->mHostTime)) : 0; mc+=n;
    for(UInt32 i=0;i<n;i++){ if(maccn==0){ mic_base = cb0 ? cb0+i : mic_base+FS; mic_base_valid = cb0!=0; }
      float s; if(chmode==1||ch==1) s=p[i*ch]; else if(chmode==2) s=p[i*ch+1]; else {s=0;for(UInt32 j=0;j<ch;j++)s+=p[i*ch+j]; s/=ch;}
      if(dg_state==1){ if(dg_n==0) dg_base=mic_base+maccn; dg_mic[dg_n++]=s; if(dg_n==DG){ dg_state=2; dg_n=0; } }
      macc[maccn++]=s; frames_in++; if(maccn==FS){ mic_frame(); maccn=0; } }
    break; }
  return 0; }
static OSStatus cleanProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  static float tmp[8192];
  for(UInt32 k=0;k<out->mNumberBuffers;k++){ AudioBuffer*ab=&out->mBuffers[k]; UInt32 ch=ab->mNumberChannels; if(!ch)continue; UInt32 n=ab->mDataByteSize/sizeof(float)/ch; float*p=ab->mData; if(n>8192)n=8192;
    unsigned f=rfill(&cleanRing); if(f>4800) rpop(&cleanRing,NULL,f-1440);
    unsigned got=rpop(&cleanRing,tmp,n); if(got<n) clean_underruns++; for(unsigned i=got;i<n;i++) tmp[i]=0;
    for(UInt32 i=0;i<n;i++) for(UInt32 j=0;j<ch;j++) p[i*ch+j]=tmp[i];
    break; }
  return 0; }

static AudioObjectID findDev(const char*sub,Boolean wantIn,Boolean wantOut){
  AudioObjectPropertyAddress pa={kAudioHardwarePropertyDevices,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  UInt32 sz=0; AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&pa,0,0,&sz); int n=sz/sizeof(AudioObjectID); AudioObjectID*ids=malloc(sz);
  AudioObjectGetPropertyData(kAudioObjectSystemObject,&pa,0,0,&sz,ids); AudioObjectID res=0;
  for(int i=0;i<n;i++){ CFStringRef nm=0; UInt32 s2=sizeof nm; AudioObjectPropertyAddress np={kAudioObjectPropertyName,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    if(AudioObjectGetPropertyData(ids[i],&np,0,0,&s2,&nm)||!nm)continue; char buf[256]; CFStringGetCString(nm,buf,256,kCFStringEncodingUTF8); CFRelease(nm);
    if(!strstr(buf,sub)) continue;
    int sc = wantIn ? 0 : 1; AudioObjectPropertyAddress sp={kAudioDevicePropertyStreams,sc==0?kAudioObjectPropertyScopeInput:kAudioObjectPropertyScopeOutput,kAudioObjectPropertyElementMain}; UInt32 z=0; AudioObjectGetPropertyDataSize(ids[i],&sp,0,0,&z);
    if(z>0){ res=ids[i]; fprintf(stderr,"found %s device: %s (id %u)\n",sc==0?"input":"output",buf,(unsigned)res); break; } }
  free(ids); return res; }
static void setRate(AudioObjectID d,Float64 r){ AudioObjectPropertyAddress p={kAudioDevicePropertyNominalSampleRate,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  Float64 cur=0; UInt32 s=sizeof cur; AudioObjectGetPropertyData(d,&p,0,0,&s,&cur); if(cur==r) return;
  OSStatus e=AudioObjectSetPropertyData(d,&p,0,0,sizeof r,&r); if(e) fprintf(stderr,"warn: set 48k on dev %u failed %d\n",(unsigned)d,(int)e); }
static void onsig(int s){running=0;}
static double cpu_s(void){ struct rusage u; getrusage(RUSAGE_SELF,&u); return u.ru_utime.tv_sec+u.ru_stime.tv_sec+(u.ru_utime.tv_usec+u.ru_stime.tv_usec)/1e6; }
int main(int argc,char**argv){
  const char*in="Built-in Input",*out="X2 Clean Mic",*spk="X2 Harman Speaker",*hw="Built-in Output"; int pipe_=0,verbose=0,stat_s=30,custom_peq=0;
  for(int i=1;i<argc;i++){ if(!strcmp(argv[i],"--in")&&i+1<argc)in=argv[++i]; else if(!strcmp(argv[i],"--out")&&i+1<argc)out=argv[++i];
    else if(!strcmp(argv[i],"--spk")&&i+1<argc)spk=argv[++i]; else if(!strcmp(argv[i],"--hw")&&i+1<argc)hw=argv[++i];
    else if(!strcmp(argv[i],"--gain")&&i+1<argc)gain_lin=powf(10,atof(argv[++i])/20); else if(!strcmp(argv[i],"--wet")&&i+1<argc)wet=atof(argv[++i]);
    else if(!strcmp(argv[i],"--ch")&&i+1<argc){const char*c=argv[++i]; chmode=!strcmp(c,"left")?1:!strcmp(c,"right")?2:0;}
    else if(!strcmp(argv[i],"--peq")&&i+1<argc){ char t[8]; double f,g,q; if(sscanf(argv[++i],"%7[^:]:%lf:%lf:%lf",t,&f,&g,&q)==4){ if(!custom_peq){nbq=0;custom_peq=1;}
        add_bq(!strcmp(t,"hpf")?BQ_HPF:!strcmp(t,"hs")?BQ_HSHELF:!strcmp(t,"ls")?BQ_LSHELF:BQ_PEAK,f,g,q);} }
    else if(!strcmp(argv[i],"--thr")&&i+1<argc)drc_thr=atof(argv[++i]); else if(!strcmp(argv[i],"--ratio")&&i+1<argc)drc_ratio=atof(argv[++i]);
    else if(!strcmp(argv[i],"--makeup")&&i+1<argc)makeup=atof(argv[++i]); else if(!strcmp(argv[i],"--ceil")&&i+1<argc)ceil_db=atof(argv[++i]);
    else if(!strcmp(argv[i],"--lead")&&i+1<argc)ref_lead=atoi(argv[++i]); else if(!strcmp(argv[i],"--tail")&&i+1<argc)tail_ms=atoi(argv[++i]); else if(!strcmp(argv[i],"--no-aec"))aec_enabled=0;
    else if(!strcmp(argv[i],"--bypass-dsp"))dsp_bypass=1; else if(!strcmp(argv[i],"--stats")&&i+1<argc)stat_s=atoi(argv[++i]);
    else if(!strcmp(argv[i],"--pipe"))pipe_=1; else if(!strcmp(argv[i],"-v"))verbose=1;
    else {fprintf(stderr,"usage: %s [--in N] [--out N] [--spk N] [--hw N] [--gain dB] [--wet 0..1] [--ch avg|left|right]\n"
      "  [--peq type:f:gain:q]... (type hpf|pk|ls|hs; first --peq replaces defaults) [--thr dB] [--ratio r] [--makeup dB] [--ceil dBFS]\n"
      "  [--tail ms] [--lead frames] [--no-aec] [--bypass-dsp] [--stats s] [-v] | --pipe\n",argv[0]);return 1;} }
  { mach_timebase_info_data_t tb; mach_timebase_info(&tb); tick2frame = (double)tb.numer/tb.denom*48000.0/1e9; }
  rn=rnnoise_create(NULL);
  if(pipe_){ short b[FS]; while(fread(b,sizeof(short),FS,stdin)==FS){ float f[FS],o[FS]; for(int i=0;i<FS;i++)f[i]=b[i]*gain_lin; rnnoise_process_frame(rn,o,f); for(int i=0;i<FS;i++){float v=wet*o[i]+(1-wet)*f[i]; b[i]=s16(v);} fwrite(b,sizeof(short),FS,stdout);} return 0; }
  if(!custom_peq){ add_bq(BQ_HPF,95,0,0.7071); add_bq(BQ_PEAK,160,2.5,0.9); add_bq(BQ_PEAK,3200,2.0,1.2); add_bq(BQ_HSHELF,10000,3.0,0.7071); }
  drc_att=1-expf(-1.f/(0.005f*SR)); drc_rel=1-expf(-1.f/(0.150f*SR)); lim_rel=1-expf(-1.f/(0.060f*SR)); ceil_lin=powf(10,ceil_db/20);
  for(int k=0;k<=LA;k++) lim_gq[k]=1;
  int tail=(int)(tail_ms*SR/1000); ec=speex_echo_state_init(FS,tail); int sr=48000; speex_echo_ctl(ec,SPEEX_ECHO_SET_SAMPLING_RATE,&sr);
  pp=speex_preprocess_state_init(FS,48000); int off=0, es=-40, ea=-15;
  speex_preprocess_ctl(pp,SPEEX_PREPROCESS_SET_DENOISE,&off); speex_preprocess_ctl(pp,SPEEX_PREPROCESS_SET_AGC,&off);
  speex_preprocess_ctl(pp,SPEEX_PREPROCESS_SET_DEREVERB,&off); speex_preprocess_ctl(pp,SPEEX_PREPROCESS_SET_ECHO_STATE,ec);
  speex_preprocess_ctl(pp,SPEEX_PREPROCESS_SET_ECHO_SUPPRESS,&es); speex_preprocess_ctl(pp,SPEEX_PREPROCESS_SET_ECHO_SUPPRESS_ACTIVE,&ea);
  rinit(&playRing,65536); rinit(&refRing,32768); rinit(&cleanRing,65536);
  signal(SIGINT,onsig); signal(SIGTERM,onsig);
  AudioObjectID di=findDev(in,1,0), dout=findDev(out,0,1), dspk=findDev(spk,1,0), dhw=findDev(hw,0,1);
  if(!di){fprintf(stderr,"input device '%s' not found\n",in);return 2;} if(!dout){fprintf(stderr,"output device '%s' not found (install the X2 Clean Mic driver)\n",out);return 3;}
  if(!dspk||!dhw){ fprintf(stderr,"playback path disabled (%s / %s not found); AEC has no reference\n",spk,hw); dspk=dhw=0; }
  setRate(di,48000); setRate(dout,48000); if(dspk){ setRate(dspk,48000); setRate(dhw,48000); }
  AudioDeviceIOProcID pi,po,ps=0,ph=0;
  if(AudioDeviceCreateIOProcID(di,micProc,0,&pi)||AudioDeviceCreateIOProcID(dout,cleanProc,0,&po)){fprintf(stderr,"IOProc create failed\n");return 4;}
  if(dspk && (AudioDeviceCreateIOProcID(dspk,spkProc,0,&ps)||AudioDeviceCreateIOProcID(dhw,outProc,0,&ph))){fprintf(stderr,"playback IOProc create failed\n");return 4;}
  { float z[960]={0}; rpush(&cleanRing,z,960); }
  if(dspk){ if(AudioDeviceStart(dhw,ph)) fprintf(stderr,"start %s failed\n",hw); if(AudioDeviceStart(dspk,ps)) fprintf(stderr,"start %s failed\n",spk); }
  if(AudioDeviceStart(dout,po)){fprintf(stderr,"start out failed\n");return 5;}
  if(AudioDeviceStart(di,pi)){fprintf(stderr,"start in failed (mic permission?)\n");return 6;}
  fprintf(stderr,"x2-mic-denoise 2.0 running: playback %s -> DSP(%s, %d biquads, thr %.1f ratio %.1f makeup %.1f ceil %.1f) -> %s | capture %s -> %s(%d ms) -> RNNoise -> %s\n",
    dspk?spk:"(off)", dsp_bypass?"bypass":"on", nbq, drc_thr, drc_ratio, makeup, ceil_db, dspk?hw:"(off)", in, aec_enabled?"AEC":"no-AEC", tail_ms, out);
  double c0=cpu_s(); int t=0;
  signal(SIGUSR1,onusr1); signal(SIGUSR2,onusr2);
  while(running){ sleep(1); t++; if(dg_state==2){ diag_xcorr(); dg_state=0; }
    if(stats_now || t%(verbose?2:stat_s)==0){ double c1=cpu_s(); static int tl=0; int dt=t-tl; tl=t; if(dt<1)dt=1; stats_now=0; double erle = (aec_frames&&erle_out>0)?10*log10(erle_mic/erle_out):0;
      fprintf(stderr,"stats: %ds cpu=%.1f%% mic=%.1fdBFS clean=%.1fdBFS play_peak=%.1fdBFS lim_hits=%lu play_underruns=%lu overruns=%lu trims=%lu slips=%lu playfill=%u refahead=%d aec_frames=%lu erle=%.1fdB clean_underruns=%lu reanchors=%lu spk_idle=%d\n",
        dt, 100*(c1-c0)/dt, 10*log10(st_mic/(st_n+1)+1e-20), 10*log10(st_clean/(st_n+1)+1e-20), 20*log10f(play_peak+1e-9f), lim_hits, play_underruns, play_overruns, play_trims, play_slips, rfill(&playRing)/2, (int)(int64_t)(__atomic_load_n(&refEnd,__ATOMIC_ACQUIRE)-mic_base), aec_frames, erle, clean_underruns, reanchors, spk_silent_frames>100);
      c0=c1; play_peak=0; st_mic=st_clean=0; st_n=0; erle_mic=erle_out=0; aec_frames=0; } }
  AudioDeviceStop(di,pi); AudioDeviceStop(dout,po); if(dspk){ AudioDeviceStop(dspk,ps); AudioDeviceStop(dhw,ph); }
  rnnoise_destroy(rn); speex_echo_state_destroy(ec); speex_preprocess_state_destroy(pp); return 0; }
