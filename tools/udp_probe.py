"""One paired-by-IP, fixed-size UDP downlink sweep for the Tab5 probe build."""
import argparse
import ipaddress
import socket
import struct
import time

PORT = 15907
SIZE = 1286
RATES = (25, 30, 35, 40, 45, 50, 50, 45, 40, 35, 30, 25)


def run(host, peer, ready=None, rates=RATES, *, extra_mbps=0):
    with socket.socket() as listener, socket.socket(type=socket.SOCK_DGRAM) as udp:
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((host, PORT))
        udp.bind((host, PORT))
        listener.listen(1)
        listener.settimeout(120)
        print("Waiting for Tab5", flush=True)
        if ready:
            ready.set()
        conn, addr = listener.accept()
        with conn:
            if addr[0] != peer:
                raise ValueError("Unexpected client")
            conn.settimeout(6)
            port, = struct.unpack("!H", conn.recv(2, socket.MSG_WAITALL))
            if port < 1024:
                raise ValueError("Expected ephemeral UDP port")
            udp.connect((peer, port))
            packet = bytearray(SIZE)
            for phase, rate in enumerate(rates, 1):
                if conn.recv(1) != bytes([phase]):
                    raise ValueError("Phase mismatch or disconnect")
                count = rate * 2_000_000 // (8 * SIZE)
                # The device expects the original packet count for each phase.
                # Increase pacing only and record the actual target in the sender log.
                rate += extra_mbps
                start = time.perf_counter_ns()
                for seq in range(count):
                    # Four-packet bursts like TurboVideo. Use absolute deadlines.
                    if seq % 4 == 0:
                        deadline = start + seq * SIZE * 8000 // rate
                        wait = deadline - time.perf_counter_ns()
                        if wait > 0:
                            time.sleep(wait / 1e9)
                    struct.pack_into("!BBI", packet, 0, 0xA5, phase, seq)
                    if udp.send(packet) != SIZE:
                        raise OSError("Short UDP send")
                us = (time.perf_counter_ns() - start) // 1000
                conn.sendall(struct.pack("!I", us))
                print(f"phase={phase} target={rate} sent={count} actual={count*SIZE*8/us:.3f} Mbps", flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for field in ("host", "peer"):
        cli.add_argument(field, type=ipaddress.IPv4Address)
    cli.add_argument("--schedule", action="store_true", help="36 phases for TAB5_SCHED_TEST")
    cli.add_argument("--fast", action="store_true", help="pace scheduler phases at 60/65/70 Mbps")
    cli.add_argument("--extra", type=int, default=0, help="add fixed Mbps offset to pacing rate")
    args = cli.parse_args()
    if args.fast and not args.schedule:
        cli.error("--fast requires --schedule")
    if any(not ip.is_private or ip.is_multicast or ip.is_unspecified for ip in (args.host, args.peer)):
        cli.error("Use explicit LAN addresses only")
    rates = [rate for rate in (45,50,55,55,50,45) for _ in range(6)] if args.schedule else RATES
    extra = 15 if args.fast else args.extra
    run(str(args.host), str(args.peer), rates=rates, extra_mbps=extra)
