// dtln-npu-ab: closed-loop A/B of dtln.c on CPU (ORT) vs NPU (--npu), same synthetic 16 kHz stream, real-time pacing,
// optional warm sleep/wake of the NPU every G seconds (exercises the capture gate path). Writes output to a raw f32 file.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/resource.h>
#include <mach/mach_time.h>
int dtln_init(const char*m1,const char*m2); int dtln_process(const float*m,const float*r,float*o,int n);
int dtln_npu_init(const char*b1,const char*b2); void dtln_npu_gate(int on); void dtln_npu_stats(char*b,int n);
static double cpu_s(void){ struct rusage u; getrusage(RUSAGE_SELF,&u); return u.ru_utime.tv_sec+u.ru_stime.tv_sec+(u.ru_utime.tv_usec+u.ru_stime.tv_usec)/1e6; }
int main(int argc,char**argv){
  int npu=argc>1&&!strcmp(argv[1],"npu"); int secs=argc>2?atoi(argv[2]):10; const char*outp=argc>3?argv[3]:"/tmp/ab.f32"; int G=argc>4?atoi(argv[4]):0; int realtime=argc>5?atoi(argv[5]):1;
  if(dtln_init("/usr/local/share/x2audio/dtln_aec_128_1.onnx","/usr/local/share/x2audio/dtln_aec_128_2.onnx")) return 1;
  if(npu && dtln_npu_init(getenv("B1")?getenv("B1"):"/usr/local/share/x2audio/dtln_aec_128_1_5010.blob",getenv("B2")?getenv("B2"):"/usr/local/share/x2audio/dtln_aec_128_2_5010.blob")) fprintf(stderr,"npu init failed -> CPU\n");
  FILE*fo=fopen(outp,"wb"); float m[160],r[160],o[160]; unsigned s=1; struct timespec ts={0,10000000};
  mach_timebase_info_data_t tb; mach_timebase_info(&tb); uint64_t tot=0,mx=0; double c0=cpu_s(); struct timespec w0,w1; clock_gettime(CLOCK_MONOTONIC,&w0);
  for(int k=0;k<secs*100;k++){
    if(G && k>0 && k%(G*100)==0){ dtln_npu_gate(0); nanosleep(&(struct timespec){0,50000000},0); dtln_npu_gate(1); }
    for(int i=0;i<160;i++){ s=s*1103515245+12345; float n=((s>>16)&0x7fff)/32768.f-0.5f; double t=(k*160+i)/16000.0; r[i]=0.08*sin(2*M_PI*440*t)*(0.5+0.5*sin(2*M_PI*0.7*t))+0.02*n; m[i]=0.05*sin(2*M_PI*220*t)*(1+0.5*sin(2*M_PI*3*t))+0.3*r[i]+0.01*n; }
    uint64_t a=mach_absolute_time(); dtln_process(m,r,o,160); uint64_t d=(mach_absolute_time()-a)*tb.numer/tb.denom; tot+=d; if(d>mx) mx=d;
    fwrite(o,4,160,fo); if(realtime) nanosleep(&ts,0); }
  clock_gettime(CLOCK_MONOTONIC,&w1); double wall=(w1.tv_sec-w0.tv_sec)+(w1.tv_nsec-w0.tv_nsec)/1e9; fclose(fo);
  char nb[200]="npu=off"; if(npu) dtln_npu_stats(nb,sizeof nb);
  printf("%s: %d s, dtln_process avg %.1f us per 10 ms chunk, max %.1f us, process CPU %.2f%% of a core | %s\n",npu?"NPU":"CPU",secs,tot/1e3/(secs*100),mx/1e3,100*(cpu_s()-c0)/wall,nb);
  return 0; }
