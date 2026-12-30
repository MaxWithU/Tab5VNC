// Static, dark-by-default diagnostic for the Tab5 v3 ST7121 only. No LVGL, media,
// radio, network, credentials or NVS writes. Gray mode needs a serial trigger.
#include <stdint.h>
#include <string.h>
#include "bsp/m5stack_tab5.h"
#include "driver/gpio.h"
#include "esp_cache.h"
#include "esp_attr.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "soc/hp_sys_clkrst_struct.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "DARKLCD"
#define STEP(x) do { esp_err_t r=(x); if(r!=ESP_OK){ \
    ESP_LOGE(TAG,"%s failed: %s",#x,esp_err_to_name(r));return r;} } while(0)
_Static_assert(BSP_LCD_BITS_PER_PIXEL==16 && BSP_LCD_H_RES==720 && BSP_LCD_V_RES==1280,
               "Requires native Tab5 RGB565 geometry");
static uint32_t refreshes;
// Avoid repeatedly initializing the panel if its BSP faults during startup.
static RTC_NOINIT_ATTR volatile uint32_t in_progress;
#define DIAG_RUNNING 0x44524b33u
static bool IRAM_ATTR refresh(esp_lcd_panel_handle_t panel,esp_lcd_dpi_panel_event_data_t *event,void *user){
    __atomic_fetch_add(&refreshes,1u,__ATOMIC_RELAXED);
    return false;
}
#ifdef PANEL_GRAY_ONCE
#include "gray_once.h"
#elif defined(PANEL_LOAD)
#include "panel_load.h"
#endif
static esp_err_t run(esp_lcd_panel_handle_t *panel){
    STEP(bsp_i2c_init());
    STEP(i2c_master_bus_reset(bsp_i2c_get_handle()));
    vTaskDelay(pdMS_TO_TICKS(100));
    if(!bsp_io_expander_init())return ESP_FAIL;
    // Use only the BSP's LCD enable signal. Leave other expander pins alone.
    STEP(bsp_feature_enable(BSP_FEATURE_LCD,false));
    vTaskDelay(pdMS_TO_TICKS(150));
    // Same per-lane rate as BSP v3 bsp_display_lcd_init. Do not override
    // the vendor initialization sequence, porches, pixel clock or pixel format.
    const bsp_display_config_t cfg={.dsi_bus={.phy_clk_src=0,.lane_bit_rate_mbps=965}};
    bsp_lcd_handles_t handles={0};
    STEP(bsp_display_new_with_handles(&cfg,&handles));
    if(!handles.panel)return ESP_FAIL;
    *panel=handles.panel;
    STEP(bsp_display_backlight_off());
    void *pixels=NULL;
    STEP(esp_lcd_dpi_panel_get_frame_buffer(*panel,1,&pixels));
    if(!pixels)return ESP_FAIL;
#if PANEL_LOAD == 888
    const size_t size=BSP_LCD_H_RES*BSP_LCD_V_RES*3;
#else
    const size_t size=BSP_LCD_H_RES*BSP_LCD_V_RES*2;
#endif
#ifdef PANEL_GRAY_ONCE
    for(size_t i=0;i<size/2;i++)((uint16_t*)pixels)[i]=0x8410;
#else
    memset(pixels,0,size);
#endif
    STEP(esp_cache_msync(pixels,size,ESP_CACHE_MSYNC_FLAG_DIR_C2M));
    esp_lcd_dpi_panel_event_callbacks_t cb={.on_refresh_done=refresh};
    STEP(esp_lcd_dpi_panel_register_event_callbacks(*panel,&cb,NULL));

    unsigned div=1u+HP_SYS_CLKRST.peri_clk_ctrl03.reg_mipi_dsi_dpiclk_div_num;
    ESP_LOGI(TAG,"static bytes=%u backlight=0 divider=%u",(unsigned)size,div);
    if(div!=3)return ESP_ERR_INVALID_STATE;
    STEP(esp_lcd_panel_disp_on_off(*panel,true));
    vTaskDelay(pdMS_TO_TICKS(250));
#ifdef PANEL_GRAY_ONCE
    return gray_once();
#elif defined(PANEL_LOAD)
    return panel_load(size);
#else
    int64_t start=esp_timer_get_time();
    unsigned base=__atomic_load_n(&refreshes,__ATOMIC_RELAXED),previous=base;
    for(unsigned i=1;i<=15;i++){
        vTaskDelay(pdMS_TO_TICKS(1000));
        unsigned count=__atomic_load_n(&refreshes,__ATOMIC_RELAXED);
        ESP_LOGI(TAG,"sample=%u refresh_events=%u",i,count-previous);
        if(count==previous)return ESP_ERR_TIMEOUT;
        previous=count;
    }
    double seconds=(esp_timer_get_time()-start)/1e6;
    ESP_LOGI(TAG,"events=%u time=%.3f s event_rate=%.2f Hz",previous-base,seconds,(previous-base)/seconds);
    return ESP_OK;
#endif
}
void app_main(void){
    // Set output latch low before enabling the output. The BSP initializes
    // the LEDC PWM with duty 0.
    if(gpio_set_level(BSP_LCD_BACKLIGHT,0)!=ESP_OK ||
       gpio_set_direction(BSP_LCD_BACKLIGHT,GPIO_MODE_OUTPUT)!=ESP_OK){
        ESP_LOGE(TAG,"cannot disable backlight, no panel test");
        return;
    }
    ESP_LOGI(TAG,"panel-diag v1 reset_reason=%d",esp_reset_reason());
    if(in_progress==DIAG_RUNNING && esp_reset_reason()!=ESP_RST_POWERON){
        ESP_LOGE(TAG,"previous test interrupted; leaving panel dark");
        return;
    }
    in_progress=DIAG_RUNNING;
    esp_lcd_panel_handle_t panel=NULL;
    esp_err_t result=run(&panel);
    if(panel){
        esp_lcd_dpi_panel_event_callbacks_t cb={0};
        esp_lcd_dpi_panel_register_event_callbacks(panel,&cb,NULL);
        esp_err_t off=bsp_display_backlight_off();
        esp_err_t sleep=esp_lcd_panel_disp_on_off(panel,false);
        ESP_LOGI(TAG,"backlight_off=%s display_off=%s",esp_err_to_name(off),esp_err_to_name(sleep));
    }
    in_progress=0;
    ESP_LOGI(TAG,"done result=%s; no further display tests",esp_err_to_name(result));
}
