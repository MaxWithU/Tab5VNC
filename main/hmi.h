#pragma once
#ifndef TAB5_HAS_HMI
#define TAB5_HAS_HMI 1
#endif
#include "driver/i2c_master.h"
#include "nvs.h"

// M5Stack Module HMI (SKU M129, STM32F030) on Tab5 rear M-Bus primary I2C bus.
// Register map matches official m5stack/M5Module-HMI library.
#define HMI_ADDR              0x41
#define HMI_REG_ENCODER       0x00  // int32_t LE (4 bytes)
#define HMI_REG_INCREMENT     0x10  // int32_t LE (4 bytes)
#define HMI_REG_BUTTON_S      0x20  // rotary encoder push switch (1 byte)
#define HMI_REG_BUTTON_A      0x21  // button 1 / A (1 byte)
#define HMI_REG_BUTTON_B      0x22  // button 2 / B (1 byte)
#define HMI_REG_LED0          0x30  // LED 0 (1 byte)
#define HMI_REG_LED1          0x31  // LED 1 (1 byte)
#define HMI_REG_RESET_CNT     0x40  // write 1 to reset counter
#define HMI_REG_FW_VER        0xFE  // firmware version (1 byte)

#define HMI_BRIGHT_MIN        5
#define HMI_BRIGHT_MAX        100
#define HMI_BRIGHT_DEFAULT    60
#define HMI_VOL_DEFAULT       55
#define HMI_VOL_STEP          5

static struct {
    i2c_master_dev_handle_t dev;
    bool online;
    uint8_t fw;
    uint8_t idle_btn[3]; // calibrated at connect time (active-low = 1, active-high = 0)
    int32_t last_enc;
    int32_t enc_accum;
    bool btn_down[3];
    int64_t btn_ts[3];

    // Shared UI/audio state (atomic for cross-task reads)
    int brightness;
    int volume;
    bool muted;

    // Pending actions queued from HMI worker -> main presentation task
    int pending_vol_steps;
    bool pending_btn_a;
    bool pending_btn_b;
    bool pending_btn_s;
    bool led_dirty;
    uint8_t led_want[2];

    // Debounced NVS save
    bool nvs_dirty;
    int64_t nvs_save_at;
} hmi = {
    .brightness = HMI_BRIGHT_DEFAULT,
    .volume = HMI_VOL_DEFAULT,
    .muted = false,
};

static inline bool hmi_is_online(void) {
    return __atomic_load_n(&hmi.online, __ATOMIC_ACQUIRE);
}
static inline bool hmi_hide_corner_exit(void) {
    return hmi_is_online();
}
static inline int hmi_get_brightness(void) {
    return __atomic_load_n(&hmi.brightness, __ATOMIC_ACQUIRE);
}
static inline int hmi_get_volume(void) {
    return __atomic_load_n(&hmi.volume, __ATOMIC_ACQUIRE);
}
static inline bool hmi_get_muted(void) {
    return __atomic_load_n(&hmi.muted, __ATOMIC_ACQUIRE);
}
static inline void hmi_set_leds(bool led0, bool led1) {
    uint8_t a = led0 ? 1 : 0, b = led1 ? 1 : 0;
    if (hmi.led_want[0] != a || hmi.led_want[1] != b) {
        hmi.led_want[0] = a;
        hmi.led_want[1] = b;
        __atomic_store_n(&hmi.led_dirty, true, __ATOMIC_RELEASE);
    }
}

