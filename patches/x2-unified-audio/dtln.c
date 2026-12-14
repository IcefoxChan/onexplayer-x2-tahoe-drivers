// dtln.c -- DTLN-aec 128 (Westhausen, MIT; ONNX conversion by fastrepl/anarlog) streaming inference via ONNX Runtime C API.
// 16 kHz, block 512, shift 128. Inputs: mic (after AEC3) + loopback reference. No analysis window (as in run_aec.py).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "onnxruntime_c_api.h"
#include "kiss_fftr.h"
#define BL 512
#define BS 128
#define NB 257
static const OrtApi*api; static OrtEnv*env; static OrtSession*s1,*s2; static OrtMemoryInfo*mi;
static float inmag[NB], lpbmag[NB], st1[512], st1o[512], mask[NB], est[BL], lpbblk[BL], st2[512], st2o[512], outblk[BL];
static OrtValue *v_inmag,*v_lpbmag,*v_st1,*v_st1o,*v_mask,*v_est,*v_lpb,*v_st2,*v_st2o,*v_out;
static float inbuf[BL], lpbbuf[BL], outbuf[BL];
static kiss_fftr_cfg cf, ci; static kiss_fft_cpx X[NB], L[NB];
static float fwd_s=1, inv_s=1.0f/BL;
static float pend_m[BS], pend_r[BS]; static int npend=0;
#define OQ 4096
static float oq[OQ]; static unsigned oq_w=0, oq_r=0;
#define CK(x) do{ OrtStatus*_s=(x); if(_s){ fprintf(stderr,"dtln/ort: %s\n",api->GetErrorMessage(_s)); api->ReleaseStatus(_s); return -1; } }while(0)
static int mk(float*b,size_t n,const int64_t*sh,size_t nd,OrtValue**v){ CK(api->CreateTensorWithDataAsOrtValue(mi,b,n*sizeof(float),sh,nd,ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,v)); return 0; }
int dtln_init(const char*m1,const char*m2){
  api=OrtGetApiBase()->GetApi(ORT_API_VERSION); if(!api) return -1;
  CK(api->CreateEnv(ORT_LOGGING_LEVEL_WARNING,"x2dtln",&env));
  OrtSessionOptions*so; CK(api->CreateSessionOptions(&so)); CK(api->SetIntraOpNumThreads(so,1)); CK(api->SetInterOpNumThreads(so,1));
  CK(api->SetSessionExecutionMode(so,ORT_SEQUENTIAL)); CK(api->SetSessionGraphOptimizationLevel(so,ORT_ENABLE_ALL));
  CK(api->AddSessionConfigEntry(so,"session.intra_op.allow_spinning","0"));
  CK(api->CreateSession(env,m1,so,&s1)); CK(api->CreateSession(env,m2,so,&s2));
  CK(api->CreateCpuMemoryInfo(OrtArenaAllocator,OrtMemTypeDefault,&mi));
  int64_t smag[3]={1,1,NB}, sst[4]={1,2,128,2}, sblk[3]={1,1,BL};
  if(mk(inmag,NB,smag,3,&v_inmag)||mk(lpbmag,NB,smag,3,&v_lpbmag)||mk(st1,512,sst,4,&v_st1)||mk(st1o,512,sst,4,&v_st1o)||mk(mask,NB,smag,3,&v_mask)||
     mk(est,BL,sblk,3,&v_est)||mk(lpbblk,BL,sblk,3,&v_lpb)||mk(st2,512,sst,4,&v_st2)||mk(st2o,512,sst,4,&v_st2o)||mk(outblk,BL,sblk,3,&v_out)) return -1;
  cf=kiss_fftr_alloc(BL,0,NULL,NULL); ci=kiss_fftr_alloc(BL,1,NULL,NULL);
  { float t[BL]; for(int i=0;i<BL;i++) t[i]=1; kiss_fftr(cf,t,X); fwd_s=(float)BL/X[0].r; for(int k=0;k<NB;k++){ X[k].r*=fwd_s; X[k].i*=fwd_s; }
    kiss_fftri(ci,X,t); inv_s=1.0f/t[0]; fprintf(stderr,"dtln: fft scale fwd=%g inv=%g\n",fwd_s,inv_s); memset(X,0,sizeof X); }
  for(int i=0;i<BS;i++) oq[oq_w++ & (OQ-1)]=0;   // 128-sample priming so 160-sample pops never starve
  return 0; }

