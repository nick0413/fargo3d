# AGENTS.md — orientation for an AI coding agent

You are working on a **fork of FARGO3D**, a GPU hydrodynamics code for protoplanetary
disks. This file tells you where things are, what the additions do, how to build and run
them, what the project is *for*, and which rules are not negotiable. Read it before
touching anything.

Everything here was verified against the tree on 2026-11-18. If the tree disagrees with
this file, the tree wins — then fix this file.

---

## 1. What this repository is

Upstream: `https://github.com/FARGO3D/fargo3d`, pinned at commit `f205466`.
This fork adds three things and changes nothing else about the solver:

| Addition | File(s) | Dormant unless |
|---|---|---|
| Live frame emitter | `src/control.c` | `FARGO_CONTROL_PORT` is set |
| Planet accretion sink + budget diagnostic | `src/accretion.c` | a planet's `Accretion` column > 0 **and** `FARGO_ACCRETION=1` |
| Browser live viewer (relay + UI) | `tools/live/**` | you start it |

A plain build with none of these flags behaves exactly like upstream.

### Branch discipline — the most important rule here

```
main                    = upstream f205466. STAYS CLEAN. Never commit on it.
local/instrumentation   = every local addition. ALL work goes here.
```

The laptop checkout has no `origin` push rights and no GitHub credentials, so nothing is
pushed from it. Pushing, when it happens, is done from servidor.

Do not create new branches, do not rebase, do not amend published commits, and do not
`git add -A`. Stage explicit paths only — a stray staged file has cost real work in this
project before.

---

## 2. What the project is actually for — read this before choosing work

This is the visualisation half of a **graded university course project**
(CGT 57000 Information Visualization, Purdue, Fall 2026). The grading shape is fixed and
it is not primarily "does the physics work":

```
Design (problem identification, ideation)   7%
Development                                 8%
In-class human-subject evaluation           5%
Presentation                                5%
Final co-authored paper                    10%
```

Two requirements from the brief that should shape every decision you make:

- *"The data has to be complex and significant in scope (i.e. not a simple spreadsheet
  table)."* A 2D hydrodynamic disk simulation satisfies this comfortably. Do not degrade
  it into a canned dataset to make the UI easier.
- *"Design, develop, and evaluate an innovative visualization system with **interlinked
  multiple views** to represent a large complex dataset."* Multiple coordinated views and
  a real interaction story are **explicitly graded**. A single pretty field render is not
  the deliverable.

Consequence: **the visible, interactive, evaluable artifact outranks solver refinement.**
When choosing between two pieces of work of equal effort, prefer the one that produces
something a person can see, operate, and be observed using. The owner's own stated
criterion for the physics is: *"It does not have to be super physically accurate, as much
as show the phenomena."*

The deadline is near. Work that cannot be demonstrated is not work.

---

## 3. The machine you are on

The checkout lives on the **laptop** (Fedora, KDE):

```
/home/nick/Nextcloud/Personal/Purdue/Course_material/2026-2/Info_visualization/project/fargo3d
```

Note it sits **inside a Nextcloud sync folder**. Two consequences that matter:

- **Never write simulation output, benchmark runs, or scratch data into the tree.**
  `outputs/` replicates to the server and will churn the network for hours.
  Use a scratch directory outside the sync root: `~/fargo-bench/<run-name>`.
- Do not create large new tracked files. `jupiter_gap.mp4` is deliberately untracked.

Hardware and toolchain, as measured:

| Item | Value |
|---|---|
| GPU | NVIDIA RTX 4060 Laptop, 8 GiB, driver 620.70.06 |
| CPU | Intel i7-13620H, 16 threads |
| RAM | 23 GiB |
| OS | Fedora 45, kernel 7.3.3-300 |
| CUDA toolkit | 12.4 (`nvcc` inside the conda env, not `/usr/local/cuda`) |
| git identity | repo-local: `nick0413 <cordobagarzonnicolas@gmail.com>` |
| node / npm | **ABSENT on this host** |
| system `g++` | **ABSENT on this host** |

### The build toolchain is in a conda env, and it is non-obvious

