"""Summarize complete, stable pairs of up/down UDP sweep phases from one boot log."""
import argparse
from collections import defaultdict
from pathlib import Path
import re
from udp_probe import RATES, SIZE


def radio_label(log):
    """Label only the association immediately preceding one complete sweep."""
    before, _, rest = log.partition("UDPTEST ")
    if "AXPHY: association" in rest.partition("UDPTEST complete")[0]:
        raise ValueError("association changed during sweep")
    reports = [line for line in before.splitlines() if "AXPHY:" in line]
    if not reports:
        return ""
    def fields(line):
        return dict(re.findall(r"(\w+)=([\w-]+)", line))
    version, target, link = {}, {}, {}
    for line in reports:
        if "AXPHY: pid=" in line:
            version, target, link = fields(line), {}, {}
        elif "AXPHY: target=" in line:
            target, link = fields(line), {}
        elif "AXPHY: association " in line:
            link = fields(line)
    limit = version.get("limit", "unknown")
    if link.get("status") != "0" or link.get("primary") != target.get("target"):
        return f" limit={limit} link=unknown"
    width = link.get("width_MHz", "0")
    actual = f"{width}MHz" if width in ("20","40","80") else "unknown"
    return (f" limit={limit} requested={link.get('requested','unknown')}"
            f" primary={link.get('primary','unknown')}MHz width={actual}")


def summarize(log):
    rows, usb = {}, {}
    profile = None
    for line in log.splitlines():
        parts = dict(re.findall(r"(\w+)=([\d.]+)", line))
        if 'phase' not in parts:
            continue
        phase = int(parts['phase'])
        m = re.search(r"UDPTEST (\w+) phase=", line)
        if m:
            if phase in rows or profile not in (None, m[1]):
                raise ValueError("use exactly one run per log")
            profile = m[1]
            rows[phase] = parts
        elif 'USBTEST phase=' in line:
            if phase in usb:
                raise ValueError("duplicate USB phase")
            usb[phase] = parts
    phases = set(range(1, len(RATES)+1))
    if 'UDPTEST complete' not in log or set(rows) != phases or set(usb) != phases:
        raise ValueError("missing sweep or USB counters")
    groups = defaultdict(list)
    for i, target in enumerate(RATES, 1):
        row = rows[i]
        if (int(row['target']) != target or int(row['stable']) != 1 or
                int(row['sent']) != target*2_000_000//(8*SIZE) or
                int(row['unique'])+int(row['loss']) != int(row['sent'])):
            raise ValueError(f"inconsistent or unstable phase {i}")
        groups[target].append({**row, **usb[i]})
    yield f"{profile}{radio_label(log)}   RX up/down Mbps   loss %   gap max ms   parse us/cb   drained   refill us/event   empty/full"
    for target, pair in groups.items():
        def total(key):
            return sum(int(s[key]) for s in pair)
        def mean(key, denom):
            return f"{total(key)/total(denom):.1f}" if total(denom) else "-"
        gap = max(int(s['gap_us']) for s in pair)
        yield (f"{target:>3}   {float(pair[0]['Mbps']):6.2f}/{float(pair[1]['Mbps']):5.2f}"
               f"   {100*total('loss')/total('sent'):7.3f}   {gap/1000:10.2f}"
               f"   {mean('parse_us','completions'):>11}   {total('drained'):7}"
               f"   {mean('refill_us','drained'):>15}   {total('empty')}/{total('full')}")


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("logs", nargs='+', type=Path)
    for path in cli.parse_args().logs:
        try:
            print(path, *summarize(path.read_text(errors="replace")), sep="\n")
        except (ValueError, KeyError) as exc:
            cli.error(f"{path}: {exc}")
