"""Compare complete Tab5 TCP probe logs. Report incomplete runs explicitly."""
import argparse
import re
from pathlib import Path
from statistics import mean, median

phase = re.compile(r'NETCHECK phase=(\d+) mode=(\w+) bytes=(\d+) us=(\d+)')
perf = re.compile(r'AXPERF empty=(\d+) full=(\d+) malformed=(\d+) txdrop=(\d+) rxpeak=(\d+) poolpeak=(\d+)')

def report(path):
    data = path.read_text(errors='replace')
    samples = phase.findall(data)
    print(path, len(samples), 'phases')
    if not samples or data.count('NETCHECK complete') != 1 or 'assert failed' in data or 'NETCHECK incomplete' in data:
        raise ValueError('not one complete run')
    for expected, (index, mode, size, duration) in enumerate(samples, 1):
        if int(index) != expected or mode != ('continuous' if expected%2 else 'ack') or int(size) != 128*87552 or int(duration)<=0:
            raise ValueError('unexpected phase or payload')
    if len(samples)%2:
        raise ValueError('missing paired phase')
    for label in ('continuous', 'ack', 'all'):
        pairs = [(int(size)*8,int(duration)) for _,mode,size,duration in samples if label in (mode,'all')]
        rates = [bits/us for bits,us in pairs]
        effective = sum(bits for bits,_ in pairs)/sum(us for _,us in pairs)
        print(f'{label:10s} mean {mean(rates):.2f} median {median(rates):.2f} range {min(rates):.2f}-{max(rates):.2f} aggregate {effective:.2f} Mbps')
    if len(samples)>6:
        for start in range(0,len(samples),6):
            group=samples[start:start+6]
            bits=sum(int(row[2])*8 for row in group)
            elapsed=sum(int(row[3]) for row in group)
            print(f'phases {start+1:2}-{start+len(group):2} aggregate {bits/elapsed:.2f} Mbps')
    counters = perf.findall(data)
    if counters:
        if len(counters)!=len(samples):
            raise ValueError('missing per-phase metrics')
        col = list(zip(*[list(map(int,row)) for row in counters]))
        print('RX pool exhausted, queue full, decoder rejected, TX failures:',*[sum(c) for c in col[:4]])
        print('peak RX queue and total pool usage:',*[max(c) for c in col[4:]])
    links = re.findall(r'NETCHECK AX900 MHz=(\d+).*?stable=(\d+)',data)
    if links:
        if len(links)!=len(samples) or any(int(freq)<5000 or stable!='1' for freq,stable in links):
            raise ValueError('unstable or missing 5 GHz link')
        print('5 GHz confirmed in each phase')

if __name__=='__main__':
    args=argparse.ArgumentParser(description=__doc__)
    args.add_argument('logs',type=Path,nargs='+')
    for path in args.parse_args().logs:
        report(path)
