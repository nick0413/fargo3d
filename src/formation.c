/* Opt-in educational multi-embryo dust sink. Serial 2D only. */
#include "fargo3d.h"
#include "planet_tree.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FORMATION_MAX_EMBRYOS 20
#if FORMATION_MAX_EMBRYOS > MAXEXTRABODIES
#error FORMATION_MAX_EMBRYOS exceeds the MAXEXTRABODIES slots in psys.c
#endif
static int enabled, embryo = -1, persistent, first_embryo, embryo_count;
static real threshold = 1.25, radius = 0.07, rate = 0.5, seed_mass = 0.0;
static FILE *events;
static double gravity_theta = 0.5, gravity_softening = 0.03;
static double gravity_ax[MAX1D/6], gravity_ay[MAX1D/6];
static int gravity_cached, gravity_start_count, gravity_enabled = 1;

/* Formation opts into mutual gravity for all planets; the stock RK direct
   planet-planet force is disabled in this mode to avoid counting it twice. */
int FormationGravityEnabled(void) { return enabled && gravity_enabled; }
static void FormationGravityRefresh(void) {
  double x[MAX1D/6], y[MAX1D/6], mass[MAX1D/6];
  int i, n = Sys->nb;
  if (n == 1) { gravity_ax[0] = gravity_ay[0] = 0.0; gravity_cached=1; return; }
  for (i=0; i<n; i++) { x[i]=Sys->x[i]; y[i]=Sys->y[i]; mass[i]=Sys->mass[i]; }
  if (!planet_tree_accel(n,x,y,mass,G,gravity_theta,gravity_softening,gravity_ax,gravity_ay)) {
    mastererr("FORMATION planet gravity tree failed\n"); prs_exit(1);
  }
  gravity_cached=1;
}
static void FormationGravityKick(real dt, int count) {
  int i;
  for(i=0;i<count;i++) { Sys->vx[i]+=dt*gravity_ax[i]; Sys->vy[i]+=dt*gravity_ay[i]; }
}
void FormationGravityBegin(real dt) {
  if (!FormationGravityEnabled()) return;
  if (!gravity_cached) FormationGravityRefresh();
  gravity_start_count=Sys->nb;
  FormationGravityKick(0.5*dt,gravity_start_count);
}
void FormationGravityEnd(real dt) {
  if (!FormationGravityEnabled()) return;
  FormationGravityRefresh();
  /* Newborns were absent during this interval; they get their first kick next step. */
  FormationGravityKick(0.5*dt,gravity_start_count);
}


