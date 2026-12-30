"""Run the actual gray test logic with simulated serial, PWM, timing and VSYNC."""
import subprocess
from tempfile import TemporaryDirectory
from pathlib import Path
gray=Path(__file__).with_name('gray_once.h').read_text()
code=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#define ESP_OK 0
#define ESP_ERR_TIMEOUT -1
#define ESP_ERR_INVALID_STATE -2
#define STEP(x) do{int e=(x);if(e)return e;}while(0)
#define ESP_LOGI(tag,fmt,...) ((void)0)
#define CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH 1
#define LEDC_LOW_SPEED_MODE 0
#define pdMS_TO_TICKS(x) (x)
typedef int esp_err_t;
typedef int *esp_timer_handle_t;
typedef struct{void (*callback)(void *);const char *name;} esp_timer_create_args_t;
static unsigned refreshes,duty,on,stopped,index_in,mode;
static int64_t clock_us,expire,lit;
static void (*stop_cb)(void*);
static int ledc_stop(int a,int b,int c){assert(!c);duty=0;stopped++;return 0;}
static int ledc_set_duty(int a,int b,int d){
    assert(b==1 && d==51 && expire>clock_us && !on);
    lit=clock_us;duty=d;on++;return 0;
}
static int ledc_update_duty(int a,int b){return 0;}
static unsigned ledc_get_duty(int a,int b){return duty;}
static int64_t esp_timer_get_time(void){return clock_us;}
static int esp_timer_create(esp_timer_create_args_t *cfg,int **h){stop_cb=cfg->callback;return 0;}
static int esp_timer_start_once(int *h,int64_t delta){expire=clock_us+delta;return 0;}
static int esp_timer_stop(int *h){expire=0;return 0;}
static int esp_timer_delete(int *h){return 0;}
static void vTaskDelay(int ms){
    clock_us+=ms*1000;
    if(expire && clock_us>=expire)stop_cb(NULL);
    if(ms>=990 && mode!=3 && !(mode==4 && on))refreshes+=65;
}
static int usb_serial_jtag_ll_read_rxfifo(uint8_t *out,int n){
    if(mode==1)return -1;
    *out=mode==2?'x':"GRAY-TEST-5\n"[index_in++];return 1;
}

''' + gray[gray.index('#define GRAY_CHANNEL'):] + r'''
int main(void){
    for(mode=0;mode<=4;mode++){
        index_in=duty=on=stopped=refreshes=0;clock_us=expire=lit=0;
        int rc=gray_once();
        assert(!duty);
        if(mode==0)assert(rc==0 && on==1 && stopped==2 && clock_us-lit==5000000);
        else if(mode==4)assert(rc!=0 && on==1 && stopped && clock_us-lit==1000000);
        else assert(rc!=0 && !on);
    }
    puts("PASS 5-second limit, no command, malformed command, unstable warmup and lost refresh");
}
'''
with TemporaryDirectory() as dest:
    exe=Path(dest)/'gray'
    subprocess.run(['cc','-std=c11','-fsanitize=undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True,timeout=5)
