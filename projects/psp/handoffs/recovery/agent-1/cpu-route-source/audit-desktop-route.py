"""Verify a captured Luigi GP route against ENPT records from the supplied course."""

from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import runpy
import struct
import sys

run, source, native_cooker = map(Path, sys.argv[1:])
products = Path('build-macos/Products/WiiCompiled.app/Contents/MacOS/WiiCompiled')
desktop = run / 'WiiCompiled.app/Contents/MacOS/WiiCompiled'
source_hash = sha256((source / products).read_bytes()).hexdigest()
assert sha256(desktop.read_bytes()).hexdigest() == source_hash
assert f'dvd_root={source / "Assets/DATA"}' in (run / 'reference.log').read_text()

cooker = runpy.run_path(str(native_cooker))
kmp = cooker['extract'](source / 'Assets/DATA/files/Race/Course/beginner_course.szs')['course.kmp']
assert kmp[:4] == b'RKMD'
size, sections, header = struct.unpack_from('>IHH', kmp, 4)
assert size == len(kmp)
starts = [header + offset for offset in struct.unpack_from(f'>{sections}I', kmp, 16)]
base, = [start for start in starts if kmp[start:start + 4] == b'ENPT']
count, = struct.unpack_from('>H', kmp, base + 4)
base += 8
points = [struct.unpack_from('>3f', kmp, base + 20 * i) for i in range(count)]

def rows(name):
    return [json.loads(line) for line in (run / name).read_text().splitlines()]

actors = {}
packet_rows = [row for row in rows('cpu-actions.jsonl') if row['event'] == 'packet']
for row in packet_rows:
    assert row['slot'] == 1
    actors.setdefault(row['actor'], []).append(row)

def is_luigi_gp(samples):
    first = samples[0]['route_target']
    return first['point_indices'] == [1, 0, 0] and math.dist(first['position'], points[0]) < 1000.0

racers = [samples for samples in actors.values() if is_luigi_gp(samples)]
assert len(racers) == 1
samples, = racers
assert all(tuple(row['route_target']['point_indices']) in (
    (1, 0, 0), (2, 1, 0), (3, 2, 1), (4, 3, 2)) for row in samples)
steps = []
for row in samples:
    target = row['route_target']
    if not steps or list(steps[-1][0]) != target['point_indices']:
        steps.append((tuple(target['point_indices']), target['mode']))
    assert all(0 <= point < count for point in target['point_indices'])
    assert all(math.isfinite(x) for x in target['position'])
    assert target['position'][1] == points[target['point_indices'][1]][1]

assert [mode for _, mode in steps] == [2, 1, 1, 1]
print('Supplied executable SHA-256', source_hash)
print('Supplied Luigi ENPT KMP SHA-256', sha256(kmp).hexdigest())
print(f'Slot 1 recorded {len(samples)} GP route snapshots, through source tick {samples[-1]["tick"]}.')
print('Target progression and source modes', steps)

drive = rows('cpu-drive-reference.jsonl')
print('Drive-entry samples by transmission', dict(Counter(row['transmission'] for row in drive)))
print('Drive-entry checks with nonzero steering demand',
      sum(row['checks']['drive_steering'] != 0 for row in drive))
print('Output coverage remains open. The return hook produced ambiguous accelerator samples.')
