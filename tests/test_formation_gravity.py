#!/usr/bin/env python3
"""GPU integration: tree on/off changes both an embryo and the original planet."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BIN = Path(os.environ.get('FARGO_TEST_BIN', ROOT / 'fargo3d'))

def run(root, active):
    out = root / ('tree' if active else 'off')
    par = (ROOT / 'setups/fargo_multifluid/fargo_multifluid.par').read_text()
    for key, value in [('Ntot','10'), ('Ninterm','5'), ('OutputDir',str(out))]:
        par = re.sub(r'^'+key+r'\s+.*$', key+' '+value, par, flags=re.I|re.M)
    path = root / ('tree.par' if active else 'off.par')
    path.write_text(par)
    env = dict(os.environ, FARGO_FORMATION='1', FARGO_FORMATION_GRAVITY=str(int(active)))
    env.pop('FARGO_ACCRETION', None)
    p = subprocess.run([str(BIN), '-k', str(path)], cwd=ROOT, env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=180)
    assert p.returncode == 0, p.stdout[-4000:]
    assert ('FORMATION mutual Barnes-Hut gravity:' in p.stdout) == active
    def last(n):
        lines=(out / f'bigplanet{n}.dat').read_text().splitlines()
        return [float(x) for x in lines[-1].split()]
    return last(0), last(1)

with tempfile.TemporaryDirectory(prefix='fargo-tree-') as d:
    a,b = run(Path(d),False),run(Path(d),True)
    for i in range(2):
        delta = sum((a[i][k]-b[i][k])**2 for k in (1,2,4,5))**0.5
        assert delta > 1e-9, (i,delta)
        print(f'body {i} on/off position/velocity difference: {delta:.6g}')
    print('PASS: gravity changes both original planet and embryo')
