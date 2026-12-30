// Off-device LVGL render of the real forms using synthetic data only.
#include <arpa/inet.h>
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include <png.h>
#include "lvgl.h"
#define VNC_IP "192.168.1.24"
#define VNC_PASS ""
#define VNC_PORT 5900
#define TAB5_AX_SSID "Studio Network 5G"
#define bsp_display_lock(x) ((void)0)
#define bsp_display_unlock() ((void)0)
#define LOG(...) ((void)0)
#define portMAX_DELAY 0
#define xSemaphoreCreateBinary() 1
#define xSemaphoreTake(s,t) ((void)0)
#define xSemaphoreGive(s) (++signals)
static int signals;
typedef int SemaphoreHandle_t;
static uint16_t artbuf[576*720] __attribute__((aligned(64)));
static struct {uint16_t *pixels;} viewer={artbuf};
#include "../main/connect_ui.h"
static bool ax_prompt;
static lv_obj_t *ax_entry;
static int ax_action;
#include "../main/wifi_ui.h"
#include "../main/keys.h"
typedef struct {uint8_t mod,key;} Report;
#include "../main/form_input.h"
static uint16_t fb[720*1280] __attribute__((aligned(64)));
static unsigned char rgb[720*1280*3];
static lv_display_t *display;
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *data){
    lv_display_flush_ready(d);
}
static lv_indev_t *pointer;
static lv_indev_data_t sample;
static void read_touch(lv_indev_t *in,lv_indev_data_t *out){*out=sample;}
static void tap(int x,int y){
    sample.point=(lv_point_t){x,y};
    sample.state=LV_INDEV_STATE_PRESSED;lv_indev_read(pointer);
    lv_tick_inc(40);sample.state=LV_INDEV_STATE_RELEASED;lv_indev_read(pointer);
    lv_obj_update_layout(form);
}
static void save(const char *path){
    lv_obj_update_layout(form);
    lv_obj_invalidate(form);
    lv_refr_now(display);
    for(size_t i=0;i<720*1280;i++){
        uint16_t v=fb[i];
        rgb[3*i]=(v>>11)*255/31;
        rgb[3*i+1]=((v>>5)&63)*255/63;
        rgb[3*i+2]=(v&31)*255/31;
    }
    png_image img={.version=PNG_IMAGE_VERSION,.width=1280,.height=720,.format=PNG_FORMAT_RGB};
    assert(png_image_write_to_file(&img,path,0,rgb,0,NULL));
    lv_mem_monitor_t m;
    lv_mem_monitor(&m);
    printf("%s heap peak=%zu\n",path,m.max_used);
}
int main(void){
    (void)connection_form;(void)ax_password;
    lv_init();
    display=lv_display_create(1280,720);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display,fb,NULL,sizeof fb,LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display,flush);
    pointer=lv_indev_create();
    lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer,read_touch);
    lv_indev_set_display(pointer,display);
    const char *link="AX900  /  5 GHz  /  192.168.1.53";
    compression_available=compression_enabled=true;
    ui_keyboard_state(true);
    build_connection(link,link);
    save("connect.png");
    assert(active_field==fields[2]);
    tap(1105,67);assert(current_page==OPTIONS);
    tap(928,156);assert(transport_mode==1);
    save("vnc.png");
    tap(1094,157);assert(transport_mode==2);
    save("settings.png");
    tap(1150,68);assert(current_page==HOME);
    local_key((Report){0,30});assert(!strcmp(lv_textarea_get_text(fields[2]),"1"));
    local_key((Report){0,42});assert(!*lv_textarea_get_text(fields[2]));
    local_key((Report){2,20});assert(!strcmp(lv_textarea_get_text(fields[2]),"Q"));
    local_key((Report){0,43});assert(active_field==fields[0]);
    local_key((Report){2,43});assert(active_field==fields[2]);
    tap(885,216);assert(active_field==fields[0]);
    tap(801,420);assert(active_field==fields[1]);
    save("server.png");
    tap(916,536);assert(active_field==fields[2]);
    tap(912,216);
    lv_textarea_set_text(fields[0],"255.255.255.255");
    lv_textarea_set_text(fields[1],"65535");
    local_key((Report){0,40});
    assert(current_page==HOME);
    lv_obj_update_layout(form);
    assert(lv_obj_get_width(target_text)<=492);
    tap(860,215);lv_textarea_set_text(fields[0],"");
    local_key((Report){0,41});
    assert(current_page==HOME && !strcmp(lv_textarea_get_text(fields[0]),"255.255.255.255"));
    lv_textarea_set_text(fields[0],VNC_IP);
    lv_textarea_set_text(fields[1],"5900");
    select_field(fields[2]);
    lv_textarea_set_text(fields[2],"pass");
    save("turbo.png");
    lv_textarea_set_text(fields[1],"65536");
    local_key((Report){0,40});
    assert(!signals && active_field==fields[1]);
    save("error.png");
    lv_textarea_set_text(fields[1],"5900");
    local_key((Report){0,40});assert(current_page==HOME);
    tap(1105,67);tap(1160,479);assert(!lv_obj_has_state(sound_box,LV_STATE_CHECKED));
    tap(900,277);assert(!lv_obj_has_state(gesture_box,LV_STATE_CHECKED));
    tap(1150,68);tap(1000,480);assert(signals==1);
    local_key((Report){0,40});assert(signals==1 && !sound_enabled && !strcmp(password,"pass"));
    ui_close_form();assert(active_field==NULL);
    build_wifi("Saved on this device after joining");
    save("wifi.png");local_key((Report){0,40});assert(!ax_action);
    tap(932,564);assert(ax_action==2 && signals==2);
    ui_close_form();
    build_wifi("Saved on this device after joining");
    for(int i=0;i<8;i++)local_key((Report){0,4});
    local_key((Report){0,40});
    assert(signals==3 && ax_action==1 && lv_textarea_get_password_mode(ax_entry));
    ui_close_form();ax_prompt=false;
    compression_available=false;
    build_connection("VNC authentication failed",link);
    assert(lv_obj_has_state(compression_box,LV_STATE_DISABLED));
    ui_keyboard_state(false);save("offline.png");
    tap(1105,67);tap(1170,570);assert(!lv_obj_has_state(compression_box,LV_STATE_CHECKED));
    local_key((Report){0,41});assert(current_page==HOME);
    lv_textarea_set_text(fields[0],"999.0.0.1");
    submit(NULL);assert(signals==3 && active_field==fields[0]);
    ui_close_form();
    form=lv_screen_active();
    lv_obj_t *badge=lv_label_create(form);
    ui_style_status(badge);lv_label_set_text(badge,"Connecting");lv_obj_center(badge);
    lv_obj_t *exit=ui_exit(form);
    lv_obj_update_layout(form);
    assert(lv_obj_get_x(exit)==1198 && lv_obj_get_y(exit)==4);
    puts("PASS navigation / validation / duplicate submit / Wi-Fi fallback");
}
