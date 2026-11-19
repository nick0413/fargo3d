#ifndef PLANET_TREE_H
#define PLANET_TREE_H
/* Softened 2D Barnes-Hut gravity; output vectors are accelerations. */
int planet_tree_accel(int n, const double *x, const double *y, const double *mass,
                      double gravitational_constant, double opening, double softening,
                      double *ax, double *ay);
#endif
