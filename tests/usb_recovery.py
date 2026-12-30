"""Compile the built HCD error parser and AX900 recovery guard with host mocks."""
from pathlib import Path
import subprocess, tempfile
root=Path(__file__).resolve().parents[1]
def function(path, start):
    text=(root/path).read_text()
    begin=text.index(start)
    return text[begin:text.index('\n}',begin)+2]
parser=function('build/tab5_hal/hcd_dwc.c','static inline void _buffer_parse_error(dma_buffer_block_t *buffer)\n{')
guard=function('third_party/ax900/components/ax900/ax900_usb.c','static bool resume_data_ep(')
code=r'''
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
enum {ESP_OK=0,HCD_PIPE_EVENT_NONE,HCD_PIPE_EVENT_ERROR_XFER,HCD_PIPE_EVENT_ERROR_URB_NOT_AVAIL,
 HCD_PIPE_EVENT_ERROR_OVERFLOW,HCD_PIPE_EVENT_ERROR_STALL,USB_TRANSFER_STATUS_CANCELED,
 USB_TRANSFER_STATUS_NO_DEVICE,USB_TRANSFER_STATUS_ERROR,USB_TRANSFER_STATUS_OVERFLOW,USB_TRANSFER_STATUS_STALL};
typedef struct {int actual_num_bytes,status,bEndpointAddress;} usb_transfer_t;
typedef struct {usb_transfer_t transfer;} urb_t;
typedef struct {urb_t *urb;struct {int pipe_event,was_canceled;} status_flags;} dma_buffer_block_t;
typedef int esp_err_t;
typedef struct {int runtime,associated,fault,gone,stopping,waiting_id,usb;int64_t usb_recovery_start;unsigned usb_recoveries;} ax900_device_t;
static struct {int usb_errors;} state;
static int64_t clock_us=100;
static int fail_clear;
static int64_t esp_timer_get_time(void){return clock_us;}
static int usb_host_endpoint_clear(int dev,int ep){assert(dev==1 && ep==129);return fail_clear;}
#define ESP_LOGW(...)
#define taskENTER_CRITICAL(x)
#define taskEXIT_CRITICAL(x)
''' + parser + '\n' + guard + r'''
int main(void){
    urb_t urb={{1024,0,129}};
    dma_buffer_block_t b={&urb,{HCD_PIPE_EVENT_ERROR_URB_NOT_AVAIL,0}};
    _buffer_parse_error(&b);
    assert(urb.transfer.status==USB_TRANSFER_STATUS_ERROR && !urb.transfer.actual_num_bytes);
    ax900_device_t d={.runtime=1,.associated=1,.usb=1};
    d.waiting_id=1;assert(!resume_data_ep(&d,&urb.transfer));d.waiting_id=0;
    for(int i=0;i<3;i++)assert(resume_data_ep(&d,&urb.transfer));
    assert(!resume_data_ep(&d,&urb.transfer));
    clock_us+=5000001;
    assert(resume_data_ep(&d,&urb.transfer));
    fail_clear=1;assert(!resume_data_ep(&d,&urb.transfer));
    assert(state.usb_errors==4);
    b.status_flags.pipe_event=HCD_PIPE_EVENT_ERROR_STALL;
    _buffer_parse_error(&b);
    assert(urb.transfer.status==USB_TRANSFER_STATUS_STALL && !resume_data_ep(&d,&urb.transfer));
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'test'
    subprocess.run(['cc','-std=c11','-Wall','-Werror','-x','c','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('PASS USB descriptor error, recovery limit, command and stall guards')
