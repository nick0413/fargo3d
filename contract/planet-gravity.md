# Formation-mode planet gravity

Formation mode (`FARGO_FORMATION=1`) applies softened mutual gravity between
all bodies in the planet array, including planets present at startup and newly
formed planetesimals. The star's gravity and any stellar indirect term remain
in FARGO3D's existing Runge–Kutta integrator. The original direct
planet-to-planet term is disabled in this mode, so it is not counted twice;
formation mode therefore overrides the config's `FeelOthers` flags for these
bodies. Outside formation mode the original integrator is unchanged.

A CPU quadtree calculates forces at coarse-step boundaries. A half-velocity
kick on each side of the existing fine-step evolution reuses the same boundary
force, so after initialization there is one tree build per coarse step, not
per CFL step or Runge–Kutta stage. The boundary tree is built after dust
accretion and formation; newly born bodies do not receive the preceding
half-kick. The accelerations are in the current rotating axes and are
recomputed after those axes rotate. Formation remains restricted to serial 2D.

The optional `FARGO_GRAVITY_THETA` opening angle defaults to 0.5 and accepts
0–1; zero opens every node and gives the direct softened force. Larger values
are faster but less accurate. `FARGO_GRAVITY_SOFTENING` defaults to 0.03 code
length units and must be positive. The force uses Plummer softening,
`G m r / (r² + softening²)^(3/2)`, to limit close-encounter accelerations;
the coarse update also means close encounters are approximate. Neither this
softening nor the default opening angle is a realistic physical size.

Individual Barnes–Hut force estimates are not exactly pairwise symmetric, so
momentum and angular momentum need not be conserved exactly. The force cadence
and the splitting from the stellar integrator also introduce integration
error. This is an educational approximation, not a high-accuracy close
encounter integrator. `FARGO_FORMATION_GRAVITY=0` restores the previous
formation behavior for comparison. It does not enable mergers; bodies can
pass through one another.
