"""Compile the driver's actual decapsulation and enqueue logic against real packet pools."""
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory
root=Path(__file__).resolve().parents[1]
d=root/'third_party/ax900/components/ax900'
source=(d/'ax900_net.c').read_text()
enqueue=source[source.index('_Static_assert(sizeof(((ax_packet_t*)0)'):source.index('void ax_net_receive(')]
code=r'''
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include "ax900_rx.h"
#include "ax900_pool.h"
#include "ax900_metrics.h"
typedef int QueueHandle_t;
static struct {
    atomic_uint generation;
    ax_packet_t *rx_ring[AX_RX_DEPTH];
    unsigned rx_head,rx_tail,eap_queued;
    bool rx_ready;
    int eap_rx;
} net={.generation=42,.rx_ready=true,.eap_rx=2};
static ax_packet_t *got[4];
static unsigned count,dropped;
static bool reject;
static void drain_test_ring(void){
    while(net.rx_tail!=net.rx_head){
        assert(count<4);
        got[count++]=net.rx_ring[net.rx_tail++&(AX_RX_DEPTH-1)];
    }
}
static int xQueueSend(int q,ax_packet_t **p,int timeout){
    drain_test_ring();
    assert(timeout==0 && count<4 && (*p)->generation==42);
    assert(q==2 && (*p)->bytes[12]==0x88 && (*p)->bytes[13]==0x8e);
    if(reject)return 0;
    got[count++]=*p;
    return 1;
}
#define pdTRUE 1
static void ax_packet_count(bool tx,bool drop){assert(!tx && drop);dropped++;}
''' + enqueue + r'''
static uint8_t record[4200],bssid[]={11,12,13,14,15,16};
static uint8_t dst[]={1,2,3,4,5,6},src[]={7,8,9,10,11,12};
static uint8_t *begin(bool qos,bool aggregate,bool protected,unsigned iv){
    memset(record,0,sizeof record);
    record[49]=3;record[48]=aggregate;
    uint8_t *f=record+60;
    f[0]=qos?0x88:8;f[1]=2|(protected?64:0);
    memcpy(f+4,dst,6);memcpy(f+10,bssid,6);memcpy(f+16,src,6);
    return f+(qos?26:24)+iv;
}
static void fill(uint8_t *p,int n,bool auth){
    memcpy(p,"\xaa\xaa\x03\0\0\0",6);p[6]=auth?0x88:8;p[7]=auth?0x8e:0;
    for(int i=0;i<n;i++)p[8+i]=(uint8_t)(i+9);
}
static bool run(uint8_t *end){
    unsigned n=end-record-60;
    record[0]=n;record[1]=n>>8;
    bool ok=ax_decode_rx(record,n+60,3,bssid,enqueue_rx,NULL);
    drain_test_ring();
    return ok;
}
static void verify(unsigned i,int n,bool auth,bool enc){
    ax_packet_t *p=got[i];
    assert(p->len==n+14 && p->encrypted==enc);
    assert(!memcmp(p->bytes,dst,6) && !memcmp(p->bytes+6,src,6));
    assert(p->bytes[12]==(auth?0x88:8) && p->bytes[13]==(auth?0x8e:0));
    for(int j=0;j<n;j++)assert(p->bytes[j+14]==(uint8_t)(j+9));
    ax_pool_release(p);
}
int main(void){
    assert(ax_pool_init()==ESP_OK);
    int sizes[]={0,1,46,1286,1500,1504,1505};
    for(int flags=0;flags<16;flags++)for(unsigned k=0;k<sizeof sizes/sizeof *sizes;k++){
        int n=sizes[k];bool enc=flags&2,auth=flags&4;
        uint8_t *p=begin(flags&1,false,enc,flags&8);
        fill(p,n,auth);
        if(n>1504){assert(!run(p+n+8) && !count);continue;}
        assert(run(p+n+8) && count==1);
        memset(record,0,sizeof record); // USB may reuse storage immediately.
        verify(0,n,auth,enc);count=0;
    }
    for(unsigned iv=0;iv<=8;iv+=8){
        uint8_t *p=begin(true,true,true,iv);
        for(int j=0;j<2;j++){
            memcpy(p,dst,6);memcpy(p+6,src,6);p[12]=0;p[13]=11;fill(p+14,3,j==1);
            p+=j==0?28:25;
        }
        p[-11]=0;assert(!run(p) && !count); // invalid second SNAP: reject entire aggregate
        p[-11]=0xaa;assert(run(p) && count==2);
        verify(0,3,false,true);verify(1,3,true,true);count=0;
    }
    uint8_t *p=begin(false,false,false,0);fill(p,64,false);
    record[70]^=1;assert(!run(p+72));record[70]^=1;
    record[49]=4;assert(!run(p+72));record[49]=3;
    // Saturate the lock-free RX ring and verify overflow drops and releases cleanly.
    net.rx_head=AX_RX_DEPTH;net.rx_tail=0;
    unsigned n=72;record[0]=n;record[1]=0;
    assert(ax_decode_rx(record,n+60,3,bssid,enqueue_rx,NULL) && !count && dropped==1 && !ax_pool_used());
    net.rx_head=net.rx_tail=0;
    reject=true;fill(p,64,true);assert(run(p+72) && !count && dropped==2 && !ax_pool_used());
    reject=false;fill(p,64,false);
    ax_packet_t *held[AX_RX_COUNT];
    for(int i=0;i<AX_RX_COUNT;i++){held[i]=ax_pool_acquire(AX_PACKET_RX);assert(held[i]);}
    assert(run(p+72) && !count && dropped==3);
    fill(p,64,true);assert(run(p+72) && count==1);
    verify(0,64,true,false);
    for(int i=0;i<AX_RX_COUNT;i++)ax_pool_release(held[i]);
    assert(!ax_pool_used() && ax_pool_destroy()==ESP_OK);
    puts("PASS normal/QoS/CCMP, aggregate atomicity, bounds, ownership, EAPOL reservation and queue failure");
}
'''
with TemporaryDirectory() as tmp:
    for flags in (['-DTAB5_RX_BASELINE'],[]):
        exe=Path(tmp)/'ax_receive'
        subprocess.run(['cc','-std=c11','-Wall','-Werror','-fsanitize=undefined',
                        *flags,'-I',d,'-I',root/'tests/ax_host',d/'ax900_pool.c',d/'ax900_metrics.c',
                        '-x','c','-','-o',exe],input=code,text=True,check=True)
        subprocess.run([exe],check=True,timeout=10)
