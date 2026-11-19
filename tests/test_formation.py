#!/usr/bin/env python3
"""GPU integration check for the illustrative multi-embryo formation path."""
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get("FARGO_TEST_BIN", ROOT / "fargo3d"))


def run(temp, threshold):
    directory = temp / ("on" if threshold < 10 else "below")
    source = (ROOT / "setups/fargo_multifluid/fargo_multifluid.par").read_text()
    for key, value in (("Ntot", "20" if threshold < 10 else "4"), ("Ninterm", "5"), ("OutputDir", str(directory))):
        source = re.sub(r"^" + key + r"\s+.*$", key + " " + value, source,
                        flags=re.MULTILINE | re.IGNORECASE)
    par = temp / (directory.name + ".par")
    par.write_text(source)
    env = dict(os.environ, FARGO_FORMATION="1", FARGO_FORMATION_THRESHOLD=str(threshold))
    env.pop("FARGO_ACCRETION", None)
    completed = subprocess.run([str(BINARY), "-k", str(par)], cwd=ROOT, env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, timeout=120)
    if completed.returncode:
        raise AssertionError(completed.stdout[-5000:])
    rows = [line.split() for line in (directory / "formation.dat").read_text().splitlines()
            if line and not line.startswith("#")]
    return directory, rows


def main():
    with tempfile.TemporaryDirectory(prefix="fargo-formation-") as path:
        temp = Path(path)
        _, below = run(temp, 999)
        assert not below, "birth occurred below threshold"
        output, rows = run(temp, 1.25)
        assert rows and rows[0][1] == "birth", "no embryo formed"
        births = [row for row in rows if row[1] == "birth"]
        assert len(births) == 10, f"expected capacity of 10 births, got {len(births)}"
        assert any(row[1] == "growth" for row in rows), "embryo did not grow"
        previous = {}
        for row in rows:
            t, dm, mass, x, y, dpx, dpy, before, after = map(float,
                (row[0], row[3], row[4], row[5], row[6], row[7], row[8], row[9], row[10]))
            assert all(map(math.isfinite, (t, dm, mass, x, y, dpx, dpy, before, after)))
            assert dm > 0 and after >= 0
            assert math.isclose(before-after, dm, rel_tol=2e-8, abs_tol=1e-15), row
            planet = int(row[2])
            assert math.isclose(previous.get(planet, 0.0)+dm, mass, rel_tol=1e-12, abs_tol=1e-20), row
            oldpx, oldpy, newpx, newpy = map(float, row[11:15])
            assert math.isclose(newpx-oldpx, dpx, rel_tol=1e-11, abs_tol=1e-20), row
            assert math.isclose(newpy-oldpy, dpy, rel_tol=1e-11, abs_tol=1e-20), row
            previous[planet] = mass
        positions = [(float(r[5]), float(r[6])) for r in rows if r[2] == births[0][2]]
        assert max(math.hypot(x-positions[0][0], y-positions[0][1]) for x, y in positions) > .05
        assert (output / "planet1.dat").exists(), "embryo missing from planet outputs"
        print("PASS: threshold, multiple births, mass transfer, growth and orbital motion")


if __name__ == "__main__":
    main()
