from collections import Counter, defaultdict
import csv
import json
from pathlib import Path
import sys

source, output = map(Path, sys.argv[1:])
with source.open() as file:
    rows = list(csv.DictReader(file))
assert all(all(row.values()) for row in rows[:-1])
if not all(rows[-1].values()):
    rows.pop()
streams = defaultdict(list)
for row in rows:
    streams[int(row['controller'])].append(row)
assert sorted(streams) == list(range(11))
common_ticks = min(map(len, streams.values()))
summary = []
for controller, data in sorted(streams.items()):
    assert [int(row['tick']) for row in data] == list(range(len(data)))
    outside = []
    max_error = 0.0
    bits = Counter()
    for row in data[:common_ticks]:
        buttons = int(row['buttons'])
        x, y = int(row['raw_x']), int(row['raw_y'])
        trick = int(row['trick'])
        if buttons & ~0xf or not (0 <= x <= 14 and 0 <= y <= 14 and 0 <= trick <= 4):
            outside.append((int(row['tick']), buttons, x, y, trick))
        max_error = max(max_error, abs(float(row['stick_x']) - (x-7)/7),
                        abs(float(row['stick_y']) - (y-7)/7))
        for bit, name in enumerate(('accelerate', 'brake', 'item', 'drift')):
            bits[name] += bool(buttons & (1 << bit))
        bits['trick'] += trick != 0
    summary.append({'controller': controller, 'ticks': common_ticks, 'inputs': dict(bits),
                    'outside_host_packet_range': len(outside), 'examples': outside[:10],
                    'stick_max_error': max_error})
output.write_text(json.dumps(summary, indent=2) + '\n')
for row in summary:
    print(row['controller'], row['ticks'], row['inputs'], row['outside_host_packet_range'],
          f"{row['stick_max_error']:.5g}")
print('total', sum(row['ticks'] for row in summary))
