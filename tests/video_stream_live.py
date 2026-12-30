"""D2 real UDP loopback. Feedback travels through a test pipe, no screen access."""
from pathlib import Path
from tempfile import TemporaryDirectory
import os,socket,subprocess,sys
root=Path(__file__).resolve().parents[1]
hd='--hd' in sys.argv
args=[v for v in sys.argv[1:] if v!='--hd']
mac=Path(args[0]) if args else root.parents[1]/'MacScreenManager'
jpeg=Path(os.environ.get("JPEG_PREFIX","/opt/homebrew/opt/jpeg-turbo"))
src=mac/'Sources/MacScreenManager'
ssl=Path(os.environ.get("OPENSSL_PREFIX","/opt/homebrew/opt/openssl"))
with TemporaryDirectory() as td:
    t=Path(td)
    (t/'main.swift').write_text('''
import Foundation
import Darwin
import CryptoKit
#if HD
import CoreVideo
UserDefaults.standard.register(defaults:[PictureMode.key:3])
precondition(PictureMode.selected == .hd40)
let encoder=TurboEncoder()
encoder.independentMotion=true
var pixel:CVPixelBuffer?
precondition(CVPixelBufferCreate(nil,1280,720,kCVPixelFormatType_32BGRA,nil,&pixel)==0)
let b=pixel!
func motion(_ index:Int)throws->Data {
    let shift=29-(index/200)%3
    CVPixelBufferLockBaseAddress(b,[])
    let base=CVPixelBufferGetBaseAddress(b)!
    for y in 0..<720 {
        let row=(base+y*CVPixelBufferGetBytesPerRow(b)).assumingMemoryBound(to:UInt32.self)
        for x in 0..<1280 {
            let xx=x+(index%90)*3,yy=y+index%90
            let hash=UInt32(truncatingIfNeeded:xx*131+yy*271) &* 2654435761
            let noise=(hash>>shift)*0x010101
            let rgb=UInt32((xx/4)&255)<<16 | UInt32((yy/3)&255)<<8 | UInt32(((xx/23+yy/27)&1)*110+50)
            row[x]=0xff000000 | ((rgb &+ noise)&0xffffff)
        }
    }
    CVPixelBufferUnlockBaseAddress(b,[])
    return try autoreleasepool{try encoder.frame(b,time:Double(index)/40)!}
}
_=try motion(0) // initial TCP reference
#endif
let port=UInt16(CommandLine.arguments[1])!, feedback=Int32(CommandLine.arguments[2])!
let total=Int(CommandLine.arguments[3])!
let peer=socket(AF_INET,SOCK_DGRAM,0)
var addr=sockaddr_in()
addr.sin_family=sa_family_t(AF_INET);addr.sin_len=UInt8(MemoryLayout<sockaddr_in>.size)
addr.sin_addr.s_addr=inet_addr("127.0.0.1");addr.sin_port=port.bigEndian
let ok=withUnsafePointer(to:&addr){p in
    p.withMemoryRebound(to:sockaddr.self,capacity:1){connect(peer,$0,socklen_t(MemoryLayout<sockaddr_in>.size))}
}
precondition(ok==0)
let v=TurboVideo(peer:peer,port:port,key:SymmetricKey(data:Data(count:16)),standalone:true)!
var frame=Data([70,1,1,0,0,0,0,2,208,5,0]);frame.put32(127000-15)
frame.append(contentsOf:(15..<127000).map{UInt8(truncatingIfNeeded:$0)})
var f=VideoFlight(standalone:true), pacer=VideoPacer()
let clock={ProcessInfo.processInfo.systemUptime}
var peak=0
_ = fcntl(feedback,F_SETFL,O_NONBLOCK)
let start=clock()
for i in 1...total {
    #if HD
    frame=try motion(i)
    guard frame.count<=160000 else{print("oversize",i,frame.count);throw TurboError.format}
    #endif
    let target=max(pacer.deadline,start+Double(i-1)*0.025)
    while clock()<target {
        usleep(UInt32(min(1000,max(1,(target-clock())*1e6))))
    }
    var word:UInt32=0
    while read(feedback,&word,4)==4 {
        let id=Int(UInt32(bigEndian:word))
        _=try f.receipt(id:id,ok:true)
    }
    let sent=clock()
    precondition(!f.full && !f.stalled(at:sent))
    let seq=try f.enqueue(at:sent,bytes:frame.count)
    peak=max(peak,f.pending.count)
    let count=try v.transmit(frame,seq)
    if i<=12 || i==total { print("TX",i,frame.count,"sent_ms",(sent-start)*1000,"seal_ms",(clock()-sent)*1000) }
    pacer.sent(at:sent,bytes:frame.count,packets:count)
}
usleep(150000)
print("TX frames=\\(total) peak_pending=\\(peak)")
''')
    subprocess.run(['swiftc','-O',*(['-DHD'] if hd else []),t/'main.swift',src/'TurboFrames.swift',src/'TurboVideo.swift',src/'TurboAudio.swift','-o',t/'sender'],check=True)
    subprocess.run(['cc','-DLIVE',*(['-DHD','-I',jpeg/'include','-L',jpeg/'lib','-lturbojpeg'] if hd else []),'-O2','-std=c11','-I',ssl/'include',root/'tests/video_stream.c','-L',ssl/'lib','-lcrypto','-o',t/'receiver'],check=True)
    with socket.socket(type=socket.SOCK_DGRAM) as udp:
        udp.bind(('127.0.0.1',0))
        stop,signal=os.pipe()
        statuses,tx=os.pipe()
        num=os.environ.get('FRAME_COUNT','1200')
        rx=subprocess.Popen([t/'receiver',str(udp.fileno()),str(stop),str(tx),num],pass_fds=(udp.fileno(),stop,tx))
        try:
            if hd:
                import select
                # Dynamic loading of the host JPEG decoder can lag behind the
                # sender. Match the real first-frame handshake before UDP starts.
                assert select.select([statuses],[],[],5)[0] and os.read(statuses,4)==b'RDY!'
            subprocess.run([t/'sender',str(udp.getsockname()[1]),str(statuses),num],pass_fds=(statuses,),check=True,timeout=45)
        finally:
            os.close(signal)
            result=rx.wait(timeout=10)
            for f in (stop,statuses,tx):os.close(f)
        assert result==0
