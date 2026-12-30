#pragma once
static void ax_finish(int action){
    if(ax_action)return;
    if(action==1 && strlen(lv_textarea_get_text(ax_entry))<8){
        ui_focus(ax_entry,true,true);ui_status("Enter at least 8 characters",true);return;
    }
    ax_action=action;
    xSemaphoreGive(submitted);
}
static void ax_click(lv_event_t *e){
    ax_finish((int)(intptr_t)lv_event_get_user_data(e));
}
static void ax_edit(lv_event_t *e){
    ui_focus(ax_entry,true,false);
    ui_status("AX900  /  5 GHz",false);
}
static void build_wifi(const char *message){
    ax_prompt=true;ax_action=0;
    form=lv_obj_create(lv_screen_active());
    ui_header(form,"Wi-Fi setup","AX900  /  5 GHz");
    ui_text(page,"Join network",88,157,UI_BODY,UI_MUTED);
    lv_obj_t *ssid=ui_text(page,TAB5_AX_SSID,88,196,UI_HEADING,UI_TEXT);
    ui_single_line(ssid,528);
    ax_entry=ui_field(page,88,336,528,"Wi-Fi password","Enter network password",64,true);
    active_field=ax_entry;
    ui_text(page,message,88,415,UI_BODY,UI_DIM);
    lv_obj_t *alt=ui_link(page,"Use internal Wi-Fi",188,534,328);
    lv_obj_t *join=ui_button(page,"Join 5 GHz    " LV_SYMBOL_RIGHT,88,466,528,68,true);
    lv_obj_add_event_cb(alt,ax_click,LV_EVENT_CLICKED,(void*)2);
    lv_obj_add_event_cb(join,ax_click,LV_EVENT_CLICKED,(void*)1);
    ui_focus(ax_entry,true,false);
    lv_obj_add_event_cb(ax_entry,ax_edit,LV_EVENT_VALUE_CHANGED,NULL);
}
static __attribute__((unused)) int ax_password(char *dest,const char *message){
    bsp_display_lock(0);
    if(!submitted)submitted=xSemaphoreCreateBinary();
    xSemaphoreTake(submitted,0);
    build_wifi(message);
    bsp_display_unlock();
    LOG("AX5 waiting for local Wi-Fi entry");
    xSemaphoreTake(submitted,portMAX_DELAY);
    bsp_display_lock(0);
    if(ax_action==1)strlcpy(dest,lv_textarea_get_text(ax_entry),65);
    lv_textarea_set_text(ax_entry,"");
    ui_close_form();ax_prompt=false;ax_entry=NULL;
    bsp_display_unlock();
    return ax_action;
}

