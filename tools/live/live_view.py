#!/usr/bin/env python3
"""FARGO3D live relay: consumes v1 frames from the in-process control emitter (src/control.c)
and serves them to the browser over HTTP, with a RAM ring the UI can scrub, clear or truncate.

Path B was the dump-file bridge; this is path C - the producer is the simulation itself, so
frames exist at two per coarse step instead of one per NINTERM.

Controls exposed on POST /control:
  sim_stop / sim_run   SIGSTOP / SIGCONT the simulation
  clear                drop every stored frame (capture continues from wherever the sim is)
  truncate             drop every frame AFTER the playhead index given as {"from": idx}
"""
import array
import json
import math
import os
import re
import signal
import socket
import struct
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
try:
    import numpy as np
except ImportError:
    np = None

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))          # tools/live -> repository root
# Every writable artefact (dumps, logs, pid files) lives under ONE base directory.
# Override with --base-dir or FARGO_LIVE_DIR; nothing outside it is assumed to exist.
BASE = os.environ.get("FARGO_LIVE_DIR") or os.path.join(os.path.expanduser("~"), "fargo-live")
CONTROL_ADDR = ("127.0.0.1", 9100)
PORT = 8088
SIM_PID = None
MAX_ORBITS = 60.0
WEB_DIR = os.path.join(HERE, "web", "dist")            # built by tools/live/build_web.sh
CTRL_LOG = None                                        # resolved to <BASE>/live-controls.log
SIM_LOG = None                                         # resolved to <BASE>/live-sim.log
BIN = None                                             # resolved to <REPO>/fargo3d
PAR = None
WORKDIR = None
_popen = None
DUMPDIR = None
NINTERM = None                                         # taken from the .par unless overridden
DT = None                                              # taken from the .par unless overridden
OMEGA = None                                           # taken from the .par unless overridden
MIME = {".html": "text/html; charset=utf-8", ".js": "text/javascript",
        ".css": "text/css", ".svg": "image/svg+xml", ".png": "image/png",
        ".ico": "image/x-icon", ".json": "application/json", ".map": "application/json"}

FRAMES = []              # list of dicts: index, orbit, t, blob
FORMATION = os.environ.get("FARGO_FORMATION") == "1"
FORMATION_BUFFER_BYTES = 3 * 1024 * 1024 * 1024
LOCK = threading.Lock()
META = {"sim_stopped": False, "buffer_full": False, "error": None,
        "connected": False, "received": 0, "rate": 0.0, "recomputing": False}


def encode_fields_f16(blob):
    """Store v2 fields as independently scaled IEEE binary16; preserve header/planets."""
    nx, ny, nfields = struct.unpack_from("<II4xI", blob, 16)
    nplanets, payload_bytes = struct.unpack_from("<II", blob, 64)
    cells = nx * ny
    offset = 80 + 56 * nplanets
    if not cells or not nfields or payload_bytes != cells * nfields * 4 or len(blob) != offset + payload_bytes:
        raise ValueError("invalid frame for float16 storage")
    scales = []
    parts = [blob[:offset]]
    if np is not None:
        fields = np.frombuffer(blob, dtype='<f4', count=cells * nfields, offset=offset).reshape(nfields, cells)
        if not np.isfinite(fields).all():
            raise ValueError("non-finite field cannot be stored as float16")
        for values in fields:
            scale = float(np.max(np.abs(values))) or 1.0
            parts.append((values / scale).astype('<f2').tobytes())
            scales.append(scale)
        return b''.join(parts), tuple(scales)
    fmt32, fmt16 = '<%df' % cells, '<%de' % cells
    for field in range(nfields):
        values = struct.unpack_from(fmt32, blob, offset + field * cells * 4)
        if not all(map(math.isfinite, values)):
            raise ValueError("non-finite field cannot be stored as float16")
        scale = max(map(abs, values)) or 1.0
        parts.append(struct.pack(fmt16, *(value / scale for value in values)))
        scales.append(scale)
    return b''.join(parts), tuple(scales)


