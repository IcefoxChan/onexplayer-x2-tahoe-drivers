// dtln-cpu-bench: CPU (ONNX Runtime) DTLN-aec cost baseline, same chunking as x2-mic-denoise (160 samples @16k per 10 ms)
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include <sys/resource.h>
#include <mach/mach_time.h>
int dtln_init(const char*m1,const char*m2); int dtln_process(const float*m,const float*r,float*o,int n);
static double cpu_s(void){ struct rusage u; getrusage(RUSAGE_SELF,&u); return u.ru_utime.tv_sec+u.ru_stime.tv_sec+(u.ru_utime.tv_usec+u.ru_stime.tv_usec)/1e6; }
int main(int argc,char**argv){
  if(dtln_init("/usr/local/share/x2audio/dtln_aec_128_1.onnx","/usr/local/share/x2audio/dtln_aec_128_2.onnx")) return 1;
  int secs=argc>1?atoi(argv[1]):10; float m[160],r[160],o[160]; unsigned s=1;
  struct timespec ts={0,10000000}; double c0=cpu_s(); uint64_t tot=0,mx=0; mach_timebase_info_data_t tb; mach_timebase_info(&tb);
  struct timespec w0,w1; clock_gettime(CLOCK_MONOTONIC,&w0);
  for(int k=0;k<secs*100;k++){ for(int i=0;i<160;i++){ s=s*1103515245+12345; float n=((s>>16)&0x7fff)/32768.f-0.5f; double t=(k*160+i)/16000.0; r[i]=0.08*sin(2*M_PI*440*t)+0.02*n; m[i]=0.05*sin(2*M_PI*220*t)+0.3*r[i]+0.01*n; }
    uint64_t a=mach_absolute_time(); dtln_process(m,r,o,160); uint64_t d=(mach_absolute_time()-a)*tb.numer/tb.denom; tot+=d; if(d>mx) mx=d; nanosleep(&ts,0); }
  clock_gettime(CLOCK_MONOTONIC,&w1); double wall=(w1.tv_sec-w0.tv_sec)+(w1.tv_nsec-w0.tv_nsec)/1e9;
  printf("cpu-dtln: %d s audio, compute avg %.1f us per 10 ms chunk (%.1f us per 8 ms hop), max %.1f us, process CPU %.2f%% of a core\n",secs,tot/1e3/(secs*100),tot/1e3/(secs*125.0),mx/1e3,100*(cpu_s()-c0)/wall);
  return 0; }
