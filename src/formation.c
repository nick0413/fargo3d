/* Opt-in educational multi-embryo dust sink. Serial 2D only. */
#include "fargo3d.h"
#include "planet_tree.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FORMATION_MAX_EMBRYOS 120
#if FORMATION_MAX_EMBRYOS > MAXEXTRABODIES
#error FORMATION_MAX_EMBRYOS exceeds the MAXEXTRABODIES slots in psys.c
#endif
static int enabled, persistent, configured_bodies;
/* The cap is on bodies ALIVE, not on bodies ever born: a merge frees a slot
   and the disc can seed a replacement (Nicolas, 2026-12-02). */
static real threshold = 1.25, radius = 0.07, rate = 0.5, seed_mass = 0.0;
/* gather law: dm = sweep * Sigma * r_cap * dt, linear in the capture radius */
/* Capture disc = RHILL_FACTOR x the body's Hill radius, and the body removes
   GATHER_FRAC of everything inside it per coarse step. Together these make
   dm proportional to r^2, hence dm/dt ~ m^(2/3): still a diminishing return
   on added mass, but twice as steep as the old linear-in-r law, so a body
   that pulls ahead keeps pulling ahead fast enough to become a giant. */
static real rhill_factor = 2.0, gather_frac = 0.05;
static real m_reference = 1.0e-3, r_max_cap = 0.0;
static real cell_dr = 0.0, cell_dphi = 0.0;
/* cos/sin of every azimuth index, computed once: the gather loops touch
   millions of cells per step and libm trig dominated the CPU time. */
static real *cell_cs = NULL, *cell_sn = NULL;
/* non-physical encounter booster: gravity between two light bodies inside
   boost_range is multiplied by up to boost */
/* Nicolas 2026-12-02: make the small-body encounter boost bite. K applies to
   pairs both below maxmass, which now reaches Saturn so a growing giant does
   not lose the boost while it is still accreting. */
static real boost = 10.0, boost_range = 0.06, boost_maxmass = 3.0e-4;
static int probe_sites = 0;   /* FARGO_FORMATION_PROBE=1 prints the birth-cell ratios */
/* merge rule: two bodies closer than merge_radius become one. merge_vmax is a
   speed guard in code units; 0 means no speed limit at all, because a
   collision is a geometric event, not a gravitationally bound one. */
