# Educational formation stream, version 2

The earlier opt-in `FARGO_FORMATION=1` prototype used the same 80-byte little-endian header and planet records as v1, with header version **2**. Its payload is field-major float32: gas density, gas azimuthal velocity, gas radial velocity, followed by the density of each dust fluid in setup order. The supplied multifluid setup therefore sends six fields. This is a separate version: v1 consumers must reject it. The formation implementation supports only the supplied gas-first serial 2D multifluid setup.

The original configured planet remains index 0. The current implementation permits up to ten new embryos; frame planet count changes on birth. The producer now emits v3, while the relay and viewer retain v2 decoding support. The embryo consumes dust1 with an illustrative, accelerated rule; it is not a prediction of physical planet formation. Fixed-frame simulation time divided by 2π is displayed as reference orbits at code radius 1, not as measured orbital phase.

Restart/seek is intentionally unsupported for formation runs. The relay retains frames until 60 reference orbits or a 3 GiB frame budget, then pauses the simulation rather than discarding the oldest frames. The browser uses the same selected frame and density field for the disk and radial profile.

The relay stores each field in RAM as IEEE float16 after dividing by that field's maximum absolute value, with a separate scale per field. Headers and planet records remain unchanged. When serving `/frame`, the relay multiplies by the scale and reconstructs the float32 payload specified above; this encoding does not change the solver or the wire schema. Very small values relative to a field's peak can still underflow, and stored field values are approximate.
