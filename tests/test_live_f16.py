#!/usr/bin/env python3
"""The relay stores scaled half precision but returns valid float32 frames."""
import importlib.util
from pathlib import Path
import struct

path = Path(__file__).resolve().parents[1] / 'tools/live/live_view.py'
spec = importlib.util.spec_from_file_location('live_view_f16', path)
live = importlib.util.module_from_spec(spec)
spec.loader.exec_module(live)

header = bytearray(80)
struct.pack_into('<4sHH', header, 0, b'FG3D', 2, 1)
struct.pack_into('<IIII', header, 16, 4, 1, 1, 3)
struct.pack_into('<II', header, 64, 1, 4 * 3 * 4)
planet = struct.pack('<7d', 1, 2, 3, 4, 5, 6, 7)
values = [1e-5, 1e-8, 0, 3e-4, -1, 2, 0.5, -0.1, 0, 0, 0, 0]
wire = bytes(header) + planet + struct.pack('<12f', *values)
stored, scales = live.encode_fields_f16(wire)
assert len(stored) == 80 + 56 + 12 * 2
assert stored[:136] == wire[:136]
restored = live.decode_fields_f16(stored, scales)
assert len(restored) == len(wire) and restored[:136] == wire[:136]
actual = struct.unpack_from('<12f', restored, 136)
for original, decoded in zip(values, actual):
    assert abs(decoded - original) <= max(1e-12, abs(original) * 0.002), (original, decoded)
assert actual[1] != 0, 'small dust density was erased'
print('PASS: scaled f16 storage halves field bytes and restores f32 frames without erasing small values')