def decode_fields_f16(blob, scales):
    """Reconstruct the original v2 float32 wire layout for existing clients."""
    nx, ny, nfields = struct.unpack_from("<II4xI", blob, 16)
    nplanets, payload_bytes = struct.unpack_from("<II", blob, 64)
    cells = nx * ny
    offset = 80 + 56 * nplanets
    if len(scales) != nfields or payload_bytes != cells * nfields * 4 or len(blob) != offset + cells * nfields * 2:
        raise ValueError("invalid stored float16 frame")
    fmt32, fmt16 = '<%df' % cells, '<%de' % cells
    parts = [blob[:offset]]
    if np is not None:
        fields = np.frombuffer(blob, dtype='<f2', count=cells * nfields, offset=offset).reshape(nfields, cells)
        for field, scale in zip(fields, scales):
            parts.append((field.astype('<f4') * scale).astype('<f4', copy=False).tobytes())
        return b''.join(parts)
    for field, scale in enumerate(scales):
        values = struct.unpack_from(fmt16, blob, offset + field * cells * 2)
        parts.append(struct.pack(fmt32, *(value * scale for value in values)))
    return b''.join(parts)


def capture_frame(frame):
    """Keep history until the byte budget is reached. Caller holds LOCK."""
    if FORMATION and sum(len(item["blob"]) for item in FRAMES) + len(frame["blob"]) > FORMATION_BUFFER_BYTES:
        return False
    FRAMES.append(frame)
    return True


def resolve_paths():
    """Fill in every path derived from BASE. Called once, after the arguments are parsed."""
    global CTRL_LOG, SIM_LOG, BIN
    CTRL_LOG = os.path.join(BASE, "live-controls.log")
    SIM_LOG = os.path.join(BASE, "live-sim.log")
    if BIN is None:
        BIN = os.path.join(REPO, "fargo3d")


def log_control(what):
    if not CTRL_LOG:
        return
    try:
        with open(CTRL_LOG, "a") as f:
            f.write("%s bridge pid=%s action=%s\n" % (time.strftime("%Y-%m-%dT%H:%M:%S"), SIM_PID, what))
    except OSError:
        pass


def recvn(s, n):
    b = bytearray()
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c:
            raise EOFError("peer closed")
        b += c
    return bytes(b)


def stop_sim(reason):
    if SIM_PID is None or META.get("sim_stopped"):
        return
    try:
        os.kill(SIM_PID, signal.SIGSTOP)
        META["sim_stopped"] = True
        log_control("sim_stop reason=%s" % reason)
        print("[relay] sim %d stopped: %s" % (SIM_PID, reason), flush=True)
    except OSError as e:
        META["error"] = repr(e)


def reader():
    """Consume frames from the emitter and append them to the ring."""
    t_win = []
    while True:
        s = None
        try:
            s = socket.create_connection(CONTROL_ADDR, timeout=5.0)
            # Paused simulations can legitimately send nothing for minutes.
            s.settimeout(None)
            META["connected"] = True
            print("[relay] connected to %s:%d" % CONTROL_ADDR, flush=True)
            while True:
                hdr = recvn(s, 80)
                if hdr[0:4] != b"FG3D":
                    raise ValueError("bad magic")
                version = struct.unpack_from("<H", hdr, 4)[0]
                if version not in (1, 2, 3) or (version in (2, 3) and not FORMATION):
                    raise ValueError("unsupported frame version %s" % version)
                fid, dropped, nx, ny, nz, nfields = struct.unpack("<IIIIII", hdr[8:32])
                t, theta, omega, dt = struct.unpack("<dddd", hdr[32:64])
                npl, plen = struct.unpack("<II", hdr[64:72])
                if plen != nfields * nx * ny * 4 or npl > 1000 or plen > 100_000_000:
                    raise ValueError("invalid frame dimensions or payload length")
                body = recvn(s, npl * 56 + plen)
                blob = hdr + body
                scales = None
                if FORMATION and version in (2, 3):
                    blob, scales = encode_fields_f16(blob)
                orbit = (t / (2 * 3.141592653589793) if FORMATION else
                         (t * omega) / (2 * 3.141592653589793) if omega else 0.0)
                with LOCK:
                    stored = capture_frame({"index": fid, "orbit": orbit, "t": t, "blob": blob, "scales": scales})
                    META["received"] += 1
                    META["recomputing"] = False
                    now = time.time()
                    t_win.append(now)
                    while len(t_win) > 2 and now - t_win[0] > 2.0:
                        t_win.pop(0)
                    if len(t_win) > 1:
                        META["rate"] = (len(t_win) - 1) / max(1e-6, now - t_win[0])
                    full = (not stored or orbit >= MAX_ORBITS) and not META.get("buffer_full")
                    if full:
                        META["buffer_full"] = True
                if full:
                    stop_sim("buffer byte limit reached" if not stored else
                             "buffer reached %.1f orbits (max %.1f)" % (orbit, MAX_ORBITS))
        except Exception as e:
            if META.get("connected"):
                META["connected"] = False
                print("[relay] emitter disconnected: %r" % (e,), flush=True)
            time.sleep(1.0)
        finally:
            if s is not None:
                try: s.close()
                except OSError: pass