There is no system `g++` and no `cc1plus`, so nvcc's host-compiler step fails with
`cannot execute 'cc1plus'`. The working toolchain is
`/home/nick/miniconda3/envs/fargo3d`. Point nvcc at it with a wrapper — do not install
packages, do not modify the system.

```bash
mkdir -p /tmp/nvccwrap
cat > /tmp/nvccwrap/nvcc <<'EOF'
#!/bin/bash
exec /home/nick/miniconda3/envs/fargo3d/bin/nvcc \
  -ccbin /home/nick/miniconda3/envs/fargo3d/bin/x86_64-conda-linux-gnu-g++ "$@"
EOF
chmod +x /tmp/nvccwrap/nvcc
```

`/tmp` is cleared on reboot, so this wrapper must be recreated after a restart.

Build:

```bash
cd <checkout>
source ~/miniconda3/etc/profile.d/conda.sh && conda activate fargo3d
export CUDA_HOME=$CONDA_PREFIX/targets/x86_64-linux   # cuda.h lives here
export LIBRARY_PATH=$CONDA_PREFIX/lib                # libcudart.so resolves here
export PATH=/tmp/nvccwrap:$PATH
make clean && make SETUP=fargo PARALLEL=0 GPU=1 BIGMEM=1 \
  CC="$CONDA_PREFIX/bin/x86_64-conda-linux-gnu-gcc -std=gnu11"
```

The binary is written to `./fargo3d` (`EXENAME` in `src/makefile`). On a machine with a
normal `g++` and CUDA, `make SETUP=fargo PARALLEL=0 GPU=1 BIGMEM=1` alone is enough —
`INSTALL.md` documents that path for other people.

---

## 4. THE PRECISION TRAP — read this before you change any build flag

FARGO3D's makefile does **not** track `.opt` changes, and two GPU reduction objects
depend only on their `.cu` file:

```
src/makefile:631   %_gpu.o : %.cu ${GLOBAL}          <- rebuilds on .opt change
src/makefile:640   reduction_sum_device.o: ... .cu   <- depends ONLY on the .cu
src/makefile:645   reduction_min_device.o: ... .cu   <- depends ONLY on the .cu
```

Edit `.opt` and run a plain `make`, and you get a **mixed-precision binary**: everything
float32 except the two reduction kernels, which keep float64 strides, index float arrays
out of bounds, and fail. The visible symptom is `Error!!!--> Null dt`, which is secondary —
the first casualty is the planet-torque reduction at output 0.

Rules:

1. **Always `make clean` before changing precision.** A plain `make` after an `.opt` edit
   can be a total no-op.
2. `-DFLOAT` is **not** a make variable. `make FLOAT=1` is silently dropped. The only
   mechanism is `FARGO_OPT += -DFLOAT` in `setups/<setup>/<setup>.opt`.
3. There is no fp16 path. `real` is float32 or float64.
4. **Standing decision: stay on float64.** float32 measures only 1.23x faster, shifts peak
   density by 42% and diverges point-wise (mean 19.5%) by t=200·DT. Do not propose
   float32 as a speed fix.

### Verify what you actually built — never trust the build log

```bash
./fargo3d -0 setups/fargo/fargo_test.par              # initialise only
grep REALTYPE outputs/fargo/variables.par             # float32 | float64 (self-reported)
ls -l outputs/fargo/gasdens0.dat                      # 49152 cells: 196608 f32 | 393216 f64
nm -C fargo3d | grep -m2 'kernel_SUM\|kernel_MIN'     # float* vs double* — catches a mixed build
```

Fast discriminator when a GPU run dies but the code compiles: re-run the same binary with
`-C` (EverythingOnCPU). Runs fine ⇒ the defect is in a CUDA path. Still dies ⇒ type or
setup layer. No rebuild needed.

For a GPU fault, `compute-sanitizer` ships in the conda env and names the kernel, thread
and allocation boundary:

```bash
compute-sanitizer --tool memcheck --print-limit 5 ./fargo3d par.par > san.txt 2>&1
```

---

## 5. Source map — where the hooks are

The main loop is `src/main.c`. `NTOT` coarse steps; each is an inner `while (dtemp<DT)`
fine-step loop. One outer iteration = one `DT` of physical time.

