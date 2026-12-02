#ifndef PLANET_TREE_H
#define PLANET_TREE_H
/* Softened 2D Barnes-Hut gravity; output vectors are accelerations.
   boost > 1 multiplies the attraction between two bodies lighter than
   boost_maxmass when they are closer than boost_range. The multiplier depends
   only on the pair separation, so the pair force stays equal and opposite and
   both momentum and energy are conserved. */
int planet_tree_accel(int n, const double *x, const double *y, const double *mass,
                      double gravitational_constant, double opening, double softening,
                      double boost, double boost_range, double boost_maxmass,
                      double *ax, double *ay);
#endif