static void hmi_nvs_load(void) {
    if (nvs_flash_init() != ESP_OK) return;
    nvs_handle_t h;
    if (nvs_open("tab5_ui", NVS_READONLY, &h) != ESP_OK) return;
    int32_t v = 0;
    if (nvs_get_i32(h, "bright", &v) == ESP_OK && v >= HMI_BRIGHT_MIN && v <= HMI_BRIGHT_MAX) {
        __atomic_store_n(&hmi.brightness, (int)v, __ATOMIC_RELEASE);
    }
    if (nvs_get_i32(h, "vol", &v) == ESP_OK && v >= 0 && v <= 100) {
        __atomic_store_n(&hmi.volume, (int)v, __ATOMIC_RELEASE);
    }
    uint8_t m = 0;
    if (nvs_get_u8(h, "mute", &m) == ESP_OK) {
        __atomic_store_n(&hmi.muted, m != 0, __ATOMIC_RELEASE);
    }
    nvs_close(h);
}

static void hmi_nvs_mark_dirty(void) {
    hmi.nvs_save_at = now() + 1500000;
    __atomic_store_n(&hmi.nvs_dirty, true, __ATOMIC_RELEASE);
}

static void hmi_nvs_poll(void) {
    if (!__atomic_load_n(&hmi.nvs_dirty, __ATOMIC_ACQUIRE)) return;
    if (now() < hmi.nvs_save_at) return;
    __atomic_store_n(&hmi.nvs_dirty, false, __ATOMIC_RELEASE);
    nvs_handle_t h;
    if (nvs_open("tab5_ui", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_i32(h, "bright", hmi_get_brightness());
    nvs_set_i32(h, "vol", hmi_get_volume());
    nvs_set_u8(h, "mute", hmi_get_muted() ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
}

static void hmi_apply_brightness(int val) {
    if (val < HMI_BRIGHT_MIN) val = HMI_BRIGHT_MIN;
    if (val > HMI_BRIGHT_MAX) val = HMI_BRIGHT_MAX;
    if (val == hmi_get_brightness()) return;
    __atomic_store_n(&hmi.brightness, val, __ATOMIC_RELEASE);
    bsp_display_brightness_set(val);
    hmi_nvs_mark_dirty();
}

static esp_err_t hmi_i2c_read(uint8_t reg, uint8_t *buf, size_t len) {
    if (!hmi.dev) return ESP_ERR_INVALID_STATE;
    return i2c_master_transmit_receive(hmi.dev, &reg, 1, buf, len, 40);
}

static esp_err_t hmi_i2c_write1(uint8_t reg, uint8_t val) {
    if (!hmi.dev) return ESP_ERR_INVALID_STATE;
    uint8_t b[2] = { reg, val };
    return i2c_master_transmit(hmi.dev, b, 2, 40);
}

static int32_t hmi_le32(const uint8_t *b) {
    return (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) |
                     ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24));
}

static bool hmi_attach(void) {
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) return false;
    if (i2c_master_probe(bus, HMI_ADDR, 50) != ESP_OK) return false;
    if (!hmi.dev) {
        const i2c_device_config_t dc = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = HMI_ADDR,
            .scl_speed_hz = 100000,
        };
        if (i2c_master_bus_add_device(bus, &dc, &hmi.dev) != ESP_OK) return false;
    }
    uint8_t fw = 0, enc_b[4] = {0}, btns[3] = {1, 1, 1};
    if (hmi_i2c_read(HMI_REG_FW_VER, &fw, 1) != ESP_OK) return false;
    if (hmi_i2c_read(HMI_REG_ENCODER, enc_b, 4) != ESP_OK) return false;
    if (hmi_i2c_read(HMI_REG_BUTTON_S, btns, 3) != ESP_OK) return false;
    hmi.fw = fw;
    hmi.last_enc = hmi_le32(enc_b);
    hmi.enc_accum = 0;
    for (int i = 0; i < 3; i++) {
        hmi.idle_btn[i] = btns[i] ? 1 : 0;
        hmi.btn_down[i] = false;
        hmi.btn_ts[i] = 0;
    }
    hmi.led_want[0] = 0;
    hmi.led_want[1] = hmi_get_muted() ? 1 : 0;
    (void)hmi_i2c_write1(HMI_REG_LED0, hmi.led_want[0]);
    (void)hmi_i2c_write1(HMI_REG_LED1, hmi.led_want[1]);
    __atomic_store_n(&hmi.online, true, __ATOMIC_RELEASE);
    ESP_LOGI("hmi", "Module HMI online (addr=0x%02x, fw=v%u, enc=%ld, idle=%u/%u/%u)",
             HMI_ADDR, (unsigned)fw, (long)hmi.last_enc,
             (unsigned)hmi.idle_btn[0], (unsigned)hmi.idle_btn[1], (unsigned)hmi.idle_btn[2]);
    return true;
}

