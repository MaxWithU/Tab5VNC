#pragma once
// Redraw a stationary pointer after remote damage. Moving the pointer or
// compositing touch rings still uses mark_box to restore the old background.
static uint32_t arrow_ink[18],arrow_edge[18];
static void build_arrow_mask(void){
    for(int x=-1;x<=16;x++)for(int y=-1;y<=24;y++){
        uint32_t bit=1u<<(y+1);
        if(arrow_pixel(x,y))arrow_ink[x+1]|=bit;
        else for(int k=-1;k<=1;k++)
            if(arrow_pixel(x+k,y-1)||arrow_pixel(x+k,y)||arrow_pixel(x+k,y+1))
                arrow_edge[x+1]|=bit;
    }
}
static void redraw_arrow(void){
    int sx=arrow.x>WIDTH-19?-1:1,sy=arrow.y>HEIGHT-26?-1:1;
    int x0=MAX(0,arrow.x-(sx==1?1:16)),x1=MIN(WIDTH,arrow.x+(sx==1?17:2));
    int y0=MAX(0,arrow.y-(sy==1?1:24)),y1=MIN(HEIGHT,arrow.y+(sy==1?25:2));
    if(x1<=x0 || y1<=y0)return;
    clean_tiles(y0,WIDTH-x1,y1-y0,x1-x0);
    for(int x=x0;x<x1;x++){
        int col=(x-arrow.x)*sx+1;
        uint32_t edge=arrow_edge[col],mask=edge|arrow_ink[col];
        PanelPixel *row=scanout+(WIDTH-1-x)*HEIGHT;
        while(mask){
            int bit=__builtin_ctz(mask);
            mask&=mask-1;
            int y=arrow.y+sy*(bit-1);
            if(y<y0 || y>=y1 || (x>=1194 && y<52))continue;
            uint8_t c=(edge>>bit)&1?255:0;
            row[y]=panel_pack((Pixel24){c,c,c});
        }
    }
    esp_cache_msync(scanout+(WIDTH-x1)*HEIGHT+y0,((x1-x0-1)*HEIGHT+y1-y0)*PANEL_BYTES,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M|ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}
