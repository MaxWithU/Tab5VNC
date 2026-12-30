// Host test of the clean-tile cache with a simulated panel and Exit overlay.
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#define WIDTH 1280
#define HEIGHT 720
#define ESP_OK 0
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 2
#include "../main/panel_format.h"
static struct {_Alignas(64) uint8_t pixels[18000000];} viewer;
static PanelPixel scanout[WIDTH*HEIGHT],reference[WIDTH*HEIGHT];
static PanelPixel *turbo_pixels(void){return (PanelPixel*)viewer.pixels;}
static int esp_cache_msync(void *p,size_t n,int flags){
    assert((uint8_t*)p+n<=(uint8_t*)(scanout+WIDTH*HEIGHT) && flags==3);
    return ESP_OK;
}
#include "../main/turbo_direct.h"
int main(void){
    panel_jpeg=true;
    memset(scanout,0x33,sizeof scanout);
    save_exit();
    for(int y=0;y<WIDTH;y+=16){
        int h=y?16:WIDTH;
        memset(reference+y*HEIGHT,y/16,h*HEIGHT*PANEL_BYTES);
        memcpy(scanout+y*HEIGHT,reference+y*HEIGHT,h*HEIGHT*PANEL_BYTES);
        assert(panel_jpeg && panel_written(y,h));
        // A partial staged update shares a tile with an overlay.
        int pos=y*HEIGHT+108;
        memset(reference+pos,0x98,48*PANEL_BYTES);
        memcpy(scanout+pos,reference+pos,48*PANEL_BYTES);
        memcpy(turbo_pixels()+pos,reference+pos,48*PANEL_BYTES);
        clean_tiles(99,y,80,16);
        memset(scanout+pos,255,48*PANEL_BYTES);
        clean_tiles(0,y,HEIGHT,h);
        assert(!memcmp(reference,turbo_pixels(),sizeof reference));
        memcpy(scanout+pos,turbo_pixels()+pos,48*PANEL_BYTES);
        for(int j=1194;j<WIDTH;j++)assert(!memcmp(scanout+j*HEIGHT,exit_patch()+(j-1194)*52,52*PANEL_BYTES));
    }
    assert(!whole_tiles(1,0,80,16) && !whole_tiles(0,1,80,16));
    for(int x=0;x<HEIGHT;x+=80)for(int w=80;x+w<=HEIGHT;w+=80){
        int y=1120,h=160;
        assert(whole_tiles(x,y,w,h));
        for(int j=y;j<y+h;j++){
            int off=j*HEIGHT+x;
            memset(reference+off,(x+w)/80,w*PANEL_BYTES);
            memcpy(scanout+off,reference+off,w*PANEL_BYTES);
        }
        // Unchanged neighbor contains a local overlay and must stay clean.
        int neighbor=x?0:HEIGHT-1;
        if(w<HEIGHT)scanout[y*HEIGHT+neighbor]=panel_pack((Pixel24){19,71,131});
        assert(panel_tiles(x,y,w,h));
        clean_tiles(0,y,HEIGHT,h);
        assert(!memcmp(reference,turbo_pixels(),sizeof reference));
        if(w<HEIGHT)scanout[y*HEIGHT+neighbor]=reference[y*HEIGHT+neighbor];
        for(int j=1194;j<WIDTH;j++)
            assert(!memcmp(scanout+j*HEIGHT,exit_patch()+(j-1194)*52,52*PANEL_BYTES));
    }
    puts("PASS " PANEL_NAME " full frame, partial strips, staged writes, overlays, clean copy and Exit");
}
