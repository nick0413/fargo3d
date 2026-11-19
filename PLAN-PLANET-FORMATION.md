# Educational planet formation: implementation plan

**Historical plan:** The implemented state has moved beyond this initial scope. See [the formation demo guide](tools/live/FORMATION.md) and [gravity design](contract/planet-gravity.md) for current behavior and limitations.

## Goal and scope

Demonstrate an evolving gas-and-dust disk in which a dust concentration forms a new, orbiting embryo that grows by consuming dust. Make the birth, local dust depletion, and embryo mass visible in coordinated views. Parameters and timescales may be deliberately accelerated; label the mechanism as an illustrative model rather than a prediction of actual planet formation.

**Today’s target:** one or a few embryos, deterministic birth and growth, a short verified run, and a visible demonstration. This is feasible as a focused prototype, not guaranteed until the multifluid build, GPU run, and UI build are tested. Full many-body planetesimal formation, scientifically calibrated rates, merging, and general MPI/3D support are outside today's target.

## What the code already does

- `setups/fargo_multifluid/` defines gas plus three dust fluids. `MULTIFLUID(...)` selects each in turn; `SelectFluid()` changes global `Density`, `Vx`, and `Vy` pointers. After a multifluid loop the selected pointers refer to its last fluid, even though `FluidIndex` has advanced to `NFLUIDS`.
- `src/accretion.c` removes density within a fraction of a planet's Hill radius and adds the removed mass to an existing planet when enabled and its accretion rate is positive. It operates on the currently selected fluid, not explicitly on gas or every dust species. In the normal coarse-step path the preceding `MULTIFLUID(MonitorGlobal(...))` selects the last fluid. Verify this on a run before relying on it.
- The sink's velocity update and angular-momentum diagnostic have the known P-1/P-2 defects. Additionally, its `dpx`/`dpy` accumulation treats `Vx`/`Vy` as Cartesian components, although the cylindrical grid uses azimuthal/radial components. Audit staggered locations, frame rotation and momentum conversion before using the sink for dust. Do not assume fixing only the documented mass-weighting expression establishes conservation.
- `InitPlanetarySystem()` counts configuration entries and allocates CPU and GPU arrays at startup; the accretion diagnostic also allocates per-planet arrays then. The extra `nb+1` allocation is not a general dynamic-capacity interface. Planet integration happens during fine steps in `compute_potential()` / `AdvanceSystemRK5()`, while `SolveOrbits()` writes orbital elements. RK work arrays have fixed `MAX1D` storage, including arrays indexed as `6*n`.
- Restart reads each configured planet's state from its `planetN.dat`; it does not reconstruct a dynamically changing planet count. The emitter sends `Sys->nb` planet states. The v1 format identifies gas density and velocity for three fields; it has no defined dust identities.

## Implementation sequence

### 1. Establish a measured baseline

1. Clean-build `SETUP=fargo_multifluid PARALLEL=0 GPU=1 BIGMEM=1` with the documented conda toolchain, preserving float64. Save build/run logs and all output under a scratch directory outside Nextcloud. Verify `REALTYPE`, a density dump's cell count and byte size, and the GPU reduction kernel signatures.
2. Run a short four-fluid case and inspect each density dump for finite values and distinct evolution. Record parameters and runtime. Choose a demonstrably dust-rich region and tune the educational threshold and rate from observed data; do not assume the default setup produces a ring on today's timescale.
3. Keep an existing configured planet as the source of disk structure and frame reference. If no embryo forms in a useful interval, adjust the illustrative parameters or use a documented controlled initial dust enhancement, not a fabricated simulation result.

### 2. Add a bounded embryo lifecycle

