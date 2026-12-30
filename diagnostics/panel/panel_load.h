#pragma once
// All stress writes are offscreen. The LCD scans a separate black buffer.
#include "driver/jpeg_decode.h"
#include "driver/ledc.h"
#include "esp_async_fbcpy.h"
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "hal/axi_icm_ll.h"
#include "hal/usb_serial_jtag_ll.h"
#include "load_fixture.h"

#if PANEL_LOAD == 888
#define LOAD_FMT LCD_COLOR_FMT_RGB888
#define LOAD_JPEG JPEG_DECODE_OUT_FORMAT_RGB888
#else
#define LOAD_FMT LCD_COLOR_FMT_RGB565
#define LOAD_JPEG JPEG_DECODE_OUT_FORMAT_RGB565
#endif
esp_err_t __real_esp_lcd_new_panel_dpi(esp_lcd_dsi_bus_handle_t,const esp_lcd_dpi_panel_config_t*,esp_lcd_panel_handle_t*);
esp_err_t __wrap_esp_lcd_new_panel_dpi(esp_lcd_dsi_bus_handle_t bus,const esp_lcd_dpi_panel_config_t *cfg,esp_lcd_panel_handle_t *out){
    esp_lcd_dpi_panel_config_t p=*cfg;
    if(p.dpi_clock_freq_mhz!=70 || p.video_timing.vsync_front_porch!=200 ||
       p.video_timing.h_size!=720 || p.video_timing.v_size!=1280)return ESP_ERR_NOT_SUPPORTED;
    p.in_color_format=LOAD_FMT;p.out_color_format=LOAD_FMT;
    return __real_esp_lcd_new_panel_dpi(bus,&p,out);
}
static bool IRAM_ATTR load_done(esp_async_fbcpy_handle_t h,esp_async_fbcpy_event_data_t *e,void *ctx){
    BaseType_t wake=pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx,&wake);
    return wake==pdTRUE;
}
static bool dark(void){return ledc_get_duty(LEDC_LOW_SPEED_MODE,CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH)==0;}
typedef struct {
    uint8_t *a,*b,*work;
    size_t size;
    jpeg_decoder_handle_t decoder;
    esp_async_fbcpy_handle_t copy;
    SemaphoreHandle_t done;
} load_state_t;
uint32_t diag_underruns;
#ifdef LOAD_SERIAL
#define LOAD_STAGES 7
#else
#define LOAD_STAGES 6
#endif
static struct {unsigned loops,events,under;int64_t elapsed;} stats[LOAD_STAGES];
static esp_err_t workload(load_state_t *s,int stage){
    const jpeg_decode_cfg_t fmt={.output_format=LOAD_JPEG,.conv_std=JPEG_YUV_RGB_CONV_STD_BT601,
                                .rgb_order=JPEG_DEC_RGB_ELEMENT_ORDER_BGR};
    unsigned errors=__atomic_load_n(&diag_underruns,__ATOMIC_RELAXED);
    int64_t start=esp_timer_get_time();
    unsigned begin=__atomic_load_n(&refreshes,__ATOMIC_RELAXED);
    unsigned loops=0;
    ESP_LOGI(TAG,"LOAD_BEGIN rgb=%d stage=%d duty=0",PANEL_LOAD,stage);
    while(esp_timer_get_time()-start<3000000){
        if(!dark())return ESP_ERR_INVALID_STATE;
        if(stage==0)vTaskDelay(pdMS_TO_TICKS(100));
        if(stage==1 || stage>=3){
            uint32_t bytes=0;
            STEP(jpeg_decoder_process(s->decoder,&fmt,fixture,sizeof fixture,s->a,s->size,&bytes));
            if(bytes!=s->size)return ESP_ERR_INVALID_SIZE;
        }
        if(stage>=2){
            esp_async_fbcpy_trans_desc_t op={
                .src_buffer=s->a,.src_buffer_size_x=720,.src_buffer_size_y=1280,
                .dst_buffer=s->b,.dst_buffer_size_x=720,.dst_buffer_size_y=1280,
                .copy_size_x=stage==2?720:560,.copy_size_y=stage==2?1280:720,
                .dst_offset_x=stage==2?0:80,.dst_offset_y=stage==2?0:160,
                .pixel_format_unique_id={.color_type_id=LOAD_FMT}};
            STEP(esp_async_fbcpy(s->copy,&op,load_done,s->done));
            // Same bytes in both arms. Change only the position of the wait.
            bool serial=false;
#ifdef LOAD_SERIAL
            serial=(stage==4 || stage==6);
#endif
            if(serial && xSemaphoreTake(s->done,pdMS_TO_TICKS(1000))!=pdTRUE)return ESP_ERR_TIMEOUT;
            if(stage>=3){
                memset(s->work,loops,384*1024);
                STEP(esp_cache_msync(s->work,384*1024,ESP_CACHE_MSYNC_FLAG_DIR_C2M));
            }
            if(!serial && xSemaphoreTake(s->done,pdMS_TO_TICKS(1000))!=pdTRUE)return ESP_ERR_TIMEOUT;
        }
        loops++;
    }
    unsigned events=__atomic_load_n(&refreshes,__ATOMIC_RELAXED)-begin;
    int64_t us=esp_timer_get_time()-start;
    stats[stage].loops=loops;stats[stage].elapsed=us;stats[stage].events=events;
    stats[stage].under=__atomic_load_n(&diag_underruns,__ATOMIC_RELAXED)-errors;
    return events?ESP_OK:ESP_ERR_TIMEOUT;
}
static esp_err_t panel_load(size_t size){
    if(!dark())return ESP_ERR_INVALID_STATE;
    ESP_LOGI(TAG,"LOAD_READY rgb=%d backlight=0",PANEL_LOAD);
    const char cmd[]="DARK-LOAD\n";
    int64_t deadline=esp_timer_get_time()+30000000;
    for(unsigned i=0;i<sizeof cmd-1;){
        if(esp_timer_get_time()>deadline)return ESP_ERR_TIMEOUT;
        uint8_t c;
        if(!usb_serial_jtag_ll_read_rxfifo(&c,1)){vTaskDelay(pdMS_TO_TICKS(10));continue;}
        if(c!=cmd[i++])return ESP_ERR_INVALID_ARG;
    }
    // Keep allocations for this one-shot program's lifetime, including on timeout.
    load_state_t s={.size=size};
    unsigned cap=MALLOC_CAP_8BIT|MALLOC_CAP_SPIRAM;
    s.a=heap_caps_aligned_alloc(64,size,cap);
    s.b=heap_caps_aligned_alloc(64,size,cap);
    s.work=heap_caps_aligned_alloc(64,384*1024,cap);
    s.done=xSemaphoreCreateBinary();
    if(!s.a || !s.b || !s.work || !s.done)return ESP_ERR_NO_MEM;
    jpeg_decode_engine_cfg_t cfg={.timeout_ms=500};
    STEP(jpeg_new_decoder_engine(&cfg,&s.decoder));
    esp_async_fbcpy_config_t copy={};
    STEP(esp_async_fbcpy_install(&copy,&s.copy));
    const unsigned r0=AXI_ICM.mst_arqos_reg0.reg_gdma_mst1_arqos,r1=AXI_ICM.mst_arqos_reg0.reg_gdma_mst2_arqos;
    #ifndef LOAD_SERIAL
    const unsigned w0=AXI_ICM.mst_awqos_reg0.reg_gdma_mst1_awqos,w1=AXI_ICM.mst_awqos_reg0.reg_gdma_mst2_awqos;
    #endif
    ESP_LOGI(TAG,"LOAD_QOS default=%u,%u",r0,r1);
#ifdef LOAD_SERIAL
    ESP_LOGI(TAG,"LOAD_SERIAL sequential=4,6");
#endif
    for(int i=0;i<LOAD_STAGES;i++){
#ifndef LOAD_SERIAL
        // Compare the mixed workload before, during and after a temporary
        // read priority change. Do not touch LCD timing or any clock.
        if(i==4){
            axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0,w0,15);
            axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1,w1,15);
            ESP_LOGI(TAG,"LOAD_QOS test=%u,%u",(unsigned)AXI_ICM.mst_arqos_reg0.reg_gdma_mst1_arqos,
                     (unsigned)AXI_ICM.mst_arqos_reg0.reg_gdma_mst2_arqos);
        }
