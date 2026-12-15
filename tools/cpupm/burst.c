#include <stdio.h>
#include <stdlib.h>
#include <mach/mach_time.h>
#include <unistd.h>
// burst N: 600 frames at 120 Hz, each runs N iterations of a dependent integer loop; prints work time median/p90/p99 (us)
static int cmp(const void*a,const void*b){double x=*(double*)a,y=*(double*)b;return x<y?-1:x>y;}
int main(int c,char**v){ long n=c>1?atol(v[1]):2000000; mach_timebase_info_data_t tb; mach_timebase_info(&tb);
 double d[600]; volatile unsigned long x=1; uint64_t next=mach_absolute_time();
 for(int i=0;i<600;i++){ uint64_t t0=mach_absolute_time(); for(long k=0;k<n;k++) x=x*6364136223846793005UL+1442695040888963407UL;
  uint64_t t1=mach_absolute_time(); d[i]=(double)(t1-t0)*tb.numer/tb.denom/1000.0;
  next+=8333333ULL*tb.denom/tb.numer; uint64_t now=mach_absolute_time(); if(next>now) mach_wait_until(next); else next=now; }
 qsort(d,600,sizeof(double),cmp); printf("work us med %.0f p90 %.0f p99 %.0f\n",d[300],d[540],d[594]); return 0; }