def launch(extra=None):
    """Start (or restart) the simulation. Returns its pid.

    cwd matters: FARGO3D resolves setups/<setup>/<setup>.bound and planets/*.cfg relative to it,
    so a relaunch from the par's directory dies before the main loop."""
    global _popen
    import subprocess
    env = dict(os.environ)
    env["FARGO_CONTROL_PORT"] = str(CONTROL_ADDR[1])
    args = [BIN] + (extra or []) + [PAR]
    log = open(SIM_LOG, "ab")
    _popen = subprocess.Popen(args, cwd=WORKDIR or os.path.dirname(PAR) or None,
                              stdout=log, stderr=log, stdin=subprocess.DEVNULL, env=env,
                              start_new_session=True)
    return _popen.pid


def kill_sim(pid):
    if pid is None:
        return
    for sig in (signal.SIGCONT, signal.SIGKILL):
        try:
            os.kill(pid, sig)
        except OSError:
            pass
        time.sleep(0.2)


def dump_index_for_orbit(orbit):
    """Restart index = output index. One output every NINTERM coarse steps, each DT long."""
    if NINTERM is None or DT is None or OMEGA is None:
        raise RuntimeError("seek needs Ninterm, DT and OmegaFrame: pass --par, or "
                           "--ninterm / --dt / --omega explicitly")
    if not DUMPDIR:
        raise RuntimeError("seek needs --dumpdir pointing at the simulation's OutputDir")
    per_output = NINTERM * DT * OMEGA / (2 * 3.141592653589793)
    if per_output <= 0:
        return 0
    idx = int(round(orbit / per_output))
    # clamp to what actually exists on disk
    have = []
    try:
        for f in os.listdir(DUMPDIR):
            m = re.match(r"gasdens(\d+)(_\d+)?\.dat$", f)
            if m:
                have.append(int(m.group(1)))
    except OSError:
        return max(0, idx)
    return max(0, min(idx, max(have) if have else 0))


def do_seek(orbit):
    global SIM_PID, OMEGA
    idx = dump_index_for_orbit(orbit)
    META["recomputing"] = True
    META["error"] = None
    META["connected"] = False
    pid = SIM_PID
    kill_sim(pid)
    with LOCK:
        FRAMES.clear()
        META["buffer_full"] = False
        META["sim_stopped"] = False
    time.sleep(0.4)
    newpid = launch(["-s", str(idx)])
    SIM_PID = newpid
    time.sleep(1.5)
    if _popen is not None and _popen.poll() is not None:
        raise RuntimeError("relaunch exited rc=%s - see %s" % (_popen.returncode, SIM_LOG))
    log_control("seek orbit=%.3f dump=%d pid=%d" % (orbit, idx, newpid))
    return idx, newpid