static int npu_requested=0; static int nm_was_on(void){ return npu_requested; }
#ifdef X2_NPU
// ---- 3.2: DTLN on the Intel NPU (MeowNPU 0.3.x + meownpu-rt), CPU (ORT) fallback on any error/timeout ----
#include <pthread.h>
#include <mach/mach_time.h>
#include "meownpu_rt.h"
static mrt_model *nm1, *nm2; static float *n1_mag, *n1_st, *n1_lpb, *n1_mask, *n1_sto, *n2_est, *n2_st, *n2_lpb, *n2_out, *n2_sto;
static int npu_on = 0, npu_asleep = 0; static uint32_t npu_boot_gen = 0; static pthread_mutex_t npu_mx = PTHREAD_MUTEX_INITIALIZER;
static unsigned long npu_runs = 0, npu_fails = 0, npu_fallback_blocks = 0, npu_wakes = 0; static double npu_us_sum = 0, npu_us_max = 0; static char npu_why[96] = "off";
#define NPU_FW "/usr/local/share/meownpu/vpu_50xx_v1.bin"
#define NPU_TIMEOUT_US 20000
static void npu_disable(const char *why) { if (npu_on) fprintf(stderr, "dtln/npu: disabled (%s), falling back to CPU\n", why); npu_on = 0; snprintf(npu_why, sizeof npu_why, "%s", why); }
static int npu_ensure_awake(void) { // caller holds npu_mx
  uint32_t bc = 0; int st = mrt_state(&bc);
  if (bc != npu_boot_gen) { npu_disable("npu cold-rebooted, models lost"); return -1; }
  if (st == 4) { if (mrt_wake()) { npu_disable("warm wake failed"); return -1; } npu_wakes++; st = mrt_state(&bc); if (bc != npu_boot_gen) { npu_disable("wake fell back to cold boot"); return -1; } }
  npu_asleep = 0;
  if (st != 2) { npu_disable("npu not booted"); return -1; }
  return 0; }
static float *io(mrt_model *m, int out, int i, const char *name, uint32_t bytes) {
  uint32_t b = 0; float *p = mrt_io(m, out, i, &b); const char *n = mrt_io_name(m, out, i);
  if (!p || b < bytes || (name && (!n || strcmp(n, name)))) { fprintf(stderr, "dtln/npu: io %d/%d is '%s' (%u bytes), expected '%s' (%u)\n", out, i, n ? n : "?", b, name ? name : "-", bytes); return NULL; }
  return p; }
int dtln_npu_init(const char *b1, const char *b2) {
  npu_requested = 1;
  if (mrt_open()) { npu_disable("MeowNPU not available"); return -1; }
  uint32_t bc = 0; int st = mrt_state(&bc);
  if (st == 0 || st == 3) { for (int i = 0; i < 3 && st != 2; i++) { system("/usr/bin/sudo -n /usr/local/bin/meownpu-ctl sleep >/dev/null 2>&1; /usr/bin/sudo -n /usr/local/bin/meownpu-ctl boot " NPU_FW " >>/tmp/x2-mic-denoise-npu.log 2>&1"); st = mrt_state(&bc); } }
  if (st == 4) { mrt_wake(); st = mrt_state(&bc); }
  if (st != 2) { npu_disable("npu boot failed"); return -1; }
  npu_boot_gen = bc;
  nm1 = mrt_load(b1, 0xb000d, 1); nm2 = nm1 ? mrt_load(b2, 0xb000d, 2) : NULL;
  if (!nm1 || !nm2) { npu_disable("blob load failed"); return -1; }
  if (!(n1_mag = io(nm1, 0, 0, "input_3", NB * 4)) || !(n1_st = io(nm1, 0, 1, "input_5", 2048)) || !(n1_lpb = io(nm1, 0, 2, "input_4", NB * 4)) ||
      !(n1_mask = io(nm1, 1, 0, "Identity", NB * 4)) || !(n1_sto = io(nm1, 1, 1, "Identity_1", 2048)) ||
      !(n2_est = io(nm2, 0, 0, "input_6", BL * 4)) || !(n2_st = io(nm2, 0, 1, "input_8", 2048)) || !(n2_lpb = io(nm2, 0, 2, "input_7", BL * 4)) ||
      !(n2_out = io(nm2, 1, 0, "Identity", BL * 4)) || !(n2_sto = io(nm2, 1, 1, "Identity_1", 2048))) { npu_disable("blob io mismatch"); return -1; }
  npu_on = 1; snprintf(npu_why, sizeof npu_why, "on"); fprintf(stderr, "dtln/npu: DTLN-aec on NPU (boot gen %u)\n", bc);
  return 0; }
void dtln_npu_gate(int on) { // capture gate: warm sleep the NPU while capture is off
  if (!nm1) return; pthread_mutex_lock(&npu_mx);
  if (!on && npu_on && !npu_asleep) { if (mrt_sleepwarm() == 0) npu_asleep = 1; else npu_disable("warm sleep failed"); }
  else if (on && npu_on && npu_asleep) npu_ensure_awake();
  pthread_mutex_unlock(&npu_mx); }
static int npu_run(mrt_model *m) {
  uint64_t ns = 0; int r = mrt_run(m, NPU_TIMEOUT_US, &ns); npu_runs++;
  double us = ns / 1e3; npu_us_sum += us; if (us > npu_us_max) npu_us_max = us;
  if (r) { npu_fails++; char w[64]; snprintf(w, sizeof w, "job error %d", r); npu_disable(w); return -1; }
  return 0; }