```
src/main.c:331   ControlInit();                     <- before the main loop
src/main.c:332   AccretionInit();
src/main.c:324   for (i=begin_i; i<=NTOT; i++)       <- MAIN LOOP
src/main.c:456     AccretionStep(dt);                <- per FINE step: accumulate time only
src/main.c:458     ControlTick(dtemp, DT);           <- per FINE step: emits at DT/2
src/main.c:466   ControlCoarseDone();                <- per COARSE step: emits at DT
src/main.c:477     AccretionCoarse();                <- per COARSE step, BEFORE SolveOrbits
src/main.c:478     SolveOrbits (Sys);
```

Both new files are plain CPU objects appended to `MAINOBJ` (`src/makefile:309`). They are
**not** translated to `.cu`; if you add a file, you must add it to `MAINOBJ` yourself —
the build lists are explicit, never globbed.

### Two rules for anything you add to a GPU build

- **Read fields through `INPUT()`/`OUTPUT()`** (`src/define.h:563-578`) or the
  `fresh_cpu`/`fresh_gpu` flags lie and you corrupt the run. Summing `field_cpu` without
  `INPUT(field)` returns a stale host copy — this has already produced a fake 8.67%
  "bug" in this project. It is an instrument fault, not a physics fault.
- **Do not put CPU-only hooks in `src/setuphook1.c`.** `SetupHook1` is a function pointer;
  in a GPU build `change_arch.c` reassigns it to the EMPTY `_gpu` variant once a
  build-config entry says `= g`. A setup-local CPU setuphook compiles, links, and is
  never called — a dead instrument with no error.

Other facts that are cheap to forget and expensive to get wrong:

- **Parameter registry**: `Param Var_Set[MAXVARIABLES]` in `src/param.c` is filled from a
  `var.c` generated at build from the `.par`. A runtime setter is a table lookup. New
  parameters need a `.par` entry **and a rebuild**.
- **Planets**: `compute_potential()` copies x,y,z,mass H2D every step, so writing
  `Sys->mass[i]` on the host reaches the GPU with no plumbing. `PLANETMASS` in the `.par`
  is init-only and overrides planet 0 only.
- **Dumped velocity is TOTAL in the rotating frame, not the FARGO residual.** The residual
  (what shows gap-opening flow) is not in any dump. Inertial conversion:
  `v_inertial = v_rot + Omega z_hat x r`.
- **Snapshots are raw binary, not ASCII**: `np.fromfile(path, dtype=np.float64).reshape(ny, nx)`
  — `float32` in a FLOAT build. File size = cells × `sizeof(real)` is the fastest
  precision check.
- **CFL uses the residual** `vx - vxmed`. `Null dt` comes from `StepTime <= SMALLTIME`.
- **Setups are 2D by default.** `fargo`, `fargo_nu`, `fargo_multifluid`, `binary` are 2D
  (`-DX -DY`). 3D needs `p3diso` / `p3disof` or `mri` / `otvortex`.
- **Physics that is ABSENT**: self-gravity (no `SELFGRAVITY`, no FFTW, no Poisson solver —
  the gas is a massless test fluid), and stellar accretion. **Physics that is PRESENT but
  easy to miss**: dust/multifluid, which is called `collisions`, not drag
  (`src/collisions.c`, `setups/fargo_multifluid/`). Before declaring a feature missing,
  grep the FILE LIST as well as file contents — `grep -i drag src/*.c` returns nothing and
  has already caused one false retraction here.

---

## 6. Running the simulation

```bash
# from the CHECKOUT ROOT — setups/<setup>/<setup>.bound and planets/*.cfg resolve
# relative to CWD; a relaunch from the .par's directory dies before the main loop
# with no message
./fargo3d -k setups/fargo/fargo_test.par
```

`-k` keeps the per-rank dump suffix (`gasdensN_0.dat`) that a restart requires. Run the
live sim with `-k`.

