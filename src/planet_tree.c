#include "planet_tree.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Each leaf holds a linked bucket; the depth cap also handles coincident points. */
typedef struct { double x,y,half,mass,mx,my; int child[4], head; } Node;
typedef struct { Node *node; int used, cap, *next; const double *x,*y,*m; } Tree;
static int node_new(Tree *t, double x, double y, double half) {
  int i, id;
  if (t->used == t->cap) {
    int cap = t->cap ? t->cap * 2 : 32;
    Node *p = realloc(t->node, (size_t)cap * sizeof(*p));
    if (!p) return -1;
    t->node=p; t->cap=cap;
  }
  id=t->used++; t->node[id]=(Node){.x=x,.y=y,.half=half,.head=-1};
  for (i=0;i<4;i++) t->node[id].child[i]=-1;
  return id;
}
static int quadrant(const Node *p, double x, double y) {
  return (x >= p->x) + 2*(y >= p->y);
}
static int insert(Tree *t, int id, int body, int depth) {
  Node *p=&t->node[id];
  int old, q, child;
  if (p->child[0] < 0 && (p->head < 0 || depth >= 32 || p->half <= 1e-15)) {
    t->next[body]=p->head; p->head=body; return 1;
  }
  if (p->child[0] < 0) {
    double x=p->x,y=p->y,h=p->half*0.5;
    old=p->head; p->head=-1;
    for (q=0;q<4;q++) {
      child=node_new(t,x+(q&1?h:-h),y+(q&2?h:-h),h);
      if (child<0) return 0;
      t->node[id].child[q]=child;
    }
    while (old>=0) { int next=t->next[old]; if (!insert(t,id,old,depth)) return 0; old=next; }
  }
  q=quadrant(&t->node[id],t->x[body],t->y[body]);
  return insert(t,t->node[id].child[q],body,depth+1);
}
static void aggregate(Tree *t, int id) {
  Node *p=&t->node[id]; int j;
  if (p->child[0]<0) {
    for(j=p->head;j>=0;j=t->next[j]) {
      p->mass+=t->m[j]; p->mx+=t->m[j]*t->x[j]; p->my+=t->m[j]*t->y[j];
    }
  } else for(j=0;j<4;j++) {
    Node *c; aggregate(t,p->child[j]); c=&t->node[p->child[j]];
    p->mass+=c->mass; p->mx+=c->mass*c->mx; p->my+=c->mass*c->my;
  }
  if(p->mass>0) { p->mx/=p->mass; p->my/=p->mass; }
}
static void force(const Tree *t,int id,int target,double g,double theta,double eps2,
                   double boost,double boost_range,double boost_maxmass,
                   double *ax,double *ay) {
  const Node *p=&t->node[id]; double dx,dy,r2,coef; int j;
  if (!(p->mass>0)) return;
  if (p->child[0]<0) {
    for (j=p->head;j>=0;j=t->next[j]) if(j!=target) {
      dx=t->x[j]-t->x[target]; dy=t->y[j]-t->y[target]; r2=dx*dx+dy*dy+eps2;
      if (r2>0) {
        double mul = 1.0;
        /* Encounter booster: only between two light bodies, only inside the
           range, tapering smoothly to 1 at the range so the force stays
           continuous. Same multiplier in both directions. */
        if (boost > 1.0 && t->m[j] <= boost_maxmass && t->m[target] <= boost_maxmass) {
          double rtrue = sqrt(dx*dx+dy*dy);
          if (rtrue < boost_range) {
            double w = 1.0 - rtrue/boost_range;
            mul = 1.0 + (boost - 1.0)*w*w;
          }
        }
        coef=mul*g*t->m[j]/(r2*sqrt(r2)); *ax+=coef*dx; *ay+=coef*dy;
      }
    }
    return;
  }
  dx=p->mx-t->x[target]; dy=p->my-t->y[target]; r2=dx*dx+dy*dy;
  /* Never approximate a cell that contains the target, including its boundaries. */
  /* A cell inside the boost zone is never approximated: the boost applies to
     individual pairs, so the tree must reach the leaves there. */
  if ((fabs(t->x[target]-p->x)>p->half || fabs(t->y[target]-p->y)>p->half) &&
      4*p->half*p->half < theta*theta*r2 &&
      !(boost > 1.0 && r2 < (boost_range+1.5*p->half)*(boost_range+1.5*p->half))) {
    r2+=eps2; coef=g*p->mass/(r2*sqrt(r2)); *ax+=coef*dx; *ay+=coef*dy;
  } else for(j=0;j<4;j++)
    force(t,p->child[j],target,g,theta,eps2,boost,boost_range,boost_maxmass,ax,ay);
}
int planet_tree_accel(int n,const double *x,const double *y,const double *mass,
                      double g,double theta,double softening,
                      double boost,double boost_range,double boost_maxmass,
                      double *ax,double *ay) {
  Tree t={0}; double minx,maxx,miny,maxy,half; int i,ok=0;
  if(n<0 || theta<0 || softening<0) return 0;
  if(n==0) return 1;
  minx=maxx=x[0]; miny=maxy=y[0];
  for(i=0;i<n;i++) {
    if(!isfinite(x[i]) || !isfinite(y[i]) || !isfinite(mass[i]) || mass[i]<0) return 0;
    minx=fmin(minx,x[i]); maxx=fmax(maxx,x[i]); miny=fmin(miny,y[i]); maxy=fmax(maxy,y[i]);
    ax[i]=ay[i]=0;
  }
  t.x=x;t.y=y;t.m=mass;t.next=malloc((size_t)n*sizeof(*t.next)); if(!t.next) return 0;
  half=fmax(fmax(maxx-minx,maxy-miny)*0.500000001,1e-12);
  if(node_new(&t,0.5*(minx+maxx),0.5*(miny+maxy),half)<0) goto done;
  for(i=0;i<n;i++) if(!insert(&t,0,i,0)) goto done;
  aggregate(&t,0);
  for(i=0;i<n;i++)
    force(&t,0,i,g,theta,softening*softening,boost,boost_range,boost_maxmass,&ax[i],&ay[i]);
  ok=1;
done: free(t.next); free(t.node); return ok;
}
