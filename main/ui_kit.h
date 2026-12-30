#pragma once
// All positions are logical 1280 x 720 coordinates. Keep the display path idle
// outside user events: no animation, shadows, gradients or background polling.
#include "ui_landscape.h"
enum {
    UI_BG=0x101321, UI_BAR=0x1c2033, UI_KEY=0x262b42, UI_SPECIAL=0x3e435e,
    UI_LINE=0x363b54, UI_TEXT=0xf9f8ff, UI_MUTED=0xb5bad1, UI_DIM=0x999fba,
    UI_ACCENT=0xc4b6ff, UI_TINT=0x302b50, UI_INK=0x1d153e, UI_WARN=0xffcc9a,
    UI_ERROR=0xff9996, UI_PRESS=0x353856, UI_DANGER_BG=0x241824,
    UI_DANGER_LINE=0x5a2e3a, UI_MARGIN=88, UI_FIELD_H=76, UI_W=528
};
static lv_obj_t *page,*key_hint,*net_card,*net_label,*net_chevron;
static void (*form_enter_cb)(void),(*form_esc_cb)(void);
static bool keyboard_online;
#define UI_HEADING (&lv_font_montserrat_36)
#define UI_VALUE   (&lv_font_montserrat_28)
#define UI_BODY    (&lv_font_montserrat_20)
static void ui_surface(lv_obj_t *o,int x,int y,int w,int h,int bg,int radius){
    lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);
    lv_obj_set_style_pad_all(o,0,0);
    lv_obj_set_style_border_width(o,0,0);
    lv_obj_set_style_radius(o,radius,0);
    lv_obj_set_style_bg_color(o,lv_color_hex(bg),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_shadow_width(o,0,0);
    lv_obj_set_style_outline_width(o,0,LV_STATE_FOCUS_KEY);
    lv_obj_set_scrollable(o,false);
}
static lv_obj_t *ui_block(lv_obj_t *parent,int x,int y,int w,int h,int color,int radius){
    lv_obj_t *o=lv_obj_create(parent);
    ui_surface(o,x,y,w,h,color,radius);
    lv_obj_set_clickable(o,false);
    return o;
}
static lv_obj_t *ui_text(lv_obj_t *parent,const char *str,int x,int y,const lv_font_t *font,int color){
    lv_obj_t *o=lv_label_create(parent);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_label_set_text(o,str);lv_obj_set_pos(o,x,y);
    return o;
}
static void ui_single_line(lv_obj_t *o,int width){
    lv_obj_set_width(o,width);
    lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);
}
static lv_obj_t *ui_button(lv_obj_t *parent,const char *str,int x,int y,int w,int h,bool primary){
    lv_obj_t *o=lv_button_create(parent);
    ui_surface(o,x,y,w,h,primary?UI_ACCENT:UI_KEY,12);
    lv_obj_set_style_bg_color(o,lv_color_hex(primary?0xa998ea:UI_PRESS),LV_STATE_PRESSED);
    lv_obj_t *txt=ui_text(o,str,0,0,primary?UI_VALUE:UI_BODY,primary?UI_INK:UI_TEXT);
    lv_obj_center(txt);
    return o;
}
static lv_obj_t *ui_page(void){
    lv_obj_t *o=lv_obj_create(form);
    ui_surface(o,SCENE_W,0,1280-SCENE_W,720,UI_BG,0);
    return o;
}
static lv_obj_t *ui_link(lv_obj_t *parent,const char *name,int x,int y,int w){
    lv_obj_t *o=ui_button(parent,name,x,y,w,60,false);
    lv_obj_set_style_bg_color(o,lv_color_hex(UI_BG),0);
    lv_obj_set_style_text_color(lv_obj_get_child(o,0),lv_color_hex(UI_ACCENT),0);
    return o;
}
static void ui_header(lv_obj_t *parent,const char *heading,const char *network){
    ui_surface(parent,0,0,1280,720,UI_BG,0);
    lv_obj_set_style_text_font(parent,UI_BODY,0);
    lv_obj_set_style_text_color(parent,lv_color_hex(UI_TEXT),0);
    uint16_t *sky=viewer.pixels;
    ui_landscape(sky);
    lv_obj_t *art=lv_canvas_create(parent);
    lv_canvas_set_buffer(art,sky,SCENE_W,720,LV_COLOR_FORMAT_RGB565);
    lv_obj_set_clickable(art,false);
    ui_block(parent,52,53,42,29,UI_TEXT,5);
    ui_block(parent,56,57,34,21,0x24234e,2);
    ui_block(parent,70,81,6,6,UI_TEXT,0);
    ui_block(parent,63,86,20,3,UI_TEXT,1);
    ui_text(parent,"Tab5",110,48,UI_HEADING,UI_TEXT);
    ui_text(parent,heading,52,109,UI_BODY,0xd4d4ef);
    net_card=lv_obj_create(parent);
    ui_surface(net_card,38,626,488,56,UI_BG,12);
    lv_obj_set_style_bg_opa(net_card,LV_OPA_TRANSP,0);
    lv_obj_set_clickable(net_card,false);
    ui_text(net_card,LV_SYMBOL_WIFI,14,16,UI_BODY,UI_ACCENT);
    net_label=ui_text(net_card,network,54,16,UI_BODY,0xe1def5);
    ui_single_line(net_label,396);
    net_chevron=ui_text(net_card,LV_SYMBOL_RIGHT,458,16,UI_BODY,UI_ACCENT);
    lv_obj_set_hidden(net_chevron,true);
    page=ui_page();
    hint=ui_text(parent,"",SCENE_W+UI_MARGIN,594,UI_BODY,UI_ERROR);
    ui_single_line(hint,UI_W);
    key_hint=ui_text(parent,LV_SYMBOL_KEYBOARD "  Attach the Tab5 Keyboard to type",SCENE_W+UI_MARGIN,654,UI_BODY,UI_WARN);
    lv_obj_set_hidden(key_hint,keyboard_online);
}
static void ui_enable_wifi_card(lv_event_cb_t cb,void *ud){
    if(!net_card)return;
    lv_obj_set_style_bg_color(net_card,lv_color_hex(0x16192b),0);
    lv_obj_set_style_bg_opa(net_card,LV_OPA_90,0);
    lv_obj_set_style_bg_color(net_card,lv_color_hex(UI_KEY),LV_STATE_PRESSED);
    lv_obj_set_style_border_color(net_card,lv_color_hex(UI_LINE),0);
    lv_obj_set_style_border_width(net_card,1,0);
    lv_obj_set_clickable(net_card,true);
    if(net_chevron)lv_obj_set_hidden(net_chevron,false);
    if(cb)lv_obj_add_event_cb(net_card,cb,LV_EVENT_CLICKED,ud);
}
static __attribute__((unused)) void ui_set_network_text(const char *str){
    if(form && net_label && str)lv_label_set_text(net_label,str);
}
static void ui_status(const char *msg,bool error){
    lv_label_set_text_fmt(hint,"%s%s",error?LV_SYMBOL_WARNING "  ":"",error&&msg?msg:"");
}
static void ui_keyboard_state(bool online){
    keyboard_online=online;
    if(form && key_hint)lv_obj_set_hidden(key_hint,online);
}
static void ui_focus(lv_obj_t *o,bool active,bool invalid){
    lv_obj_set_style_border_color(o,lv_color_hex(invalid?UI_ERROR:active?UI_ACCENT:UI_LINE),0);
    lv_obj_set_style_bg_color(o,lv_color_hex(active?0x201f37:UI_BAR),0);
    lv_obj_set_style_border_opa(o,active||invalid?LV_OPA_COVER:LV_OPA_70,0);
    lv_obj_set_style_opa(o,active?LV_OPA_COVER:LV_OPA_TRANSP,LV_PART_CURSOR);
}
static lv_obj_t *ui_field(lv_obj_t *parent,int x,int y,int w,const char *name,const char *placeholder,int limit,bool secret){
    ui_text(parent,name,x,y-38,UI_BODY,UI_MUTED);
    lv_obj_t *o=lv_textarea_create(parent);
    lv_textarea_set_one_line(o,true);
    lv_textarea_set_max_length(o,limit);
    if(secret){
        lv_textarea_set_password_mode(o,true);
        lv_textarea_set_password_show_time(o,0);
    }
    lv_textarea_set_placeholder_text(o,placeholder);
    lv_obj_set_style_text_font(o,UI_VALUE,0);
    lv_obj_set_style_text_color(o,lv_color_hex(UI_TEXT),0);
    lv_obj_set_style_text_color(o,lv_color_hex(UI_DIM),LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_width(o,2,0);
    lv_obj_set_style_outline_width(o,0,LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(o,0,LV_STATE_FOCUS_KEY);
    lv_obj_set_style_radius(o,12,0);
    lv_obj_set_style_pad_hor(o,18,0);
    lv_obj_set_style_pad_ver(o,15,0);
    lv_obj_set_style_border_color(o,lv_color_hex(UI_ACCENT),LV_PART_CURSOR);
    lv_obj_set_style_bg_opa(o,LV_OPA_TRANSP,LV_PART_CURSOR);
    lv_obj_set_style_border_width(o,2,LV_PART_CURSOR);
    lv_obj_set_style_border_side(o,LV_BORDER_SIDE_LEFT,LV_PART_CURSOR);
    lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,UI_FIELD_H);
    ui_focus(o,false,false);
    return o;
}
static void ui_flip(lv_event_t *e){
    lv_obj_t *control=lv_event_get_user_data(e);
    if(!lv_obj_has_state(control,LV_STATE_DISABLED))
        lv_obj_set_checked(control,!lv_obj_has_state(control,LV_STATE_CHECKED));
}
static lv_obj_t *ui_toggle(lv_obj_t *parent,const char *name,const char *detail,int y,bool checked){
    lv_obj_t *row=lv_obj_create(parent);
    ui_surface(row,72,y,560,92,UI_BG,12);
    lv_obj_set_style_bg_color(row,lv_color_hex(UI_KEY),LV_STATE_PRESSED);
    lv_obj_set_clickable(row,true);
    ui_text(row,name,16,11,UI_VALUE,UI_TEXT);
    ui_text(row,detail,16,53,UI_BODY,UI_MUTED);
    lv_obj_t *sw=lv_switch_create(row);
    lv_obj_set_size(sw,70,38);
    lv_obj_align(sw,LV_ALIGN_RIGHT_MID,-16,0);
    lv_obj_set_clickable(sw,false);
    lv_obj_set_style_bg_color(sw,lv_color_hex(UI_SPECIAL),0);
    lv_obj_set_style_bg_color(sw,lv_color_hex(0x7764cb),LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw,lv_color_hex(UI_TEXT),LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw,-4,LV_PART_KNOB);
    lv_obj_set_style_anim_duration(sw,0,0);
    lv_obj_set_checked(sw,checked);
    lv_obj_add_event_cb(row,ui_flip,LV_EVENT_CLICKED,sw);
    return sw;
}
static void ui_close_form(void){
    active_field=NULL;key_hint=NULL;page=NULL;
    net_card=NULL;net_label=NULL;net_chevron=NULL;
    memset(fields,0,sizeof fields);
    lv_obj_delete(form);form=NULL;
}

// The 78x44 button and four-pixel inset fit the reserved 86x52 scanout patch.
static lv_obj_t *ui_exit(lv_obj_t *parent){
    lv_obj_t *o=ui_button(parent,"Exit",0,0,78,44,false);
    lv_obj_align(o,LV_ALIGN_TOP_RIGHT,-4,4);
    lv_obj_set_style_bg_color(o,lv_color_hex(UI_BAR),0);
    lv_obj_set_style_border_color(o,lv_color_hex(UI_ACCENT),0);
    lv_obj_set_style_border_width(o,1,0);
    return o;
}
static void ui_style_status(lv_obj_t *o){
    lv_obj_set_style_text_color(o,lv_color_hex(UI_TEXT),0);
    lv_obj_set_style_text_font(o,UI_VALUE,0);
    lv_obj_set_style_bg_color(o,lv_color_hex(UI_BAR),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_pad_hor(o,28,0);lv_obj_set_style_pad_ver(o,18,0);
    lv_obj_set_style_radius(o,14,0);
    lv_obj_set_style_border_side(o,LV_BORDER_SIDE_LEFT,0);
    lv_obj_set_style_border_color(o,lv_color_hex(UI_ACCENT),0);
    lv_obj_set_style_border_width(o,4,0);
}