The shipped parameter file `setups/fargo/fargo_test.par`: 384×128, `Ymin 0.4`–`Ymax 2.5`,
`DT 0.314159265359`, `Ninterm 20`, `Ntot 1000`, `Frame G` (`OmegaFrame` recomputed each
step), `IndirectTerm Yes`. With `NINTERM=20` and `DT=0.314159` at `Omega=1.0005`, one
output interval is one planetary orbit — the `-t` line "CPU Time since last time step"
**is** seconds per orbit. Quote it; do not derive it.

### What the numbers mean in the picture (this matters for the UI)

`r = 1` in code units is **Jupiter's orbit**, not the Sun's.

```
object     a [AU]   code units   in the domain 0.4–2.5?
Mercury     0.387     0.074       no
Earth       1.000     0.192       no
Jupiter     5.204     1.000       yes
Saturn      9.583     1.841       yes
Uranus     19.19      3.688       no
```

So `Ymin 0.4` is 2.08 AU (inner asteroid belt) and `Ymax 2.5` is 13.0 AU (between Saturn
and Uranus). **The black centre of the render is not a cavity around a star — it is where
the modelled disk stops.** Do not label it as the star, and do not "explain" it as a gap.
Earth's orbit has always been outside the grid. `SigmaSlope 0` = flat surface density; the
disk mass inside the domain is 1.22% of the star.

Planet config (`planets/*.cfg`), one line per planet:

```
Name   distance   mass   accretion   FeelsDisk   FeelsOthers
Jupiter   1.0     0.001    0.0          NO          NO
```

- `FeelsDisk` = the disk's gravity acts on the planet (i.e. it migrates).
- `FeelsOthers` = other planets' gravity acts on it. Both govern the force **on** that
  planet; the gas always feels the planet.
- **`IndirectTerm Yes` couples planets even when `FeelOthers` is NO** — the star's reflex
  motion transmits the coupling. Measured: two planets give a 7% radius oscillation that
  vanishes at `IndirectTerm NO`. Use `IndirectTerm NO` for clean single-planet comparisons.
- The mass in the config is in stellar masses (Jupiter ≈ 1e-3).

### Benchmarking honestly

This machine's noise floor, measured back to back on one binary: **±2%** run-to-run, and
the baseline drifted **+29%** between two sessions on identical code.

- **A wall-clock A/B cannot resolve an effect below ~2% on this machine.** Anything smaller
  needs `cudaEvents` inside the step, clock pinning (`nvidia-smi -lgc`, root), or many
  reps with a median.
- **Interleave reps** (f64, f32, f64, f32, …) so thermal drift hits both arms equally.
- **Record the power state.** Battery + `quiet` + `powersave` measured 1.31x slower than
  AC/performance. An absolute time without the power state is meaningless.
- **Quote the fine-step count beside every wall time.** `ms/coarse` is only comparable at
  equal fine-step counts — a weaker planet needs far fewer fine steps, and comparing
  against it reads as a phantom regression.
- **`numpy` is not a benchmark for a GPU code path.**

Measured cost model (RTX 4060 laptop, float64, fixed domain r=0.4–2.5):

```
GRID         CELLS     ms/COARSE   FINE/COARSE   s/ORBIT   VRAM
128 x 64      8,192      21.5        6.94         0.43      98 MiB
384 x 128    49,152      51.0       14.24         1.02     104 MiB
768 x 256   196,608     204.5       28.49         4.09     134 MiB
1536 x 512  786,432   1,198.0       54.62        23.96     250 MiB
```

Overhead-bound below ~200k cells; VRAM is never the constraint (~205 bytes/cell).

---

## 7. The live viewer

Producer = the simulation itself (`src/control.c`), not the dump files. Two frames per
coarse step (one at `DT/2`, one at `DT`). Dump files cannot be sub-coarse: `NINTERM` and
`NSNAP` both count coarse steps.

```
sim  --(TCP 127.0.0.1:9100, binary v1 frames)-->  tools/live/live_view.py
                                                        |
                                                        +--> HTTP :8088 --> browser UI
```

The wire format is frozen in `contract/fargo-control-v1.md`: 80-byte header, then
`nplanets × 7 f64`, then `nfields × nx × ny` float32, field-major (`dens, vx, vy`).
Coordinates are the **rotating frame**; the producer never pre-corrects. A consumer that
cannot parse `version` must refuse, not guess.