void FormationInit(void) {
  const char *e = getenv("FARGO_FORMATION");
  const char *acc = getenv("FARGO_ACCRETION");
  const char *diag = getenv("FARGO_DIAG");
  char path[MAXLINELENGTH];
  if (!e || atoi(e) == 0) return;
#if !defined(CYLINDRICAL) || !defined(X) || !defined(Y) || NFLUIDS != 4
  mastererr("FORMATION requires the four-fluid 2D cylindrical build\n");
  prs_exit(1);
#endif
  if (CPU_Number != 1 || Nz != 1 || !ThereArePlanets || !Sys || Sys->nb < 1 ||
      6 * (Sys->nb + FORMATION_MAX_EMBRYOS) > MAX1D || Restart || Restart_Full ||
      (acc && atoi(acc) != 0) || (diag && atoi(diag) != 0)) {
    mastererr("FORMATION requires serial 2D, an existing planet, no restart and no accretion sink\n");
    prs_exit(1);
  }
  if (Fluids[0]->Fluidtype != GAS || Fluids[1]->Fluidtype != DUST ||
      Fluids[2]->Fluidtype != DUST || Fluids[3]->Fluidtype != DUST) {
    mastererr("FORMATION requires gas followed by three dust fluids\n");
    prs_exit(1);
  }
  if ((e = getenv("FARGO_FORMATION_THRESHOLD"))) threshold = atof(e);
  if ((e = getenv("FARGO_FORMATION_RADIUS"))) radius = atof(e);
  if ((e = getenv("FARGO_FORMATION_RATE"))) rate = atof(e);
  if ((e = getenv("FARGO_FORMATION_SEED"))) seed_mass = atof(e);
  if ((e = getenv("FARGO_FORMATION_GRAVITY"))) gravity_enabled = atoi(e) != 0;
  if ((e = getenv("FARGO_GRAVITY_THETA"))) gravity_theta = atof(e);
  if ((e = getenv("FARGO_GRAVITY_SOFTENING"))) gravity_softening = atof(e);
  if (!isfinite(gravity_theta) || gravity_theta < 0 || gravity_theta > 1 ||
      !isfinite(gravity_softening) || gravity_softening <= 0) {
    mastererr("FORMATION gravity requires 0 <= theta <= 1 and positive softening\n"); prs_exit(1);
  }
  if (!(threshold > 1.0 && radius > 0.0 && rate > 0.0 && seed_mass >= 0.0)) {
    mastererr("FORMATION invalid threshold, radius, rate or seed\n");
    prs_exit(1);
  }
  if (snprintf(path, sizeof(path), "%sformation.dat", OUTPUTDIR) >= (int)sizeof(path) ||
      !(events = fopen(path, "w"))) {
    mastererr("FORMATION cannot open event ledger\n");
    prs_exit(1);
  }
  fprintf(events, "# time event planet dm mass x y dpx dpy dust_before dust_after px_before py_before px_after py_after\n");
  first_embryo = Sys->nb;
  if (gravity_enabled) masterprint("FORMATION mutual Barnes-Hut gravity: theta %.3g, softening %.3g, once per coarse step\n", gravity_theta, gravity_softening);
  enabled = 1;
  masterprint("FORMATION enabled: illustrative dust1 threshold %.3g, radius %.3g, rate %.3g, seed %.3g\n",
              (double)threshold, (double)radius, (double)rate, (double)seed_mass);
  masterprint("FORMATION capacity: %d embryos plus %d configured bodies\n",
              FORMATION_MAX_EMBRYOS, Sys->nb);
}

