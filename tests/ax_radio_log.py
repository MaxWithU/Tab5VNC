"""Exercise mode attribution separately from throughput arithmetic."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from udp_summary import radio_label

init = "I (10) AXPHY: pid=8d81 firmware=12345678 features=00800300 phy=02000000 map=1 limit=HE80\n"
target = "I (20) AXPHY: target=5745 vht=1 he=0 center_channel=155 blocked=0 selected=VHT80\n"
assoc = "I (30) AXPHY: association status=0 requested=VHT80 primary=5745 width_MHz=40 center_MHz=5755 narrow=1 blocked=0\n"
sweep = "UDPTEST DIRECT phase=1\nUDPTEST complete\n"
info = init + target + assoc
assert radio_label(info+sweep) == " limit=HE80 requested=VHT80 primary=5745MHz width=40MHz"
assert radio_label(info.replace("width_MHz=40","width_MHz=0")+sweep).endswith("width=unknown")
assert radio_label(info.replace("width_MHz=40","width_MHz=80")+sweep).endswith("width=80MHz")
assert not radio_label(sweep)
for stale in [target, init, assoc.replace("status=0","status=1"),assoc.replace("primary=5745","primary=5180")]:
    assert radio_label(info+stale+sweep).endswith("link=unknown")
assert radio_label(info+sweep+assoc)==radio_label(info+sweep)
try:
    radio_label(info+"UDPTEST DIRECT phase=1\n"+assoc+sweep)
except ValueError:
    pass
else:
    raise AssertionError("mid-test association accepted")
print("PASS requested vs negotiated, unknown, stale and changed links")
