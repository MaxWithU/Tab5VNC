#pragma once
// Only the presentation task touches the panel and this clean-pixel cache.
// Aligned writes replace complete 80x16 tiles. Copy clean tiles back
// on demand BEFORE a local overlay can modify them, or before CopyRect reads.
static bool panel_jpeg;
static uint16_t missing[WIDTH/16];
_Static_assert(WIDTH%16==0 && HEIGHT==720,"panel tile grid");
static void clean_tiles(int x,int y,int w,int h){
    for(int r=y/16;r<=(y+h-1)/16;r++){
        if(!missing[r])continue;
        for(int c=x/80;c<=(x+w-1)/80;c++){
            if(!(missing[r]&(1u<<c)))continue;
            for(int j=0;j<16;j++){
                int off=(16*r+j)*HEIGHT+80*c;
                memcpy(turbo_pixels()+off,scanout+off,80*sizeof(PanelPixel));
            }
            missing[r]&=~(1u<<c);
        }
    }
}
// Reserved after the three RX slots in viewer.pixels. No allocations per frame.
static PanelPixel *exit_patch(void){return (PanelPixel*)((uint8_t*)viewer.pixels+10*1024*1024);}
static void save_exit(void){
    for(int y=1194;y<WIDTH;y++)memcpy(exit_patch()+(y-1194)*52,scanout+y*HEIGHT,52*PANEL_BYTES);
}
static bool whole_tiles(int x,int y,int w,int h){
    return x%80==0 && w%80==0 && y%16==0 && h%16==0;
}
// A complete tile can replace an old local overlay. Save clean pixels only
// when the cursor, a touch ring, Exit or a later CopyRect actually needs them.
#ifndef TAB5_HAS_HMI
static inline bool hmi_hide_corner_exit(void){return false;}
#endif
static bool panel_tiles(int x,int y,int w,int h){
    const unsigned mask=((1u<<(w/80))-1)<<(x/80);
    for(int r=y/16;r<(y+h)/16;r++)missing[r]|=mask;
    if(x!=0 || hmi_hide_corner_exit())return true;
    int lo=y>1194?y:1194;
    if(lo>=y+h)return true;
    clean_tiles(0,lo,52,y+h-lo);
    for(int j=lo;j<y+h;j++)memcpy(scanout+j*HEIGHT,exit_patch()+(j-1194)*52,52*PANEL_BYTES);
    return esp_cache_msync(scanout+lo*HEIGHT,((y+h-lo-1)*HEIGHT+52)*PANEL_BYTES,
        ESP_CACHE_MSYNC_FLAG_DIR_C2M|ESP_CACHE_MSYNC_FLAG_UNALIGNED)==ESP_OK;
}
static bool panel_written(int y,int h){return panel_tiles(0,y,HEIGHT,h);}
