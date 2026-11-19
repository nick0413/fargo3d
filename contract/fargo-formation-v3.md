# Educational formation stream, version 3

Version 3 retains the v1 header and planet block layout. Each planet record contains
`x, y, z, vx, vy, vz, mass` as seven float64 values. In this solver the positions and
inertial velocity vectors are expressed in the rotating grid axes (`RotatePsys` rotates
both vectors). A consumer converts both to inertial axes with `R(+theta)`; it must not
add `omega × r` to the planet velocity. Grid velocity fields, by contrast, are velocities
in the rotating frame, with azimuthal and radial components.

The v3 float32 payload has 12 fields: gas density, gas azimuthal velocity, gas radial
velocity, dust 1 density, dust 2 density, dust 3 density, then dust 1 azimuthal and
radial velocities, dust 2 azimuthal and radial velocities, and dust 3 azimuthal and
radial velocities. Velocity fields are staggered on their respective cell faces.
Consumers must reject versions or field layouts they do not understand. The relay stores
scaled float16 field copies and returns float32 on HTTP, as in the v2 description.

The browser's optional orbit overlay uses position and inertial velocity to draw a
two-body osculating ellipse in code units (`G = Mstar = 1`). It is an instantaneous
approximation and not the recorded trajectory or a prediction including perturbations.
Unbound and degenerate states are omitted. Flow arrows use the selected fluid's radial
velocity and its azimuthal velocity after subtracting the radial-row azimuthal mean.

The inertial view rotates every layer by the transmitted `theta`. The planet-following
view rotates every layer by minus planet 0's instantaneous angle in the grid, keeping
that planet on the positive x-axis. This display transform works even for a fixed grid
(`Frame F`, `OmegaFrame = 0`) and does not change the solver's frame or its data.
