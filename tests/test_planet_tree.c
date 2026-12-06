/* gcc -O2 -std=c11 -Isrc tests/test_planet_tree.c src/planet_tree.c -lm -o /tmp/test-planet-tree */
#include "planet_tree.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
  enum {N=512};
  double x[N],y[N],m[N],ax[N],ay[N],exactx[N],exacty[N],sum=0,err=0;
  int i,j; const double eps=0.03;
  srand(7341);
  for(i=0;i<N;i++) {
    x[i]=2.0*rand()/RAND_MAX-1; y[i]=2.0*rand()/RAND_MAX-1;
    m[i]=1e-5*(0.1+rand()/(double)RAND_MAX);
    exactx[i]=exacty[i]=0;
  }
  for(i=0;i<N;i++) for(j=0;j<N;j++) if(i!=j) {
    double dx=x[j]-x[i],dy=y[j]-y[i],r2=dx*dx+dy*dy+eps*eps;
    double c=m[j]/(r2*sqrt(r2)); exactx[i]+=c*dx; exacty[i]+=c*dy;
  }
  assert(planet_tree_accel(N,x,y,m,1,0,eps,1.0,0.0,0.0,ax,ay));
  for(i=0;i<N;i++) assert(hypot(ax[i]-exactx[i],ay[i]-exacty[i])<1e-12);
  assert(planet_tree_accel(N,x,y,m,1,0.5,eps,1.0,0.0,0.0,ax,ay));
  for(i=0;i<N;i++) { err+=pow(ax[i]-exactx[i],2)+pow(ay[i]-exacty[i],2); sum+=pow(exactx[i],2)+pow(exacty[i],2); }
  printf("Barnes-Hut RMS relative force error: %.4g\n",sqrt(err/sum));
  assert(sqrt(err/sum)<0.015);
  x[0]=x[1]=0; y[0]=y[1]=0;
  assert(planet_tree_accel(2,x,y,m,1,0.5,eps,1.0,0.0,0.0,ax,ay));
  assert(ax[0]==0 && ay[0]==0 && ax[1]==0 && ay[1]==0);
  x[1]=1; m[0]=2; m[1]=3;
  assert(planet_tree_accel(2,x,y,m,1,0.5,eps,1.0,0.0,0.0,ax,ay));
  assert(ax[0]>0 && ax[1]<0 && fabs(m[0]*ax[0]+m[1]*ax[1])<1e-12);
  puts("PASS: direct reference, approximate forces, coincident and mutual pairs");
}
