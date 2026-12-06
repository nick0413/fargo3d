# FARGO3D live control — the TCP transport layer

Status: describes `src/control.c` (producer) and `tools/live/live_view.py` (consumer) as they
are in this tree. The frame bytes are frozen in `contract/fargo-control-v1.md`; this file
covers the connection that carries them. If the code and this file disagree, the code is
right — then fix this file.

## 1. What this layer is, and what it is not

One direction only. The solver opens a listening socket, accepts exactly one client, and
writes whole frames to it. Nothing is ever read from that socket: there is no command
channel, no handshake, no acknowledgement and no reply. Control of the simulation comes
from `SIGSTOP`/`SIGCONT` on the process, and from the relay's HTTP endpoint — both outside
this transport.

```
fargo3d (src/control.c)  --TCP, 127.0.0.1:9100, binary frames-->  live_view.py (reader)
                                                                        |
                                                                        +--HTTP :8088--> browser
```

The relay→browser link is HTTP (`GET /frame`, `GET /meta`, `POST /control`) and is
described in §10 only because it is the one part of the picture that is reachable from
outside the host.

## 2. Socket setup

| Property | Value | Where |
|---|---|---|
| family | `AF_INET`, `SOCK_STREAM` (TCP) | `control.c` `ControlInit` |
| bind address | `INADDR_LOOPBACK` — loopback only, never a routable interface | same |
| port | `FARGO_CONTROL_PORT`; not set, or not in 1..65535, means the emitter stays dormant | same |
| reuse | `SO_REUSEADDR` on the listener, so a restart during `TIME_WAIT` still binds | same |
| backlog | `listen(fd, 1)` — a connection attempt made between frames is held by the kernel until the emitter's next frame tick | same |
| blocking | listener and client socket both `O_NONBLOCK` | same, `ctl_try_accept` |
| send buffer | `SO_SNDBUF` raised to 4 MiB on the accepted socket, so a single large frame (a multifluid frame is about 2.36 MB) can be queued while the relay is busy | `ctl_try_accept` |

If `bind()` fails — usually the port is taken — the emitter prints `CONTROL: bind(N) failed`
and disables itself. The simulation runs on regardless; you simply get no frames.

## 3. Connection lifecycle

- **Accept is polled, not signalled.** `ctl_try_accept()` is called at the top of each
  frame emission. A relay that connects between two frames completes the TCP handshake
  immediately (the kernel holds it in the backlog) but is only taken over by the emitter
  at the next frame tick.
- **Single client, last one wins.** A new connection closes the current one. This is
  deliberate: a killed relay is otherwise only noticed on a failed send, and the emitter
  would hold the dead socket forever, so a restarted relay would connect and receive
  nothing.
- **A dead reader cannot kill the solver.** Sends use `MSG_NOSIGNAL`, and any error other
  than `EAGAIN`, `EWOULDBLOCK`, `EINTR` closes the client instead of propagating.
- The emitter never reconnects upward. It only listens; the reader is the active side.

## 4. Framing, ordering and back-pressure

TCP is a byte stream, so the receiver's job is exact-length reads. The producer guarantees
the following:

- **One frame in flight.** If a previous frame is still partly unsent, the next tick first
  tries to finish it. Only if it completes does the new frame get written; otherwise the
  new frame is discarded and `dropped` is incremented.
- **A short write is not a failed frame.** `ctl_offset` resumes the send on a later tick.
  Frames therefore never interleave and the stream always contains whole frames in order.
- **The solver never blocks.** No send call can stall the hydrodynamics. The cost of a slow
  reader is lost frames, measured and reported, not a slowed simulation.
- **A full send buffer skips a frame.** The emitter does not queue up a backlog of frames;
  it drops and counts.

Loss is visible on the wire, not by silence: `frame_id` (header offset 8) is the count of
fully delivered frames and is monotonic, while `dropped` (offset 12) is cumulative. A gap
in `frame_id` larger than one is frames that were skipped. Both counters are 32-bit and
wrap.

## 5. Emission cadence

Two frames per coarse step, tied to the solver's own stepping and to nothing else:

| call site | when | why |
|---|---|---|
| `ControlTick(dtemp, DTv)` | first fine step where `dtemp >= 0.5 * DTv` | one frame at the midpoint of the `DT` interval |
| `ControlCoarseDone()` | after the fine loop, once per coarse step | one frame at the `DT` boundary |