#endif
        esp_err_t result=workload(&s,i);
#ifndef LOAD_SERIAL
        if(i==4){
            axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0,w0,r0);
            axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1,w1,r1);
        }
#endif
        if(result!=ESP_OK)return result;
    }
    for(int j=0;j<2;j++){
        for(int i=0;i<LOAD_STAGES;i++){
            vTaskDelay(pdMS_TO_TICKS(60));
            ESP_LOGI(TAG,"LOAD_END stage=%d cycles=%u us=%lld events=%u under=%u",i,
                stats[i].loops,(long long)stats[i].elapsed,stats[i].events,stats[i].under);
        }
        vTaskDelay(pdMS_TO_TICKS(60));
        ESP_LOGI(TAG,"LOAD_TOTAL under=%u duty=%u restored=%u,%u",
            __atomic_load_n(&diag_underruns,__ATOMIC_RELAXED),
            (unsigned)ledc_get_duty(LEDC_LOW_SPEED_MODE,CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH),
            (unsigned)AXI_ICM.mst_arqos_reg0.reg_gdma_mst1_arqos,
            (unsigned)AXI_ICM.mst_arqos_reg0.reg_gdma_mst2_arqos);
    }
    return dark()?ESP_OK:ESP_ERR_INVALID_STATE;
}