Start and stop:

```bash
tools/live/start_demo.sh     # builds the par into $FARGO_LIVE_DIR, launches sim + relay
tools/live/restart_bridge.sh # relay only
```

Overrides: `FARGO_LIVE_DIR` (default `~/fargo-live`), `FARGO_BIN`, `FARGO_WEB_DIR`,
`FARGO_PAR`, `NTOT`, `NINTERM`, `MAXORBITS`, `CPORT`, `PORT`, `PLANETS`. All paths derive
from the script's own location, so a fresh clone needs no editing.

Desktop launchers on the laptop point at `/home/nick/fargo-bench/demo-start.sh` and
`demo-stop.sh`, which are wrappers around `tools/live/start_demo.sh` with a two-planet
config. Use the scripts in `tools/live/` when working from the repo.

Two operational facts:

- **The UI bundle is not in the repo** (`tools/live/web/dist` is gitignored, and `node`/`npm`
  are absent on this host). `/meta` and `/frame` work without it; the page 404s until
  somebody builds it. Build on a host with node: `tools/live/build_web.sh` (`npm ci` from
  the committed lockfile, then `vite build`).
- **Pause/Resume is `SIGSTOP`/`SIGCONT` on the sim pid** — a stop-the-world pause. It is
  honestly labelled as such in the UI.

Measured emitter cost: **+0.8%** on 384×128, with dumps unchanged.

### Seek by restart — the only real rewind

A solver cannot be rewound from a buffer. The mechanism is a restart from the nearest
saved state, and three facts decide whether it works:

1. Launch with **cwd = the checkout root**.
2. Run the live sim with **`-k`**, or `RestartSimulation` looks for `gasdensN_0.dat` and
   finds the merged `gasdensN.dat`, then fails.
3. **Reap the child** (`Popen` + `poll()`); an unreaped relaunch becomes a zombie and the
   failure is silent.

Seek granularity **is** the dump cadence. `NINTERM=10` = a saved state every 0.5 orbit,
costing ~4.3 MB/s of NVMe while running.

---

## 8. Current state — defects that are known

`REVIEW-2026-11-11.md` is the authoritative record and it is more complete than this
section. **Read it before planning work.** Status summary so you do not report these as
new discoveries:

**Fixed** (`deaf916`, `e05e677`, `e2fc4ef`): S-1 … S-6, S-8 — all hardcoded
`/home/nick/fargo-bench` paths, `live_view.py` argument parsing (it now rejects unknown
flags), `plot_disk.py` dtype inference, missing `INSTALL.md` and `package-lock.json`.

**Open — sharing / correctness / robustness:**

| ID | What | Where |
|---|---|---|
| S-7 | Radial extent hardcoded in the viewer (`RMIN 0.4`, `RMAX 2.5`, `2.62`); the frame header carries no geometry, so a consumer cannot adapt. A changed domain draws a wrong picture with plausible numbers | `tools/live/web/src/lib/fargo.ts:24,25,120,160,441` |
| C-1 | `orbit = t * omega / 2π`. Under `Frame=G` omega is recomputed each step, so this is a rate times total time, not accumulated phase. Use the header's `theta / 2π` | `live_view.py:98`, `App.tsx:181` |
| C-2 | `cwd=WORKDIR or os.path.dirname(PAR)` — the fallback relaunches from the par's directory, which dies before the main loop. Require `--workdir` and fail loudly | `live_view.py:136` |
| C-3 | Web-root check is a bare prefix with no separator; a sibling directory with the same leading characters escapes it | `live_view.py:221` |
| C-4 | `FRAMES` never evicts. ~590 KB/frame × 2/coarse × ~25 coarse/s ≈ **29 MB/s**; 60 orbits ≈ 1.4 GB resident. `buffer_full` is an orbit gate, not a memory gate | `live_view.py:43,99-108` |
| C-5 | `os.kill` with no `try`; a dead pid returns 500 and leaves `META` describing a state never reached | `live_view.py:316` |
| C-10 | Frame parsing has no length check; a wrong-resolution frame throws a bare `RangeError`. Validate `byteLength` against `80 + npl*56 + nfields*nx*ny*4` | `fargo.ts:43-44` |
| C-11 | `plot_disk.py` prints the frame index as "orbits"; only true for the shipped par. Convert from `NINTERM`, `DT`, `Omega` | `plot_disk.py:85` |

