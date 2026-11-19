#!/usr/bin/env python3
"""Formation history must stop at its byte limit, not silently evict frames."""
import importlib.util
from pathlib import Path

path = Path(__file__).resolve().parents[1] / 'tools/live/live_view.py'
spec = importlib.util.spec_from_file_location('live_view', path)
live = importlib.util.module_from_spec(spec)
spec.loader.exec_module(live)
live.FORMATION = True
live.FORMATION_BUFFER_BYTES = 1000
live.FRAMES.clear()
for i in range(100):
    assert live.capture_frame({'index': i, 'blob': b'x' * 10})
assert len(live.FRAMES) == 100 and live.FRAMES[0]['index'] == 0
assert not live.capture_frame({'index': 100, 'blob': b'x'})
assert len(live.FRAMES) == 100 and live.FRAMES[-1]['index'] == 99
del live.FRAMES[50:]
assert live.capture_frame({'index': 100, 'blob': b'x' * 10})
print('PASS: history retains the first frame, stops at its byte cap, and accepts frames after truncation')