static int  merge_enabled = 1;
static real merge_radius = 2.0e-3, merge_vmax = 0.0;
/* gas drag on planetesimals: tau in code time, 0 = off */
static real drag_time = 0.0, drag_maxmass = 1.0e-4;
static real *gas_vx = NULL, *gas_vy = NULL;   /* fetched once per coarse step */
/* timing probe: answers 'how much of the step is the CPU code' */
static double t_gather = 0.0, t_merge = 0.0, t_birth = 0.0;
static long   t_steps = 0;
static double NowSec(void) {
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + 1e-9*(double)ts.tv_nsec;
}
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
  if (!planet_tree_accel(n,x,y,mass,G,gravity_theta,gravity_softening,
                         boost,boost_range,boost_maxmass,gravity_ax,gravity_ay)) {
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
  if ((e = getenv("FARGO_FORMATION_RHILL"))) rhill_factor = atof(e);
  if ((e = getenv("FARGO_FORMATION_FRAC"))) gather_frac = atof(e);
  if ((e = getenv("FARGO_FORMATION_MREF"))) m_reference = atof(e);
  if ((e = getenv("FARGO_FORMATION_RMAX"))) r_max_cap = atof(e);
  if ((e = getenv("FARGO_GRAVITY_BOOST"))) boost = atof(e);
  if ((e = getenv("FARGO_GRAVITY_BOOST_RANGE"))) boost_range = atof(e);
  if ((e = getenv("FARGO_GRAVITY_BOOST_MAXMASS"))) boost_maxmass = atof(e);
  if ((e = getenv("FARGO_FORMATION_MERGE"))) merge_enabled = atoi(e) != 0;
  if ((e = getenv("FARGO_FORMATION_MERGE_RADIUS"))) merge_radius = atof(e);
  if ((e = getenv("FARGO_FORMATION_MERGE_VMAX"))) merge_vmax = atof(e);
  if ((e = getenv("FARGO_FORMATION_DRAG"))) drag_time = atof(e);
  if ((e = getenv("FARGO_FORMATION_DRAG_MAXMASS"))) drag_maxmass = atof(e);
  if ((e = getenv("FARGO_FORMATION_PROBE"))) probe_sites = atoi(e) != 0;
  if ((e = getenv("FARGO_FORMATION_GRAVITY"))) gravity_enabled = atoi(e) != 0;
  if ((e = getenv("FARGO_GRAVITY_THETA"))) gravity_theta = atof(e);
  if ((e = getenv("FARGO_GRAVITY_SOFTENING"))) gravity_softening = atof(e);
  if (!isfinite(gravity_theta) || gravity_theta < 0 || gravity_theta > 1 ||
      !isfinite(gravity_softening) || gravity_softening <= 0) {
    mastererr("FORMATION gravity requires 0 <= theta <= 1 and positive softening\n"); prs_exit(1);
  }
  cell_dr = ymed(NGHY+1) - ymed(NGHY);
  cell_dphi = xmed(NGHX+1) - xmed(NGHX);
  {
    int ia, na = Nx + 2*NGHX;
    cell_cs = (real*)malloc(sizeof(real)*na);
    cell_sn = (real*)malloc(sizeof(real)*na);
    if (!cell_cs || !cell_sn) { mastererr("FORMATION cannot allocate trig table\n"); prs_exit(1); }
    for (ia = 0; ia < na; ia++) { cell_cs[ia] = (real)cos((double)xmed(ia)); cell_sn[ia] = (real)sin((double)xmed(ia)); }
  }
  if (!(r_max_cap > 0.0)) r_max_cap = 2.0*radius;
  if (!(threshold > 1.0 && radius > 0.0 && rate > 0.0 && seed_mass >= 0.0 &&
        rhill_factor > 0.0 && gather_frac > 0.0 && gather_frac <= 1.0 &&
        m_reference > 0.0 && r_max_cap > cell_dr &&
        boost >= 1.0 && boost_range > 0.0 && boost_maxmass > 0.0 &&
        merge_radius > 0.0 && merge_vmax >= 0.0 && drag_time >= 0.0 && drag_maxmass > 0.0)) {
    mastererr("FORMATION invalid threshold, radius, rate, seed, sweep or boost\n");
    prs_exit(1);
  }
  if (snprintf(path, sizeof(path), "%sformation.dat", OUTPUTDIR) >= (int)sizeof(path) ||
      !(events = fopen(path, "w"))) {
    mastererr("FORMATION cannot open event ledger\n");
    prs_exit(1);
  }
  fprintf(events, "# time event planet dm mass x y dpx dpy dust_before dust_after px_before py_before px_after py_after\n");
  if (gravity_enabled) masterprint("FORMATION mutual Barnes-Hut gravity: theta %.3g, softening %.3g, once per coarse step\n", gravity_theta, gravity_softening);
  if (boost > 1.0) masterprint("FORMATION encounter boost: x%.4g for pairs closer than %.4g with both masses <= %.3g\n",
                               (double)boost, (double)boost_range, (double)boost_maxmass);
  configured_bodies = Sys->nb;
  enabled = 1;
  masterprint("FORMATION enabled: illustrative dust1 threshold %.3g, radius %.3g, rate %.3g, seed %.3g\n",
              (double)threshold, (double)radius, (double)rate, (double)seed_mass);
  masterprint("FORMATION gather: every body takes %.3g of its capture disc per step, "
              "r = %.3g x Hill radius, capped at %.4g (cell %.5g)\n",
              (double)gather_frac, (double)rhill_factor,
              (double)r_max_cap, (double)cell_dr);
  if (drag_time > 0.0) masterprint("FORMATION drag: tau %.4g * (m/%.3g)^(1/3) for bodies <= %.3g\n",
                                   (double)drag_time, (double)m_reference, (double)drag_maxmass);
  if (merge_enabled) masterprint("FORMATION merge: bodies closer than %.4g become one, %s\n",
                                  (double)merge_radius,
                                  merge_vmax > 0.0 ? "speed guard on" : "no speed limit");
  masterprint("FORMATION capacity: up to %d planetesimals alive at once, plus %d configured bodies\n",
              FORMATION_MAX_EMBRYOS, configured_bodies);
}

/* ---- cell / disc overlap --------------------------------------------------
   A grid cell is a sector of the cylindrical grid. Locally it is a rectangle,
   r*dphi wide azimuthally and dr deep radially, so the part of it lying inside
   the capture disc is a rectangle-disc intersection. Counting whole cells
   instead made the gathered mass flat below one cell; this keeps it
   proportional to r^2, and therefore the gathered mass proportional to r, all
   the way down to a radius far smaller than a cell. */

