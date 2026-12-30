"""Compare Tab5 reporting windows. Use --seconds 25 to exclude later gestures."""
import argparse
import pathlib
import re
import statistics

cli = argparse.ArgumentParser(description=__doc__)
cli.add_argument("logs", type=pathlib.Path, nargs="+")
cli.add_argument("--seconds", type=float, default=25)
cli.add_argument("--target", type=float, default=25)
cli.add_argument("--min-udp", type=int, default=0,
                 help="include only reporting windows with at least this many delivered UDP frames")
args = cli.parse_args()
if args.min_udp < 0:
    cli.error("--min-udp must be nonnegative")
pattern = re.compile(r"\((\d+)\).*Turbo ([\d.]+) updates/s, ([\d.]+) Mbps, ([\d.]+) ms render, .*?wait=([\d.]+) ms crypto=([\d.]+) ms")
for path in args.logs:
    sessions = path.read_text(errors="replace").split("Turbo records: ")[1:]
    for index, text in enumerate(sessions, 1):
        text = text.split("viewer: Disconnected")[0]
        start = re.search(r"\((\d+)\).*Turbo GCM internal=", text)
        if not start:
            continue
        origin = int(start[1])
        samples = []
        prev = origin
        for m in pattern.finditer(text):
            values = tuple(map(float, m.groups()))
            interval = values[0] - prev
            prev = values[0]
            line = text[m.end():].split("\n", 1)[0]
            gap = re.search(r"max_gap_us=(\d+) gaps80=(\d+)", line)
            udp = re.search(r"udp=(\d+) drops=(\d+) fixed=(\d+)", line)
            full = re.search(r"full=(\d+) full_ms=([\d.]+)", line)
            # Filter after advancing prev so excluded desktop time is never
            # counted as an interval belonging to the next video window.
            if args.min_udp and (udp is None or int(udp[1]) < args.min_udp):
                continue
            samples.append((*values, interval, tuple(map(int, gap.groups())) if gap else None,
                            tuple(map(int, udp.groups())) if udp else None,
                            (int(full[1]),float(full[2])) if full else None))
        print(path,index,"session underruns",text.count("underrun happens"))
        if not samples:
            print("  no matching complete windows")
        for label, rows in (("first", [r for r in samples if r[0]-origin<=1000*args.seconds]),
                            ("later", [r for r in samples if r[0]-origin>1000*args.seconds])):
            if not rows:
                continue
            _,fps,rate,render,wait,crypto,duration,gaps,udp,full = zip(*rows)
            # Use elapsed time so a long stall in a reporting window counts in full.
            weighted = sum(f*d for f,d in zip(fps,duration))/max(1,sum(duration))
            print(f"{label}: {len(rows)} windows, {sum(duration)/1000:.2f} s, elapsed avg {weighted:.2f}, window mean {statistics.mean(fps):.2f}, "
                  f"range {min(fps)}–{max(fps)} updates/s, >={args.target:g} {sum(n>=args.target for n in fps)}/{len(rows)}, "
                  f"{statistics.mean(rate):.2f} Mbps, render {statistics.mean(render):.2f} ms, "
                  f"wait {statistics.mean(wait):.2f} ms, crypto {statistics.mean(crypto):.2f} ms")
            if all(gaps):
                print(f"  longest gap {max(g[0] for g in gaps)/1000:.1f} ms, "
                      f">=80 ms {sum(g[1] for g in gaps)} (includes desktop idle)")
            if all(udp):
                good, lost, fixed = (sum(c) for c in zip(*udp))
                print(f"  UDP delivered {good}, discarded {lost}, reconstructed fragments {fixed}")
            if all(full) and (n := sum(count for count, _ in full)):
                avg = sum(count * ms for count, ms in full) / n
                print(f"  {n} direct full JPEG frames, weighted render {avg:.2f} ms")
