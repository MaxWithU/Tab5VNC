"""Summarize serial logs by update type. Rates are means of reporting windows."""
import re
import statistics
import sys

pattern = re.compile(r'Turbo ([\d.]+) updates/s, ([\d.]+) Mbps, ([\d.]+) ms render, JPEG=(\d+) lossless=(\d+) copy=(\d+)(?:, wait=([\d.]+) ms crypto=([\d.]+) ms)?')
for path in sys.argv[1:]:
    with open(path, errors="replace") as log:
        rows = [tuple(float(x or 0) for x in m.groups()) for line in log if (m := pattern.search(line))]
    for label, group in [('JPEG-majority', [r for r in rows if r[3] > r[4]+r[5]]),
                         ('other', [r for r in rows if r[3] <= r[4]+r[5]])]:
        if not group:
            continue
        fps, mbps, render, _, _, _, wait, crypto = map(statistics.mean, zip(*group))
        print(path, label, len(group), 'windows', f'{fps:.1f} updates/s {mbps:.2f} Mbps render {render:.2f} ms',
              f'wait {wait:.2f} ms crypto {crypto:.2f} ms' if wait else '')