static double QuadArea(double qx, double qy, double qr) {
  double chord;
  if (qx <= 0.0 || qy <= 0.0) return 0.0;
  if (qx*qx + qy*qy <= qr*qr) return qx*qy;
  if (qx >= qr && qy >= qr) return 0.25*3.14159265358979323846*qr*qr;
  if (qx >= qr) return 0.5*(qy*sqrt(qr*qr - qy*qy) + qr*qr*asin(qy/qr));
  if (qy >= qr) return 0.5*(qx*sqrt(qr*qr - qx*qx) + qr*qr*asin(qx/qr));
  chord = sqrt(qr*qr - qy*qy);
  return 0.5*qy*chord + 0.5*qx*sqrt(qr*qr - qx*qx)
       + 0.5*qr*qr*asin(qx/qr) - 0.5*qr*qr*acos(qy/qr);
}
static double QuadSigned(double qx, double qy, double qr) {
  double qs = (qx < 0.0 ? -1.0 : 1.0) * (qy < 0.0 ? -1.0 : 1.0);
  return qs * QuadArea(fabs(qx), fabs(qy), qr);
}
/* area of the rectangle [dx-a, dx+a] x [dy-b, dy+b] inside the disc of radius rd */
static double DiscRectArea(double dx, double dy, double ha, double hb, double rd) {
  return QuadSigned(dx + ha, dy + hb, rd) - QuadSigned(dx - ha, dy + hb, rd)
       - QuadSigned(dx + ha, dy - hb, rd) + QuadSigned(dx - ha, dy - hb, rd);
}
/* fraction of one cell inside the disc. ru is the cell centre's offset from the
   body along the local radial axis, rv along the local azimuthal axis; ha is the
   azimuthal half-width, hb the radial half-width. */
static real CellShare(real ru, real rv, real ha, real hb, real rd) {
  double area, full = 4.0*(double)ha*(double)hb;
  double hd = sqrt((double)(ha*ha + hb*hb)), d = sqrt((double)(ru*ru + rv*rv));
  if (!(rd > 0.0) || !(ha > 0.0) || !(hb > 0.0)) return 0.0;
  if (d > rd + hd) return 0.0;
  if (d + hd <= rd) return 1.0;
  area = DiscRectArea((double)ru, (double)rv, (double)hb, (double)ha, (double)rd);
  if (!(area > 0.0)) return 0.0;
  if (area > full) area = full;
  return (real)(area/full);
}

/* Capture radius from the body's own mass: r = radius * (m/m_reference)^(1/3).
   radius is the old fixed value, now assigned to a body of m_reference (a
   Jupiter mass). No lower floor: the overlap weighting makes a sub-cell disc
   meaningful, so a Vesta keeps a Vesta-sized reach. Capped above. */
static real CaptureRadius(real m, real a) {
  real r;
  if (!(m > 0.0) || !(a > 0.0)) return 0.0;
  /* Hill radius: r_H = a (m / 3M*)^(1/3). Scaling with the orbital radius as well
     as the mass is what the old fixed 0.07 did not do. */
  r = rhill_factor * a * (real)pow((double)(m / (3.0*MSTAR)), 1.0 / 3.0);
  /* RESOLUTION FLOOR. A seed mass has a Hill radius of 3.5e-4, twenty times smaller
     than a cell, and a disc that small holds 0.6% of one cell: measured growth with
     no floor was 2.3e-8 Msun over 60 orbits, i.e. nothing. One cell is the smallest
     reach the grid can honour, so it is the floor. */
  if (r < cell_dr) r = cell_dr;
  if (r > r_max_cap) r = r_max_cap;
  return r;
}

/* Offset of cell (i,j) from (xp,yp) in the cell's own radial/azimuthal frame,
   plus that cell's half-widths. */
static void CellFrame(int i, int j, real xp, real yp, real *u, real *v,
                      real *a, real *b) {
  real r = ymed(j), phi = xmed(i), cc = cos(phi), ss = sin(phi);
  real ox = r*cc - xp, oy = r*ss - yp;
  *u =  ox*cc + oy*ss;
  *v = -ox*ss + oy*cc;
  *a = 0.5*r*cell_dphi;
  *b = 0.5*cell_dr;
}

/* ---- capture window ------------------------------------------------------
   Only cells whose centre is within one cell diagonal of the capture disc can
   contribute, so every pass walks a box around the body instead of the whole
   grid. With 121 bodies that is three hundred thousand cell visits per coarse
   step instead of eighteen million, which is why the CPU used to sit at 100%
   on one core while the GPU waited. */