static void hmi_worker(void *arg) {
    for (;;) {
        if (!hmi_is_online() && !hmi_attach()) {
            __atomic_store_n(&hmi.online, false, __ATOMIC_RELEASE);
            vTaskDelay(pdMS_TO_TICKS(1500));
            continue;
        }
        int errs = 0;
        for (;;) {
            uint8_t enc_b[4], btns[3];
            if (hmi_i2c_read(HMI_REG_ENCODER, enc_b, 4) != ESP_OK ||
                hmi_i2c_read(HMI_REG_BUTTON_S, btns, 3) != ESP_OK) {
                if (++errs >= 5) {
                    ESP_LOGW("hmi", "Module HMI offline");
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(30));
                continue;
            }
            errs = 0;
            int32_t enc = hmi_le32(enc_b);
            int32_t delta = enc - hmi.last_enc;
            if (delta != 0) {
                hmi.last_enc = enc;
                // Module HMI quadrature encoder typically advances 2 counts per detent.
                // Clamp abnormal spikes and emit 1 volume step per 2 counts (or 1 if fast).
                if (delta > -64 && delta < 64) {
                    hmi.enc_accum += delta;
                    int steps = hmi.enc_accum / 2;
                    if (steps != 0) {
                        hmi.enc_accum -= steps * 2;
                        __atomic_add_fetch(&hmi.pending_vol_steps, steps, __ATOMIC_ACQ_REL);
                        ESP_LOGI("hmi", "Encoder delta=%ld steps=%d enc=%ld", (long)delta, steps, (long)enc);
                    }
                }
            }
            int64_t t = now();
            for (int i = 0; i < 3; i++) {
                bool pressed = (btns[i] ? 1 : 0) != hmi.idle_btn[i];
                if (pressed != hmi.btn_down[i] && t - hmi.btn_ts[i] >= 35000) {
                    hmi.btn_down[i] = pressed;
                    hmi.btn_ts[i] = t;
                    if (pressed) {
                        ESP_LOGI("hmi", "Button %c pressed (raw=%u)", "SAB"[i], (unsigned)btns[i]);
                        if (i == 0) __atomic_store_n(&hmi.pending_btn_s, true, __ATOMIC_RELEASE);
                        else if (i == 1) __atomic_store_n(&hmi.pending_btn_a, true, __ATOMIC_RELEASE);
                        else __atomic_store_n(&hmi.pending_btn_b, true, __ATOMIC_RELEASE);
                    }
                }
            }
            if (__atomic_exchange_n(&hmi.led_dirty, false, __ATOMIC_ACQ_REL)) {
                (void)hmi_i2c_write1(HMI_REG_LED0, hmi.led_want[0]);
                (void)hmi_i2c_write1(HMI_REG_LED1, hmi.led_want[1]);
            }
            vTaskDelay(pdMS_TO_TICKS(25));
        }
        __atomic_store_n(&hmi.online, false, __ATOMIC_RELEASE);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

static void hmi_start(void) {
    hmi_nvs_load();
    // Probe synchronously once at boot so hmi_is_online() is known immediately.
    if (hmi_attach()) {
        // Already attached; worker will poll cleanly after initial check.
        __atomic_store_n(&hmi.online, true, __ATOMIC_RELEASE);
    }
    xTaskCreate(hmi_worker, "hmi", 3072, NULL, 3, NULL);
}
