#include <ApplicationServices/ApplicationServices.h>
#include <math.h>
#include <unistd.h>
#include <stdlib.h>
int main(int c,char**v){double secs=c>1?atof(v[1]):10;CGRect b=CGDisplayBounds(CGMainDisplayID());
double cx=b.size.width/2,cy=b.size.height*0.35,r=b.size.height*0.2;long n=(long)(secs*120);
for(long i=0;i<n;i++){double a=i*0.05;CGWarpMouseCursorPosition(CGPointMake(cx+r*cos(a),cy+r*sin(a)));usleep(8333);}
CGWarpMouseCursorPosition(CGPointMake(cx,b.size.height*0.9));printf("warps %ld bounds %.0fx%.0f\n",n,b.size.width,b.size.height);return 0;}