static int WindowRadialFirst(real rbody, real R) {
  int j = NGHY + (int)floor((double)((rbody - R - cell_dr - ymed(NGHY))/cell_dr));
  return j < NGHY ? NGHY : j;
}
static int WindowRadialLast(real rbody, real R) {
  int j = NGHY + (int)ceil((double)((rbody + R + cell_dr - ymed(NGHY))/cell_dr));
  return j > Ny + NGHY - 1 ? Ny + NGHY - 1 : j;
}
static int WindowAzimuthBase(real xp, real yp) {
  real phib = (real)atan2((double)yp, (double)xp);
  return (int)floor((double)((phib - xmed(NGHX))/cell_dphi) + 0.5);
}
static int WindowAzimuthHalf(int j, real R) {
  real width = ymed(j)*cell_dphi;
  int dj = (int)((R + 0.5*width)/width) + 2;
  return dj > Nx/2 ? Nx/2 : dj;
}

/* Mass of fluid 1 inside the disc of radius R around (xp,yp). */
static real DiscMass(real *rho, int k, real xp, real yp, real R) {
  int j, q, j1, j2, ibase;
  real total = 0.0, rbody = (real)hypot((double)xp, (double)yp);
  if (!(R > 0.0)) return 0.0;
  j1 = WindowRadialFirst(rbody, R); j2 = WindowRadialLast(rbody, R);
  ibase = WindowAzimuthBase(xp, yp);
  for (j = j1; j <= j2; j++) {
    int dj = WindowAzimuthHalf(j, R);
    real r = ymed(j), ha = 0.5*r*cell_dphi, hb = 0.5*cell_dr;
    for (q = -dj; q <= dj; q++) {
      int i = NGHX + (((ibase + q) % Nx) + Nx) % Nx;
      real c = cell_cs[i], sn = cell_sn[i];
      real ox = r*c - xp, oy = r*sn - yp;
      real ru = ox*c + oy*sn, rv = -ox*sn + oy*c;
      real share = CellShare(ru, rv, ha, hb, R);
      if (share > 0.0) total += rho[i+j*Pitch_cpu+k*Stride_cpu]*share*Vol(i,j,k);
    }
  }
  return total;
}

/* Gather dust for ONE body. Planet 0 is included: every body eats.
   The body removes the same fraction of every cell inside its capture disc,
   and that fraction is sweep*dt/(PI*r), so the gathered mass per step is
   dm = sweep * Sigma_local * r * dt -- linear in the capture radius. With
   r ~ m^(1/3) this gives dm/dt ~ m^(1/3): each unit of added mass buys less
   capture than the last, and m grows like t^1.5 rather than exponentially. */
