"""Serve only synthetic data to the named Tab5 for one throughput test."""
import socket, sys, time
from contextlib import closing
host, peer = sys.argv[1:3]
phases = int(sys.argv[3]) if len(sys.argv)==4 else 6
if not 1 <= phases <= 64:
    raise ValueError("expected 1 to 64 phases")
payload = bytes(87552)
with closing(socket.socket()) as listener:
    listener.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
    listener.bind((host,15907))
    listener.listen(1)
    deadline = time.monotonic()+100
    print("listening", flush=True)
    while True:
        listener.settimeout(max(.1,deadline-time.monotonic()))
        sock, addr=listener.accept()
        if addr[0]==peer:
            break
        sock.close()
        if time.monotonic()>deadline:
            raise TimeoutError()
with sock:
    sock.settimeout(15)
    sock.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,1)
    def check(expected):
        if sock.recv(1)!=bytes([expected]):
            raise ValueError("unexpected phase or disconnect")
    for i in range(phases):
        check(i+1)
        sock.sendall(bytes(262144))
        check(0x47)
        start=time.monotonic()
        for j in range(128):
            sock.sendall(payload)
            if i%2 or j==127:
                check(0x41)
        elapsed=time.monotonic()-start
        try:
            mss=sock.getsockopt(socket.IPPROTO_TCP,socket.TCP_MAXSEG)
        except (AttributeError,OSError):
            mss=None
        print(i+1, 'ack' if i%2 else 'continuous',f'{128*len(payload)*8e-6/elapsed:.3f} Mbps',f'mss={mss}',flush=True)
