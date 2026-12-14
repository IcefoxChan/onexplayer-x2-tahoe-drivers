// x2-mic-denoise 3.1 -- full-duplex X2 audio daemon, on-demand (capture/playback paths start only while an app uses X2 Clean Mic / X2 Harman Speaker).
// Playback: "X2 Harman Speaker" (output-only device; its hidden tap X2HarmanSpeaker_2_UID shares the driver's in-process ring,
//           volume/mute applied by the driver) -> HPF/PEQ/DRC/limiter -> adaptive (PI drift-locked) resampler -> Built-in Output.
// Capture:  Built-in Input -> WebRTC AEC3 (ref = post-DSP playback actually sent to the speaker, host-time aligned)
//           -> 48k->16k -> DTLN-aec 128 (dual input: mic + speaker ref, ONNX Runtime) -> 16k->48k -> RNNoise (fan/room noise)
//           -> adaptive resampler -> hidden feed X2CleanMic_2_UID -> "X2 Clean Mic" (input-only device).
// Same binary path + signing identifier as 1.x/2.x so the TCC Microphone grant keeps working.
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <math.h>
#include <pthread.h>
#include <dispatch/dispatch.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <mach/mach_time.h>
#include "rnnoise.h"
int aec3_init(int ns_level,int hpf); void aec3_process(const float*ref,float*mic,int delay_ms); double aec3_erle(void); int aec3_delay(void);
int dtln_init(const char*m1,const char*m2); int dtln_process(const float*m,const float*r,float*o,int n);
int dtln_npu_init(const char*b1,const char*b2); void dtln_npu_gate(int on); void dtln_npu_stats(char*b,int n); static int npu_denoise=0;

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


// ---------- adaptive drift-locked resampler (cubic Hermite, PI on ring fill) ----------
typedef struct { float h[4][2]; double mu, integ, fillavg; int ch, primed; double ppm; } ARS;
static inline float herm(float y0,float y1,float y2,float y3,float t){ float c1=0.5f*(y2-y0), c2=y0-2.5f*y1+2*y2-0.5f*y3, c3=0.5f*(y3-y0)+1.5f*(y1-y2); return ((c3*t+c2)*t+c1)*t+y1; }
// produce n frames (a->ch interleaved) from q; returns frames produced (n) or 0 on starvation (out zeroed)
static unsigned ars_run(ARS*a,Ring*q,float*out,unsigned n,double target){
  unsigned fill=rfill(q)/a->ch;
  if(!a->primed){ if(fill<target){ memset(out,0,n*a->ch*sizeof(float)); return 0; } a->primed=1; a->fillavg=fill; a->mu=0; memset(a->h,0,sizeof a->h); }
  if(fill < n+8){ a->primed=0; memset(out,0,n*a->ch*sizeof(float)); return 0; }
  a->fillavg += 0.02*((double)fill-a->fillavg);
  double e=a->fillavg-target; a->integ += 4e-10*e; if(a->integ>3e-3)a->integ=3e-3; if(a->integ<-3e-3)a->integ=-3e-3;
  double adj=a->integ+1.5e-7*e; if(adj>4e-3)adj=4e-3; if(adj<-4e-3)adj=-4e-3; double ratio=1.0+adj; a->ppm=adj*1e6;
  float f[2];
  for(unsigned i=0;i<n;i++){
    while(a->mu>=1.0){ memmove(a->h[0],a->h[1],3*sizeof a->h[0]); if(rpop(q,f,a->ch)==(unsigned)a->ch){ a->h[3][0]=f[0]; a->h[3][1]=a->ch>1?f[1]:0; } else { a->h[3][0]=a->h[3][1]=0; } a->mu-=1.0; }
    float t=(float)a->mu; for(int c=0;c<a->ch;c++) out[i*a->ch+c]=herm(a->h[0][c],a->h[1][c],a->h[2][c],a->h[3][c],t);
    a->mu+=ratio; }
  return n; }