static void FormationGather(int body, real dt) {
  int i, j, q, k = NGHZ, j1, j2, ibase;
  real *rho, *vphi, *vr, frac, xp, yp, rcap, mdisc = 0.0;
  real dm = 0.0, dpx = 0.0, dpy = 0.0, before = 0.0, after = 0.0;
  real mass = Sys->mass[body], old, total, oldpx, oldpy, rbody;
  Field *fd, *fx, *fy;
  if (!enabled || !(mass > 0.0)) return;
  /* The fields were fetched once for the whole step by FormationCoarse.
     Fetching them here cost a full device-to-host copy per body per step,
     because Input_CPU re-copies while fresh_cpu is NO and only the density
     was ever marked as written. */
  fd = Fluids[1]->Density; fx = Fluids[1]->Vx; fy = Fluids[1]->Vy;
  rho = fd->field_cpu; vphi = fx->field_cpu; vr = fy->field_cpu;
  xp = Sys->x[body]; yp = Sys->y[body];
  rbody = (real)hypot((double)xp, (double)yp);   /* BEFORE the radius, which needs it */
  rcap = CaptureRadius(mass, rbody);
  if (!(rcap > 0.0)) return;
  j1 = WindowRadialFirst(rbody, rcap); j2 = WindowRadialLast(rbody, rcap);
  ibase = WindowAzimuthBase(xp, yp);

  /* pass 1: dust in the window, and the part of it inside the disc */
  for (j = j1; j <= j2; j++) {
    int dj = WindowAzimuthHalf(j, rcap);
    real r = ymed(j), ha = 0.5*r*cell_dphi, hb = 0.5*cell_dr;
    for (q = -dj; q <= dj; q++) {
      real c, sn, ox, oy, ru, rv, share, cell;
      i = NGHX + (((ibase + q) % Nx) + Nx) % Nx;
      c = cell_cs[i]; sn = cell_sn[i];
      ox = r*c - xp; oy = r*sn - yp;
      ru = ox*c + oy*sn; rv = -ox*sn + oy*c;
      share = CellShare(ru, rv, ha, hb, rcap);
      cell = rho[i+j*Pitch_cpu+k*Stride_cpu]*Vol(i,j,k);
      before += cell;
      if (share > 0.0) mdisc += cell*share;
    }
  }
  if (!(mdisc > 0.0)) return;
  frac = gather_frac;              /* per coarse step, independent of the radius */
  (void)dt;
  if (frac > 1.0) frac = 1.0;
  if (!(frac > 0.0)) return;

  /* pass 2: remove that fraction of each cell's share of the disc */
  for (j = j1; j <= j2; j++) {
    int dj = WindowAzimuthHalf(j, rcap);
    real r = ymed(j), ha = 0.5*r*cell_dphi, hb = 0.5*cell_dr;
    for (q = -dj; q <= dj; q++) {
      int idx, ip;
      real c, sn, ox, oy, ru, rv, share, cm, az, radial;
      i = NGHX + (((ibase + q) % Nx) + Nx) % Nx;
      idx = i+j*Pitch_cpu+k*Stride_cpu;
      c = cell_cs[i]; sn = cell_sn[i];
      ox = r*c - xp; oy = r*sn - yp;
      ru = ox*c + oy*sn; rv = -ox*sn + oy*c;
      share = CellShare(ru, rv, ha, hb, rcap);
      if (!(share > 0.0)) continue;
      cm = frac*rho[idx]*share*Vol(i,j,k);
      if (!(cm > 0.0)) continue;
      ip = (i + 1 == Nx + NGHX) ? NGHX : i + 1;
      az = 0.5*(vphi[idx] + vphi[ip+j*Pitch_cpu+k*Stride_cpu]) + OMEGAFRAME*r;
      radial = 0.5*(vr[idx] + vr[idx+Pitch_cpu]);
      dm += cm;
      dpx += cm*(radial*c - az*sn);
      dpy += cm*(radial*sn + az*c);
      rho[idx] *= 1.0-frac*share;
    }
  }

  /* pass 3: what is left in the same window */
  for (j = j1; j <= j2; j++) {
    int dj = WindowAzimuthHalf(j, rcap);
    for (q = -dj; q <= dj; q++) {
      i = NGHX + (((ibase + q) % Nx) + Nx) % Nx;
      after += rho[i+j*Pitch_cpu+k*Stride_cpu]*Vol(i,j,k);
    }
  }
  if (!(dm > 0.0)) return;
  old = Sys->mass[body]; total = old+dm;
  oldpx = old*Sys->vx[body]; oldpy = old*Sys->vy[body];
  Sys->vx[body] = (old*Sys->vx[body]+dpx)/total;
  Sys->vy[body] = (old*Sys->vy[body]+dpy)/total;
  Sys->mass[body] = total;
  fprintf(events, "%.17g growth %d %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
          (double)PhysicalTime, body, (double)dm, (double)total, (double)xp, (double)yp,
          (double)dpx, (double)dpy, (double)before, (double)after, (double)oldpx, (double)oldpy,
          (double)(Sys->mass[body]*Sys->vx[body]), (double)(Sys->mass[body]*Sys->vy[body]));
  fflush(events);
}

/* Birth: locate the strongest dust peak, wait for it to persist, then create a
   body with the explicit seed mass taken from the dust around it. */
