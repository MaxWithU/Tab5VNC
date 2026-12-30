"""Exercise the diagnostic control flow with a mock panel, never a real device."""
import subprocess
from tempfile import TemporaryDirectory
from pathlib import Path
source=Path(__file__).with_name('panel_diag.c').read_text()
code=r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#define IRAM_ATTR
#define RTC_NOINIT_ATTR
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_TIMEOUT -2
#define ESP_ERR_INVALID_STATE -3
#define ESP_RST_POWERON 1
#define GPIO_MODE_OUTPUT 1
#define BSP_LCD_BITS_PER_PIXEL 16
#define BSP_LCD_BACKLIGHT 22
#define BSP_LCD_H_RES 720
#define BSP_LCD_V_RES 1280
#define BSP_FEATURE_LCD 0
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 0
#define ESP_LOGE(...)
#define ESP_LOGI(tag,fmt,...) do{if(0)printf(fmt,__VA_ARGS__);}while(0)
#define esp_err_to_name(e) ((e)?"fail":"ok")
typedef int esp_err_t;
typedef void *esp_lcd_panel_handle_t;
typedef int esp_lcd_dpi_panel_event_data_t;
typedef struct {struct {int phy_clk_src,lane_bit_rate_mbps;} dsi_bus;} bsp_display_config_t;
typedef struct {void *panel;} bsp_lcd_handles_t;
typedef struct {bool (*on_refresh_done)(void*,int*,void*);} esp_lcd_dpi_panel_event_callbacks_t;
static struct {struct {unsigned reg_mipi_dsi_dpiclk_div_num;} peri_clk_ctrl03;} HP_SYS_CLKRST;
static uint16_t pixels[720*1280];
static int64_t time_us;
static esp_lcd_dpi_panel_event_callbacks_t cb;
static int enabled,off,dark,mode,initializations;
static int gpio_set_level(int pin,int value){assert(pin==22 && value==0);return 0;}
static int gpio_set_direction(int pin,int value){return 0;}
static int bsp_display_backlight_off(void){dark++;return 0;}
static int esp_reset_reason(void){return 2;}
static int bsp_i2c_init(void){return 0;}
static int bsp_i2c_get_handle(void){return 1;}
static int i2c_master_bus_reset(int handle){return 0;}
static int bsp_io_expander_init(void){return 1;}
static int bsp_feature_enable(int f,bool on){assert(!on && f==0);return 0;}
static int bsp_display_new_with_handles(const bsp_display_config_t *cfg,bsp_lcd_handles_t *h){
    initializations++;assert(cfg->dsi_bus.lane_bit_rate_mbps==965);h->panel=pixels;
    return mode==1?ESP_FAIL:0;
}
static int esp_lcd_dpi_panel_get_frame_buffer(void *panel,int count,void **buf){*buf=pixels;return 0;}
static int esp_lcd_dpi_panel_register_event_callbacks(void *p,const esp_lcd_dpi_panel_event_callbacks_t *c,void *u){cb=*c;return 0;}
static int esp_lcd_panel_disp_on_off(void *p,bool on){if(on){assert(dark);enabled++;}else off++;return 0;}
static int esp_cache_msync(void *p,size_t n,int flags){
    assert(n==sizeof pixels);
    for(size_t i=0;i<n;i++)assert(!((uint8_t*)p)[i]);
    return 0;
}
#define pdMS_TO_TICKS(ms) (ms)
static int64_t esp_timer_get_time(void){return time_us;}
static void vTaskDelay(int ms){
    time_us+=ms*1000;
    if(ms==1000 && mode!=2)for(int i=0;i<65;i++)cb.on_refresh_done(NULL,NULL,NULL);
}
''' + source[source.index('#define TAG'):] + r'''
int main(void){
    for(mode=0;mode<4;mode++){
        enabled=off=dark=initializations=0;time_us=refreshes=0;
        HP_SYS_CLKRST.peri_clk_ctrl03.reg_mipi_dsi_dpiclk_div_num=mode==3?3:2;
        memset(pixels,0xff,sizeof pixels);
        app_main();
        assert(!cb.on_refresh_done && !in_progress);
        assert(initializations==1 && off==(mode!=1));
        assert(enabled==(mode==0 || mode==2));
        if(mode==0)assert(refreshes==975);
        if(mode==2)assert(time_us<2000000);
    }
    in_progress=DIAG_RUNNING;initializations=0;app_main();
    assert(initializations==0);
    puts("PASS black buffer, 15 samples, init failure, missing refresh, unexpected clock, interrupted boot");
}
'''
with TemporaryDirectory() as folder:
    exe=Path(folder)/'test'
    subprocess.run(['cc','-std=c11','-Wall','-Werror','-fsanitize=undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
