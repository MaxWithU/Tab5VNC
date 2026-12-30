#pragma once
// LVGL objects are created and destroyed under the BSP lock between sessions.
static lv_obj_t *form,*fields[3],*active_field,*hint;
static SemaphoreHandle_t submitted;
static bool compression_available,compression_enabled;
static lv_obj_t *compression_box,*gesture_box,*mark_box_ui,*sound_box;
static lv_obj_t *mode_buttons[3],*mode_note;
static bool sound_enabled=true,gestures_enabled=true,show_marks=true;
static bool ui_submitting;
static bool wifi_manager_available,wifi_requested,wifi_link_ready=true;
static void (*wifi_live_cb)(void);
static int transport_mode;
static char address[16]=VNC_IP,password[9]=VNC_PASS;
static int port=VNC_PORT;
static lv_obj_t *edit_page,*options_page,*target_text,*home_note;
typedef enum {HOME,EDIT_SERVER,OPTIONS} FormPage;
static FormPage current_page;
static char saved_host[16],saved_port[6];
#include "ui_kit.h"

static void update_mode(void){
    static const char *const notices[]={
        LV_SYMBOL_WARNING "  Auto may fall back to unencrypted VNC",
        LV_SYMBOL_WARNING "  VNC traffic is not encrypted",
        LV_SYMBOL_OK "  Encrypted connection via MacScreenManager"
    };
    for(int i=0;i<3;i++){
        bool selected=i==transport_mode;
        lv_obj_t *o=mode_buttons[i];
        lv_obj_set_style_bg_color(o,lv_color_hex(selected?UI_TINT:UI_BG),0);
        lv_obj_set_style_border_width(o,selected?2:0,0);
        lv_obj_set_style_border_color(o,lv_color_hex(UI_ACCENT),0);
        lv_obj_set_style_text_color(lv_obj_get_child(o,0),lv_color_hex(selected?UI_ACCENT:UI_MUTED),0);
    }
    lv_label_set_text(mode_note,notices[transport_mode]);
    lv_label_set_text(home_note,transport_mode==0?LV_SYMBOL_WARNING "  Auto may use unencrypted VNC":
        transport_mode==1?LV_SYMBOL_WARNING "  VNC is unencrypted":LV_SYMBOL_OK "  Turbo encrypted");
    lv_obj_set_style_text_color(home_note,lv_color_hex(transport_mode==2?UI_MUTED:UI_WARN),0);
    lv_obj_set_style_text_color(mode_note,lv_color_hex(transport_mode==2?UI_ACCENT:UI_WARN),0);
}
static void choose_mode(lv_event_t *e){
    if(ui_submitting)return;
    transport_mode=(int)(intptr_t)lv_event_get_user_data(e);
    update_mode();
}
static void set_page(FormPage next){
    if(next==EDIT_SERVER && current_page!=EDIT_SERVER){
        strlcpy(saved_host,lv_textarea_get_text(fields[0]),sizeof saved_host);
        strlcpy(saved_port,lv_textarea_get_text(fields[1]),sizeof saved_port);
    }
    current_page=next;
    lv_obj_set_hidden(page,next!=HOME);
    lv_obj_set_hidden(edit_page,next!=EDIT_SERVER);
    lv_obj_set_hidden(options_page,next!=OPTIONS);
    lv_obj_move_foreground(hint);
    lv_obj_move_foreground(key_hint);
    if(next==HOME){
        const char *ip=lv_textarea_get_text(fields[0]);
        lv_label_set_text_fmt(target_text,"%s%s%s",*ip?ip:"Set server",*ip?":":"",
                              *ip?lv_textarea_get_text(fields[1]):"");
    }
}
static void select_field(lv_obj_t *field){
    set_page(field==fields[2]?HOME:EDIT_SERVER);
    active_field=field;
    for(int i=0;i<3;i++)ui_focus(fields[i],fields[i]==field,false);
}
static void cancel_edit(lv_event_t *e){
    if(current_page!=EDIT_SERVER)return;
    lv_textarea_set_text(fields[0],saved_host);
    lv_textarea_set_text(fields[1],saved_port);
    ui_status(NULL,false);
    select_field(fields[2]);
}
static void focus_field(lv_event_t *e){select_field(lv_event_get_target(e));}
static void clear_error(lv_event_t *e){
    lv_obj_t *field=lv_event_get_target(e);
    ui_focus(field,active_field==field,false);
    ui_status(NULL,false);
}
static bool valid_target(void){
    struct in_addr ip;
    int n=atoi(lv_textarea_get_text(fields[1]));
    int invalid=inet_pton(AF_INET,lv_textarea_get_text(fields[0]),&ip)!=1?0:(n<1 || n>65535)?1:-1;
    if(invalid<0)return true;
    select_field(fields[invalid]);ui_focus(fields[invalid],true,true);
    ui_status(invalid?"Port must be 1 to 65535":"Enter a valid IPv4 address",true);
    return false;
}
static void change_page(lv_event_t *e){
    FormPage next=(FormPage)(intptr_t)lv_event_get_user_data(e);
    if(ui_submitting || (current_page==EDIT_SERVER && !valid_target()))return;
    ui_status(NULL,false);
    if(next==OPTIONS){active_field=NULL;set_page(OPTIONS);}
    else select_field(fields[next==HOME?2:0]);
}
static void finish_page(void){
    if(current_page!=EDIT_SERVER || valid_target()){
        ui_status(NULL,false);select_field(fields[2]);
    }
}
static void open_wifi_page(lv_event_t *e){
    if(ui_submitting)return;
    wifi_requested=true;
    ui_submitting=true;
    xSemaphoreGive(submitted);
}
static void submit(lv_event_t *e){
    if(ui_submitting || !valid_target())return;
    if(wifi_manager_available && !wifi_link_ready){
        ui_status("Connect to a Wi-Fi network first",true);
        return;
    }
    const char *host=lv_textarea_get_text(fields[0]);
    int n=atoi(lv_textarea_get_text(fields[1]));
    const char *secret=lv_textarea_get_text(fields[2]);
    if(strlen(secret)>8){
        select_field(fields[2]);ui_focus(fields[2],true,true);
        ui_status("Password exceeds 8 bytes",true);return;
    }
    strlcpy(address,host,sizeof address);strlcpy(password,secret,sizeof password);
    port=n;
    compression_enabled=compression_available && lv_obj_has_state(compression_box,LV_STATE_CHECKED);
    sound_enabled=lv_obj_has_state(sound_box,LV_STATE_CHECKED);
    gestures_enabled=lv_obj_has_state(gesture_box,LV_STATE_CHECKED);
    show_marks=lv_obj_has_state(mark_box_ui,LV_STATE_CHECKED);
    ui_submitting=true;
    xSemaphoreGive(submitted);
}
static void build_connection(const char *message,const char *network_name){
    ui_submitting=false;current_page=HOME;
    form=lv_obj_create(lv_screen_active());
    ui_header(form,"Remote Desktop",network_name);
    edit_page=ui_page();options_page=ui_page();
    if(wifi_manager_available){
        lv_obj_t *wifi_btn=ui_link(page,LV_SYMBOL_WIFI "  Wi-Fi",312,38,134);
        lv_obj_add_event_cb(wifi_btn,open_wifi_page,LV_EVENT_CLICKED,NULL);
        ui_enable_wifi_card(open_wifi_page,NULL);
    }
    lv_obj_t *settings=ui_link(page,LV_SYMBOL_SETTINGS "   Settings",460,38,166);
    lv_obj_add_event_cb(settings,change_page,LV_EVENT_CLICKED,(void*)OPTIONS);
    ui_text(page,"Connect to",88,157,UI_BODY,UI_MUTED);
    lv_obj_t *target=ui_link(page,"",72,188,560);
    target_text=lv_obj_get_child(target,0);
    lv_obj_set_style_text_font(target_text,UI_HEADING,0);
    lv_obj_set_style_text_color(target_text,lv_color_hex(UI_TEXT),0);
    lv_obj_align(target_text,LV_ALIGN_LEFT_MID,16,0);
    ui_text(target,LV_SYMBOL_EDIT,515,18,UI_BODY,UI_ACCENT);
    lv_obj_add_event_cb(target,change_page,LV_EVENT_CLICKED,(void*)EDIT_SERVER);
    fields[2]=ui_field(page,88,336,528,"VNC password","Enter password",8,true);
    lv_obj_t *button=ui_button(page,"Connect    " LV_SYMBOL_RIGHT,88,438,528,76,true);
    lv_obj_add_event_cb(button,submit,LV_EVENT_CLICKED,NULL);
    home_note=ui_text(page,"",88,540,UI_BODY,UI_MUTED);
    ui_text(edit_page,"Server",88,134,UI_HEADING,UI_TEXT);
    lv_obj_t *cancel=ui_link(edit_page,"Cancel",506,127,126);
    lv_obj_add_event_cb(cancel,cancel_edit,LV_EVENT_CLICKED,NULL);
    fields[0]=ui_field(edit_page,88,258,528,"Server IPv4","192.168.1.10",15,false);
    fields[1]=ui_field(edit_page,88,393,528,"Port","5900",5,false);
    lv_obj_t *done=ui_button(edit_page,"Done",88,500,528,72,true);
    lv_obj_add_event_cb(done,change_page,LV_EVENT_CLICKED,(void*)HOME);
    ui_text(options_page,"Settings",88,45,UI_HEADING,UI_TEXT);
    done=ui_link(options_page,"Done",518,38,120);
    lv_obj_add_event_cb(done,change_page,LV_EVENT_CLICKED,(void*)HOME);
    static const char *const modes[]={"Auto","VNC","Turbo"};
    ui_block(options_page,88,124,528,64,UI_BAR,14);
    for(int i=0;i<3;i++){
        mode_buttons[i]=ui_button(options_page,modes[i],92+174*i,128,172,56,false);
        lv_obj_add_event_cb(mode_buttons[i],choose_mode,LV_EVENT_CLICKED,(void*)(intptr_t)i);
    }
    mode_note=ui_text(options_page,"",88,204,UI_BODY,UI_MUTED);
    update_mode();
    lv_textarea_set_accepted_chars(fields[0],"0123456789.");
    lv_textarea_set_accepted_chars(fields[1],"0123456789");
    char number[8];snprintf(number,sizeof number,"%d",port);
    lv_textarea_set_text(fields[0],address);lv_textarea_set_text(fields[1],number);
    lv_textarea_set_text(fields[2],password);
    gesture_box=ui_toggle(options_page,"Trackpad","Relative pointer & gestures",247,gestures_enabled);
    mark_box_ui=ui_toggle(options_page,"Touch rings","Show contact points",341,show_marks);
    sound_box=ui_toggle(options_page,"Audio","Mac sound in Turbo",435,sound_enabled);
    compression_box=ui_toggle(options_page,"Zlib 720p",compression_available?"Compress VNC updates":"Unavailable",529,
                              compression_available && compression_enabled);
    lv_obj_set_disabled(compression_box,!compression_available);
    for(int i=0;i<3;i++){
        lv_obj_add_event_cb(fields[i],focus_field,LV_EVENT_PRESSED,NULL);
        lv_obj_add_event_cb(fields[i],clear_error,LV_EVENT_VALUE_CHANGED,NULL);
    }
    select_field(fields[address[0]?2:0]);
    if(message && strcmp(message,network_name) && strcmp(message,"Disconnected"))ui_status(message,true);
}
static void connection_form(const char *message,const char *network_name){
    wifi_requested=false;
    bsp_display_lock(0);
    if(!submitted)submitted=xSemaphoreCreateBinary();
    xSemaphoreTake(submitted,0);
    build_connection(message,network_name);
    bsp_display_unlock();
    LOG("Connection form ready");
#ifdef TAB5_HAS_HMI
    int tick=0;
    while(xSemaphoreTake(submitted,pdMS_TO_TICKS(50))!=pdTRUE){
        osd_poll();
        if(wifi_live_cb && (++tick%6)==0)wifi_live_cb();
    }
#else
    xSemaphoreTake(submitted,portMAX_DELAY);
#endif
    bsp_display_lock(0);
    ui_close_form();
    bsp_display_unlock();
}
