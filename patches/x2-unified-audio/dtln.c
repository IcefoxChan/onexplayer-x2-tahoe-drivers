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
static int block(void){
  static const char*n1i[3]={"input_3","input_4","input_5"}, *n1o[2]={"Identity","Identity_1"};
  static const char*n2i[3]={"input_6","input_7","input_8"}, *n2o[2]={"Identity","Identity_1"};
  kiss_fftr(cf,inbuf,X); kiss_fftr(cf,lpbbuf,L); for(int k=0;k<NB;k++){ X[k].r*=fwd_s; X[k].i*=fwd_s; L[k].r*=fwd_s; L[k].i*=fwd_s; }
  for(int k=0;k<NB;k++){ inmag[k]=hypotf(X[k].r,X[k].i); lpbmag[k]=hypotf(L[k].r,L[k].i); }
  { const OrtValue*iv[3]={v_inmag,v_lpbmag,v_st1}; OrtValue*ov[2]={v_mask,v_st1o}; CK(api->Run(s1,NULL,n1i,iv,3,n1o,2,ov)); }
  memcpy(st1,st1o,sizeof st1);
  for(int k=0;k<NB;k++){ X[k].r*=mask[k]; X[k].i*=mask[k]; }
  kiss_fftri(ci,X,est); for(int i=0;i<BL;i++) est[i]*=inv_s;
  memcpy(lpbblk,lpbbuf,sizeof lpbblk);
  { const OrtValue*iv[3]={v_est,v_lpb,v_st2}; OrtValue*ov[2]={v_out,v_st2o}; CK(api->Run(s2,NULL,n2i,iv,3,n2o,2,ov)); }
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

