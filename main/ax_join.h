#pragma once
#include "ax900.h"
#include "ax900_radio.h"
#include "ax900_metrics.h"
#include "usb/usb_host.h"
#include "mbedtls/platform_util.h"
#if __has_include("ax_target.h")
#include "ax_target.h"
#else
#define TAB5_AX_SSID ""
#endif

static bool ax_online,ax_prompt;
static lv_obj_t *ax_entry;
static int ax_action;
static char ax_info[64];
#include "wifi_ui.h"
#include "wifi_manager.h"

static void ax_usb_events(void *arg){
    for(;;){
        uint32_t flags=0;
        if(usb_host_lib_handle_events(portMAX_DELAY,&flags)!=ESP_OK)vTaskDelay(pdMS_TO_TICKS(100));
    }
}
static bool ax_enum(const usb_device_desc_t *desc,uint8_t *cfg){
    LOG("USB device %04x:%04x",desc->idVendor,desc->idProduct);
    *cfg=1;return true;
}
static bool ax_usb_start(void){
    if(bsp_feature_enable(BSP_FEATURE_USB,false)!=ESP_OK)return false;
    vTaskDelay(pdMS_TO_TICKS(1000));
    if(bsp_feature_enable(BSP_FEATURE_USB,true)!=ESP_OK)return false;
    vTaskDelay(pdMS_TO_TICKS(500));
    usb_host_config_t cfg={.intr_flags=ESP_INTR_FLAG_LEVEL1,.peripheral_map=1,.enum_filter_cb=ax_enum};
    esp_log_level_set("AX900",ESP_LOG_WARN);
    if(usb_host_install(&cfg)!=ESP_OK)return false;
    if(xTaskCreate(ax_usb_events,"usb_events",4096,NULL,7,NULL)!=pdPASS)return false;
    esp_err_t rc=ax900_start();
    LOG("AX5 start %s, internal heap %u",esp_err_to_name(rc),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return rc==ESP_OK;
}
static bool ax_valid(const ax900_link_status_t *s){
    return s->has_ip && s->authenticated;
}
static void ax_update_label(void){
    ax900_link_status_t s;
    ax900_get_link_status(&s);
    wm_format_net_bar(&s,ax_info,sizeof ax_info);
    wifi_link_ready=ax_valid(&s);
}
static void ax_refresh_connect_ui(void){
    static char prev[64];
    ax_update_label();
    if(strcmp(prev,ax_info)!=0){
        strlcpy(prev,ax_info,sizeof prev);
        bsp_display_lock(0);
        ui_set_network_text(ax_info);
        bsp_display_unlock();
    }
}
static void ax_monitor(void *arg){
    bool up=false;
    for(;;){
        ax900_link_status_t s;
        ax900_get_link_status(&s);
        bool ready=ax_valid(&s);
        if(ready!=up){
            up=ready;
            if(up){
                LOG("AX5 online %u MHz IP %s saved=%u",s.connected_frequency,s.ip,s.saved_networks);
                xEventGroupSetBits(network,1);
            }else{
                xEventGroupClearBits(network,1);
                LOG("AX5 offline");
            }
        }
        vTaskDelay(pdMS_TO_TICKS(300));
    }
}
static bool ax_try_join(const char *existing){
    if(!ax_usb_start())return false;
    ax900_link_status_t s={0};
    int64_t start=now();
    bool seen=false;
    for(;;){
        ax900_get_link_status(&s);
        seen|=s.present;
        if(ax_valid(&s))break;
        if(s.ready && !s.scanning && s.scan_generation && !s.connecting && !s.associated && !s.reconnect_pending)break;
        if(now()-start>(seen?20000000:5500000))break;
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    if(!seen || !s.ready)return false;
    if(!ax_valid(&s) && TAB5_AX_SSID[0] && existing && existing[0]){
        ax900_ap_t *aps=heap_caps_calloc(AX900_MAX_APS,sizeof(*aps),MALLOC_CAP_SPIRAM);
        if(aps){
            size_t count=ax900_get_scan_results(aps,AX900_MAX_APS,NULL);
            ax900_ap_t selected={0};
            for(size_t i=0;i<count && i<AX900_MAX_APS;i++){
                ax900_ap_t *a=aps+i;
                if(a->frequency<=5000 || a->ssid_len!=strlen(TAB5_AX_SSID) ||
                   memcmp(a->raw_ssid,TAB5_AX_SSID,a->ssid_len))continue;
                if(!a->secured || !a->wpa2_psk || a->pmf_required)continue;
                if(!selected.frequency || a->rssi>selected.rssi)selected=*a;
            }
            free(aps);
            if(selected.frequency && !ax900_has_saved(&selected)){
                status("AX900  /  Joining 5 GHz");
                if(ax900_connect(&selected,existing)==ESP_OK){
                    start=now();
                    do{
                        vTaskDelay(pdMS_TO_TICKS(250));ax900_get_link_status(&s);
                        if(ax_valid(&s) || !s.ready || now()-start>15000000)break;
                    }while(s.connecting || s.associated || s.reconnect_pending);
                }
            }
        }
    }
    return xTaskCreate(ax_monitor,"ax_link",4096,NULL,3,NULL)==pdPASS;
}
