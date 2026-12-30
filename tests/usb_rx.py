"""Compile the actual AX900 Bulk IN functions against a deterministic host queue."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

root = Path(__file__).resolve().parents[1]
driver = root / "third_party/ax900/components/ax900"
source = (driver / "ax900_usb.c").read_text()
header = (driver / "ax900_internal.h").read_text()
slots = header[header.index("#ifndef AX_RX_DEPTH_USB"):header.index("struct ax_usb_data")]
pump = source[source.index("static esp_err_t refill_rx("):source.index("\n}",source.index("void ax_pump("))+2]
rx = source[source.index("static void parse_rx("):source.index("static void done_cb(")]
code = slots + r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
enum {ESP_OK,ESP_ERR_INVALID_STATE,ESP_FAIL,USB_TRANSFER_STATUS_COMPLETED,
      USB_TRANSFER_STATUS_ERROR,USB_TRANSFER_STATUS_CANCELED,USB_TRANSFER_STATUS_STALL};
typedef int esp_err_t;
typedef struct transfer {
    int status,num_bytes,bEndpointAddress,device_handle,actual_num_bytes;
    void (*callback)(struct transfer *);
    void *context;
    bool owned;
} usb_transfer_t;
typedef struct {
    usb_transfer_t *rx[AX_RX_SLOTS];
    unsigned rx_pending,rx_held,rx_done_count;
    uint8_t rx_done[AX_RX_SLOTS];
    int64_t rx_empty_at;
    int usb,in_ep;
    bool runtime,rx_flushed,stopping,gone,fault,endpoint_stalled;
} ax900_device_t;
static ax900_device_t *active;
static int submits,allocs,freed,packets,fail_alloc,fail_submit;
#define ESP_LOGW(...)
#define ESP_LOGI(...)
#define usb_host_client_handle_events(c,n) ((void)0)
static int order[16],armed[16];
static bool consume(usb_transfer_t *t){
    assert(!t->owned && packets<16);
    order[packets]=t->actual_num_bytes;
    armed[packets++]=__builtin_popcount(active->rx_pending);
    return true;
}
#define ax_walk_records(...) consume(t)
#ifdef TAB5_UDP_PROBE
static int64_t tick;
#define esp_timer_get_time() (++tick)
#define ax_metric_add(k,x) ((void)(x))
#endif
static void transport_fault(ax900_device_t *d,int e){assert(e!=ESP_OK);d->fault=true;}
static bool resume_data_ep(ax900_device_t *d,usb_transfer_t *t){return t->status==USB_TRANSFER_STATUS_ERROR;}
static int usb_host_transfer_alloc(int bytes,int flags,usb_transfer_t **out){
    assert(bytes==16384 && flags==0);
    if(++allocs==fail_alloc)return ESP_FAIL;
    *out=calloc(1,sizeof **out);return ESP_OK;
}
static void usb_host_transfer_free(usb_transfer_t *t){assert(!t->owned);++freed;free(t);}
static int usb_host_transfer_submit(usb_transfer_t *t){
    assert(!t->owned && t->callback && t->num_bytes==16384);
    for(int i=0;i<AX_RX_SLOTS;i++)if(active->rx[i]==t)assert(!(active->rx_held&(1u<<i)));
    if(++submits==fail_submit)return ESP_FAIL;
    t->owned=true;return ESP_OK;
}
""" + pump + "\n" + rx + r"""
static void complete(unsigned i,int status){
    usb_transfer_t *t=active->rx[i];
    assert(t && t->owned);t->owned=false;t->actual_num_bytes=i;t->status=status;t->callback(t);
}
#ifdef TAB5_RX_PIPE
static void drain(ax900_device_t *d){
    d->stopping=true;
    for(unsigned i=0;i<AX_RX_SLOTS;i++)
        if(d->rx_pending&(1u<<i))complete(i,USB_TRANSFER_STATUS_CANCELED);
    release_rx(d);
    assert(!d->rx_held && !d->rx_pending && !d->rx_done_count);
}
int main(void){
    ax900_device_t d={.runtime=true};active=&d;
    unsigned n=AX_RX_DEPTH_USB;
    assert(start_rx(&d)==ESP_OK && d.rx_pending==(1u<<n)-1);
    for(unsigned i=n;i>0;i--)complete(i-1,USB_TRANSFER_STATUS_COMPLETED);
    assert(!packets && !d.rx_pending && d.rx_done_count==n);
    ax_pump(0);
    for(unsigned i=0;i<n;i++)assert(order[i]==n-1-i && armed[i]==i+1);
    assert(__builtin_popcount(d.rx_pending)==n && !d.rx_held);
    complete(n,USB_TRANSFER_STATUS_ERROR);
    for(unsigned i=0;i<n;i++)if(d.rx_pending&(1u<<i))complete(i,USB_TRANSFER_STATUS_CANCELED);
    ax_pump(0);assert(!d.fault && __builtin_popcount(d.rx_pending)==n);
    drain(&d);
    d=(ax900_device_t){.runtime=true};fail_alloc=allocs+n+1;
    assert(start_rx(&d)==ESP_OK && !d.rx[n]);
    complete(1,USB_TRANSFER_STATUS_COMPLETED);complete(0,USB_TRANSFER_STATUS_COMPLETED);
    ax_pump(0);assert(armed[n]==n-2 && armed[n+1]==n-1);
    drain(&d);
    d=(ax900_device_t){.runtime=true};assert(start_rx(&d)==ESP_OK);
    complete(0,USB_TRANSFER_STATUS_COMPLETED);fail_submit=submits+1;
    ax_pump(0);assert(d.fault && packets==n+2);drain(&d);
    d=(ax900_device_t){.runtime=true};assert(start_rx(&d)==ESP_OK);
    complete(0,USB_TRANSFER_STATUS_COMPLETED);d.gone=true;
    ax_pump(0);assert(packets==n+2);drain(&d);
    assert(freed==allocs-1);
    printf("PASS depth %u: ordered pipeline, spare, recovery, allocation fallback, submit failure, detach\n",n);
}
#else
int main(void){
    ax900_device_t d={.runtime=true};active=&d;
    assert(start_rx(&d)==ESP_OK && d.rx_pending==3);
    complete(0,USB_TRANSFER_STATUS_COMPLETED);
    assert(packets==1 && submits==2 && d.rx_pending==2);
    ax_pump(0);assert(d.rx_pending==3 && submits==3);
    complete(1,USB_TRANSFER_STATUS_ERROR);complete(0,USB_TRANSFER_STATUS_CANCELED);
    assert(!d.fault && packets==1 && !d.rx_pending);
    ax_pump(0);assert(!d.rx_flushed && d.rx_pending==3);
    d.stopping=true;
    complete(1,USB_TRANSFER_STATUS_CANCELED);ax_pump(0);release_rx(&d);
    assert(!freed && d.rx_pending==1);
    complete(0,USB_TRANSFER_STATUS_CANCELED);release_rx(&d);
    assert(freed==2 && !d.rx[0] && !d.rx[1]);
    d=(ax900_device_t){.runtime=true};fail_alloc=allocs+2;
    assert(start_rx(&d)==ESP_OK && d.rx_pending==1 && !d.rx[1]);
    d.gone=true;complete(0,USB_TRANSFER_STATUS_COMPLETED);ax_pump(0);release_rx(&d);
    assert(freed==3 && packets==1);
    d=(ax900_device_t){.runtime=true};fail_submit=submits+2;
    assert(start_rx(&d)==ESP_FAIL && d.fault && d.rx_pending==1);
    ax_pump(0);complete(0,USB_TRANSFER_STATUS_CANCELED);release_rx(&d);
    assert(freed==5);
    d=(ax900_device_t){0};assert(start_rx(&d)==ESP_OK && d.rx_pending==1);
    complete(0,USB_TRANSFER_STATUS_STALL);ax_pump(0);release_rx(&d);
    assert(d.fault && d.endpoint_stalled && freed==6);
    puts("PASS double RX, rearm, flush, drain, disconnect, fallback, submit failure, loader and stall");
}
#endif
"""
with TemporaryDirectory() as temp:
    exe = Path(temp) / "usb-rx"
    for depth in (0,2,3,4):
        flags = ["-DTAB5_UDP_PROBE", "-DTAB5_RX_PIPE", f"-DAX_RX_DEPTH_USB={depth}"] if depth else []
        subprocess.run(["cc","-std=c11","-Wall","-Werror","-fsanitize=undefined",*flags,"-x","c","-","-o",exe],
                       input=code,text=True,check=True)
        subprocess.run([exe],check=True,timeout=10)
