#include <stdio.h>
#include <stdlib.h>
#include <math.h>
int main(int c,char**v){ FILE*a=fopen(v[1],"rb"),*b=fopen(v[2],"rb"); double se=0,sr=0,mx=0; float x,y; long n=0; while(fread(&x,4,1,a)==1&&fread(&y,4,1,b)==1){ double d=x-y; se+=d*d; sr+=(double)x*x; if(fabs(d)>mx) mx=fabs(d); n++; }
 printf("closed-loop CPU vs NPU output: %ld samples, rms %.3g, maxabs diff %.3g, SNR %.1f dB\n",n,sqrt(sr/n),mx,10*log10(sr/(se+1e-30))); return 0; }