static void FormationBirth(real elapsed) {
  int i, j, q, k = NGHZ, best_i = -1, best_j = -1;
  real best = threshold, xp, yp, dm = 0.0, dpx = 0.0, dpy = 0.0;
  real *rho, *vphi, *vr, frac, before = 0.0, after = 0.0, mdisc = 0.0;
  Field *d, *xv, *yv;
  if (!enabled) return;
  d = Fluids[1]->Density; xv = Fluids[1]->Vx; yv = Fluids[1]->Vy;
  INPUT(d); INPUT(xv); INPUT(yv);
  rho = d->field_cpu; vphi = xv->field_cpu; vr = yv->field_cpu;
  for (j = NGHY; j < Ny + NGHY; j++) {
    real mean = 0.0;
    for (i = NGHX; i < Nx + NGHX; i++) mean += rho[i+j*Pitch_cpu+k*Stride_cpu];
    mean /= Nx;
    if (!(mean > 0.0)) continue;
    for (i = NGHX; i < Nx + NGHX; i++) {
      real c = cell_cs[i], sn = cell_sn[i], r = ymed(j), x, y;
      real ratio = rho[i+j*Pitch_cpu+k*Stride_cpu] / mean;
      int p, near = 0;
      /* Cheapest test first. The proximity loop over every body used to run for
         every cell: 49152 cells x 121 bodies of hypot per step, 34 ms. Only a
         cell that beats the running best can matter, so test that first. */
      if (!(ratio > best)) continue;
      x = r*c; y = r*sn;
      for (p = 0; p < Sys->nb; p++)
        if (hypot(x-Sys->x[p], y-Sys->y[p]) < 2.0*radius) { near = 1; break; }
      if (!near) { best = ratio; best_i = i; best_j = j; }
    }
  }
  if (best_i < 0) { persistent = 0; return; }
  xp = ymed(best_j)*cell_cs[best_i];
  yp = ymed(best_j)*cell_sn[best_i];
  if (++persistent < 3) return;

  frac = 1.0-exp(-rate*elapsed);
  if (seed_mass > 0.0) {
    real fs;
    mdisc = DiscMass(rho, k, xp, yp, radius);
    if (!(mdisc > 0.0)) return;
    fs = seed_mass/mdisc;
    if (fs > 1.0) fs = 1.0;
    frac = fs;
  }
  {
    int j1 = WindowRadialFirst((real)hypot((double)xp,(double)yp), radius);
    int j2 = WindowRadialLast((real)hypot((double)xp,(double)yp), radius);
    int ibase = WindowAzimuthBase(xp, yp);
    for (j = j1; j <= j2; j++) {
      int dj = WindowAzimuthHalf(j, radius);
      for (q = -dj; q <= dj; q++) {
        i = NGHX + (((ibase + q) % Nx) + Nx) % Nx;
        before += rho[i+j*Pitch_cpu+k*Stride_cpu]*Vol(i,j,k);
      }
    }
    OUTPUT(d);
    for (j = j1; j <= j2; j++) {
      int dj = WindowAzimuthHalf(j, radius);
      real r = ymed(j), ha = 0.5*r*cell_dphi, hb = 0.5*cell_dr;
      for (q = -dj; q <= dj; q++) {
        int idx, ip;
        real c, sn, ox, oy, ru, rv, share, cm, az, radial;
        i = NGHX + (((ibase + q) % Nx) + Nx) % Nx;
        idx = i+j*Pitch_cpu+k*Stride_cpu;
        c = cell_cs[i]; sn = cell_sn[i];
        ox = r*c - xp; oy = r*sn - yp;
        ru = ox*c + oy*sn; rv = -ox*sn + oy*c;
        share = CellShare(ru, rv, ha, hb, radius);
        if (!(share > 0.0)) continue;
        cm = frac*rho[idx]*share*Vol(i,j,k);
        if (!(cm > 0.0)) continue;
        ip = (i + 1 == Nx + NGHX) ? NGHX : i + 1;
        az = 0.5*(vphi[idx] + vphi[ip+j*Pitch_cpu+k*Stride_cpu]) + OMEGAFRAME*r;
        radial = 0.5*(vr[idx] + vr[idx+Pitch_cpu]);
        dm += cm;
        dpx += cm*(radial*c - az*sn);
        dpy += cm*(radial*sn + az*c);
        rho[idx] *= 1.0-frac*share;
      }
    }
    for (j = j1; j <= j2; j++) {
      int dj = WindowAzimuthHalf(j, radius);
      for (q = -dj; q <= dj; q++) {
        i = NGHX + (((ibase + q) % Nx) + Nx) % Nx;
        after += rho[i+j*Pitch_cpu+k*Stride_cpu]*Vol(i,j,k);
      }
    }
  }
  if (!(dm > 0.0)) return;
  {
    int embryo = Sys->nb++;
    Sys->x[embryo] = xp; Sys->y[embryo] = yp; Sys->z[embryo] = 0.0;
    Sys->vx[embryo] = dpx/dm; Sys->vy[embryo] = dpy/dm; Sys->vz[embryo] = 0.0;
    Sys->mass[embryo] = dm; Sys->acc[embryo] = 0.0;
    Sys->FeelDisk[embryo] = NO; Sys->FeelOthers[embryo] = NO;
    /* INSTRUMENT: what the birth cell actually looks like in every fluid, at the
       moment of the decision, each against its own radial row mean. This answers
       "are planetesimals born in dust or in gas" from the model rather than from
       a dump one orbit away. */
    if (probe_sites) {
      int f, q, jj, ii;
      real rb2 = (real)hypot((double)xp, (double)yp);
      jj = (int)floor((double)((rb2 - ymed(NGHY))/cell_dr)) + NGHY;
      if (jj < NGHY) jj = NGHY;
      if (jj > Ny + NGHY - 1) jj = Ny + NGHY - 1;
      ii = (int)floor((double)((atan2((double)yp, (double)xp) - xmed(NGHX))/cell_dphi)) + NGHX;
      ii = ((((ii - NGHX) % Nx) + Nx) % Nx) + NGHX;
      for (f = 0; f < NFLUIDS; f++) INPUT(Fluids[f]->Density);
      masterprint("FORMATION birthsite r %.3f phi %.3f :", (double)rb2, (double)atan2((double)yp, (double)xp));
      for (f = 0; f < NFLUIDS; f++) {
        real *dd = Fluids[f]->Density->field_cpu, rowmean = 0.0, val;
        for (q = NGHX; q < Nx + NGHX; q++) rowmean += dd[q+jj*Pitch_cpu+k*Stride_cpu];
        rowmean /= Nx;
        val = rowmean > 0.0 ? dd[ii+jj*Pitch_cpu+k*Stride_cpu]/rowmean : 0.0;
        masterprint("  f%d %.2f", f, (double)val);
      }
      masterprint("\n");
    }
    fprintf(events, "%.17g birth %d %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g 0 0 %.17g %.17g\n",
            (double)PhysicalTime, embryo, (double)dm, (double)dm, (double)xp, (double)yp,
            (double)dpx, (double)dpy, (double)before, (double)after,
            (double)(Sys->mass[embryo]*Sys->vx[embryo]), (double)(Sys->mass[embryo]*Sys->vy[embryo]));
    masterprint("FORMATION birth planet %d mass %.8g at t %.8g\n", embryo, (double)dm, (double)PhysicalTime);
  }
  fflush(events);
}