// returns 0 if the NPU produced mask/st1o (m1) or outblk/st2o (m2); -1 -> caller runs ORT
static int npu_m1(void) { int ok = -1; if (!npu_on) return -1; pthread_mutex_lock(&npu_mx);
  if (npu_on && (!npu_asleep || npu_ensure_awake() == 0)) { memcpy(n1_mag, inmag, NB * 4); memcpy(n1_st, st1, 2048); memcpy(n1_lpb, lpbmag, NB * 4);
    if (npu_run(nm1) == 0) { memcpy(mask, n1_mask, NB * 4); memcpy(st1o, n1_sto, 2048); ok = 0; } }
  pthread_mutex_unlock(&npu_mx); return ok; }
static int npu_m2(void) { int ok = -1; if (!npu_on) return -1; pthread_mutex_lock(&npu_mx);
  if (npu_on && (!npu_asleep || npu_ensure_awake() == 0)) { memcpy(n2_est, est, BL * 4); memcpy(n2_st, st2, 2048); memcpy(n2_lpb, lpbblk, BL * 4);
    if (npu_run(nm2) == 0) { memcpy(outblk, n2_out, BL * 4); memcpy(st2o, n2_sto, 2048); ok = 0; } }
  pthread_mutex_unlock(&npu_mx); return ok; }
void dtln_npu_stats(char *b, int n) { snprintf(b, n, "npu=%s runs=%lu fails=%lu cpu_fallback_blocks=%lu wakes=%lu job_us=%.0f/%.0f", npu_why, npu_runs, npu_fails, npu_fallback_blocks, npu_wakes, npu_runs ? npu_us_sum / npu_runs : 0, npu_us_max); npu_us_sum = 0; npu_us_max = 0; npu_runs = 0; }
#else
int dtln_npu_init(const char *b1, const char *b2) { (void)b1; (void)b2; fprintf(stderr, "dtln/npu: built without X2_NPU\n"); return -1; }
void dtln_npu_gate(int on) { (void)on; }
void dtln_npu_stats(char *b, int n) { snprintf(b, n, "npu=unavailable"); }
static int npu_m1(void) { return -1; }
static int npu_m2(void) { return -1; }
static unsigned long npu_fallback_blocks = 0; static int npu_on = 0;
#endif
static int block(void){
  static const char*n1i[3]={"input_3","input_4","input_5"}, *n1o[2]={"Identity","Identity_1"};
  static const char*n2i[3]={"input_6","input_7","input_8"}, *n2o[2]={"Identity","Identity_1"};
  kiss_fftr(cf,inbuf,X); kiss_fftr(cf,lpbbuf,L); for(int k=0;k<NB;k++){ X[k].r*=fwd_s; X[k].i*=fwd_s; L[k].r*=fwd_s; L[k].i*=fwd_s; }
  for(int k=0;k<NB;k++){ inmag[k]=hypotf(X[k].r,X[k].i); lpbmag[k]=hypotf(L[k].r,L[k].i); }
  if(npu_m1()){ if(npu_on==0 && nm_was_on()) npu_fallback_blocks++; const OrtValue*iv[3]={v_inmag,v_lpbmag,v_st1}; OrtValue*ov[2]={v_mask,v_st1o}; CK(api->Run(s1,NULL,n1i,iv,3,n1o,2,ov)); }
  memcpy(st1,st1o,sizeof st1);
  for(int k=0;k<NB;k++){ X[k].r*=mask[k]; X[k].i*=mask[k]; }
  kiss_fftri(ci,X,est); for(int i=0;i<BL;i++) est[i]*=inv_s;
  memcpy(lpbblk,lpbbuf,sizeof lpbblk);
  if(npu_m2()){ const OrtValue*iv[3]={v_est,v_lpb,v_st2}; OrtValue*ov[2]={v_out,v_st2o}; CK(api->Run(s2,NULL,n2i,iv,3,n2o,2,ov)); }
  memcpy(st2,st2o,sizeof st2);
  memmove(outbuf,outbuf+BS,(BL-BS)*sizeof(float)); memset(outbuf+BL-BS,0,BS*sizeof(float));
  for(int i=0;i<BL;i++) outbuf[i]+=outblk[i];
  for(int i=0;i<BS;i++) oq[oq_w++ & (OQ-1)]=outbuf[i];
  return 0; }
// push n samples of mic/ref (16 kHz, [-1,1]) and pop n processed samples
int dtln_process(const float*m,const float*r,float*o,int n){
  int rc=0; if(n<=0) return 0;
  for(int i=0;i<n;i++){ pend_m[npend]=m[i]; pend_r[npend]=r[i];
    if(++npend==BS){ memmove(inbuf,inbuf+BS,(BL-BS)*sizeof(float)); memcpy(inbuf+BL-BS,pend_m,sizeof pend_m);
      memmove(lpbbuf,lpbbuf+BS,(BL-BS)*sizeof(float)); memcpy(lpbbuf+BL-BS,pend_r,sizeof pend_r); npend=0; if(block()) rc=-1; } }
  for(int i=0;i<n;i++) o[i] = (oq_w-oq_r)>0 ? oq[oq_r++ & (OQ-1)] : 0;
  return rc; }