static void FormationOne(real elapsed) {
  int i, j, k = NGHZ, best_i = -1, best_j = -1;
  real best = threshold, xp, yp, dm = 0.0, dpx = 0.0, dpy = 0.0;
  real *rho, *vphi, *vr, frac, before = 0.0, after = 0.0;
  Field *d, *xv, *yv;
  if (!enabled) return;
  d = Fluids[1]->Density; xv = Fluids[1]->Vx; yv = Fluids[1]->Vy;
  INPUT(d); INPUT(xv); INPUT(yv);
  rho = d->field_cpu; vphi = xv->field_cpu; vr = yv->field_cpu;
  if (embryo < 0) {
    for (j = NGHY; j < Ny + NGHY; j++) {
      real mean = 0.0;
      for (i = NGHX; i < Nx + NGHX; i++) mean += rho[i+j*Pitch_cpu+k*Stride_cpu];
      mean /= Nx;
      if (!(mean > 0.0)) continue;
      for (i = NGHX; i < Nx + NGHX; i++) {
        real phi = xmed(i), r = ymed(j), x = r*cos(phi), y = r*sin(phi);
        real ratio = rho[i+j*Pitch_cpu+k*Stride_cpu] / mean;
        int p, near = 0;
        for (p = 0; p < Sys->nb; p++)
          if (hypot(x-Sys->x[p], y-Sys->y[p]) < 2.0*radius) near = 1;
        if (!near && ratio > best) { best = ratio; best_i = i; best_j = j; }
      }
    }
    if (best_i < 0) { persistent = 0; return; }
    xp = ymed(best_j)*cos(xmed(best_i));
    yp = ymed(best_j)*sin(xmed(best_i));
    if (++persistent < 3) return;
  } else { xp = Sys->x[embryo]; yp = Sys->y[embryo]; }

  frac = 1.0-exp(-rate*elapsed);
  if (seed_mass > 0.0 && embryo < 0) {
    /* Births get an explicit mass instead of a share of the whole capture disc,
       so a planetesimal can start far below one grid cell's dust content.
       Growth keeps using the rate-based fraction below. */
    real mdisc = 0.0, fs;
    for (j = NGHY; j < Ny + NGHY; j++) for (i = NGHX; i < Nx + NGHX; i++) {
      real r = ymed(j), phi = xmed(i), x = r*cos(phi), y = r*sin(phi);
      if ((x-xp)*(x-xp)+(y-yp)*(y-yp) > radius*radius) continue;
      mdisc += rho[i+j*Pitch_cpu+k*Stride_cpu]*Vol(i,j,k);
    }
    if (!(mdisc > 0.0)) return;
    fs = seed_mass/mdisc;
    if (fs > 1.0) fs = 1.0;
    frac = fs;
  }
  for (j = NGHY; j < Ny + NGHY; j++) for (i = NGHX; i < Nx + NGHX; i++)
    before += rho[i+j*Pitch_cpu+k*Stride_cpu]*Vol(i,j,k);
  OUTPUT(d);
  for (j = NGHY; j < Ny + NGHY; j++) for (i = NGHX; i < Nx + NGHX; i++) {
    int idx = i+j*Pitch_cpu+k*Stride_cpu;
    int ip = (i + 1 == Nx + NGHX) ? NGHX : i + 1;
    real r = ymed(j), phi = xmed(i), x = r*cos(phi), y = r*sin(phi);
    real mass, az, radial;
    if ((x-xp)*(x-xp)+(y-yp)*(y-yp) > radius*radius) continue;
    mass = frac * rho[idx] * Vol(i,j,k);
    az = 0.5*(vphi[idx] + vphi[ip+j*Pitch_cpu+k*Stride_cpu]) + OMEGAFRAME*r;
    radial = 0.5*(vr[idx] + vr[idx+Pitch_cpu]);
    dm += mass;
    dpx += mass*(radial*cos(phi)-az*sin(phi));
    dpy += mass*(radial*sin(phi)+az*cos(phi));
    rho[idx] *= 1.0-frac;
  }
  for (j = NGHY; j < Ny + NGHY; j++) for (i = NGHX; i < Nx + NGHX; i++)
    after += rho[i+j*Pitch_cpu+k*Stride_cpu]*Vol(i,j,k);
  if (!(dm > 0.0)) return;
  if (embryo < 0) {
    embryo = Sys->nb++;
    embryo_count++;
    Sys->x[embryo] = xp; Sys->y[embryo] = yp; Sys->z[embryo] = 0.0;
    Sys->vx[embryo] = dpx/dm; Sys->vy[embryo] = dpy/dm; Sys->vz[embryo] = 0.0;
    Sys->mass[embryo] = dm; Sys->acc[embryo] = 0.0;
    Sys->FeelDisk[embryo] = NO; Sys->FeelOthers[embryo] = NO;
    fprintf(events, "%.17g birth %d %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g 0 0 %.17g %.17g\n",
            (double)PhysicalTime, embryo, (double)dm, (double)dm, (double)xp, (double)yp,
            (double)dpx, (double)dpy, (double)before, (double)after,
            (double)(Sys->mass[embryo]*Sys->vx[embryo]), (double)(Sys->mass[embryo]*Sys->vy[embryo]));
    masterprint("FORMATION birth planet %d mass %.8g at t %.8g\n", embryo, (double)dm, (double)PhysicalTime);
  } else {
    real old = Sys->mass[embryo], total = old+dm;
    real oldpx = old*Sys->vx[embryo], oldpy = old*Sys->vy[embryo];
    Sys->vx[embryo] = (old*Sys->vx[embryo]+dpx)/total;
    Sys->vy[embryo] = (old*Sys->vy[embryo]+dpy)/total;
    Sys->mass[embryo] = total;
    fprintf(events, "%.17g growth %d %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
            (double)PhysicalTime, embryo, (double)dm, (double)total, (double)xp, (double)yp,
            (double)dpx, (double)dpy, (double)before, (double)after, (double)oldpx, (double)oldpy,
            (double)(Sys->mass[embryo]*Sys->vx[embryo]), (double)(Sys->mass[embryo]*Sys->vy[embryo]));
  }
  fflush(events);
}

/* Grow each existing embryo, then consider at most one new birth per step.
   Existing bodies are excluded by the same separation test as initial planets. */
void FormationCoarse(real elapsed) {
  int i;
  if (!enabled) return;
  for (i = 0; i < embryo_count; i++) {
    embryo = first_embryo + i;
    FormationOne(elapsed);
  }
  if (embryo_count < FORMATION_MAX_EMBRYOS) {
    embryo = -1;
    FormationOne(elapsed);
  }
}