1. Implement an opt-in, serial 2D prototype, dormant in ordinary runs. Prefer a small, explicitly bounded capacity with a separate active count over treating arbitrary zero-mass configured planets as safely inactive. Audit every loop, GPU copy, torque/output path, and the `6*n <= MAX1D` integrator bound before selecting an approach. Never place an inactive body at the origin or coincident with another body: the integrator divides by distances.
2. At one documented coarse-step boundary, identify an eligible region using an explicit dust surface-density or dust-to-gas threshold, a persistence time, minimum local available mass, spacing from existing bodies, and a maximum embryo count. State that this threshold is a visualization rule, not a collapse criterion. Resolve ties deterministically and record birth time, location, transferred mass, and parameters.
3. Initialize the embryo's position and velocity from the removed dust's mass-weighted state, converting cylindrical grid velocities to Cartesian inertial velocity expressed in the rotating axes. Implement the conversion using the actual staggered velocity layout, and test with analytically chosen radial and azimuthal velocities. Set the intended planet interaction flags explicitly. Activate the body at a boundary before the next potential calculation so its host state reaches the GPU.
4. Remove exactly the seed mass from explicitly chosen dust species, with nonnegative densities and `INPUT`/`OUTPUT` freshness handling. Update planet mass and momentum consistently. Do not use the existing sink unchanged; factor out or replace it only after its velocity and conservation audit.
5. Grow active embryos through an opt-in, accelerated dust capture rule with a minimum resolved capture region, bounded transfer per step and deterministic overlap handling. Maintain a per-event ledger so the decrease in dust mass equals the embryo's gained mass, independent of boundary fluxes. Test momentum in a common frame. Avoid implying physical angular momentum is conserved if a point sink relocates mass from distinct cell positions without accounting for the difference.

### 3. Make the event visible

1. Define a versioned, unambiguous field identity scheme for gas and dust; preserve v1 interpretation and reject unsupported versions. Include planet identity and birth status in an explicit compatible extension or separate metadata/event channel; do not silently reinterpret existing fields. The relay and client must agree on frame sizes and validate lengths.
2. Add a dust-species selector. The disk and radial profile use the same selected field and playhead. Show embryo position, birth event, and mass history alongside the disk; make their time alignment clear. Clearly identify accelerated settings and code units.
3. Bound relay memory and check the larger payload under the nonblocking send behavior. Avoid a second field stream for another view. Check `Frame F` time labeling separately: wrapped frame angle is not an accumulated orbit count, and is zero when the fixed frame is stationary.

### 4. Verify and demonstrate

- **Regression:** with formation and accretion disabled, compare plain and emitter-enabled dumps for the same multifluid initial state. Exercise old v1 frames with the existing client/parser.
- **Birth:** a controlled field below threshold creates no body; a sustained, sufficiently massive concentration creates exactly one at the expected boundary, with no duplicates. An inadequate mass or exhausted capacity creates none and gives a visible reason.
- **Accounting:** compare independent before/after sums of each affected dust field and body mass; check nonnegative density and test Cartesian momentum transfer with known polar velocities. Test overlapping capture regions. Include an existing-planet accretion case that fails with the current P-1 update and one that exposes polar-to-Cartesian misinterpretation.
- **Dynamics and GPU:** verify a born body survives subsequent fine steps, stays finite, and influences the potential after the host-to-device copy. Confirm the viewer shows the same position and mass. Test emitter-disconnected and slow-reader behavior without changing solver results.
- **Restart:** for a complete seekable version, checkpoint active count, slots, formation state, event history and per-body state consistently with dust dumps; compare an uninterrupted run against a run restarted before and after birth. Until that passes, disable or explicitly mark seek/restart unsupported for formation runs rather than silently producing a different history.
- **Acceptance:** demonstrate a dust concentration, an identifiable birth, dust depletion, and a growing orbiting embryo in linked views; record logs, parameters, measured runtime and any limitations.

## Delivery decision for today

Baseline verified on 2026-11-18: a 20-coarse-step multifluid GPU run completed with finite gas and three dust density fields. `variables.par` reports `REALTYPE float64`, each 384×128 density dump is 393,216 bytes, and `kernel_MIN` and `kernel_SUM` take `double*`. `tests/test_control_multifluid.py` reproduces the emitter's former gas/dust misidentification and passes after the fix.

The initial prototype formed one embryo after three consecutive steps with a qualifying dust1 peak, which need not be the same location on each step. The current implementation allows up to ten new bodies. It accretes dust1 with an accelerated capture rule. The ledger checks dust mass loss and planet momentum bookkeeping; the staggered velocity interpolation and physical angular momentum of material relocated to a point remain approximations. Formation restart is rejected and seek is disabled. The current formation viewer uses the v3 stream; see `contract/fargo-formation-v3.md`.

Prioritize a single deterministic embryo with a short, inspectable mass ledger and visible growth. Add multiple births only after that path works. If UI bundling is unavailable on this host, produce a verified simulation and a small visualization from its real outputs, then integrate the browser when a Node-capable build host is available. If restart or long-run stability is unfinished, report that limitation explicitly; do not call the prototype a fully validated planet-formation simulation.

The existing demo launcher kills processes by executable name and deletes its live directory. Inspect and use a dedicated scratch location before launching it; do not disrupt an unrelated run.
