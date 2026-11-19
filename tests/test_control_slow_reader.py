#!/usr/bin/env python3
"""A temporarily slow reader must not corrupt or disconnect a partial v3 frame."""
import os
from pathlib import Path
import re
import socket
import struct
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
binary = Path(os.environ.get('FARGO_TEST_BIN', ROOT / 'fargo3d'))
with tempfile.TemporaryDirectory(prefix='fargo-slow-reader-') as tmp:
    tmp = Path(tmp)
    par = (ROOT / 'setups/fargo_multifluid/fargo_multifluid.par').read_text()
    for name, value in [('Ntot', '300'), ('Ninterm', '100'), ('OutputDir', str(tmp / 'output'))]:
        par = re.sub(r'^' + name + r'\s+.*$', name + ' ' + value, par, flags=re.M | re.I)
    (tmp / 'case.par').write_text(par)
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0)); port = probe.getsockname()[1]
    env = dict(os.environ, FARGO_FORMATION='1', FARGO_CONTROL_PORT=str(port))
    with (tmp / 'sim.log').open('w') as log:
        sim = subprocess.Popen([str(binary), '-k', str(tmp / 'case.par')], cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            end = time.monotonic() + 30
            while True:
                try: sock = socket.create_connection(('127.0.0.1', port), timeout=2); break
                except OSError:
                    if sim.poll() is not None or time.monotonic() > end:
                        raise RuntimeError((tmp / 'sim.log').read_text())
                    time.sleep(.02)
            with sock:
                sock.settimeout(15)
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 65536)
                time.sleep(4.0)
                def read(n):
                    result = bytearray()
                    while len(result) < n:
                        part = sock.recv(n-len(result))
                        if not part: raise AssertionError('stream disconnected on a partial frame')
                        result.extend(part)
                    return result
                previous = -1
                for _ in range(8):
                    header = read(80)
                    assert header[:4] == b'FG3D' and struct.unpack_from('<H', header, 4)[0] == 3
                    frame = struct.unpack_from('<I', header, 8)[0]
                    npl, payload = struct.unpack_from('<II', header, 64)
                    assert frame > previous and payload == 12 * 384 * 128 * 4
                    previous = frame
                    read(npl * 56 + payload)
            print('PASS: slow reader receives complete, ordered frames without reconnecting')
        finally:
            if sim.poll() is None:
                sim.terminate(); sim.wait(timeout=15)
