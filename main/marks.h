#pragma once
#include "gestures.h"
static QueueHandle_t mark_queue;
static Contacts visible;
static bool arrow_visible;
static Contact arrow;
static lv_obj_t *fallback_arrow;
// Tip at the click location. Mirror near screen edges to keep it visible.
static bool arrow_pixel(int x,int y){
    return x>=0 && y>=0 && ((x<=y && (y<=14 || x+y<=19))
        || (y>=12 && y<=23 && x>=y/2-2 && x<=y/2+1));
}
static int64_t mark_until;
static lv_obj_t *dots[5];
static bool mark_overlap(Contact a,int x,int y,int r,int b){
    return a.x+24>=x && a.x-24<r && a.y+24>=y && a.y-24<b;
}
// Draw from the current remote pixels; never bake local feedback into CopyRect.
static void mark_box(Contact a,bool paint){
    int x=a.x-24,y=a.y-24,r=a.x+25,b=a.y+25;
    if(x<0)x=0;
    if(y<0)y=0;
    if(r>WIDTH)r=WIDTH;
    if(b>HEIGHT)b=HEIGHT;
    if(turbo_active)clean_tiles(y,WIDTH-r,b-y,r-x);
    if(!turbo_active && !paint && !arrow_visible){direct_paint(x,y,r,b);return;}
    // Panel scanout runs along j. Keep inner-loop stores contiguous.
    for(int i=x;i<r;i++)for(int j=y;j<b;j++){
        int at=(WIDTH-1-i)*HEIGHT+j;
        uint32_t color=turbo_active?0x10000u:viewer.pixels[j*WIDTH+i];
        for(int k=0;k<visible.n;k++){
            int dx=i-visible.p[k].x,dy=j-visible.p[k].y;
            int d=dx*dx+dy*dy;
            if((d>=17*17 && d<=23*23) || d<=16)
                color=(d>=19*19 && d<=21*21) || d<=4 ? (k?0xffa0:0x07ff) : 0x0841;
        }
        if(arrow_visible){
            int dx=(i-arrow.x)*(arrow.x>WIDTH-19?-1:1);
            int dy=(j-arrow.y)*(arrow.y>HEIGHT-26?-1:1);
            if(arrow_pixel(dx,dy))color=0x0000;
            else if(dx>=-1 && dy>=-1 && dx<=16 && dy<=24){
                for(int k=-1;k<=1;k++)
                    if(arrow_pixel(dx+k,dy-1)||arrow_pixel(dx+k,dy)||arrow_pixel(dx+k,dy+1))color=0xffff;
            }
        }
        if(turbo_active){
            if(hmi_hide_corner_exit() || i<1194 || j>=52)scanout[at]=color==0x10000u?turbo_pixels()[at]:expand565(color);
        }else front[j*WIDTH+i]=color;
    }
    if(turbo_active){
        esp_cache_msync(scanout+(WIDTH-r)*HEIGHT+y,((r-x-1)*HEIGHT+b-y)*PANEL_BYTES,
                        ESP_CACHE_MSYNC_FLAG_DIR_C2M|ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }else paint_from(front,x,y,r,b);
}
static void repaint_marks(int x,int y,int r,int b){
    if(arrow_visible && mark_overlap(arrow,x,y,r,b))mark_box(arrow,true);
    for(int i=0;i<visible.n;i++)
        if(mark_overlap(visible.p[i],x,y,r,b))mark_box(visible.p[i],true);
}
static void poll_marks(void){
    Contacts c;
    if(!xQueueReceive(mark_queue,&c,0)){
        if(!mark_until || now()<mark_until)return;
        c=(Contacts){0};
    }
    if(!c.n && visible.n && !mark_until){mark_until=now()+85000;return;}
    mark_until=0;
    if(!memcmp(&visible,&c,sizeof c))return;
    if(direct_active){
        Contacts old=visible;
        visible=c;
        for(int i=0;i<old.n;i++)mark_box(old.p[i],false);
        for(int i=0;i<c.n;i++)mark_box(c.p[i],true);
    }else{
        visible=c;
        bsp_display_lock(0);
        for(int i=0;i<5;i++){
            if(i<c.n)lv_obj_set_pos(dots[i],c.p[i].x-21,c.p[i].y-21);
            lv_obj_set_hidden(dots[i],i>=c.n);
        }
        bsp_display_unlock();
    }
}
static void move_arrow(int x,int y){
    Contact old=arrow;
    bool redraw=arrow_visible;
    if(redraw && x==old.x && y==old.y)return;
    arrow_visible=true;arrow=(Contact){x,y};
    if(direct_active){
        if(redraw)mark_box(old,true);
        mark_box(arrow,true);
    }else{
        bsp_display_lock(0);
        lv_obj_set_pos(fallback_arrow,x,y);
        lv_obj_set_hidden(fallback_arrow,false);
        bsp_display_unlock();
    }
}
static void init_marks(void){
    fallback_arrow=lv_label_create(lv_screen_active());
    lv_label_set_text(fallback_arrow,"+");
    lv_obj_set_style_text_font(fallback_arrow,&lv_font_montserrat_28,0);
    lv_obj_set_style_text_color(fallback_arrow,lv_color_hex(0x00ecff),0);
    lv_obj_set_hidden(fallback_arrow,true);
    mark_queue=xQueueCreate(1,sizeof(Contacts));
    assert(mark_queue);
    for(int i=0;i<5;i++){
        lv_obj_t *d=dots[i]=lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d,42,42);
        lv_obj_set_style_radius(d,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_border_width(d,3,0);
        lv_obj_set_style_border_color(d,lv_color_hex(i?0xffc400:0x00ecff),0);
        lv_obj_set_clickable(d,false);
        lv_obj_set_scrollable(d,false);
        lv_obj_set_hidden(d,true);
    }
}
// Use the physical scanout in the boot test, including overlap with desktop updates.
static bool verify_marks(void){
    visible=(Contacts){.n=3,.p={{200,200},{300,300},{0,719}}};
    repaint_marks(0,0,WIDTH,HEIGHT);
    bool ok=read565((WIDTH-201)*HEIGHT+200)==0x07ff &&
            read565((WIDTH-301)*HEIGHT+300)==0xffa0 &&
            read565(WIDTH*HEIGHT-1)==0xffa0;
    arrow_visible=true;arrow=(Contact){200,200};
    repaint_marks(190,190,220,220);
    ok=ok && read565((WIDTH-201)*HEIGHT+200)==0 &&
        read565((WIDTH-200)*HEIGHT+200)==0xffff;
    arrow_visible=false;
    viewer.pixels[200*WIDTH+200]=0x5423;
    for(int i=0;i<visible.n;i++)mark_box(visible.p[i],false);
    visible=(Contacts){0};
    return ok && read565((WIDTH-201)*HEIGHT+200)==0x5423 &&
           read565(WIDTH*HEIGHT-1)==viewer.pixels[719*WIDTH];
}

// Send low bits through the same overlay and restore path used by Turbo.
static bool verify_truecolor(void){
    turbo_active=true;
    bool ok=true;
    for(int v=0;v<256;v++){
        int pos=(WIDTH-1-(320+v))*HEIGHT+300;
        turbo_pixels()[pos]=panel_pack((Pixel24){v,255-v,v^0x55});
    }
    for(int x=320;x<576;x+=48)mark_box((Contact){x+24,300},false);
    arrow_visible=true;arrow=(Contact){372,300};
    mark_box(arrow,true);arrow_visible=false;mark_box(arrow,false);
    for(int v=0;v<256;v++){
        PanelPixel c=scanout[(WIDTH-1-(320+v))*HEIGHT+300];
        PanelPixel expected=panel_pack((Pixel24){v,255-v,v^0x55});
        if(memcmp(&c,&expected,sizeof c)){ok=false;break;}
    }
    turbo_active=false;
    LOG("" PANEL_NAME " 256 test colors through cursor restore: %s",ok?"passed":"failed");
    return ok;
}
