#pragma once
#include "driver/ppa.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lvgl_port_disp.h"

// Obtain the BSP's own scanout buffer without depending on private LVGL structs.
#include "esp_cache.h"
#include "panel_format.h"
static PanelPixel *scanout;
static inline PanelPixel *turbo_pixels(void){return (PanelPixel*)viewer.pixels;}
static inline uint16_t read565(int i){return quantize565(panel_rgb(scanout[i]));}
// ST7123 delegates the DPI configuration to the IDF driver.
esp_err_t __real_esp_lcd_new_panel_dpi(esp_lcd_dsi_bus_handle_t,const esp_lcd_dpi_panel_config_t*,esp_lcd_panel_handle_t*);
esp_err_t __wrap_esp_lcd_new_panel_dpi(esp_lcd_dsi_bus_handle_t bus,const esp_lcd_dpi_panel_config_t *cfg,esp_lcd_panel_handle_t *out){
    esp_lcd_dpi_panel_config_t panel=*cfg;
    panel.in_color_format=PANEL_LCD;
    panel.out_color_format=PANEL_LCD;
    LOG("Panel " PANEL_NAME ", %d x %d",HEIGHT,WIDTH);
    return __real_esp_lcd_new_panel_dpi(bus,&panel,out);
}
#ifdef TAB5_DARK_RENDER_CHECK
static esp_lcd_panel_handle_t diagnostic_panel;
#endif
static ppa_client_handle_t rotator;
static bool direct_ready,direct_active;
static unsigned paint_calls;
static int64_t paint_us;
lv_display_t *__real_lvgl_port_add_disp_dsi(const lvgl_port_display_cfg_t *,const lvgl_port_display_dsi_cfg_t *);
lv_display_t *__wrap_lvgl_port_add_disp_dsi(const lvgl_port_display_cfg_t *cfg,const lvgl_port_display_dsi_cfg_t *opts){
#ifdef TAB5_DARK_RENDER_CHECK
    diagnostic_panel=cfg->panel_handle;
#endif
    lvgl_port_display_cfg_t color=*cfg;
    color.color_format=PANEL_LV;
    color.flags.swap_bytes=false;
    color.flags.buff_dma=false;
    color.flags.buff_spiram=true;
    lv_display_t *display=__real_lvgl_port_add_disp_dsi(&color,opts);
#if CONFIG_BSP_LCD_DPI_BUFFER_NUMS == 1
    void *fb=NULL;
    if(display && esp_lcd_dpi_panel_get_frame_buffer(cfg->panel_handle,1,&fb)==ESP_OK)scanout=fb;
#endif
    return display;
}

static bool rotate_pixels(const uint16_t *src,int x,int y,int w,int h){
    if(w<=0 || h<=0)return true;
    ppa_srm_oper_config_t op={
        .in={.buffer=src,.pic_w=WIDTH,.pic_h=HEIGHT,.block_w=w,.block_h=h,
             .block_offset_x=x,.block_offset_y=y,.srm_cm=PPA_SRM_COLOR_MODE_RGB565},
        .out={.buffer=scanout,.buffer_size=WIDTH*HEIGHT*PANEL_BYTES,.pic_w=HEIGHT,.pic_h=WIDTH,
              .block_offset_x=y,.block_offset_y=WIDTH-x-w,.srm_cm=PANEL_PPA},
        .rotation_angle=PPA_SRM_ROTATION_ANGLE_90,.scale_x=1,.scale_y=1,
        .mode=PPA_TRANS_MODE_BLOCKING
    };
    return ppa_do_scale_rotate_mirror(rotator,&op)==ESP_OK;
}
#ifndef TAB5_HAS_HMI
static inline bool hmi_hide_corner_exit(void){return false;}
#endif
static bool paint_from(const uint16_t *src,int x,int y,int right,int bottom){
    // Leave the LVGL Exit button visible, including its shadow, unless HMI menu replaces it.
    int64_t start=now();
    if(!hmi_hide_corner_exit() && y<52 && right>1194){
        int end=bottom<52?bottom:52;
        if(!rotate_pixels(src,x,y,1194-x,end-y))return false;
        y=end;
    }
    if(!rotate_pixels(src,x,y,right-x,bottom-y))return false;
    paint_calls++;
    paint_us+=now()-start;
    return true;
}
static bool direct_paint(int x,int y,int r,int b){return paint_from(viewer.pixels,x,y,r,b);}
static bool direct_test(void){
    if(!scanout || ((uintptr_t)scanout&63))return false;
    ppa_client_config_t cfg={.oper_type=PPA_OPERATION_SRM,.max_pending_trans_num=1};
    if(ppa_register_client(&cfg,&rotator)!=ESP_OK)return false;
    // Test the actual PSRAM input and scanout destination, including odd offsets.
    memcpy(viewer.pixels,front,WIDTH*HEIGHT*2);
    int64_t start=now();
    for(int i=0;i<10;i++){
        viewer.pixels[0]=i;
        if(!rotate_pixels(viewer.pixels,0,0,WIDTH,HEIGHT))return false;
    }
    int64_t full=now()-start;
    LOG("720p PPA to LCD %.2f ms/frame",full/10000.);
    for(int y=0;y<HEIGHT;y+=11)for(int x=0;x<WIDTH;x+=13)
        if(read565((WIDTH-1-x)*HEIGHT+y)!=viewer.pixels[y*WIDTH+x])return false;
    viewer.pixels[121*WIDTH+303]^=0xffff;
    if(!rotate_pixels(viewer.pixels,303,121,17,9) ||
       read565((WIDTH-304)*HEIGHT+121)!=viewer.pixels[121*WIDTH+303])return false;
    start=now();
    for(int i=0;i<40;i++)
        if(!rotate_pixels(viewer.pixels,480,288,320,144))return false;
    LOG("PPA 5 percent %.2f ms/update",(now()-start)/40000.);
    start=now();
    for(int i=0;i<10;i++)
        for(int y=0;y<HEIGHT;y+=128)
            if(!direct_paint(0,y,WIDTH,y+128>HEIGHT?HEIGHT:y+128))return false;
    LOG("PPA banded 720p %.2f ms/frame",(now()-start)/10000.);
    return true;
}
static void direct_stop(void){
    if(!direct_active)return;
    bsp_display_lock(0);
    lv_display_enable_invalidation(lv_display_get_default(),true);
    direct_active=false;
    lv_obj_invalidate(lv_screen_active());
    bsp_display_unlock();
}
