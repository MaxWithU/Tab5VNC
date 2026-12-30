"""Summarize Tab5 UDP scheduling sweeps, optionally exporting per-phase counters."""
import argparse
import csv
from collections import defaultdict
from pathlib import Path
import re

def phases(log, partial=False, sender=None):
    # The serial target field selects the expected count. A faster sender can
    # transmit the same count in less time. Attribute rates using its log.
    tx={}
    for line in (sender or "").splitlines():
        if not line.startswith("phase="):
            continue
        values=dict(re.findall(r"(\w+)=([\d.]+)",line))
        index=int(values['phase'])
        if index in tx:
            raise ValueError("duplicate sender phase")
        tx[index]=values
    if sender is None:
        raise ValueError("server.log required: the device reports packet budgets, not pacing rates")
    if not partial and set(tx)!=set(range(1,37)):
        raise ValueError("incomplete sender log")
    records=defaultdict(dict)
    for line in log.splitlines():
        match=re.search(r'\b(SCHED|STACK|UDPTEST DIRECT|USBTEST) phase=(\d+)',line)
        if not match:
            continue
        tag,index=match[1],int(match[2])
        if tag in records[index]:
            raise ValueError("more than one run in this file")
        records[index][tag]=dict(re.findall(r'(\w+)=([\w.]+)',line))
    if not partial and ('UDPTEST complete' not in log or set(records)!=set(range(1,37))):
        raise ValueError("incomplete scheduling sweep")
    for i,r in sorted(records.items()):
        if partial and len(r)<4:
            continue
        if len(r)!=4:
            raise ValueError(f"missing record for phase {i}")
        row={k:v for section in r.values() for k,v in section.items()}
        if row['stable']!='1' or int(row['unique'])+int(row['loss'])!=int(row['sent']):
            raise ValueError(f"unstable or inconsistent phase {i}")
        if int(row['rx0'])+int(row['rx1'])!=int(row['unique']):
            raise ValueError(f"receiver count mismatch in phase {i}")
        expected=(45,50,55,55,50,45)[(i-1)//6]
        if int(row['target'])!=expected or int(row['sent'])!=expected*2_000_000//(8*1286):
            raise ValueError(f"wrong packet budget in phase {i}")
        if i not in tx or tx[i]['sent']!=row['sent'] or int(tx[i]['target']) not in (expected,expected+15):
            raise ValueError(f"sender mismatch in phase {i}")
        row['budget']=row['target']
        row['target']=tx[i]['target']
        row['actual']=tx[i]['actual']
        yield row

def summary(rows):
    groups=defaultdict(list)
    for row in rows:
        groups[int(row['target']),row['policy']].append(row)
    print("rate policy  n Mbps   loss%   in   reject  posted  failed  unique  gap_ms   cpu1% in/post/rx")
    for (rate,policy),g in sorted(groups.items()):
        def total(field):
            return sum(int(r[field]) for r in g)
        def count(field):
            return total(field+'0')+total(field+'1')
        def pct(field):
            return 100*total(field+'1')/max(1,count(field))
        mbps=sum(float(r['Mbps']) for r in g)/len(g)
        gap=max(int(r['gap_us']) for r in g)/1000
        print(f"{rate:4} {policy:6} {len(g)} {mbps:5.2f} {100*total('loss')/total('sent'):7.3f}"
              f" {count('in'):6} {total('reject'):5} {count('post'):7} {total('failed'):7}"
              f" {total('unique'):7} {gap:7.2f}   {pct('in'):3.0f}/{pct('post'):3.0f}/{pct('rx'):3.0f}")

if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('log',type=Path)
    cli.add_argument('--partial',action='store_true')
    cli.add_argument('--csv',type=Path)
    args=cli.parse_args()
    sender=args.log.with_name("server.log")
    rows=list(phases(args.log.read_text(errors='replace'),args.partial,
                     sender.read_text() if sender.is_file() else None))
    summary(rows)
    if args.csv and rows:
        with args.csv.open('w',newline='') as f:
            writer=csv.DictWriter(f,fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
