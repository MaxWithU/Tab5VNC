"""Extract one row per stage from dark RGB565 / RGB888 stress logs."""
import csv,re,sys
from pathlib import Path
out=csv.writer(sys.stdout)
out.writerow(['format','phase','work','elapsed_us','cycles','mean_ms','refresh_events','event_Hz','underruns'])
for file in sys.argv[1:]:
    s=Path(file).read_text(errors='replace')
    mode=re.findall(r'LOAD_READY rgb=(565|888) backlight=0',s)
    assert len(mode)==1 and 'backlight_off=ESP_OK display_off=ESP_OK' in s and 'done result=ESP_OK' in s
    start=re.search(r'LOAD_QOS default=(\d+,\d+)',s)
    total=re.search(r'LOAD_TOTAL under=(\d+) duty=0 restored=(\d+,\d+)',s)
    assert start and total and start[1]==total[2]
    entries={}
    for g in re.findall(r'LOAD_END stage=(\d+) cycles=(\d+) us=(\d+) events=(\d+) under=(\d+)',s):
        i,n,us,events,miss=map(int,g)
        assert entries.setdefault(i,(n,us,events,miss))==(n,us,events,miss)
    labels=['static','jpeg','full_copy','mixed']
    if 'LOAD_SERIAL sequential=' in s: labels+=['serial','mixed','serial']
    else: labels+=['mixed_qos','mixed_restored']
    assert len(entries)==len(labels)
    for i,work in enumerate(labels):
        n,us,events,miss=entries[i]
        out.writerow([mode[0],i,work,us,n,round(us/n/1000,3) if i else '',events,round(events*1e6/us,2),miss])
    assert int(total[1])>=sum(e[3] for e in entries.values())