def sim_alive():
    if SIM_PID is None:
        return None
    try:
        os.kill(SIM_PID, 0)
        return True
    except OSError:
        return False


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, code, body, ctype):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path, _, q = self.path.partition("?")
        if path not in ("/frame", "/meta"):
            rel = "index.html" if path in ("/", "/index.html") else path.lstrip("/")
            fp = os.path.normpath(os.path.join(WEB_DIR, rel))
            if fp.startswith(os.path.normpath(WEB_DIR)) and os.path.isfile(fp):
                ext = os.path.splitext(fp)[1]
                with open(fp, "rb") as fh:
                    self._send(200, fh.read(), MIME.get(ext, "application/octet-stream"))
                return
            self._send(404, b"not found", "text/plain")
            return
        if path == "/frame":
            m = re.search(r"(?:^|&)at=(\d+)", q)
            want = int(m.group(1)) if m else None
            with LOCK:
                frames = list(FRAMES)
            if not frames:
                self._send(503, b"no frame yet", "text/plain")
                return
            pick = frames[-1]
            if want is not None:
                cand = [f for f in frames if f["index"] <= want]
                pick = cand[-1] if cand else frames[0]
            blob = pick["blob"]
            if pick.get("scales") is not None:
                blob = decode_fields_f16(blob, pick["scales"])
            self._send(200, blob, "application/octet-stream")
            return
        with LOCK:
            if FRAMES:
                m2 = {"index_first": FRAMES[0]["index"], "index_last": FRAMES[-1]["index"],
                      "orbit_first": round(FRAMES[0]["orbit"], 3),
                      "orbit_last": round(FRAMES[-1]["orbit"], 3),
                      "t_last": FRAMES[-1]["t"], "count": len(FRAMES)}
            else:
                m2 = {"index_first": None, "index_last": None, "orbit_first": None,
                      "orbit_last": None, "t_last": None, "count": 0}
            m2["buffer_bytes"] = sum(len(frame["blob"]) for frame in FRAMES)
            m2["buffer_field_dtype"] = "scaled-float16" if FORMATION else "float32"
        m2.update(META)
        m2.update({"max_orbits": MAX_ORBITS, "sim_pid": SIM_PID, "sim_alive": sim_alive(),
                   "producer": "src/control.c (in-process, 2 frames per coarse step)",
                   "controls": "sim stop/run, clear, truncate"})
        self._send(200, json.dumps(m2).encode(), "application/json")

    def do_POST(self):
        if self.path.partition("?")[0] != "/control":
            self._send(404, b"", "text/plain")
            return
        n = int(self.headers.get("Content-Length") or 0)
        try:
            req = json.loads(self.rfile.read(n) or b"{}")
        except Exception:
            self._send(400, b'{"ok":false}', "application/json")
            return
        action = req.get("action")

        if action == "seek":
            if FORMATION:
                self._send(200, json.dumps({"ok": False, "reason": "restart is not supported for formation runs"}).encode(), "application/json")
                return
            orb = req.get("orbit")
            if orb is None:
                self._send(200, json.dumps({"ok": False, "reason": "missing 'orbit'"}).encode(),
                           "application/json")
                return
            try:
                idx, pid = do_seek(float(orb))
            except Exception as e:
                self._send(200, json.dumps({"ok": False, "reason": repr(e)}).encode(),
                           "application/json")
                return
            self._send(200, json.dumps({"ok": True, "dump": idx, "pid": pid}).encode(),
                       "application/json")
            return

        if action == "clear":
            with LOCK:
                dropped = len(FRAMES)
                FRAMES.clear()
                META["buffer_full"] = False
            log_control("clear dropped=%d" % dropped)
            self._send(200, json.dumps({"ok": True, "dropped": dropped}).encode(),
                       "application/json")
            return

        if action == "truncate":
            frm = req.get("from")
            if frm is None:
                self._send(200, json.dumps({"ok": False, "reason": "missing 'from'"}).encode(),
                           "application/json")
                return
            with LOCK:
                keep = [f for f in FRAMES if f["index"] <= int(frm)]
                dropped = len(FRAMES) - len(keep)
                FRAMES[:] = keep
                META["buffer_full"] = False
            log_control("truncate from=%s dropped=%d" % (frm, dropped))
            self._send(200, json.dumps({"ok": True, "dropped": dropped}).encode(),
                       "application/json")
            return

        if SIM_PID is None or not sim_alive():
            self._send(200, json.dumps({"ok": False, "reason": "no live sim pid"}).encode(),
                       "application/json")
            return
        if action in ("sim_stop", "sim_run"):
            if action == "sim_run" and META.get("buffer_full"):
                self._send(200, json.dumps({"ok": False, "reason": "clear or truncate the full buffer before resuming"}).encode(), "application/json")
                return
            os.kill(SIM_PID, signal.SIGSTOP if action == "sim_stop" else signal.SIGCONT)
            META["sim_stopped"] = (action == "sim_stop")
            log_control(action)
            self._send(200, json.dumps({"ok": True, "sim_stopped": META["sim_stopped"]}).encode(),
                       "application/json")
        else:
            self._send(200, json.dumps({"ok": False, "reason": "unsupported action"}).encode(),
                       "application/json")


OPTIONS = {
    "--base-dir": str, "--web-dir": str, "--bin": str, "--par": str,
    "--workdir": str, "--dumpdir": str, "--pid": int, "--port": int,
    "--control-host": str, "--control-port": int, "--max-orbits": float,
    "--ninterm": int, "--dt": float, "--omega": float,
}

USAGE = """usage: live_view.py [options]

Consumes v1 frames from the in-process emitter (src/control.c) and serves them to a browser.
Paths default to the repository this script lives in, so a fresh clone needs no editing.

  --base-dir DIR        writable working directory for logs, pid files and dumps
                        (default $FARGO_LIVE_DIR, else ~/fargo-live)
  --web-dir DIR         directory served as the UI (default tools/live/web/dist)
  --bin PATH            simulation binary (default <repo>/fargo3d)
  --par PATH            .par of the running simulation; Ninterm, DT and OmegaFrame are
                        read from it for the seek maths
  --workdir DIR         working directory for a relaunch; must be the repository root
  --dumpdir DIR         the simulation's OutputDir, needed for seek
  --pid PID             pid of the running simulation, for stop/run and seek
  --port PORT           HTTP port (default 8088)
  --control-host HOST   emitter host (default 127.0.0.1)
  --control-port PORT   emitter port (default 9100)
  --max-orbits X        stop the simulation when the buffer reaches X orbits
  --ninterm N           override Ninterm read from the .par
  --dt X                override DT read from the .par
  --omega X             override OmegaFrame read from the .par
"""


