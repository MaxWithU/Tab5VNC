"""Send actual Swift datagrams through the firmware parity code and check GCM."""
from pathlib import Path
from tempfile import TemporaryDirectory
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.exceptions import InvalidTag
import subprocess,sys
root=Path(__file__).resolve().parents[1]
mac=Path(sys.argv[1]) if len(sys.argv)>1 else root.parents[1]/'MacScreenManager'
src=mac/'Sources/MacScreenManager'
with TemporaryDirectory() as tmp:
    t=Path(tmp)
    (t/'main.swift').write_text('''
import Foundation
import CryptoKit
let n=Int(CommandLine.arguments[1])!
let blocks=try TurboVideo.fragments(Data((0..<n).map{UInt8(truncatingIfNeeded:$0)}),42,SymmetricKey(data:Data(count:16)))
for d in blocks {FileHandle.standardOutput.write(d)}
''')
    subprocess.run(['swiftc','-O',t/'main.swift',src/'TurboFrames.swift',src/'TurboAudio.swift',src/'TurboVideo.swift','-o',t/'send'],check=True)
    subprocess.run(['cc','-I',root/'main','-std=c11','-x','c','-','-o',t/'rx'],check=True,text=True,input='''
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "video_fec.h"
static uint32_t base[(V_MAX+V_LANES)*V_SIZE/4];
int main(int argc,char **argv){
    VideoBlocks v;unsigned fixed=0,n=atoi(argv[1]);
    if(!blocks_init(&v,(uint8_t*)base,n))return 1;
    uint8_t buf[1286];
    while(fread(buf,1,sizeof buf,stdin)==sizeof buf)
        blocks_add(&v,buf[4]*256+buf[5],buf+6,&fixed);
    if(v.missing)return 2;
    fwrite(base,1,n,stdout);
}
''')
    for size in [15,1264,32767,32768,32769,73421,104000,160000]:
        raw=subprocess.check_output([t/'send',str(size)])
        blocks=[raw[i:i+1286] for i in range(0,len(raw),1286)]
        length=size+16*((size+32767)//32768)
        count=(length+1279)//1280
        lanes=len(blocks)-count
        assert lanes==(count+7)//8
        def receive(packets):
            return subprocess.run([t/'rx',str(length)],input=b''.join(packets),capture_output=True)
        def verify(wire):
            plain=b''
            for i,k in enumerate(range(0,len(wire),32784)):
                plain+=AESGCM(bytes(16)).decrypt((42).to_bytes(8,'big')+i.to_bytes(4,'big'),wire[k:k+32784],size.to_bytes(4,'big'))
            assert plain==bytes(i%256 for i in range(size))
        verify(receive(blocks[:count]).stdout)
        verify(receive(blocks[lanes:][::-1]*2).stdout)
        assert receive(blocks[lanes+1:]).returncode==2
        bad=bytearray(blocks[0]);bad[7]^=42
        try:verify(receive([bad]+blocks[1:count]).stdout)
        except InvalidTag:pass
        else:raise AssertionError('corruption accepted')
print('PASS Swift -> firmware, 8 sizes, reordering, duplicates, bursts, missing parity, corrupt tag')
