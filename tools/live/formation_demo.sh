#!/bin/bash
# Dedicated, pid-scoped educational formation demo. Output stays outside the checkout.
set -eu
repo="$(cd "$(dirname "$0")/../.." && pwd)"
classic="${FARGO_DEMO_CLASSIC:-0}"
if [ "$classic" = 1 ]; then
  base="${FARGO_FORMATION_DIR:-$HOME/fargo-bench/classic-demo}"
  bin="${FARGO_BIN:-$HOME/fargo-bench/fargo3d-f64}"
  web="${FARGO_WEB_DIR:-$HOME/fargo-bench/web}"
  template="$repo/setups/fargo/fargo_test.par"
  formation=0
else
  base="${FARGO_FORMATION_DIR:-$HOME/fargo-bench/formation-demo}"
  bin="${FARGO_BIN:-$repo/fargo3d}"
  web="${FARGO_WEB_DIR:-$HOME/fargo-bench/formation-viewer}"
  template="$repo/setups/fargo_multifluid/fargo_multifluid.par"
  formation=1
fi
port="${PORT:-8088}"
cport="${CPORT:-9100}"
relay_python="${FARGO_RELAY_PYTHON:-}"
if [ -z "$relay_python" ]; then
  if [ -x "$HOME/miniconda3/envs/fargo3d/bin/python" ]; then
    relay_python="$HOME/miniconda3/envs/fargo3d/bin/python"
  else
    relay_python=python3
  fi
fi
mkdir -p "$base"

open_viewer() {
  local url="http://127.0.0.1:$port/"
  echo "Formation demo: $url"
  if [ "${FARGO_NO_BROWSER:-0}" != 1 ]; then
    # Wait for xdg-open to hand the request to the desktop before the
    # launcher's terminal exits; backgrounding it can terminate the request.
    if ! xdg-open "$url" >> "$base/browser.log" 2>&1; then
      echo "Could not open the browser automatically; open $url manually." >&2
      return 1
    fi
  fi
}

stop_one() {
  local file="$1" marker="$2" pid cmd
  [ -f "$file" ] || return 0
  pid=$(cat "$file")
  case "$pid" in *[!0-9]*|'') echo "Invalid pid in $file" >&2; return 1;; esac
  if [ -r "/proc/$pid/cmdline" ]; then
    cmd=$(tr '\0' ' ' < "/proc/$pid/cmdline")
    if [[ "$cmd" != *"$marker"* ]]; then
      echo "Refusing to stop pid $pid: it is not this demo" >&2
      return 1
    fi
    kill -CONT "$pid" 2>/dev/null || true
    kill "$pid" 2>/dev/null || true
  fi
  rm -f "$file"
}

case "${1:-start}" in
  stop)
    stop_one "$base/relay.pid" "$repo/tools/live/live_view.py"
    stop_one "$base/sim.pid" "$base/run."
    echo "Formation demo stopped."
    exit 0;;
  start) ;;
  *) echo "Usage: $0 [start|stop]" >&2; exit 2;;
esac

for file in "$base/sim.pid" "$base/relay.pid"; do
  if [ -f "$file" ] && kill -0 "$(cat "$file")" 2>/dev/null; then
    if curl -fsS "http://127.0.0.1:$port/meta" -o /dev/null 2>/dev/null; then
      echo "The formation demo is already running."
      open_viewer
      exit $?
    fi
    echo "A demo process is running but its viewer is unavailable; use the stop button first." >&2
    exit 1
  fi
done
[ -x "$bin" ] || { echo "Missing executable: $bin" >&2; exit 1; }
[ -f "$web/index.html" ] || { echo "Missing viewer: $web/index.html" >&2; exit 1; }
python3 - "$port" "$cport" <<'PY'
import socket, sys, time
for port in map(int, sys.argv[1:]):
    for attempt in range(30):
        with socket.socket() as sock:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                sock.bind(('127.0.0.1', port))
                break
            except OSError as exc:
                if attempt == 29: raise SystemExit('Port %d unavailable: %s' % (port, exc))
                time.sleep(.1)
PY
run=$(mktemp -d "$base/run.XXXXXXXX")
python3 - "$template" "$run" "$classic" "$HOME/fargo-bench/planets_two.cfg" <<'PY'
import re, sys
from pathlib import Path
source, run = Path(sys.argv[1]), Path(sys.argv[2])
text = source.read_text()
classic = sys.argv[3] == '1'
for key, value in [('Ntot', '20000' if classic else '12000'),
                   ('Ninterm', '10' if classic else '20'), ('OutputDir', str(run / 'output'))]:
    text, count = re.subn(r'^'+key+r'\s+.*$', key+' '+value, text, flags=re.M|re.I)
    if count != 1: raise SystemExit('Parameter %s appears %d times' % (key, count))
if classic:
    planets = Path(sys.argv[4])
    if not planets.is_file(): raise SystemExit('Missing planet config: '+str(planets))
    text, count = re.subn(r'^PlanetConfig\s+.*$', 'PlanetConfig '+str(planets), text, flags=re.M|re.I)
    if count != 1: raise SystemExit('PlanetConfig appears %d times' % count)
(run / 'live.par').write_text(text)
PY
cd "$repo"
setsid env FARGO_FORMATION="$formation" FARGO_CONTROL_PORT="$cport" "$bin" -k "$run/live.par" > "$run/sim.log" 2>&1 < /dev/null &
sim=$!
echo "$sim" > "$base/sim.pid"
setsid env FARGO_FORMATION="$formation" "$relay_python" "$repo/tools/live/live_view.py" --control-port "$cport" --port "$port" \
  --base-dir "$base" --web-dir "$web" --pid "$sim" \
  --par "$run/live.par" --workdir "$repo" --dumpdir "$run/output" > "$run/relay.log" 2>&1 < /dev/null &
relay=$!
echo "$relay" > "$base/relay.pid"
for _ in $(seq 1 40); do
  if curl -fsS "http://127.0.0.1:$port/frame" -o /dev/null 2>/dev/null; then
    echo "Logs and output: $run"
    open_viewer
    exit 0
  fi
  if ! kill -0 "$sim" 2>/dev/null || ! kill -0 "$relay" 2>/dev/null; then break; fi
  sleep .5
done
echo "Demo failed to start; inspect $run/sim.log and $run/relay.log" >&2
stop_one "$base/relay.pid" "$repo/tools/live/live_view.py"
stop_one "$base/sim.pid" "$base/run."
exit 1
