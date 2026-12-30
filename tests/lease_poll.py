"""Exercise the firmware renewal state machine with a fake UDP peer and clock."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

src = (Path(__file__).resolve().parents[1] / 'main/display_lease.h').read_text()
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/time.h>
#include <errno.h>
#include <string.h>
#include <arpa/inet.h>
static int64_t tick,renewal;
static bool lease_open=true,pad_granted=true,chunk_offer,video_offer,standalone_offer;
static uint8_t lease_id[16]={7};
static char address[]="127.0.0.1";
static int opens,closes,sends,mode;
static int64_t now(void){return tick;}
static bool mac_tag(const uint8_t *p,uint8_t *tag){memset(tag,p[0],32);return true;}
#define mbedtls_ct_memcmp memcmp
#define socket(...) (++opens)
#define connect(...) 0
#define setsockopt(...) 0
#define close(s) (++closes)
#define recv mock_recv
#define send mock_send
static int mock_recv(int s,uint8_t *p,int len,int flags){
    assert(flags==MSG_DONTWAIT && s==opens && len==66);
    if(!mode){errno=EAGAIN;return -1;}
    p[0]=6;memcpy(p+1,lease_id,16);memset(p+17,9,16);mac_tag(p,p+33);
    if(mode==2)p[33]++;
    if(mode==3)p[1]++;
    return mode==4?64:65;
}
static int mock_send(int s,uint8_t *p,int len,int flags){
    assert(flags==MSG_DONTWAIT && s==opens && len==65);
    assert(p[0]==1 || (p[0]==3 && p[17]==9 && p[33]==3));
    sends++;return len;
}
"""
code += src[src.index('static int pending_lease'):src.index('static void display_begin')]
code += src[src.index('static void display_poll'):src.index('\n#else')]
code += r"""
int main(void){
    display_poll();display_poll();assert(opens==1 && sends==1 && closes==0);
    tick=200000;display_poll();assert(closes==1 && sends==1);
    for(mode=1;mode<=4;mode++){
        tick+=5000000;display_poll();display_poll();
        assert(sends==mode+2 && closes==opens && pad_granted && !chunk_offer);
    }
    tick+=5000000;display_poll();lease_open=false;display_end();
    assert(opens==closes && pending_lease<0);
}
"""
with TemporaryDirectory() as tmp:
    subprocess.run(['cc','-std=c11','-x','c','-','-o',tmp+'/test'],input=code,text=True,check=True)
    subprocess.run([tmp+'/test'],check=True)
print('PASS nonblocking renewal, timeout, response checks and cleanup')