**Open — physics (latent, not currently reachable):**

| ID | What | Where |
|---|---|---|
| P-1 | The sink credits the accreted mass **twice** — `mass += dm; vx += dpx/mass` gives `p = m·v + dm·v + dp` where physics says `m·v + dp`. ~5% of planetary momentum at `m_acc ≈ 5.2e-5`, `m = 1e-3`, always along the direction of travel. Correct form: `v_new = (m*v + dp) / (m + dm)`, before the mass is overwritten | `src/accretion.c:180-182` |
| P-2 | The angular-momentum check is a **tautology** — `booking` is algebraically identical to `l_after − l_before` under the update, so `max_L_err` sits at machine precision whatever the transfer does | `src/accretion.c:175-190` |
| C-7 | `sprintf(path, "%sbudget.dat", OUTPUTDIR)` into a fixed buffer, and every MPI rank opens the same file | `src/accretion.c:87` |
| C-8 | `a = sqrt(x*x + y*y)` as the Hill semimajor axis — on an eccentric orbit `r_cap` breathes with the orbit | `src/accretion.c:138` |
| C-9 | `if (acc_frac <= 0.0) acc_frac = 0.2` — a deliberate `FARGO_ACCRETION_FRAC=0` is silently replaced instead of rejected | `src/accretion.c:77-79` |

**Open — parallel builds** (all harmless at `PARALLEL=0`, all wrong at `PARALLEL=1`;
the demo and build recipe are `PARALLEL=0`): M-1 every rank binds the same port; M-2 the
frame has no rank field; M-3 `k` pinned to `NGHZ` so 3D emits only the first plane; M-4
`budget.dat` is per-rank values in one shared file.

**Open — dead code**: D-1 `tools/live/live_view.html` (442 lines) is the earlier
single-file viewer, referenced by nothing, already diverged from `App.tsx`. Either delete
it or state plainly that it is the no-build fallback.

Both physics defects are **latent**: `planets/jupiter.cfg` ships `Accretion 0.0` and
`acc_apply()` returns early when no planet has a positive rate. They matter the moment the
sink is on. Until P-1 is fixed, **do not publish migration or accretion results from this
sink.**

---

## 9. Where the project intends to go

This section is target state, not current capability. Nothing here is implemented unless
§8 says it is. The frozen contract in `contract/fargo-control-v1.md` is the design of
record — treat its schema as binding and its code as aspirational.

### 9.1 Interactive control of a running simulation

Today the browser can only watch, pause, and seek. The contract specifies a full command
channel that is **not implemented**:

```
{"cmd":"hello","proto":1,"client":"..."}         -> {"ok":true,"nx":..,"ny":..,"version":1}
{"cmd":"subscribe","fields":["dens","vx","vy"],"dtype":"f32","every":1}
{"cmd":"get_state"}                              -> scalars, no payload
{"cmd":"pause"} | {"cmd":"resume"}               -> applied at the next coarse-step boundary
{"cmd":"step","n":10}                            -> resume for exactly n boundaries, then pause
{"cmd":"set_param","name":"NU","value":2e-5}
{"cmd":"set_planet","i":0,"mass":0.002}
{"cmd":"set_ntot","value":4000}
{"cmd":"set_pace","sim_time_per_sec":6.283}
{"cmd":"abort"}
```

Every command carries a monotonic `seq`; every ack returns
`{"seq":n,"ok":bool,"applied_at":<frame_id>}` or
`{"seq":n,"ok":false,"class":"static|derived|unknown","reason":"..."}`.

**Parameter mutability is classified and must be enforced, never silently ignored:**

```
dynamic   NTOT, DT, NU, Sys->mass[i], Sys->x/y/z/vx/vy/vz[i]
static    NX, NY, NZ, SETUP, PLANETCONFIG, PLANETMASS, SIGMA0, ASPECTRATIO
derived   OMEGAFRAME, XAxisRotationAngle   (REJECT: writing one alone desynchronises field and frame)
```