// ---------- fixed polyphase 3:1 decimator / 1:3 interpolator (Blackman windowed sinc, fc 7.4 kHz @48k, 96 taps) ----------
#define NT 96
static float fir[NT];
static void fir_design(void){ double s=0; for(int i=0;i<NT;i++){ double m=i-(NT-1)/2.0, fc=7400.0/SR, x= m==0 ? 2*fc : sin(2*M_PI*fc*m)/(M_PI*m);
  double w=0.42-0.5*cos(2*M_PI*i/(NT-1))+0.08*cos(4*M_PI*i/(NT-1)); fir[i]=(float)(x*w); s+=fir[i]; } for(int i=0;i<NT;i++) fir[i]/=s; }
typedef struct { float h[NT+FS]; } DEC;
static void decim3(DEC*d,const float*in,float*out){ memcpy(d->h+NT,in,FS*sizeof(float));
  for(int j=0;j<FS/3;j++){ const float*p=d->h+3*j+3; float a=0; for(int k=0;k<NT;k++) a+=fir[k]*p[NT-1-k]; out[j]=a; }
  memmove(d->h,d->h+FS,NT*sizeof(float)); }
typedef struct { float h[NT/3+FS/3]; } INTP;
static void interp3(INTP*d,const float*in,float*out){ const int T=NT/3; memcpy(d->h+T,in,(FS/3)*sizeof(float));
  for(int j=0;j<FS/3;j++) for(int ph=0;ph<3;ph++){ float a=0; for(int k=0;k<T;k++) a+=fir[3*k+ph]*d->h[j+T-k]; out[3*j+ph]=3*a; }
  memmove(d->h,d->h+FS/3,T*sizeof(float)); }

// ---------- state ----------
static Ring playRing, cleanRing;
static float pacc[FS*2]; static int paccn=0; static int spk_silent_frames=1000;
static unsigned long play_underruns=0, play_overruns=0, play_trims=0, clean_underruns=0, clean_overruns=0, clean_trims=0, frames_in=0, q_overruns=0;
static volatile int running=1;
static int chmode=0; static float gain_lin=1.0f, wet=1.0f;
static DenoiseState *rn; static int use_aec3=1, use_dtln=1, use_rnn=1, aec3_ns=-1, aec3_delay_hint=0;
static ARS playRS={.ch=2}, cleanRS={.ch=1}; static double play_target=1440, clean_target=1200;
#define RH 65536
static float refHist[RH]; static uint64_t refEnd=0; static double tick2frame=0; static int ref_lead=0, dtln_lead=720;
static inline uint64_t host2frame(UInt64 h){ return (uint64_t)((double)h*tick2frame); }
static unsigned long reanchors=0, ref_missing=0;
// continuous sample counter, slowly slewed toward host time (no jumps); hard re-anchor only on >100 ms disagreement (device restart)
typedef struct { double ctr; int valid; } Anchor;
static inline uint64_t anchor(Anchor*a,uint64_t hostf,unsigned n){ double d=(double)(int64_t)(hostf-(uint64_t)a->ctr);
  if(!a->valid || d>4800 || d<-4800){ if(a->valid) reanchors++; a->ctr=(double)hostf; a->valid=1; } else a->ctr += 0.002*d;
  uint64_t r=(uint64_t)llround(a->ctr); a->ctr+=n; return r; }
static volatile int stats_now=0; static void onusr2(int s){ stats_now=1; }
static double st_mic=0, st_clean=0, st_aec=0, st_dtln=0; static int dtln_hold=0; static unsigned long dtln_frames=0; static unsigned long st_n=0; static double proc_us_sum=0, proc_us_max=0; static unsigned long proc_n=0;

// 3.1 gating state
static AudioObjectID g_di,g_dout,g_dspk,g_dhw,g_cm,g_hs; static AudioDeviceIOProcID g_pi,g_po,g_ps,g_ph;
static int gate_on=1, cap_on=0, play_on=0, cap_idle=0, play_idle=0, npu_wake=0; static dispatch_queue_t gq;
static unsigned long cap_wakes=0, play_wakes=0; static double ticks_ms=0, last_start_ms=-1, last_first_mic_ms=-1, last_first_clean_ms=-1;
static uint64_t cap_req_t=0; static volatile int await_mic=0, await_clean=0;
// mic frame queue (IO thread -> worker)
typedef struct { float s[FS]; uint64_t base; int valid; } MF;
#define MQ 64
static MF mq[MQ]; static unsigned mq_w=0, mq_r=0; static dispatch_semaphore_t mq_sem;

