#pragma once
#include "panel_format.h"
// tinfl emits arbitrary byte runs, sometimes splitting a pixel across dictionary
// wraps. Never overwrite the DEFLATE dictionary with quantized samples.
typedef struct {
    PanelPixel *row;
    size_t width,stride,col;
    uint8_t partial[3];
    unsigned used;
} PanelStream;
static inline void panel_emit(PanelStream *s,const uint8_t *data,size_t n){
    while(n){
        if(s->col==s->width){s->row+=s->stride;s->col=0;}
        if(s->used || n<3){
            s->partial[s->used++]=*data++;n--;
            if(s->used==3){
                s->row[s->col++]=panel_pack((Pixel24){s->partial[0],s->partial[1],s->partial[2]});
                s->used=0;
            }
            continue;
        }
        size_t pixels=n/3;
        if(pixels>s->width-s->col)pixels=s->width-s->col;
#if TAB5_PANEL_BITS == 16
        PanelPixel *out=s->row+s->col;
        for(size_t i=0;i<pixels;i++){
            const uint8_t *p=data+i*3;
            out[i]=panel_pack((Pixel24){p[0],p[1],p[2]});
        }
#else
        memcpy(s->row+s->col,data,pixels*3);
#endif
        data+=pixels*3;n-=pixels*3;s->col+=pixels;
    }
}
