"""Wire compatibility and loss tests using the Swift sender and C RX state machine."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess,sys,os
root=Path(__file__).resolve().parents[1]
mac=Path(sys.argv[1]) if len(sys.argv)>1 else root.parents[1]/'MacScreenManager'
src=mac/'Sources/MacScreenManager'
ssl=Path(os.environ.get("OPENSSL_PREFIX","/opt/homebrew/opt/openssl"))
with TemporaryDirectory() as td:
    t=Path(td)
    (t/'main.swift').write_text('''
import Foundation
import CryptoKit
let n=Int(CommandLine.arguments[1])!,seq=Int(CommandLine.arguments[2])!
var f=Data([70,1,1,0,0,0,0,2,208,5,0]);f.put32(n-15)
f.append(contentsOf:(15..<n).map{UInt8(truncatingIfNeeded:$0+seq)})
if CommandLine.arguments.count>3 {f[2]=3}
let blocks=try TurboVideo.fragments(f,seq,SymmetricKey(data:Data(count:16)),standalone:true)
for d in blocks {FileHandle.standardOutput.write(d)}
''')
    subprocess.run(['swiftc','-O',t/'main.swift',src/'TurboFrames.swift',src/'TurboVideo.swift',src/'TurboAudio.swift','-o',t/'sender'],check=True)
    subprocess.run(['cc','-O2','-std=c11','-fsanitize=undefined','-I',ssl/'include',root/'tests/video_stream.c','-L',ssl/'lib','-lcrypto','-o',t/'receiver'],check=True)
    def make(seq,n=73421,invalid=False):
        b=subprocess.check_output([t/'sender',str(n),str(seq)]+(['bad'] if invalid else []))
        assert len(b)%1306==0
        return [b'U'+b[i:i+1306] for i in range(0,len(b),1306)]
    def read(p):
        out=subprocess.check_output([t/'receiver'],input=b''.join(p),timeout=5)
        return [tuple(map(int,l.split())) for l in out.splitlines()]
    def fence(seq):
        return [b'T\x05E'+seq.to_bytes(4,'big'),b'T\x01P']
    for j,n in enumerate((15,1264,32767,32768,32769,73421,127000,160000),10):
        b=make(j,n)
        assert read(b[:1]*2+b[1:])[0][:2]==(n,j)
        # With parity first, the last missing index in each lane is repaired.
        count=(n+16*((n+32767)//32768)+1279)//1280
        lanes=(count+7)//8
        assert read(b[lanes:][::-1])[0][:4]==(n,j,j-1,lanes)
        assert read(b[1:])[0][:4]==(n,j,j-1,1)
    one,two,three=map(make,(1,2,3))
    def flip(block,i):
        x=bytearray(block);x[i]^=1;return bytes(x)
    # Newer valid frame supersedes an unfinished one. Ignore stale datagrams.
    assert read(one[:3]+three[:2]+one+three[2:])[0][:3]==(73421,3,2)
    assert read(one+one+three)[1][:3]==(73421,3,1)
    assert read(one[:2]+[b'W']+two)[0][:2]==(0,1)
    for i in (4,7,11,26):
        assert read([flip(three[0],i)]+one)[0][:3]==(73421,1,0)
    assert read([b'X'+three[0][1:]]+one)[0][:2]==(73421,1)
    assert read([flip(one[0],42)]+one[1:]+two)[0][:2]==(0,1)
    assert read(make(5,invalid=True))[0][:2]==(0,5)
    assert read(fence(2)+one+two+three)[:2]==[(1,0,2,0,2),(73421,3,0,0,3)]
    assert read(fence(3)+fence(2))[1][0]==-1
    print('PASS D2 Swift to C: 8 sizes, reordered FEC, loss, duplicates, stale IDs, timeout, source, tampering, full-only, TCP fences')