// X2 Harman Speaker tap (hidden input-only twin; same ring as the output device)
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
      if(spk_silent_frames>100) memset(pacc,0,sizeof pacc); else dsp_frame(pacc,FS);
      if(!rpush(&playRing,pacc,FS*2)) play_overruns++;
      paccn=0; } }
  return 0; }

// Built-in Output: drift-locked playback + echo reference history (by output host time)
static OSStatus outProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  if(!out||!out->mNumberBuffers) return 0;
  AudioBuffer*b0=&out->mBuffers[0]; UInt32 ch=b0->mNumberChannels; if(!ch) return 0;
  UInt32 n=b0->mDataByteSize/sizeof(float)/ch; if(n>4096) n=4096;
  static float tmp[4096*2+4];
  unsigned fill=rfill(&playRing)/2;
  if(fill>9600){ rpop(&playRing,NULL,(unsigned)(fill-play_target)*2); play_trims++; }
  int was=playRS.primed;
  if(!ars_run(&playRS,&playRing,tmp,n,play_target)){ if(was && spk_silent_frames==0) play_underruns++; }
  for(UInt32 k=0;k<out->mNumberBuffers;k++){ AudioBuffer*ab=&out->mBuffers[k]; UInt32 c2=ab->mNumberChannels; float*p=ab->mData; if(!c2||!p) continue;
    UInt32 m=ab->mDataByteSize/sizeof(float)/c2; if(m>n) m=n;
    for(UInt32 i=0;i<m;i++) for(UInt32 j=0;j<c2;j++){ UInt32 cj = out->mNumberBuffers>1 ? k : j; p[i*c2+j] = cj==0 ? tmp[2*i] : cj==1 ? tmp[2*i+1] : 0.5f*(tmp[2*i]+tmp[2*i+1]); } }
  if(c && (c->mFlags&kAudioTimeStampHostTimeValid)){ static Anchor oa; uint64_t f0=anchor(&oa,host2frame(c->mHostTime),n);
    for(UInt32 i=0;i<n;i++) refHist[(f0+i)&(RH-1)]=0.5f*(tmp[2*i]+tmp[2*i+1]);
    __atomic_store_n(&refEnd,f0+n,__ATOMIC_RELEASE); }
  return 0; }

static void get_ref(uint64_t s0,float*r){ uint64_t end=__atomic_load_n(&refEnd,__ATOMIC_ACQUIRE); int miss=0;
  for(int i=0;i<FS;i++){ uint64_t k=s0+i; if(k<end && end-k<RH-8192) r[i]=refHist[k&(RH-1)]; else { r[i]=0; miss=1; } } if(miss && spk_silent_frames==0) ref_missing++; }

static void process_frame(MF*f){
  uint64_t t0=mach_absolute_time();
  static float m[FS], r0[FS], rd[FS], m16[FS/3], r16[FS/3], o16[FS/3], o48[FS], in[FS], o[FS];
  static DEC dm, dr; static INTP up;
  for(int i=0;i<FS;i++) m[i]=f->s[i]*gain_lin;
  double em=0; for(int i=0;i<FS;i++) em+=(double)m[i]*m[i]; st_mic+=em;
  if(f->valid){ get_ref(f->base-ref_lead,r0); get_ref(f->base-dtln_lead,rd); } else { memset(r0,0,sizeof r0); memset(rd,0,sizeof rd); }
  if(use_aec3) aec3_process(r0,m,aec3_delay_hint);
  { double ea=0; for(int i=0;i<FS;i++) ea+=(double)m[i]*m[i]; st_aec+=ea; }
  { double er=0; for(int i=0;i<FS;i++) er+=(double)rd[i]*rd[i]; if(er/FS>1e-8) dtln_hold=300; else if(dtln_hold>0) dtln_hold--; }
  if(use_dtln){ decim3(&dm,m,m16); decim3(&dr,rd,r16);
    if(dtln_hold>0 || use_dtln==2){ dtln_process(m16,r16,o16,FS/3); dtln_frames++; }
    else { // far end silent >3 s: skip inference, keep the identical 16k path + DTLN's 384+128-sample delay so latency/bandwidth never jump
      static float dl[1024]; static unsigned dw=0; for(int i=0;i<FS/3;i++){ dl[(dw+512)&1023]=m16[i]; o16[i]=dl[dw&1023]; dw++; } dtln_process(NULL,NULL,NULL,0); }
    interp3(&up,o16,o48); }
  else memcpy(o48,m,sizeof o48);
  { double ed=0; for(int i=0;i<FS;i++) ed+=(double)o48[i]*o48[i]; st_dtln+=ed; }
  if(use_rnn){ for(int i=0;i<FS;i++) in[i]=o48[i]*32768.f; float dn[FS]; rnnoise_process_frame(rn,dn,in);
    for(int i=0;i<FS;i++) o[i]=(wet*dn[i]+(1-wet)*in[i])/32768.f; }
  else memcpy(o,o48,sizeof o);
  for(int i=0;i<FS;i++){ float v=o[i]; if(v>1)v=1; if(v<-1)v=-1; o[i]=v; st_clean+=(double)v*v; }
  st_n+=FS;
  if(!rpush(&cleanRing,o,FS)) clean_overruns++;
  if(await_clean){ await_clean=0; last_first_clean_ms=(mach_absolute_time()-cap_req_t)*ticks_ms; }
  double us=(mach_absolute_time()-t0)*tick2frame/48000.0*1e6; proc_us_sum+=us; if(us>proc_us_max) proc_us_max=us; proc_n++; }
