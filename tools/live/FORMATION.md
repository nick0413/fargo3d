# Educational dust and planetesimal demo

This demo connects the four-fluid `fargo_multifluid` solver to the existing
browser viewer. It is an illustrative model, with accelerated parameters, not
a scientific prediction of planet formation. The solver uses float64; the
multifluid build and demo currently require a serial, 2D cylindrical setup.

## Build and launch

From the repository root, build the multifluid GPU executable and the UI:

```bash
make clean
make SETUP=fargo_multifluid PARALLEL=0 GPU=1 BIGMEM=1
tools/live/build_web.sh
FARGO_WEB_DIR="$PWD/tools/live/web/dist" tools/live/formation_demo.sh start
```

Use `tools/live/formation_demo.sh stop` to stop that demo. It writes separate
run directories beneath `~/fargo-bench/formation-demo`, not in the checkout.
The viewer is at `http://127.0.0.1:8088/`. A default laptop install can use
the desktop Start and Stop launchers. Starting a new run replaces the relay's
in-memory recording; output directories and logs are kept on disk. If a demo
is already running, start opens its viewer instead of replacing it.

The repository's [installation guide](../../INSTALL.md) describes general
prerequisites. On the configured laptop, the float64 CUDA toolchain is in
`~/miniconda3/envs/fargo3d`; see the local toolchain instructions before
building. `make clean` is required before a precision change because not all
reduction objects track the setup flags. The default demo launcher expects a
prebuilt viewer in `~/fargo-bench/formation-viewer`; `FARGO_WEB_DIR` overrides
it as above. On the laptop without node/npm, `build_local_view.py` can adapt
its specific existing original viewer bundle, but requires that bundle and is
not a general replacement for a normal source build.

## What happens

The setup starts with one configured planet. At each coarse step the formation
rule searches dust 1 for the strongest cell at least 1.25 times its radial
row's azimuthal mean, separated from existing planets by at least 0.14 code
length units. A qualifying peak must exist for three consecutive coarse steps;
it need not be the same peak each time. Once the three-step condition is met,
further qualifying peaks can produce additional births on successive steps;
the counter resets only when no qualifying peak exists. At most twenty additional
planetesimals can form, at most one per coarse step. Each begins at the selected
peak with an explicit seed mass, `FARGO_FORMATION_SEED`, taken from the dust and
momentum inside `FARGO_FORMATION_RADIUS`.

Every body then gathers dust at each coarse step, the configured planet
included. The gathered mass is

```
dm = SWEEP * Sigma_local * r * dt        r = RADIUS * (m / MREF)^(1/3)
```

where `Sigma_local` is the mean surface density inside the capture disc, whose
radius is bounded above by `FARGO_FORMATION_RMAX`. The gathered mass is linear
in the capture radius while the radius grows as the cube root of mass, so each
extra unit of mass buys less capture than the last: a small body grows quickly
and a planet-sized body barely moves. Since the body removes the dust it
captures, one that clears its neighbourhood then starves until drift refills it.

The capture disc is measured cell by cell as the area of each grid cell that
lies inside it, not by counting whole cells. A cell is treated locally as a
rectangle `r*dphi` wide and `dr` deep and its exact rectangle-disc overlap is
computed, so a radius smaller than one cell still captures the fraction of dust
it should. Counting whole cells made the gathered mass constant below one cell,
which switched the mass dependence off for every body under 4.3 Earth masses.
The event ledger is `output/formation.dat` in the run directory; it carries a
row per body per step, planet 0 included.

Defaults can be changed before launch: `FARGO_FORMATION_THRESHOLD` (1.25),
`FARGO_FORMATION_RADIUS` (0.07), `FARGO_FORMATION_SEED` (0, meaning the birth
takes `FARGO_FORMATION_RATE`-driven share instead), `FARGO_FORMATION_SWEEP`
(0.02), `FARGO_FORMATION_MREF` (1e-3, a Jupiter mass), `FARGO_FORMATION_RMAX`
(2 x RADIUS) and `FARGO_FORMATION_RATE` (0.5). This is a scripted threshold and
sink, not self-gravity or a resolved particle-collapse model. The sink
approximates velocity on a staggered grid and relocates mass to a point, so it
is not an exact angular-momentum-conserving model.

## Merging

`FARGO_FORMATION_MERGE` (default 1) makes any two bodies closer than
`FARGO_FORMATION_MERGE_RADIUS` (default 2e-3) into one. There is no velocity
condition by default: `FARGO_FORMATION_MERGE_VMAX` defaults to 0, meaning no
speed limit at all.

That is deliberate. A collision is a geometric event — a body that passes inside
the merge radius at five times the escape speed hits just as surely as one that
drops in slowly, and real giant impacts such as Theia-Earth arrived at about the
escape speed, not below it. The earlier design tested gravitational binding,
which answers a different question: whether the pair would stay together, not
whether it collided.