/* Drop body k from the arrays, shifting the tail down. Sys->nb shrinks. */
static void RemoveBody(int k) {
  int p;
  for (p = k; p < Sys->nb - 1; p++) {
    Sys->x[p] = Sys->x[p+1];   Sys->y[p] = Sys->y[p+1];   Sys->z[p] = Sys->z[p+1];
    Sys->vx[p] = Sys->vx[p+1]; Sys->vy[p] = Sys->vy[p+1]; Sys->vz[p] = Sys->vz[p+1];
    Sys->mass[p] = Sys->mass[p+1]; Sys->acc[p] = Sys->acc[p+1];
    Sys->FeelDisk[p] = Sys->FeelDisk[p+1]; Sys->FeelOthers[p] = Sys->FeelOthers[p+1];
  }
  Sys->nb--;
}

/* Perfectly inelastic: keep the lower index, take the total mass, the
   centre-of-mass position and the momentum-weighted velocity. Mass and momentum
   are conserved exactly; the impact energy is discarded. */
static void MergeBodies(int i, int j) {
  real mi = Sys->mass[i], mj = Sys->mass[j], m = mi + mj;
  real xi = Sys->x[i], yi = Sys->y[i], vxi = Sys->vx[i], vyi = Sys->vy[i];
  if (!(m > 0.0)) return;
  Sys->x[i]  = (mi*xi + mj*Sys->x[j])/m;
  Sys->y[i]  = (mi*yi + mj*Sys->y[j])/m;
  Sys->vx[i] = (mi*vxi + mj*Sys->vx[j])/m;
  Sys->vy[i] = (mi*vyi + mj*Sys->vy[j])/m;
  Sys->mass[i] = m;
  fprintf(events, "%.17g merge %d %.17g %.17g %.17g %.17g 0 0 0 0 0 0 0 0\n",
          (double)PhysicalTime, i, (double)mj, (double)m,
          (double)Sys->x[i], (double)Sys->y[i]);
  masterprint("FORMATION merge: body %d absorbed %d, mass %.8g at t %.8g\n",
              i, j, (double)m, (double)PhysicalTime);
  RemoveBody(j);   /* the cap is on bodies alive, so this frees a slot */
  gravity_cached = 0;      /* the cached accelerations refer to the old body list */
  fflush(events);
}

/* Any pair closer than merge_radius becomes one body, whatever its speed:
   a collision is a geometric event, and real impacts such as Theia-Earth
   arrived faster than escape speed. merge_vmax > 0 adds an optional speed
   guard for tuning. Runs until no pair is left inside the radius. */
