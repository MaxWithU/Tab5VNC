"""Synthetic RFB server. No desktop access. Run on a trusted LAN."""
import socket, struct, sys, threading, time

def read(c,n):
    b=bytearray()
    while len(b)<n:
        chunk=c.recv(n-len(b))
        if not chunk: raise EOFError()
        b.extend(chunk)
    return b

def serve(c):
    c.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,1)
    c.sendall(b'RFB 003.008\n')
    assert read(c,12)==b'RFB 003.008\n'
    c.sendall(b'\x01\x01')
    assert read(c,1)==b'\x01'
    c.sendall(bytes(4))
    read(c,1)
    fmt=struct.pack('>BBBBHHHBBBxxx',16,16,0,1,31,63,31,11,5,0)
    c.sendall(struct.pack('>HH',1280,720)+fmt+struct.pack('>I',4)+b'Tab5')
    assert read(c,20)[4:]==fmt
    read(c,4*int.from_bytes(read(c,4)[2:],'big'))
    def rect(x,y,w,h,enc=0):
        return struct.pack('>BBHHHHHi',0,0,1,x,y,w,h,enc)
    def bars(w,h):
        return (b''.join(struct.pack('<H',i)*(w//4) for i in [0x138f,0x16b1,0xff08,0xfa84]))*h
    large=(bars(1280,720),bars(1280,720)[::-1])
    small=(bars(320,144),bars(320,144)[::-1])
    for i in range(15):
        assert read(c,10)[0]==3
        assert read(c,6)[0]==5
        c.sendall(rect(i,i,16,16)+bars(16,16))
    for name,duration in [('Raw 720p',12),('Raw 5%',10),('Hextile 720p',10)]:
        start=time.monotonic()
        count=0
        while True:
            t=read(c,1)[0]
            if t==5:
                read(c,5)
                continue
            assert t==3
            read(c,9)
            elapsed=time.monotonic()-start
            if elapsed>=duration:
                print(name,round(count/elapsed,2),'updates/s',flush=True)
                c.sendall(rect(0,0,1,1)+bytes(2))
                break
            if name=='Raw 720p':
                c.sendall(rect(0,0,1280,720)+large[count%2])
            elif name=='Raw 5%':
                c.sendall(rect(480,288,320,144)+small[count%2])
            else:
                c.sendall(rect(0,0,1280,720,5)+(b'\x02'+struct.pack('<H',[0x138f,0x16b1][count%2]))*3600)
            count+=1
    print('Complete',flush=True)
    time.sleep(1)

def listen(port,bench):
    with socket.create_server((sys.argv[1],port)) as s:
        while True:
            c,addr=s.accept()
            with c:
                print(port,addr,flush=True)
                c.settimeout(40)
                try:
                    if bench:c.sendall(bytes(8*1024*1024))
                    else:serve(c)
                except (OSError,EOFError,AssertionError) as e: print(repr(e),flush=True)

if __name__=='__main__':
    threading.Thread(target=listen,args=(15901,True),daemon=True).start()
    listen(15900,False)