There is no timer, no sleeping, no wall-clock pacing and no frame-rate target in this
layer. The stream's rate is the solver's rate: a faster grid or a smaller `DT` produces
frames faster, and a paused process produces none. A consumer must therefore treat silence
as "no frames yet", never as a fault — see §7.

## 6. Frame sizes

```
frame bytes = 80 (header) + 56 * nplanets + 4 * nfields * Nx * Ny
```

`Nx` and `Ny` are interior cells only; ghost cells are never on the wire. Worked examples:

| grid | fields | planets | bytes per frame |
|---|---|---|---|
| 384 × 128 = 49,152 | 3 (`dens, vx, vy`) | 2 | 590,016 |
| 384 × 128 | 12 (gas + 3 dust) | 2 | 2,359,488 |

The `version` field of the header is **1** for the three-gas-field frame and **3** for a
formation frame (`FARGO_FORMATION` set), where `nfields = 3 * NFLUIDS`. The payload is
always float32 on the wire, including formation frames; the relay's float16 compression is
a storage decision on its own side and never changes the connection.

Header fields the in-process emitter does not fill: `flags` always has bit 0 (payload
present) set and bits 1 and 2 clear, and `wall_since_prev` (offset 72) is always `0.0`.
A consumer must not depend on either being meaningful from this producer.

## 7. What the consumer must do

`tools/live/live_view.py` is the reference reader. Its rules:

- Connect with a **5 s timeout** for the handshake only, then switch to blocking
  (`settimeout(None)`). A paused simulation can legitimately send nothing for minutes;
  there is no heartbeat and no keepalive, by design.
- Read the 80-byte header, then exactly `nplanets * 56 + payload_bytes` more bytes, in a
  loop. A partial read or an unexpected EOF is an error, not a shorter frame.
- Refuse, never guess, on: bad magic (`FG3D`), a `version` outside {1,2,3}, a version of
  2 or 3 when `FARGO_FORMATION` is not set, `payload_bytes != nfields * nx * ny * 4`, or an
  implausible size (`nplanets > 1000`, `payload_bytes > 100,000,000`).
- On any error: close, wait 1 s, reconnect. The relay is expected to outlive solver
  restarts.

## 8. Endianness and portability

Every field is written with `memcpy` of a native-typed value, under a header documented as
little-endian. That is correct on x86 and on little-endian ARM (anything this code builds
on in practice) and **wrong on a big-endian host**, where the stream would not match the
contract. A producer for a big-endian target would need explicit byte swapping.

## 9. What this layer does not provide

No authentication, no encryption, no access control beyond the loopback bind, no
retransmission or acknowledgment, no heartbeats, no multiple consumers, no flow control
other than dropping frames, and no command path. Loopback binding is the whole of the
security model: any local process on the host can connect, and doing so takes the single
client slot from the viewer.

## 10. The HTTP side, which is the exposed one

`live_view.py` serves the UI and the frame API with `ThreadingHTTPServer` bound to
`0.0.0.0:8088` (`PORT`). Routes: `GET /frame?at=N` (binary frame), `GET /meta` (JSON
state), `POST /control` (JSON commands), plus static files from `tools/live/web/dist`.

There is no authentication on any of them. Anything that can reach port 8088 can read the
frames and post control commands. Bind it to a trusted network, or put it behind a reverse
proxy that authenticates.

## 11. Failure modes

| Symptom | Cause | Check |
|---|---|---|
| no frames ever arrive | `FARGO_CONTROL_PORT` unset, or `bind()` failed | solver log: `CONTROL listening on ...` or `CONTROL: bind(N) failed` |
| frames then silence, process still running | simulation paused (`SIGSTOP`), or between coarse steps on a slow grid | `/meta` `sim_stopped`; `ps -o stat` |
| `frame_id` gaps | the reader was slower than the solver; frames skipped by design | `dropped` in the header and `/meta` `rate` |
| relay loops "connected / disconnected" | solver exited or was restarted; emitter replaces its client | solver log tail |
| huge `dropped` and rising | reader blocked long enough that a frame was still in flight on the next tick | relay process state; frame size × rate against available bandwidth |

## 12. Invariants any replacement transport must keep

The frame layout is frozen and the transport is meant to be replaceable (loopback TCP,
shared memory with a double buffer, or files replayed). A replacement keeps this contract:

1. whole frames, in order, with no interleaving;
2. producer never blocks on the consumer — a slow consumer loses frames, and the loss is
   counted in `frame_id`/`dropped`;
3. exactly one consumer per stream;
4. no data flows back toward the solver;
5. the bytes are identical to what TCP carries today, so the browser UI, and any future
   Unity client, does not change.
