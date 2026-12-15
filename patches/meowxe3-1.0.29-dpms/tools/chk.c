#include <ApplicationServices/ApplicationServices.h>
int main(){CGEventRef e=CGEventCreate(NULL);CGPoint p=CGEventGetLocation(e);printf("cursor %.0f,%.0f\n",p.x,p.y);return 0;}