static void* worker(void*x){ while(running){ dispatch_semaphore_wait(mq_sem,dispatch_time(DISPATCH_TIME_NOW,100*NSEC_PER_MSEC));
    while(__atomic_load_n(&mq_w,__ATOMIC_ACQUIRE)!=mq_r){ process_frame(&mq[mq_r%MQ]); __atomic_store_n(&mq_r,mq_r+1,__ATOMIC_RELEASE); } } return 0; }

static OSStatus micProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  static int maccn=0; static uint64_t mbase=0; static int mvalid=0; static Anchor ma;
  for(UInt32 k=0;k<in->mNumberBuffers;k++){ const AudioBuffer*ab=&in->mBuffers[k]; UInt32 ch=ab->mNumberChannels; if(!ch)continue;
    UInt32 n=ab->mDataByteSize/sizeof(float)/ch; const float*p=ab->mData;
    int hv = b && (b->mFlags&kAudioTimeStampHostTimeValid); uint64_t cb0 = hv ? anchor(&ma,host2frame(b->mHostTime),n) : 0;
    for(UInt32 i=0;i<n;i++){
      unsigned w=mq_w; MF*f=&mq[w%MQ];
      if(maccn==0){ mbase = hv ? cb0+i : mbase+FS; mvalid=hv; }
      float s; if(chmode==1||ch==1) s=p[i*ch]; else if(chmode==2) s=p[i*ch+1]; else {s=0;for(UInt32 j=0;j<ch;j++)s+=p[i*ch+j]; s/=ch;}
      f->s[maccn++]=s; frames_in++; if(await_mic){ await_mic=0; last_first_mic_ms=(mach_absolute_time()-cap_req_t)*ticks_ms; }
      if(maccn==FS){ maccn=0; if(w-__atomic_load_n(&mq_r,__ATOMIC_ACQUIRE)>=MQ-1){ q_overruns++; continue; }
        f->base=mbase; f->valid=mvalid; __atomic_store_n(&mq_w,w+1,__ATOMIC_RELEASE); dispatch_semaphore_signal(mq_sem); } }
    break; }
  return 0; }
// X2 Clean Mic feed (hidden output-only twin of the input-only X2 Clean Mic)
static OSStatus cleanProc(AudioObjectID d,const AudioTimeStamp*a,const AudioBufferList*in,const AudioTimeStamp*b,AudioBufferList*out,const AudioTimeStamp*c,void*ctx){
  static float tmp[8192];
  for(UInt32 k=0;k<out->mNumberBuffers;k++){ AudioBuffer*ab=&out->mBuffers[k]; UInt32 ch=ab->mNumberChannels; if(!ch)continue; UInt32 n=ab->mDataByteSize/sizeof(float)/ch; float*p=ab->mData; if(n>8192)n=8192;
    unsigned f=rfill(&cleanRing); if(f>9600){ rpop(&cleanRing,NULL,(unsigned)(f-clean_target)); clean_trims++; }
    int was=cleanRS.primed; if(!ars_run(&cleanRS,&cleanRing,tmp,n,clean_target) && was) clean_underruns++;
    for(UInt32 i=0;i<n;i++) for(UInt32 j=0;j<ch;j++) p[i*ch+j]=tmp[i];
    break; }
  return 0; }