The five invariants that decide whether any of this works:

```
I1  a bridge-fed run produces byte-identical dumps to a plain run
I2  a command applies only at a coarse-step boundary, never mid-DT
I3  the producer writes a journal line per applied command; the run is replayable from it
I4  the consumer sees theta and omega every frame and never recomputes theta from t
I5  a producer that cannot fill a field declares nfields smaller, never zero-filled data
```

The only clean latch point is the top of the outer loop in `src/main.c:324` — commands
apply there, before outputs, so "applied at boundary *i*, visible in frame *i*" is exact.
Pause is serviced *inside* the sync point, not by stopping compute; that is what makes
single-step deterministic. `set_param` is a table lookup in `Param Var_Set`, not a set of
bespoke cases.

### 9.2 Unity as the target client

The interface is intended to become a **Unity** application, not the browser UI. The design
decision already taken is: **one frozen binary frame layout, pluggable transport.**

| transport | use | why |
|---|---|---|
| loopback TCP | sim on one host, client on another | ordered commands, trivial C#, survives relocation |
| POSIX shm + double buffer + sequence counter | local, same host | no socket; kernel-enforced read-only via `O_RDONLY` |
| file | replay / batch | same bytes, free audit trail |

Rejected and should stay rejected: Unix socket (uneven Unity C# support), UDP (needs its
own reliability layer for commands), gRPC/ZeroMQ/WebSocket (no dependency tree exists in
this build). **No shared VRAM**: the copy is ~18.7 µs of a 16,700 µs frame — zero-copy
buys microseconds while costing a native plugin, an allocator change and cross-API
semaphores. CUDA IPC also provides no read-only enforcement.

Frame rotation rules a client must obey: `RotatePsys` applies the same `OMEGAFRAME*dt` to
every planet, so **one correction covers the whole scene**. The frame reference is
hardcoded to planet 0, so reordering planets in the `.cfg` silently redefines the frame.
Convert with `inertial_xy = R(+theta) · rotating_xy` and `phi_inertial = phi_grid + theta`;
never compute `theta = OMEGA0*t`; never lerp an angle across the wrap — advance it by
`OMEGAFRAME*dt`.

Pacing means `sim_time_per_sec`, never fps — the mapping is arbitrary. Physics must never
block on a viewer: a full send buffer skips the frame and increments `dropped`.
The contract's `payload_dtype ∈ {f64, f32, u16q}` exists because `gasdens` spans orders of
magnitude and fp16 flushes small densities to zero.

### 9.3 Physics the project wants but does not have

Ranked by payoff per unit work, under the owner's criterion "show the phenomena":

**1. Dust / multifluid — highest payoff, already coded.** The drag implementation is
named `collisions`, not drag, and ships in-tree (`src/collisions.c`,
`setups/fargo_multifluid/` with gas + 3 dust species). This is a **build flag plus a
setup**, not new physics. The work is plumbing N fluids through the frame contract: each
dust species adds one density field, so gas + 3 dust is 12 fields ≈ 2.36 MB/frame and
~118 MB/s at two frames per coarse step. Fine on loopback, far too much over a relayed
hop — so dust viewing is a local affair. Rings and traps appear within a few thousand
orbits.

**2. Self-gravity — genuinely absent, must be written.** No Poisson solver, no FFTW,
nothing to enable. Requires a Poisson solve (cuFFT on a coarse mesh with softening ~H, or
azimuthal FFT plus radial convolution) **and** a cooling model. Do not add the gravity
alone: the gas is isothermal, so `beta = t_cool·Omega = 0`, which is already deep in the
fragment-everything regime. Adding the Poisson solve without a cooling time makes the disk
shatter into clumps no real disk would produce. Measured need: `Q = 25` at `r=1` and
`Q = 4.0` at `r=2.5`, so gas self-gravity is an **outer-disk** phenomenon here, not
something to chase at Jupiter's orbit.

