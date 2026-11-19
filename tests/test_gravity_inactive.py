#!/usr/bin/env python3
"""Compare ordinary GPU output with a pre-tree executable when formation is off."""
import os, re, subprocess, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
old = Path(os.environ['FARGO_OLD_BIN'])
new = Path(os.environ.get('FARGO_TEST_BIN', ROOT/'fargo3d'))
with tempfile.TemporaryDirectory(prefix='fargo-tree-inactive-') as td:
    root=Path(td)
    for name,binary in [('old',old),('new',new)]:
        output=root/name
        par=(ROOT/'setups/fargo_multifluid/fargo_multifluid.par').read_text()
        for key,val in [('Ntot','3'),('Ninterm','1'),('OutputDir',str(output))]:
            par=re.sub(r'^'+key+r'\s+.*$',key+' '+val,par,flags=re.I|re.M)
        path=root/(name+'.par'); path.write_text(par)
        env=dict(os.environ,FARGO_FORMATION='0'); env.pop('FARGO_CONTROL_PORT',None)
        p=subprocess.run([str(binary),'-k',str(path)],cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=90)
        assert p.returncode==0,p.stdout[-3000:]
    for field in ('gasdens','gasvx','gasvy','dust1dens','dust2dens','dust3dens'):
        a=(root/'old'/f'{field}3_0.dat').read_bytes(); b=(root/'new'/f'{field}3_0.dat').read_bytes()
        assert a==b,field
    variables=(root/'new'/'variables.par').read_text()
    assert re.search(r'REALTYPE\s+float64',variables)
    assert len((root/'new'/'gasdens0_0.dat').read_bytes())==384*128*8
    print('PASS: formation-off GPU fields byte-identical; solver float64, 393216-byte field')
