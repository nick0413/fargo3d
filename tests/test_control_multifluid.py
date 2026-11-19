#!/usr/bin/env python3
"""Integration check: the v1 density field is gas in a multifluid GPU run.

Run from the checkout root with the multifluid binary built as ./fargo3d.
Uses Python's standard library and writes all simulation data to a temporary directory.
"""
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def recv_exact(sock, size):
    data = bytearray()
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise EOFError("frame stream closed")
        data.extend(part)
    return data


def main():
    binary = Path(os.environ.get("FARGO_TEST_BIN", ROOT / "fargo3d"))
    with tempfile.TemporaryDirectory(prefix="fargo-multifluid-") as temp:
        temp = Path(temp)
        par = (ROOT / "setups/fargo_multifluid/fargo_multifluid.par").read_text()
        import re
        for key, value in (("Ntot", "20"), ("Ninterm", "10"),
                           ("OutputDir", str(temp / "output"))):
            par = re.sub(r"^" + key + r"\s+.*$", key + " " + value, par,
                         flags=re.MULTILINE | re.IGNORECASE)
        (temp / "test.par").write_text(par)
        with socket.socket() as port_picker:
            port_picker.bind(("127.0.0.1", 0))
            port = port_picker.getsockname()[1]
        env = dict(os.environ, FARGO_CONTROL_PORT=str(port))
        formation = os.environ.get('FARGO_TEST_FORMATION') == '1'
        if formation:
            env['FARGO_FORMATION'] = '1'
        with (temp / "sim.log").open("w") as log:
            proc = subprocess.Popen([str(binary), "-k", str(temp / "test.par")],
                                    cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
            try:
                deadline = time.monotonic() + 30
                while True:
                    try:
                        sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                        break
                    except OSError:
                        if proc.poll() is not None or time.monotonic() > deadline:
                            raise RuntimeError("emitter did not start: " + (temp / "sim.log").read_text())
                        time.sleep(.02)
                captured = None
                with sock:
                    sock.settimeout(20)
                    while captured is None:
                        header = recv_exact(sock, 80)
                        if header[:4] != b"FG3D":
                            raise AssertionError("invalid frame magic")
                        nx, ny = struct.unpack_from("<II", header, 16)
                        nfields = struct.unpack_from("<I", header, 28)[0]
                        sim_time = struct.unpack_from("<d", header, 32)[0]
                        nplanets, payload = struct.unpack_from("<II", header, 64)
                        body = recv_exact(sock, nplanets * 56 + payload)
                        if abs(sim_time - 10 * .314159265359) < 1e-8:
                            assert nfields == (12 if formation else 3)
                            captured = body[nplanets * 56:]
                if proc.wait(timeout=30) != 0:
                    raise RuntimeError((temp / "sim.log").read_text())
                if formation:
                    for species in range(1, 4):
                        for axis, index in (('vx', 6 + 2 * (species - 1)), ('vy', 7 + 2 * (species - 1))):
                            raw = (temp / f'output/dust{species}{axis}1_0.dat').read_bytes()
                            expected = struct.pack('<%df' % (nx*ny), *struct.unpack('<%dd' % (nx*ny), raw))
                            assert captured[index*nx*ny*4:(index+1)*nx*ny*4] == expected, (species, axis)
                    print('PASS: v3 dust velocity fields match all six snapshot fields')
                    return
                gas = (temp / "output/gasdens1_0.dat").read_bytes()
                dust = (temp / "output/dust3dens1_0.dat").read_bytes()
                gas_f32 = struct.pack("<%df" % (nx * ny), *struct.unpack("<%dd" % (nx * ny), gas))
                dust_f32 = struct.pack("<%df" % (nx * ny), *struct.unpack("<%dd" % (nx * ny), dust))
                assert captured[:nx*ny*4] == gas_f32, "v1 emitted density does not match gas dump"
                assert captured[:nx*ny*4] != dust_f32, "test cannot distinguish gas and dust"
                print("PASS: v1 density matches gas, differs from dust3")
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    proc.wait(timeout=10)


if __name__ == "__main__":
    main()
