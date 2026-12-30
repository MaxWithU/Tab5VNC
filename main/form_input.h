#pragma once
static void local_key(Report r){
    lv_obj_t *field=active_field;
    uint16_t key=keysym(r.key,r.mod&0x22);
    if(form_enter_cb || form_esc_cb){
        if(key==0xff1b){if(form_esc_cb)form_esc_cb();return;}
        if(key==0xff0d){if(form_enter_cb)form_enter_cb();return;}
        if(!field)return;
        switch(key){
        case 0xff08:lv_textarea_delete_char(field);break;
        case 0xffff:lv_textarea_delete_char_forward(field);break;
        case 0xff51:lv_textarea_cursor_left(field);break;
        case 0xff53:lv_textarea_cursor_right(field);break;
        default:if(key>=32 && key<127)lv_textarea_add_char(field,key);
        }
        return;
    }
    if(ax_prompt?ax_action:ui_submitting)return;
    if(!ax_prompt && current_page!=HOME && (key==0xff0d || key==0xff1b)){
        if(key==0xff1b && current_page==EDIT_SERVER)cancel_edit(NULL);
        else finish_page();
        return;
    }
    if(!field)return;
    switch(key){
    case 0xff0d:if(ax_prompt)ax_finish(1);else submit(NULL);break;
    case 0xff08:lv_textarea_delete_char(field);break;
    case 0xffff:lv_textarea_delete_char_forward(field);break;
    case 0xff51:lv_textarea_cursor_left(field);break;
    case 0xff53:lv_textarea_cursor_right(field);break;
    case 0xff09:{
        if(ax_prompt)break;
        int i=field==fields[0]?0:field==fields[1]?1:2;
        int next=(i+((r.mod&0x22)?2:1))%3;
        if(next==2)finish_page();
        else select_field(fields[next]);
        break;
    }
    default:if(key>=32 && key<127)lv_textarea_add_char(field,key);
    }
}