static AudioObjectID findUID(const char*uid){ CFStringRef s=CFStringCreateWithCString(0,uid,kCFStringEncodingUTF8); AudioObjectID dv=0; UInt32 sz=sizeof dv;
  AudioObjectPropertyAddress p={kAudioHardwarePropertyTranslateUIDToDevice,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  AudioObjectGetPropertyData(kAudioObjectSystemObject,&p,sizeof s,&s,&sz,&dv); CFRelease(s); if(dv) fprintf(stderr,"found device by UID %s (id %u)\n",uid,(unsigned)dv); return dv; }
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


// ---------- 3.1 on-demand gating ----------
static UInt32 runSomewhere(AudioObjectID d){ UInt32 v=0,z=sizeof v; AudioObjectPropertyAddress p={kAudioDevicePropertyDeviceIsRunningSomewhere,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  if(!d) return 1; AudioObjectGetPropertyData(d,&p,0,0,&z,&v); return v; }
static void npu_cmd(const char*c){ if(!npu_wake) return; char b[200]; snprintf(b,sizeof b,"/usr/bin/sudo -n /usr/local/bin/meownpu-ctl %s >>/tmp/x2-mic-denoise-npu.log 2>&1 &",c); system(b); }
static void cap_start(void){ if(cap_on) return; cap_req_t=mach_absolute_time(); await_mic=1; await_clean=1;
  __atomic_store_n(&cleanRing.r,__atomic_load_n(&cleanRing.w,__ATOMIC_ACQUIRE),__ATOMIC_RELEASE); cleanRS.primed=0;
  OSStatus e1=AudioDeviceStart(g_dout,g_po), e2=AudioDeviceStart(g_di,g_pi); cap_on=1; cap_idle=0; cap_wakes++;
  last_start_ms=(mach_absolute_time()-cap_req_t)*ticks_ms; fprintf(stderr,"gate: capture ON (device start %.1f ms, rc %d/%d)\n",last_start_ms,(int)e1,(int)e2); npu_cmd("boot"); if(npu_denoise) dtln_npu_gate(1); }
static void cap_stop(void){ if(!cap_on) return; AudioDeviceStop(g_di,g_pi); AudioDeviceStop(g_dout,g_po); cap_on=0; fprintf(stderr,"gate: capture OFF\n"); npu_cmd("sleep"); if(npu_denoise) dtln_npu_gate(0); }
static void play_start(void){ if(play_on||!g_dspk) return; __atomic_store_n(&playRing.r,__atomic_load_n(&playRing.w,__ATOMIC_ACQUIRE),__ATOMIC_RELEASE); playRS.primed=0;
  AudioDeviceStart(g_dhw,g_ph); AudioDeviceStart(g_dspk,g_ps); play_on=1; play_idle=0; play_wakes++; fprintf(stderr,"gate: playback ON\n"); }
static void play_stop(void){ if(!play_on) return; AudioDeviceStop(g_dspk,g_ps); AudioDeviceStop(g_dhw,g_ph); play_on=0; fprintf(stderr,"gate: playback OFF\n"); }
static void gate_eval(int timer){ // runs on gq only; start at once, stop after 2 s idle (timer ticks every 250 ms)
  if(!gate_on){ play_start(); cap_start(); return; }
  if(runSomewhere(g_hs)){ play_idle=0; play_start(); } else if(play_on && timer && ++play_idle>=8) play_stop();
  if(runSomewhere(g_cm)){ cap_idle=0; cap_start(); } else if(cap_on && timer && ++cap_idle>=8) cap_stop(); }
static void onsig(int s){running=0;}
static double cpu_s(void){ struct rusage u; getrusage(RUSAGE_SELF,&u); return u.ru_utime.tv_sec+u.ru_stime.tv_sec+(u.ru_utime.tv_usec+u.ru_stime.tv_usec)/1e6; }
int main(int argc,char**argv){
  const char*in="Built-in Input",*feed="X2CleanMic_2_UID",*tap="X2HarmanSpeaker_2_UID",*hw="Built-in Output";
  const char*m1="/usr/local/share/x2audio/dtln_aec_128_1.onnx",*m2="/usr/local/share/x2audio/dtln_aec_128_2.onnx"; int verbose=0,stat_s=30,custom_peq=0;
  for(int i=1;i<argc;i++){ if(!strcmp(argv[i],"--in")&&i+1<argc)in=argv[++i]; else if(!strcmp(argv[i],"--feed-uid")&&i+1<argc)feed=argv[++i];
    else if(!strcmp(argv[i],"--tap-uid")&&i+1<argc)tap=argv[++i]; else if(!strcmp(argv[i],"--hw")&&i+1<argc)hw=argv[++i];
    else if(!strcmp(argv[i],"--gain")&&i+1<argc)gain_lin=powf(10,atof(argv[++i])/20); else if(!strcmp(argv[i],"--wet")&&i+1<argc)wet=atof(argv[++i]);
    else if(!strcmp(argv[i],"--ch")&&i+1<argc){const char*c=argv[++i]; chmode=!strcmp(c,"left")?1:!strcmp(c,"right")?2:0;}
    else if(!strcmp(argv[i],"--peq")&&i+1<argc){ char t[8]; double f,g,q; if(sscanf(argv[++i],"%7[^:]:%lf:%lf:%lf",t,&f,&g,&q)==4){ if(!custom_peq){nbq=0;custom_peq=1;}
        add_bq(!strcmp(t,"hpf")?BQ_HPF:!strcmp(t,"hs")?BQ_HSHELF:!strcmp(t,"ls")?BQ_LSHELF:BQ_PEAK,f,g,q);} }
    else if(!strcmp(argv[i],"--thr")&&i+1<argc)drc_thr=atof(argv[++i]); else if(!strcmp(argv[i],"--ratio")&&i+1<argc)drc_ratio=atof(argv[++i]);
    else if(!strcmp(argv[i],"--makeup")&&i+1<argc)makeup=atof(argv[++i]); else if(!strcmp(argv[i],"--ceil")&&i+1<argc)ceil_db=atof(argv[++i]);
    else if(!strcmp(argv[i],"--lead")&&i+1<argc)ref_lead=atoi(argv[++i]); else if(!strcmp(argv[i],"--dtln-lead")&&i+1<argc)dtln_lead=atoi(argv[++i]);
    else if(!strcmp(argv[i],"--aec3-ns")&&i+1<argc)aec3_ns=atoi(argv[++i]); else if(!strcmp(argv[i],"--delay-hint")&&i+1<argc)aec3_delay_hint=atoi(argv[++i]);
    else if(!strcmp(argv[i],"--no-aec3"))use_aec3=0; else if(!strcmp(argv[i],"--no-dtln"))use_dtln=0; else if(!strcmp(argv[i],"--no-rnnoise"))use_rnn=0;
    else if(!strcmp(argv[i],"--m1")&&i+1<argc)m1=argv[++i]; else if(!strcmp(argv[i],"--m2")&&i+1<argc)m2=argv[++i];
    else if(!strcmp(argv[i],"--clean-target")&&i+1<argc)clean_target=atof(argv[++i]); else if(!strcmp(argv[i],"--play-target")&&i+1<argc)play_target=atof(argv[++i]);
    else if(!strcmp(argv[i],"--bypass-dsp"))dsp_bypass=1; else if(!strcmp(argv[i],"--stats")&&i+1<argc)stat_s=atoi(argv[++i]);
    else if(!strcmp(argv[i],"-v")) verbose=1; else if(!strcmp(argv[i],"--always-on")) gate_on=0; else if(!strcmp(argv[i],"--npu-wake")) npu_wake=1; else if(!strcmp(argv[i],"--npu-denoise")) npu_denoise=1;
    else {fprintf(stderr,"usage: %s [--in N] [--hw N] [--tap-uid U] [--feed-uid U] [--gain dB] [--wet 0..1] [--ch avg|left|right]\n"
      "  [--peq type:f:gain:q]... [--thr dB] [--ratio r] [--makeup dB] [--ceil dBFS] [--bypass-dsp]\n"
      "  [--no-aec3] [--aec3-ns -1..3] [--lead frames] [--delay-hint ms] [--no-dtln] [--dtln-lead frames] [--m1 f --m2 f] [--no-rnnoise]\n"
      "  [--play-target frames] [--clean-target frames] [--stats s] [-v]\n",argv[0]);return 1;} }
  { mach_timebase_info_data_t tb; mach_timebase_info(&tb); tick2frame = (double)tb.numer/tb.denom*48000.0/1e9; ticks_ms=(double)tb.numer/tb.denom/1e6; }
  fir_design(); rn=rnnoise_create(NULL);
  if(!custom_peq){ add_bq(BQ_HPF,95,0,0.7071); add_bq(BQ_PEAK,160,2.5,0.9); add_bq(BQ_PEAK,3200,2.0,1.2); add_bq(BQ_HSHELF,10000,3.0,0.7071); }
  drc_att=1-expf(-1.f/(0.005f*SR)); drc_rel=1-expf(-1.f/(0.150f*SR)); lim_rel=1-expf(-1.f/(0.060f*SR)); ceil_lin=powf(10,ceil_db/20);
  for(int k=0;k<=LA;k++) lim_gq[k]=1;
  if(use_aec3 && aec3_init(aec3_ns,1)){ fprintf(stderr,"AEC3 init failed, disabled\n"); use_aec3=0; }
  if(use_dtln && dtln_init(m1,m2)){ fprintf(stderr,"DTLN-aec init failed (%s), disabled\n",m1); use_dtln=0; }
  if(use_dtln && npu_denoise && dtln_npu_init("/usr/local/share/x2audio/dtln_aec_128_1_5010.blob","/usr/local/share/x2audio/dtln_aec_128_2_5010.blob")) fprintf(stderr,"--npu-denoise: NPU unavailable, DTLN stays on CPU\n");
  if(npu_denoise && gate_on) dtln_npu_gate(0); // capture starts off: keep the NPU in warm D0i3 until the first capture
  rinit(&playRing,65536); rinit(&cleanRing,65536); mq_sem=dispatch_semaphore_create(0);
  signal(SIGINT,onsig); signal(SIGTERM,onsig);
  AudioObjectID di=findDev(in,1,0), dout=findUID(feed), dspk=findUID(tap), dhw=findDev(hw,0,1);
  if(!di){fprintf(stderr,"input device '%s' not found\n",in);return 2;} if(!dout){fprintf(stderr,"feed device %s not found (install X2CleanMic.driver v3)\n",feed);return 3;}
  if(!dspk||!dhw){ fprintf(stderr,"playback path disabled (%s / %s not found); AEC has no reference\n",tap,hw); dspk=dhw=0; }
  setRate(di,48000); setRate(dout,48000); if(dspk){ setRate(dspk,48000); setRate(dhw,48000); }
  pthread_t th; pthread_create(&th,0,worker,0);
  AudioDeviceIOProcID pi,po,ps=0,ph=0;
  if(AudioDeviceCreateIOProcID(di,micProc,0,&pi)||AudioDeviceCreateIOProcID(dout,cleanProc,0,&po)){fprintf(stderr,"IOProc create failed\n");return 4;}
  if(dspk && (AudioDeviceCreateIOProcID(dspk,spkProc,0,&ps)||AudioDeviceCreateIOProcID(dhw,outProc,0,&ph))){fprintf(stderr,"playback IOProc create failed\n");return 4;}
  g_di=di; g_dout=dout; g_dspk=dspk; g_dhw=dhw; g_pi=pi; g_po=po; g_ps=ps; g_ph=ph;
  g_cm=findDev("X2 Clean Mic",1,0); g_hs=findDev("X2 Harman Speaker",0,1); // public devices: IsRunningSomewhere = some app uses them (our twins don't count)
  if(!g_cm){ fprintf(stderr,"X2 Clean Mic not found: gating off\n"); gate_on=0; }
  gq=dispatch_queue_create("x2.gate",0);
  { AudioObjectPropertyAddress rp={kAudioDevicePropertyDeviceIsRunningSomewhere,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    if(g_cm) AudioObjectAddPropertyListenerBlock(g_cm,&rp,gq,^(UInt32 n,const AudioObjectPropertyAddress*ad){ gate_eval(0); });
    if(g_hs) AudioObjectAddPropertyListenerBlock(g_hs,&rp,gq,^(UInt32 n,const AudioObjectPropertyAddress*ad){ gate_eval(0); }); }
  dispatch_sync(gq,^{ gate_eval(0); });
  fprintf(stderr,"x2-mic-denoise 3.1 (%s) running", gate_on?"on-demand":"always-on"); fprintf(stderr,": playback tap -> DSP(%s, %d biquads, thr %.1f ratio %.1f makeup %.1f ceil %.1f) -> drift-locked -> %s | capture %s -> %s -> %s -> %s -> X2 Clean Mic\n",
    dsp_bypass?"bypass":"on", nbq, drc_thr, drc_ratio, makeup, ceil_db, dspk?hw:"(off)", in, use_aec3?"AEC3":"-", use_dtln?"DTLN-aec128":"-", use_rnn?"RNNoise":"-");
  double c0=cpu_s(); int t=0;
  signal(SIGUSR2,onusr2);
  while(running){ usleep(250000); dispatch_sync(gq,^{ gate_eval(1); }); if(++t%4) { if(!stats_now) continue; }
    { static long lm=0; struct stat sb; if(!stat("/tmp/x2-mic-denoise.ctl",&sb) && sb.st_mtime!=lm){ lm=sb.st_mtime; FILE*cf=fopen("/tmp/x2-mic-denoise.ctl","r"); int a1,a2,a3; if(cf){ if(fscanf(cf,"%d %d %d",&a1,&a2,&a3)==3){ use_aec3=a1&&use_aec3>=0?a1:use_aec3; use_dtln=a2; use_rnn=a3; fprintf(stderr,"ctl: aec3=%d dtln=%d rnn=%d\n",use_aec3,use_dtln,use_rnn);} fclose(cf);} } }
    int sec=t/4;
    if(stats_now || sec%(verbose?2:stat_s)==0){ double c1=cpu_s(); static double tl=0; double now=t/4.0, dt=now-tl; tl=now; if(dt<0.25)dt=0.25; stats_now=0;
      double n1=st_n+1;
      fprintf(stderr,"stats: %.0fs cpu=%.1f%% mic=%.1fdBFS aec3=%.1fdBFS dtln=%.1fdBFS clean=%.1fdBFS dtln_frames=%lu aec3_erle=%.1fdB aec3_delay=%dms proc=%.2f/%.2fms play_peak=%.1fdBFS lim_hits=%lu play_underruns=%lu play_trims=%lu play_ppm=%.0f clean_underruns=%lu clean_trims=%lu clean_ppm=%.0f q_over=%lu reanchors=%lu ref_missing=%lu spk_idle=%d\n",
        dt, 100*(c1-c0)/dt, 10*log10(st_mic/n1+1e-20), 10*log10(st_aec/n1+1e-20), 10*log10(st_dtln/n1+1e-20), 10*log10(st_clean/n1+1e-20), dtln_frames, use_aec3?aec3_erle():0, use_aec3?aec3_delay():-1,
        proc_n?proc_us_sum/proc_n/1000:0, proc_us_max/1000, 20*log10f(play_peak+1e-9f), lim_hits, play_underruns, play_trims, playRS.ppm, clean_underruns, clean_trims, cleanRS.ppm, q_overruns, reanchors, ref_missing, spk_silent_frames>100);
      fprintf(stderr,"gate: mode=%s cap=%d play=%d cap_wakes=%lu play_wakes=%lu last_wake: device_start=%.1fms first_mic=%.1fms first_clean=%.1fms npu_wake=%d\n",
        gate_on?"on-demand":"always-on",cap_on,play_on,cap_wakes,play_wakes,last_start_ms,last_first_mic_ms,last_first_clean_ms,npu_wake);
      if(npu_denoise){ char nb[200]; dtln_npu_stats(nb,sizeof nb); fprintf(stderr,"dtln: %s\n",nb); }
      c0=c1; play_peak=0; st_mic=st_clean=st_aec=st_dtln=0; dtln_frames=0; st_n=0; proc_us_sum=proc_us_max=0; proc_n=0; } }
  AudioDeviceStop(di,pi); AudioDeviceStop(dout,po); if(dspk){ AudioDeviceStop(dspk,ps); AudioDeviceStop(dhw,ph); }
  rnnoise_destroy(rn); return 0; }