static void FormationMerge(void) {
  int i, j, changed;
  if (!enabled || !merge_enabled) return;
  do {
    changed = 0;
    for (i = 0; i < Sys->nb && !changed; i++)
      for (j = i + 1; j < Sys->nb && !changed; j++) {
        real dd = (real)hypot((double)(Sys->x[i]-Sys->x[j]), (double)(Sys->y[i]-Sys->y[j]));
        real vrel;
        if (!(dd < merge_radius)) continue;
        if (merge_vmax > 0.0) {
          vrel = (real)hypot((double)(Sys->vx[i]-Sys->vx[j]), (double)(Sys->vy[i]-Sys->vy[j]));
          if (vrel > merge_vmax) continue;
        }
        MergeBodies(i, j);
        changed = 1;
      }
  } while (changed);
}

/* Gas drag on the planetesimals: each body's velocity relaxes toward the local
   gas velocity on a timescale tau = drag_time * (m/m_reference)^(1/3), so a
   Vesta is locked to the gas and a Mars-sized body barely feels it. Only
   bodies lighter than drag_maxmass are dragged, so the configured planet is
   untouched. This is a modelled drag, not the dust-fluid drag in collisions.c. */
static void FormationDrag(int body, real dt) {
  real m = Sys->mass[body], xp, yp, rbody, phib, tau, f, r, az, radial, c, sn, gx, gy;
  int i, j, k = NGHZ;
  if (!enabled || !(drag_time > 0.0) || !(m > 0.0) || m > drag_maxmass) return;
  if (!gas_vx || !gas_vy) return;
  xp = Sys->x[body]; yp = Sys->y[body];
  rbody = (real)hypot((double)xp, (double)yp);
  if (rbody < (real)ymed(NGHY) || rbody > (real)ymed(Ny+NGHY-1)) return;
  j = (int)floor((double)((rbody - ymed(NGHY))/cell_dr)) + NGHY;
  if (j < NGHY) j = NGHY;
  if (j > Ny + NGHY - 1) j = Ny + NGHY - 1;
  phib = (real)atan2((double)yp, (double)xp);
  i = (int)floor((double)((phib - xmed(NGHX))/cell_dphi) + 0.5);
  i = (((i % Nx) + Nx) % Nx) + NGHX;
  r = ymed(j); c = cell_cs[i]; sn = cell_sn[i];
  az = gas_vx[i+j*Pitch_cpu+k*Stride_cpu] + OMEGAFRAME*r;
  radial = gas_vy[i+j*Pitch_cpu+k*Stride_cpu];
  gx = radial*c - az*sn;
  gy = radial*sn + az*c;
  tau = drag_time*(real)pow((double)(m/m_reference), 1.0/3.0);
  if (!(tau > 0.0)) return;
  f = 1.0 - (real)exp(-(double)(dt/tau));
  if (f > 1.0) f = 1.0;
  Sys->vx[body] += (gx - Sys->vx[body])*f;
  Sys->vy[body] += (gy - Sys->vy[body])*f;
}

/* Every body gathers, planet 0 included; then pairs inside the merge radius
   become one body; then at most one new birth per step. Existing bodies are
   excluded from birth by the same separation test as initial planets. */
void FormationCoarse(real elapsed) {
  int i, n = Sys->nb;
  if (!enabled) return;
  INPUT(Fluids[1]->Density); INPUT(Fluids[1]->Vx); INPUT(Fluids[1]->Vy);
  if (drag_time > 0.0) {
    INPUT(Fluids[0]->Vx); INPUT(Fluids[0]->Vy);
    gas_vx = Fluids[0]->Vx->field_cpu;
    gas_vy = Fluids[0]->Vy->field_cpu;
  }
  {
    double t0 = NowSec();
    for (i = 0; i < n; i++) { FormationGather(i, elapsed); FormationDrag(i, elapsed); }
    t_gather += NowSec() - t0;
  }
  OUTPUT(Fluids[1]->Density);   /* the host copy is authoritative again */
  {
    double t0 = NowSec();
    FormationMerge();
    t_merge += NowSec() - t0;
  }
  {
    double t0 = NowSec();
    if (Sys->nb - configured_bodies < FORMATION_MAX_EMBRYOS) FormationBirth(elapsed);
    t_birth += NowSec() - t0;
  }
  if (++t_steps % 200 == 0)
    masterprint("FORMATION timing: %ld steps, gather %.2f ms/step, merge %.2f, birth %.2f\n",
                t_steps, 1e3*t_gather/t_steps, 1e3*t_merge/t_steps, 1e3*t_birth/t_steps);
}
