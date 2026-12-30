#include "esp_lcd_touch.h"
static bool remote_input;
static Gesture gesture;
#include "pad_actions.h"
static PadState pad_state;
static Contact cursor;
static void queue_shortcut(uint16_t key){
    Pointer event={{0,key>>8,key}};
    if(uxQueueSpacesAvailable(events)>2)xQueueSend(events,&event,0);
}
static void queue_touch(Contacts c){
    if(xQueueSend(touches,&c,0)!=pdTRUE){
        xQueueReset(touches);xQueueSend(touches,&c,0);
    }
}
static void pointer_send(int mask,Contact p){
    Pointer event={{5,mask,p.x>>8,p.x,p.y>>8,p.y}};
    if(mask && uxQueueSpacesAvailable(events)<2)return;
    if(xQueueSend(events,&event,0)!=pdTRUE && !mask){
        xQueueReset(events);
        xQueueSend(events,&event,0);
    }
}
esp_err_t __real_esp_lcd_touch_get_data(esp_lcd_touch_handle_t,esp_lcd_touch_point_data_t*,uint8_t*,uint8_t);
esp_err_t __wrap_esp_lcd_touch_get_data(esp_lcd_touch_handle_t tp,esp_lcd_touch_point_data_t *points,uint8_t *n,uint8_t max){
    esp_err_t err=__real_esp_lcd_touch_get_data(tp,points,n,max);
    if(err!=ESP_OK || !remote_input)return err;
    Contacts c={0};
    for(int i=0;i<*n && c.n<5;i++){
        if(points[i].x>=HEIGHT || points[i].y>=WIDTH)continue;
        c.p[c.n++]=(Contact){WIDTH-1-points[i].y,points[i].x};
    }
    // Route touches to the HMI Quick Menu whenever it is open.
    if(osd_touch_intercept(c)){*n=0;return err;}
    // Keep LVGL in charge of Exit only if the initial contact hit that button.
    static bool on_exit;
    if(!c.n)on_exit=false;
    if(!hmi_hide_corner_exit() && !gesture.fingers && !gesture.block && c.n && c.p[0].x>=1194 && c.p[0].y<52)on_exit=true;
    if(on_exit)return err;
    *n=0;
    if(c.n || gesture.fingers || gesture.block){
        if(c.n>gesture.fingers && !gesture.block)LOG("Contacts: %d",c.n);
        if(show_marks)xQueueOverwrite(mark_queue,&c);
        if(gestures_enabled)pad_step(&pad_state,&gesture,&cursor,c,now()/1000,
            pointer_send,pad_fd>=0?queue_touch:NULL,queue_shortcut);
        else gesture_step(&gesture,c,now()/1000,false,pointer_send);
    }
    return err;
}