def die(msg):
    sys.stderr.write("live_view: %s\nsee --help\n" % msg)
    raise SystemExit(2)


def parse_args(argv):
    """Strict: an unrecognised option is an error, never silently ignored."""
    vals = {}
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ("-h", "--help"):
            sys.stdout.write(USAGE)
            raise SystemExit(0)
        if not a.startswith("--"):
            die("unexpected argument %r" % a)
        key, eq, inline = a.partition("=")
        if key not in OPTIONS:
            die("unknown option %s" % key)
        if eq:
            raw = inline
            i += 1
        else:
            if i + 1 >= len(argv):
                die("%s needs a value" % key)
            raw = argv[i + 1]
            i += 2
        if OPTIONS[key] is str:
            vals[key] = raw
        else:
            try:
                vals[key] = OPTIONS[key](raw)
            except ValueError:
                die("%s expects %s, got %r" % (key, OPTIONS[key].__name__, raw))
    return vals


def read_par_values(path, names):
    """FARGO3D .par lines read 'Key   value   # comment'. Return the values asked for."""
    out = {}
    try:
        with open(path, "r", errors="replace") as fh:
            for line in fh:
                s = line.split("#", 1)[0].strip()
                if not s:
                    continue
                parts = s.split()
                if len(parts) >= 2 and parts[0] in names:
                    out[parts[0]] = parts[1]
    except OSError as e:
        die("cannot read %s: %s" % (path, e))
    return out


def main():
    global CONTROL_ADDR, PORT, SIM_PID, MAX_ORBITS, BIN, PAR, DUMPDIR, WORKDIR
    global BASE, WEB_DIR, NINTERM, DT, OMEGA
    v = parse_args(sys.argv[1:])

    if "--base-dir" in v:    BASE = os.path.abspath(v["--base-dir"])
    if "--web-dir" in v:     WEB_DIR = os.path.abspath(v["--web-dir"])
    if "--bin" in v:         BIN = os.path.abspath(v["--bin"])
    if "--par" in v:         PAR = os.path.abspath(v["--par"])
    if "--workdir" in v:     WORKDIR = os.path.abspath(v["--workdir"])
    if "--dumpdir" in v:     DUMPDIR = os.path.abspath(v["--dumpdir"])
    if "--pid" in v:         SIM_PID = v["--pid"]
    if "--port" in v:        PORT = v["--port"]
    if "--max-orbits" in v:  MAX_ORBITS = v["--max-orbits"]
    if "--control-host" in v: CONTROL_ADDR = (v["--control-host"], CONTROL_ADDR[1])
    if "--control-port" in v: CONTROL_ADDR = (CONTROL_ADDR[0], v["--control-port"])
    if "--ninterm" in v:     NINTERM = v["--ninterm"]
    if "--dt" in v:          DT = v["--dt"]
    if "--omega" in v:       OMEGA = v["--omega"]

    os.makedirs(BASE, exist_ok=True)
    resolve_paths()

    if PAR and os.path.isfile(PAR):
        pv = read_par_values(PAR, {"Ninterm", "DT", "OmegaFrame"})
        if NINTERM is None and "Ninterm" in pv:   NINTERM = int(float(pv["Ninterm"]))
        if DT is None and "DT" in pv:             DT = float(pv["DT"])
        if OMEGA is None and "OmegaFrame" in pv:  OMEGA = float(pv["OmegaFrame"])

    if not os.path.isdir(WEB_DIR):
        sys.stderr.write("live_view: warning: no UI bundle at %s - run tools/live/build_web.sh\n"
                         % WEB_DIR)
    if not os.path.isfile(BIN):
        sys.stderr.write("live_view: warning: no simulation binary at %s (needed only for seek)\n"
                         % BIN)

    threading.Thread(target=reader, daemon=True).start()
    print("relay: frames from %s:%d -> http 0.0.0.0:%d  pid %s  max %.1f orbits"
          % (CONTROL_ADDR[0], CONTROL_ADDR[1], PORT, SIM_PID, MAX_ORBITS), flush=True)
    print("relay: base %s  web %s  par %s" % (BASE, WEB_DIR, PAR), flush=True)
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()


if __name__ == "__main__":
    main()
