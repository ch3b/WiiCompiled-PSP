"""Convert the read-only reference inputs to the native differential probe's stdin."""
import json
from pathlib import Path
import sys


source = Path(sys.argv[1])
for line in source.read_text().splitlines():
    row = json.loads(line)
    fields = (*row['forward'], *row['target_offset'], *row['road_normal'],
              row['gain'], row['source_steer'])
    print(*fields)
