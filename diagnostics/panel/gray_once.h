#pragma once
#include "driver/ledc.h"
#include "hal/usb_serial_jtag_ll.h"

#define GRAY_CHANNEL CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH
static void gray_limit(void *unused){
    // ESP timer task, independent of the console and the sampling loop.
    ledc_stop(LEDC_LOW_SPEED_MODE,GRAY_CHANNEL,0);
}
static bool gray_trigger(void){
    const char command[]="GRAY-TEST-5\n";
    // USB Serial/JTAG console runs without a VFS RX ring buffer.
    // Use the same FIFO primitive as IDF's no-driver console.
    int64_t end=esp_timer_get_time()+60000000;
    ESP_LOGI(TAG,"GRAY_READY dark until one command");
    for(unsigned i=0;esp_timer_get_time()<end;){
        uint8_t c;
        if(usb_serial_jtag_ll_read_rxfifo(&c,1)!=1){vTaskDelay(pdMS_TO_TICKS(10));continue;}
        if(c!=command[i++])return false;
        if(i==sizeof command-1)return true;
    }
    return false;
}
static esp_err_t gray_once(void){
    if(!gray_trigger())return ESP_ERR_TIMEOUT;
    unsigned before=__atomic_load_n(&refreshes,__ATOMIC_RELAXED);
    vTaskDelay(pdMS_TO_TICKS(1000));
    unsigned warm=__atomic_load_n(&refreshes,__ATOMIC_RELAXED)-before;
    if(warm<60 || warm>70)return ESP_ERR_INVALID_STATE;
    esp_timer_handle_t guard=NULL;
    esp_timer_create_args_t cfg={.callback=gray_limit,.name="gray_limit"};
    STEP(esp_timer_create(&cfg,&guard));
    ESP_LOGI(TAG,"GRAY_BEGIN static RGB565 gray, PWM=5%% limit=5000ms warm=%u",warm);
    unsigned prev=__atomic_load_n(&refreshes,__ATOMIC_RELAXED);
    unsigned samples[5]={0},total=0;
    int64_t start=esp_timer_get_time();
    STEP(esp_timer_start_once(guard,5000000));
    // Same two operations as the BSP. No fade service or console write
    // between starting the fail-safe timer and applying the duty.
    esp_err_t result=ledc_set_duty(LEDC_LOW_SPEED_MODE,GRAY_CHANNEL,51);
    if(result==ESP_OK)result=ledc_update_duty(LEDC_LOW_SPEED_MODE,GRAY_CHANNEL);
    if(result==ESP_OK)vTaskDelay(pdMS_TO_TICKS(3)); // settle across PWM cycles
    unsigned duty=ledc_get_duty(LEDC_LOW_SPEED_MODE,GRAY_CHANNEL);
    if(result==ESP_OK && duty!=51)result=ESP_ERR_INVALID_STATE;
    for(unsigned i=0;i<5 && result==ESP_OK;i++){
        int64_t remaining=start+1000000*(i+1)-esp_timer_get_time();
        if(remaining>0)vTaskDelay(pdMS_TO_TICKS(remaining/1000));
        unsigned count=__atomic_load_n(&refreshes,__ATOMIC_RELAXED);
        samples[i]=count-prev;total+=samples[i];prev=count;
        if(samples[i]<60 || samples[i]>70)result=ESP_ERR_INVALID_STATE;
    }
    esp_err_t off=ledc_stop(LEDC_LOW_SPEED_MODE,GRAY_CHANNEL,0);
    int64_t elapsed=esp_timer_get_time()-start;
    esp_timer_stop(guard);
    esp_timer_delete(guard);
    ESP_LOGI(TAG,"GRAY_END duty=%u events=%u samples=%u,%u,%u,%u,%u elapsed_us=%lld stop=%s",
        duty,total,samples[0],samples[1],samples[2],samples[3],samples[4],
        (long long)elapsed,esp_err_to_name(off));
    return off==ESP_OK ? result:off;
}