The merge is perfectly inelastic. The lower index survives, with the total mass,
the centre-of-mass position and the momentum-weighted velocity; the other body
is dropped and the arrays shift down. Mass and momentum are conserved exactly —
measured over a 60-orbit run, initial mass plus everything gathered equals the
mass held at the end to ten significant digits. The impact energy is discarded,
so the population cools faster than a real collisional cascade would. Note also
that 2e-3 is about 200 times the true physical radius of an Earth-mass body
(9e-6 in code units): the merge radius is a resolution proxy, not a size.

`embryo_count` counts planetesimals born, not bodies alive, so once the cap is
reached the population is closed and merges only shrink it. Because the keeper
keeps the lower index, the `bigplanetN.dat` files of higher indices stop being
updated after a merge; the `merge` row in the ledger is the authority on what
happened, and it carries the absorbed mass in the `dm` column.

Measured 2026-12-02, 120 planetesimals, 60 orbits, merge radius 2e-3: 41 merges,
121 bodies down to 80, median 1.28 Earth masses, largest planetesimal 2.85 Earth
masses, Jupiter 342 Earth masses and never involved in a merge.

## Encounter boost

A deliberately non-physical switch drives planetesimals into encounters.
`FARGO_GRAVITY_BOOST` (default 1, off) multiplies the attraction between two
bodies when they are closer than `FARGO_GRAVITY_BOOST_RANGE` (0.05) and both are
lighter than `FARGO_GRAVITY_BOOST_MAXMASS` (1e-4, about 33 Earth masses):

```
multiplier = 1 + (BOOST - 1) * (1 - r / RANGE)^2      for r < RANGE
```

It tapers to exactly 1 at the range, so the force is continuous, and the
multiplier depends only on the pair separation and the two masses, so the pair
force stays equal and opposite: momentum is conserved to round-off and energy
is conserved as well, because the modified force is still a central force and
therefore still the gradient of a potential. A cell whose centre lies inside the
boost zone is never approximated by the tree; it is opened down to individual
bodies, since the multiplier applies per pair. Bodies above the mass limit, and
the configured planet, are not boosted.

The boost changes where the bodies go, not what happens when they arrive.
Nothing merges: two planetesimals that meet pass through each other, so the
boost raises the encounter rate without producing a larger body.

Formation mode also enables softened Barnes–Hut gravity between all planet
bodies, including the initial planet. It replaces their usual direct
planet-to-planet term and overrides their `FeelOthers` flags in formation mode.
For cadence, settings and approximation limits see
[planet gravity](../../contract/planet-gravity.md). Bodies do not collide or
merge, and formation-mode restart/seek from a solver checkpoint is unsupported.

## Viewer and recording

Choose gas or one of three dust densities; the linked radial profile and flow
arrows follow the selection. The gas and dust fields have separate palettes.
The second color bar maps planet mass logarithmically from 10⁻⁹ to 10⁻³
stellar masses, clamping colors outside that interval. The optional dashed
orbits are instantaneous two-body estimates, not past or predicted paths.
Planet-following and inertial displays rotate all layers consistently.
Menus render within the page and support keyboard activation and Escape.

The simulation sends v3 frames with float32 fields and float64 planet state;
see [the v3 stream contract](../../contract/fargo-formation-v3.md). The relay
stores fields in scaled float16 and reconstructs float32 for the browser;
planet data stays float64. Scaling reduces, but cannot eliminate, underflow
or rounding. Frames are retained until the default 60-reference-orbit limit
or 3 GiB field-buffer budget, when the simulation pauses. Frames can still be
skipped if the nonblocking producer encounters sustained backpressure, so the
buffer is not guaranteed to contain every emitted interval. Clear and truncate
are explicit destructive buffer actions; restarting clears the RAM recording.

## Checks

From the repository root, with the multifluid GPU binary built:

```bash
python3 tests/test_formation.py
python3 tests/test_formation_gravity.py
FARGO_TEST_FORMATION=1 python3 tests/test_control_multifluid.py
python3 tests/test_live_f16.py
python3 tests/test_live_buffer.py
gcc -O2 -std=c11 -Isrc tests/test_planet_tree.c src/planet_tree.c -lm -o /tmp/test-planet-tree
/tmp/test-planet-tree
```

Set `FARGO_TEST_BIN` to use a binary outside the checkout. The GPU tests use
temporary directories. `tests/test_dropdowns.py` additionally needs a running
viewer with at least one frame and headless Firefox; set `FARGO_TEST_BROWSER`
to the Vivaldi executable to exercise that browser instead. The tests do not
establish scientific fidelity or accuracy for all encounter configurations.
