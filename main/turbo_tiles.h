#pragma once
#include "panel_stream.h"
static bool inflate_pixels(const uint8_t *src,size_t n,PanelPixel *dst,int w,int h,int stride){
    PanelStream stream={.row=dst,.width=w,.stride=stride};
    size_t remaining=(size_t)w*h*3;
    tinfl_init(&inflater->state);
    for(;;){
        size_t used=n,produced=sizeof inflater->dict;
        tinfl_status st=tinfl_decompress(&inflater->state,src,&used,inflater->dict,
                                         inflater->dict,&produced,0);
        if(st<0 || produced>remaining || used>n)return false;
        src+=used;n-=used;remaining-=produced;
        panel_emit(&stream,inflater->dict,produced);
        if(st==TINFL_STATUS_DONE)return !remaining && !stream.used;
        if(st!=TINFL_STATUS_HAS_MORE_OUTPUT || produced!=sizeof inflater->dict)return false;
    }
}
static bool inflate_panel(const uint8_t *src,size_t n,int x,int y,int w,int h){
    return inflate_pixels(src,n,scanout+y*HEIGHT+x,w,h,HEIGHT);
}
static bool flush_rect(int x,int y,int w,int h){
    return esp_cache_msync(scanout+y*HEIGHT+x,((h-1)*HEIGHT+w)*PANEL_BYTES,
                       ESP_CACHE_MSYNC_FLAG_DIR_C2M|ESP_CACHE_MSYNC_FLAG_UNALIGNED)==ESP_OK;
}
static bool draw_tiles(int kind,int x,int y,int w,int h,uint8_t *data,uint32_t size,PanelPixel *old){
    bool dma=false;
    if(kind==1){
        if(!turbo_rect(1,w,h,data,size,old,decoded))return false;
        dma=panel_copy(decoded,x,y,w,h);
        if(!dma)for(int j=0;j<h;j++)memcpy(scanout+(y+j)*HEIGHT+x,decoded+j*w*PANEL_BYTES,w*PANEL_BYTES);
    }else if(kind==2 && inflater){
        if(!inflate_panel(data,size,x,y,w,h))return false;
        z_count++;
    }else if(kind==3 && size==4){
        // Source bounds have already been checked and snapshotted.
        int sx=be16(data),sy=be16(data+2);
        for(int j=0;j<h;j++)memcpy(scanout+(y+j)*HEIGHT+x,old+(sy+j)*HEIGHT+sx,w*PANEL_BYTES);
        copy_count++;
    }else return false;
    return (dma || flush_rect(x,y,w,h)) && panel_tiles(x,y,w,h);
}

// 320x80 pixels of 0xab, raw DEFLATE. Cross two dictionary boundaries
// at non-row offsets. Check every byte and guard columns off-screen.
static bool tile_inflate_test(void){
    static const uint8_t fixture[]={237,193,1,13,0,0,0,194,160,254,89,94,210,28,110,64,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,100};
    PanelPixel *saved=scanout;
    scanout=turbo_pixels();
    memset(scanout,0,HEIGHT*80*PANEL_BYTES);
    bool ok=inflate_panel(fixture,sizeof fixture,80,0,320,80);
    for(int j=0;ok && j<80;j++)for(int i=0;i<HEIGHT;i++){
        uint8_t v=(i>=80 && i<400)?0xab:0;
        PanelPixel expected=panel_pack((Pixel24){v,v,v});
        if(memcmp(&scanout[j*HEIGHT+i],&expected,sizeof expected)){ok=false;break;}
    }
    scanout=saved;
    return ok;
}