**3. MHD — skip.** The transport effect is already emulated: `Nu = 1e-5` corresponds to
`alpha = 4e-3`, inside the observed 1e-3 … 1e-2 range. A spatially varying alpha buys most
of the visible structure for none of the cost.

**4. Radiative transfer — only matters once self-gravity exists.** Irrelevant today.

Also worth knowing: the **accretion sink is a local addition whose momentum transfer is
wrong (P-1)** and whose verification cannot detect that (P-2). It is a research
instrument, not a result-generating one, until both are fixed.

### 9.4 The UI target

The graded requirement is *"interlinked multiple views"*. Part of this already exists in
`tools/live/web/src/App.tsx` (413 lines) and is worth knowing before you add anything:
the disk canvas is linked to a `ProfilePlot` that shows the radial Σ profile, **computed
client-side from each incoming frame** by `radialProfile(f)` and updated on an interval
(`PROF_MS`). There is no profile endpoint in the relay — do not go looking for one.

The direction of travel is more coordinated views over the same frame stream:

```
disk render (field / residual flow)  <-->  radial profile Σ(r), gap depth   [partly exists]
planet track (a(t), e(t), mass)      <-->  time scrubber over the RAM ring
angular-momentum / mass budget       <-->  the same playhead
```

Everything must stay consistent with §9.1's invariants: the client composes from `theta`
and `omega` in the header, and any parameter write goes through the mutability table.
A view that recomputes phase from `t` will drift (C-1) — fix the class of bug, not the
instance.

Note the bandwidth consequence of adding views: the frame already carries 3 float32
fields (~590 KB at 384×128) and one dust species would push it to 6 fields. New views
should consume the frame the disk view already has, not request a second stream.

### 9.5 What "done" would look like

- A person unfamiliar with the code can build it from `INSTALL.md` and see a running disk.
- A viewer can be driven — parameters changed at boundaries, single-stepped, paced —
  with every command journalled and the run replayable.
- The picture is physically legible: labelled radii in AU, the disk edge not mislabelled
  as a star, the gap-opening flow visible as a residual.
- At least one phenomenon beyond a single planet in a static disk is shown (dust rings,
  or a second planet's coupled orbit).
- Defects in §8 that touch what is demonstrated are closed, each with a test that fails
  without the fix.

---

## 10. Working rules

- **Do not modify infrastructure, services, or the host.** No installing packages, no
  editing system config, no touching other projects. The only writable surface is this
  checkout plus a scratch directory you create outside the Nextcloud sync root.
- **No `git add -A`.** Stage explicit paths. Commit on `local/instrumentation` only.
- **Do not trust a claim you have not run.** If you say a build works, run it and show the
  self-reporting evidence (`REALTYPE`, field size, kernel signature). A placeholder that
  exits 0 proves nothing.
- **Distinguish measured from inferred from unknown** when you report. The owner reads the
  work, not the summary: quote the object — the log line, the row, the file excerpt.
- **A measurement that contradicts an assumption makes the assumption the prime suspect.**
  This codebase has produced at least three instrument faults that looked like physics
  bugs. Check the instrument before the code.
- **When you change build flags or the `.par`, say what you changed and re-verify** with
  one of the checks in §4.
- **Report defects as file:line plus consequence**, severest first, and separate behaviour
  defects from portability issues from dead code that will drift.
- **Prefer the visible artifact over solver refinement** when effort is equal — §2.
- **Every fix names the test that fails without it.** A fix with no failing case is not
  verified, it is merely asserted.
- Nothing here is authorised to be pushed, published, or shared.

---

## 11. Where the rest of the knowledge is

```
INSTALL.md                     install and run for a stranger (upstream build path)
REVIEW-2026-11-11.md           the authoritative review of every local addition
contract/fargo-control-v1.md   the frozen frame layout, semantics, mutability classes, invariants
plot_disk.py                   turn snapshots into a video (dtype inferred from file size)
tools/live/live_view.py        the relay: --help lists every option
tools/live/start_demo.sh       one-command demo launch
```

Reference material for the solver's internals (parameter registry, planet system, snapshot
formats) is the upstream documentation plus the source; this file only covers what is
local, non-obvious, or has already cost somebody a day.
