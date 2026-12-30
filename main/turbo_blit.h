#pragma once
// The ST7121 can underrun when a DMA2D copy coincides with bulk CPU
// writes to PSRAM. Keep the guard out of input, socket and direct JPEG waits.
static SemaphoreHandle_t blit_bus;
static bool blit_ready;
#if __has_include("esp_async_fbcpy.h")
#include "esp_async_fbcpy.h"
static esp_async_fbcpy_handle_t blitter;
static SemaphoreHandle_t copied;
static bool IRAM_ATTR blit_complete(esp_async_fbcpy_handle_t handle,esp_async_fbcpy_event_data_t *evt,void *arg){
    BaseType_t wake=pdFALSE;
    xSemaphoreGiveFromISR(copied,&wake);
    return wake==pdTRUE;
}
static bool blit_start(void *src,int x,int y,int w,int h){
    esp_async_fbcpy_trans_desc_t op={
        .src_buffer=src,.src_buffer_size_x=w,.src_buffer_size_y=h,
        .dst_buffer=scanout,.dst_buffer_size_x=HEIGHT,.dst_buffer_size_y=WIDTH,
        .dst_offset_x=x,.dst_offset_y=y,.copy_size_x=w,.copy_size_y=h,
        .pixel_format_unique_id={.color_type_id=PANEL_LCD}
    };
    // Flush any shared edge cache lines before invalidating the destination.
    if(esp_cache_msync(scanout+y*HEIGHT+x,((h-1)*HEIGHT+w)*PANEL_BYTES,
            ESP_CACHE_MSYNC_FLAG_DIR_C2M|ESP_CACHE_MSYNC_FLAG_INVALIDATE|ESP_CACHE_MSYNC_FLAG_UNALIGNED)!=ESP_OK)return false;
    return esp_async_fbcpy(blitter,&op,blit_complete,NULL)==ESP_OK;
}
static void blit_finish(void){
    ESP_ERROR_CHECK(xSemaphoreTake(copied,pdMS_TO_TICKS(500))==pdTRUE?ESP_OK:ESP_ERR_TIMEOUT);
}
static void blit_test(void *src){
    esp_async_fbcpy_config_t cfg={};
    blit_bus=xSemaphoreCreateMutex();
    if(!blit_bus)return;
    copied=xSemaphoreCreateBinary();
    if(!copied || esp_async_fbcpy_install(&cfg,&blitter)!=ESP_OK)return;
    if(esp_cache_msync(src,WIDTH*HEIGHT*PANEL_BYTES,ESP_CACHE_MSYNC_FLAG_DIR_C2M)!=ESP_OK)return;
    int64_t t=now();
    for(int i=0;i<5;i++){
        if(!blit_start(src,0,0,HEIGHT,WIDTH))return;
        blit_finish();
    }
    LOG("" PANEL_NAME " DMA2D full copy %.2f ms",(now()-t)/5000.);
    if(memcmp(src,scanout,WIDTH*HEIGHT*PANEL_BYTES))return;
    if(!blit_start(src,80,160,560,720))return;
    blit_finish();
    for(int j=0;j<720;j++)
        if(memcmp((uint8_t*)src+j*560*PANEL_BYTES,scanout+(160+j)*HEIGHT+80,560*PANEL_BYTES))return;
    blit_ready=true;
}
#else
static bool blit_start(void *src,int x,int y,int w,int h){return false;}
static void blit_finish(void){}
static void blit_test(void *src){}
#endif

// Completion is mandatory before the caller starts its clean-buffer copy.
// Neither the RX task nor the presentation task holds this mutex across I/O.
static bool panel_copy(void *src,int x,int y,int w,int h){
    if(!blit_ready || !blit_bus || w*h<16384)return false;
    if(xSemaphoreTake(blit_bus,portMAX_DELAY)!=pdTRUE)return false;
    bool started=blit_start(src,x,y,w,h);
    if(started)blit_finish();
    xSemaphoreGive(blit_bus);
    return started;
}
static void store_plaintext(uint8_t *dst,const uint8_t *src,size_t n){
    bool guard=blit_ready && blit_bus && n>=4096;
    if(guard)ESP_ERROR_CHECK(xSemaphoreTake(blit_bus,portMAX_DELAY)==pdTRUE?ESP_OK:ESP_ERR_TIMEOUT);
    memcpy(dst,src,n);
    if(guard)xSemaphoreGive(blit_bus);
}
