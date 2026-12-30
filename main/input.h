#define KBD_SDA 0
#define KBD_SCL 1
#define KBD_ADDR 0x6D
#define KBD_REG_INT_STAT   0x01
#define KBD_REG_EVENT_NUM  0x02
#define KBD_REG_MODE       0x10
#define KBD_REG_HID_EVENT  0x30
#define KBD_REG_FW_VER     0xFE
#define KBD_MODE_HID       1

static i2c_master_bus_handle_t s_kbus;
static i2c_master_dev_handle_t s_kdev;

static esp_err_t kbd_rd(uint8_t reg, uint8_t *buf, size_t len)
{
    if (!s_kdev) return ESP_ERR_INVALID_STATE;
    return i2c_master_transmit_receive(s_kdev, &reg, 1, buf, len, 100);
}
static esp_err_t kbd_wr(uint8_t reg, uint8_t v)
{
    if (!s_kdev) return ESP_ERR_INVALID_STATE;
    const uint8_t b[2] = { reg, v };
    return i2c_master_transmit(s_kdev, b, 2, 100);
}

static bool kbd_init(void)
{
    const i2c_master_bus_config_t bc = {
        .i2c_port = I2C_NUM_0, .sda_io_num = KBD_SDA, .scl_io_num = KBD_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    if (!s_kbus && i2c_new_master_bus(&bc, &s_kbus) != ESP_OK) return false;
    const i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = KBD_ADDR, .scl_speed_hz = 100000,
    };
    if (!s_kdev && i2c_master_bus_add_device(s_kbus, &dc, &s_kdev) != ESP_OK) return false;

    uint8_t fw = 0, mode = 0, count = 0;
    if (kbd_rd(KBD_REG_FW_VER, &fw, 1) != ESP_OK) return false;
    /* 键盘固件直接生成 HID modifier/keycode，避免字符模式的二次映射。 */
    if (kbd_wr(KBD_REG_MODE, KBD_MODE_HID) != ESP_OK) return false;
    if (kbd_rd(KBD_REG_MODE, &mode, 1) != ESP_OK || mode != KBD_MODE_HID) return false;
    /* 0x02 写 0 才会清空当前模式事件队列；0x01 只清中断状态。 */
    if (kbd_wr(KBD_REG_EVENT_NUM, 0) != ESP_OK) return false;
    if (kbd_wr(KBD_REG_INT_STAT, 0) != ESP_OK) return false;
    if (kbd_rd(KBD_REG_EVENT_NUM, &count, 1) != ESP_OK) return false;
    ESP_LOGI("keyboard", "Tab5 Keyboard 在线, 固件 v%u, HID 模式, 队列=%u", fw, count);
    return true;
}
#include "keys.h"
typedef struct {uint8_t mod,key;} Report;
static QueueHandle_t reports;
static lv_indev_read_cb_t read_panel;
static void sample_panel(lv_indev_t *dev,lv_indev_data_t *data){
    static bool held,seen;
    read_panel(dev,data);
    if(!seen){LOG("Touch polling active");seen=true;}
    if(!held && data->state==LV_INDEV_STATE_PRESSED)LOG("Touch detected");
    held=data->state==LV_INDEV_STATE_PRESSED;
}
#include "form_input.h"
static void keyboard_status(bool online){
    bsp_display_lock(0);
    ui_keyboard_state(online);
    bsp_display_unlock();
}
static void keyboard_worker(void *arg){
    for(;;){
        if(!kbd_init()){vTaskDelay(pdMS_TO_TICKS(1500));continue;}
        keyboard_status(true);
        bool seen=false;
        for(;;){
            uint8_t count;
            if(kbd_rd(KBD_REG_EVENT_NUM,&count,1)!=ESP_OK)break;
            for(int i=0;i<count && i<32;i++){
                Report r;
                if(kbd_rd(KBD_REG_HID_EVENT,(uint8_t*)&r,2)!=ESP_OK)break;
                if(r.mod==255 && r.key==255)break;
                if(!seen && r.key){LOG("Keyboard input detected");seen=true;}
                bsp_display_lock(0);
                bool local=form!=NULL;
                if(local && r.key)local_key(r);
                bsp_display_unlock();
                if(!local && xQueueSend(reports,&r,0)!=pdTRUE){
                    xQueueReset(reports);
                    Report release={0};
                    xQueueSend(reports,&release,0);
                }
            }
            if(count)kbd_wr(KBD_REG_INT_STAT,0);
            vTaskDelay(pdMS_TO_TICKS(15));
        }
        keyboard_status(false);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
static bool key_event(uint16_t key,bool down){
    uint8_t msg[]={4,down,0,0,0,0,key>>8,key};
    return transmit(msg,sizeof msg);
}
static bool send_report(Report r,uint8_t *mod,uint16_t *held){
    static const uint16_t modifiers[]={0xffe3,0xffe1,0xffe9,0xffeb,0xffe4,0xffe2,0xffea,0xffec};
    uint16_t key=keysym(r.key,r.mod&0x22);
    if(*held && !key_event(*held,false))return false;
    for(int i=0;i<8;i++){
        if((r.mod^*mod)&(1<<i))
            if(!key_event(modifiers[i],(r.mod&(1<<i))!=0))return false;
    }
    *mod=r.mod;*held=key;
    return !key || key_event(key,true);
}
