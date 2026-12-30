#pragma once
#include <stdint.h>
#include <string.h>
// The wire format stays BGR24 even on the native RGB565 panel path.
#ifndef TAB5_PANEL_BITS
#define TAB5_PANEL_BITS 16
#endif
typedef struct {uint8_t b,g,r;} Pixel24;
static inline uint16_t quantize565(Pixel24 p){
    return ((uint16_t)(p.r>>3)<<11)|((p.g>>2)<<5)|(p.b>>3);
}
#if TAB5_PANEL_BITS == 16
typedef uint16_t PanelPixel;
#define PANEL_NAME "RGB565"
#define PANEL_LCD LCD_COLOR_FMT_RGB565
#define PANEL_JPEG JPEG_DECODE_OUT_FORMAT_RGB565
#define PANEL_PPA PPA_SRM_COLOR_MODE_RGB565
#define PANEL_LV LV_COLOR_FORMAT_RGB565
static inline PanelPixel panel_pack(Pixel24 p){return quantize565(p);}
static inline PanelPixel expand565(uint16_t c){return c;}
static inline Pixel24 panel_rgb(PanelPixel c){
    return (Pixel24){(c&31)*255/31,((c>>5)&63)*255/63,(c>>11)*255/31};
}
#elif TAB5_PANEL_BITS == 24
typedef Pixel24 PanelPixel;
#define PANEL_NAME "RGB888"
#define PANEL_LCD LCD_COLOR_FMT_RGB888
#define PANEL_JPEG JPEG_DECODE_OUT_FORMAT_RGB888
#define PANEL_PPA PPA_SRM_COLOR_MODE_RGB888
#define PANEL_LV LV_COLOR_FORMAT_RGB888
static inline PanelPixel panel_pack(Pixel24 p){return p;}
static inline PanelPixel expand565(uint16_t c){
    return (Pixel24){(c&31)*255/31,((c>>5)&63)*255/63,(c>>11)*255/31};
}
static inline Pixel24 panel_rgb(PanelPixel c){return c;}
#else
#error Unsupported panel pixel format
#endif
#define PANEL_BYTES (TAB5_PANEL_BITS/8)
_Static_assert(sizeof(PanelPixel)==PANEL_BYTES && sizeof(Pixel24)==3,"panel geometry");
