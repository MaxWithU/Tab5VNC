#pragma once
#include <math.h>

// 5-inch 1280x720 thumb-friendly Quick Menu & Volume HUD matching Tab5's native
// dark-indigo (#101321) + soft-lavender (#C4B6FF) + coral (#FF9996) UI style.
// Pre-rendered into physical-orientation PSRAM buffers on state change only;
// per-frame compositing onto scanout is pure row memcpy (< 0.4 ms).

#define OSD_M_W     460
#define OSD_M_H     404
#define OSD_M_X     (WIDTH - OSD_M_W - 36)   // 784
#define OSD_M_Y     ((HEIGHT - OSD_M_H) / 2 + 12) // 170
#define OSD_M_R     16
#define OSD_M_PAD   32

#define OSD_H_W     360
#define OSD_H_H     62
#define OSD_H_X     ((WIDTH - OSD_H_W) / 2)  // 460
#define OSD_H_Y     44
#define OSD_H_R     14

#define OSD_C_BG      0x101321u
#define OSD_C_BORDER  0x363b54u
#define OSD_C_TRACK   0x262b42u
#define OSD_C_PURP0   0x7c6ae6u
#define OSD_C_ACCENT  0xc4b6ffu
#define OSD_C_MUTED_F 0x4e536du
#define OSD_C_TEXT    0xf9f8ffu
#define OSD_C_VAL     0xb5bad1u
#define OSD_C_WARN    0xffcc9au
#define OSD_C_EXIT_BG 0x241824u
#define OSD_C_EXIT_PR 0x3b2232u
#define OSD_C_EXIT_BD 0x5a2e3au
#define OSD_C_EXIT_TX 0xff9996u

typedef struct {
    int rw, rh;
    PanelPixel *buf; // indexed as (rw - 1 - lx) * rh + ly to match scanout
} OsdSurface;

static struct {
    PanelPixel *menu_buf;
    PanelPixel *hud_buf;
    bool menu_open;
    bool menu_was_open;
    bool menu_dirty;
    bool exit_pressed;

    bool hud_open;
    bool hud_was_open;
    bool hud_dirty;
    int64_t hud_until;

    // Last rendered values for cheap dirty checks
    int r_bright, r_vol;
    bool r_muted, r_exit_pr;
    int h_vol;
    bool h_muted;

    // Atomic touch handoff from LVGL touch wrapper -> main presentation task
    uint32_t touch_seq;
    uint32_t touch_seen;
    int touch_x, touch_y;
    bool touch_down;
    bool touch_swallow; // keep swallowing until finger lifts after tap-outside close
    int drag_mode;      // 0=none, 1=bright, 2=vol, 3=exit
} osd;

static inline bool osd_menu_is_open(void) {
    return __atomic_load_n(&osd.menu_open, __ATOMIC_ACQUIRE);
}

static inline PanelPixel osd_pack(uint32_t hex) {
    return panel_pack((Pixel24){(uint8_t)(hex >> 16), (uint8_t)(hex >> 8), (uint8_t)hex});
}

static inline PanelPixel osd_blend(PanelPixel dst, uint32_t hex, uint8_t alpha) {
    if (alpha == 0) return dst;
    if (alpha == 255) return osd_pack(hex);
    Pixel24 d = panel_rgb(dst);
    uint8_t sr = (uint8_t)(hex >> 16), sg = (uint8_t)(hex >> 8), sb = (uint8_t)hex;
    unsigned inv = 255u - alpha;
    return panel_pack((Pixel24){
        (uint8_t)((sr * alpha + d.r * inv + 127u) / 255u),
        (uint8_t)((sg * alpha + d.g * inv + 127u) / 255u),
        (uint8_t)((sb * alpha + d.b * inv + 127u) / 255u),
    });
}

static inline void osd_put(OsdSurface *s, int x, int y, uint32_t hex, uint8_t alpha) {
    if (x < 0 || y < 0 || x >= s->rw || y >= s->rh || !alpha) return;
    int idx = (s->rw - 1 - x) * s->rh + y;
    s->buf[idx] = osd_blend(s->buf[idx], hex, alpha);
}

// Signed distance to rounded rectangle centered in [x0, x0+w) x [y0, y0+h)
static float osd_sd_rrect(float px, float py, float x0, float y0, float w, float h, float r) {
    float cx = x0 + w * 0.5f, cy = y0 + h * 0.5f;
    float hx = w * 0.5f - r, hy = h * 0.5f - r;
    float dx = fabsf(px - cx) - hx;
    float dy = fabsf(py - cy) - hy;
    float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0;
    float outside = sqrtf(ox * ox + oy * oy);
    float inside = (dx > dy ? dx : dy);
    if (inside > 0) inside = 0;
    return outside + inside - r;
}

static void osd_fill_rrect(OsdSurface *s, int x0, int y0, int w, int h, int r, uint32_t fill, uint32_t border, float bw) {
    int x1 = x0 + w, y1 = y0 + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->rw) x1 = s->rw;
    if (y1 > s->rh) y1 = s->rh;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float d = osd_sd_rrect(x + 0.5f, y + 0.5f, (float)x0, (float)y0, (float)w, (float)h, (float)r);
            if (d >= 0.75f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov <= 0.0f) continue;
            uint32_t c = fill;
            if (bw > 0 && d > -bw) {
                float bt = (d + bw) / 1.0f;
                if (bt > 1.0f) bt = 1.0f;
                if (bt > 0.0f) {
                    // Blend border over fill inside the outer edge
                    osd_put(s, x, y, fill, (uint8_t)(cov * 255.0f));
                    osd_put(s, x, y, border, (uint8_t)(cov * bt * 255.0f));
                    continue;
                }
            }
            osd_put(s, x, y, c, (uint8_t)(cov * 255.0f));
        }
    }
}

static void osd_fill_rrect_grad(OsdSurface *s, int x0, int y0, int w, int h, int r, uint32_t c0, uint32_t c1) {
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int r0 = (int)((c0 >> 16) & 255), g0 = (int)((c0 >> 8) & 255), b0 = (int)(c0 & 255);
    int r1 = (int)((c1 >> 16) & 255), g1 = (int)((c1 >> 8) & 255), b1 = (int)(c1 & 255);
    for (int y = y0; y < y0 + h; y++) {
        for (int x = x0; x < x0 + w; x++) {
            float d = osd_sd_rrect(x + 0.5f, y + 0.5f, (float)x0, (float)y0, (float)w, (float)h, (float)r);
            if (d >= 0.75f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov <= 0.0f) continue;
            float t = w > 1 ? (float)(x - x0) / (float)(w - 1) : 1.0f;
            uint32_t col = ((uint32_t)(r0 + (int)((r1 - r0) * t)) << 16) |
                           ((uint32_t)(g0 + (int)((g1 - g0) * t)) << 8) |
                           ((uint32_t)(b0 + (int)((b1 - b0) * t)));
            osd_put(s, x, y, col, (uint8_t)(cov * 255.0f));
        }
    }
}

static void osd_fill_circle(OsdSurface *s, float cx, float cy, float rad, uint32_t hex) {
    int x0 = (int)floorf(cx - rad - 1), x1 = (int)ceilf(cx + rad + 1);
    int y0 = (int)floorf(cy - rad - 1), y1 = (int)ceilf(cy + rad + 1);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float dx = (x + 0.5f) - cx, dy = (y + 0.5f) - cy;
            float d = sqrtf(dx * dx + dy * dy) - rad;
            if (d >= 0.75f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov > 0.0f) osd_put(s, x, y, hex, (uint8_t)(cov * 255.0f));
        }
    }
}

static void osd_draw_line(OsdSurface *s, float x0, float y0, float x1, float y1, float half_w, uint32_t hex) {
    float minx = fminf(x0, x1) - half_w - 1, maxx = fmaxf(x0, x1) + half_w + 1;
    float miny = fminf(y0, y1) - half_w - 1, maxy = fmaxf(y0, y1) + half_w + 1;
    float vx = x1 - x0, vy = y1 - y0, len2 = vx * vx + vy * vy;
    if (len2 < 1e-4f) return;
    for (int y = (int)floorf(miny); y <= (int)ceilf(maxy); y++) {
        for (int x = (int)floorf(minx); x <= (int)ceilf(maxx); x++) {
            float px = x + 0.5f - x0, py = y + 0.5f - y0;
            float t = (px * vx + py * vy) / len2;
            if (t < 0) t = 0; else if (t > 1) t = 1;
            float dx = px - t * vx, dy = py - t * vy;
            float d = sqrtf(dx * dx + dy * dy) - half_w;
            if (d >= 0.75f) continue;
            float cov = 0.5f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov > 0.0f) osd_put(s, x, y, hex, (uint8_t)(cov * 255.0f));
        }
    }
}

static void osd_draw_sun(OsdSurface *s, float cx, float cy, uint32_t hex) {
    osd_fill_circle(s, cx, cy, 6.2f, hex);
    for (int i = 0; i < 8; i++) {
        float a = i * (3.14159265f / 4.0f);
        osd_draw_line(s, cx + cosf(a) * 9.5f, cy + sinf(a) * 9.5f,
                         cx + cosf(a) * 13.0f, cy + sinf(a) * 13.0f, 1.3f, hex);
    }
}

static void osd_draw_speaker(OsdSurface *s, int x0, int cy, bool muted, uint32_t hex) {
    // Speaker body + flared cone
    for (int y = cy - 5; y <= cy + 5; y++)
        for (int x = x0; x <= x0 + 6; x++) osd_put(s, x, y, hex, 255);
    for (int dx = 0; dx <= 8; dx++) {
        int half = 5 + (dx * 7) / 8;
        for (int y = cy - half; y <= cy + half; y++) osd_put(s, x0 + 7 + dx, y, hex, 255);
    }
    if (muted) {
        osd_draw_line(s, (float)(x0 + 19), (float)(cy - 6), (float)(x0 + 29), (float)(cy + 6), 1.4f, OSD_C_WARN);
        osd_draw_line(s, (float)(x0 + 29), (float)(cy - 6), (float)(x0 + 19), (float)(cy + 6), 1.4f, OSD_C_WARN);
    } else {
        // Two clean sound arcs
        for (int r = 0; r < 2; r++) {
            float rad = r == 0 ? 6.5f : 11.5f;
            float acx = (float)(x0 + 17), acy = (float)cy;
            for (int y = cy - 13; y <= cy + 13; y++) {
                for (int x = x0 + 17; x <= x0 + 31; x++) {
                    float dx = (x + 0.5f) - acx, dy = (y + 0.5f) - acy;
                    if (dx <= 0 || fabsf(dy) > dx * 0.9f) continue;
                    float d = fabsf(sqrtf(dx * dx + dy * dy) - rad) - 1.25f;
                    if (d >= 0.75f) continue;
                    float cov = 0.5f - d;
                    if (cov > 1.0f) cov = 1.0f;
                    if (cov > 0.0f) osd_put(s, x, y, hex, (uint8_t)(cov * 255.0f));
                }
            }
        }
    }
}

// Measure & draw text using Tab5's native LVGL Montserrat 4-bpp static fonts.
static int osd_text_width(const lv_font_t *font, const char *str) {
    int w = 0;
    for (const char *p = str; *p; p++) {
        lv_font_glyph_dsc_t g = {0};
        if (lv_font_get_glyph_dsc(font, &g, (uint8_t)p[0], (uint8_t)p[1])) w += g.adv_w;
    }
    return w;
}

static void osd_draw_text(OsdSurface *s, const lv_font_t *font, const char *str, int x, int top_y, uint32_t hex) {
    int pen = x;
    int baseline = top_y + font->line_height - font->base_line;
    for (const char *p = str; *p; p++) {
        lv_font_glyph_dsc_t g = {0};
        if (!lv_font_get_glyph_dsc(font, &g, (uint8_t)p[0], (uint8_t)p[1])) continue;
        g.req_raw_bitmap = 1;
        const uint8_t *raw = (const uint8_t *)lv_font_get_glyph_static_bitmap(&g);
        if (raw && g.box_w && g.box_h) {
            int gx = pen + g.ofs_x;
            int gy = baseline - g.box_h - g.ofs_y;
            for (int r = 0; r < g.box_h; r++) {
                for (int c = 0; c < g.box_w; c++) {
                    uint8_t a4;
                    if (g.stride) {
                        uint8_t b = raw[r * g.stride + (c >> 1)];
                        a4 = (c & 1) ? (b & 0x0f) : (b >> 4);
                    } else {
                        int idx = r * g.box_w + c;
                        uint8_t b = raw[idx >> 1];
                        a4 = (idx & 1) ? (b & 0x0f) : (b >> 4);
                    }
                    if (a4) osd_put(s, gx + c, gy + r, hex, (uint8_t)(a4 * 17u));
                }
            }
        }
        pen += g.adv_w;
    }
}

static void osd_render_menu(void) {
    if (!osd.menu_buf) return;
    OsdSurface s = { .rw = OSD_M_W, .rh = OSD_M_H, .buf = osd.menu_buf };
    PanelPixel bg = osd_pack(OSD_C_BG);
    for (int i = 0; i < OSD_M_W * OSD_M_H; i++) s.buf[i] = bg;

    // Outer card + crisp 2px border
    osd_fill_rrect(&s, 0, 0, OSD_M_W, OSD_M_H, OSD_M_R, OSD_C_BG, OSD_C_BORDER, 2.0f);

    const int pad = OSD_M_PAD;
    const int tw = OSD_M_W - pad * 2; // 396
    const int th = 22;
    const int bright = hmi_get_brightness();
    const int vol = hmi_get_volume();
    const bool muted = hmi_get_muted();
    char num[16];

    // --- 1. Brightness ---
    const int bY = 34;
    osd_draw_sun(&s, (float)(pad + 13), (float)(bY + 14), OSD_C_ACCENT);
    osd_draw_text(&s, UI_VALUE, "Brightness", pad + 38, bY, OSD_C_TEXT);
    snprintf(num, sizeof num, "%d%%", bright);
    osd_draw_text(&s, UI_VALUE, num, OSD_M_W - pad - osd_text_width(UI_VALUE, num), bY, OSD_C_VAL);

    const int bTy = bY + 52;
    osd_fill_rrect(&s, pad, bTy, tw, th, th / 2, OSD_C_TRACK, 0, 0);
    int bFill = (tw * bright) / 100;
    if (bFill < th) bFill = th;
    osd_fill_rrect_grad(&s, pad, bTy, bFill, th, th / 2, OSD_C_PURP0, OSD_C_ACCENT);
    float bThumb = (float)pad + (float)(tw - th) * (float)bright / 100.0f + (float)th * 0.5f;
    osd_fill_circle(&s, bThumb, (float)bTy + th * 0.5f, 19.0f, OSD_C_TEXT);

    // --- 2. Volume ---
    const int vY = 160;
    osd_draw_speaker(&s, pad, vY + 14, muted || vol == 0, muted ? OSD_C_MUTED_F : OSD_C_ACCENT);
    osd_draw_text(&s, UI_VALUE, "Volume", pad + 38, vY, OSD_C_TEXT);
    if (muted) snprintf(num, sizeof num, "Muted");
    else snprintf(num, sizeof num, "%d%%", vol);
    osd_draw_text(&s, UI_VALUE, num, OSD_M_W - pad - osd_text_width(UI_VALUE, num), vY,
                  muted ? OSD_C_WARN : OSD_C_VAL);

    const int vTy = vY + 52;
    osd_fill_rrect(&s, pad, vTy, tw, th, th / 2, OSD_C_TRACK, 0, 0);
    int effVol = muted ? 0 : vol;
    int vFill = (tw * effVol) / 100;
    if (effVol > 0) {
        if (vFill < th) vFill = th;
        osd_fill_rrect_grad(&s, pad, vTy, vFill, th, th / 2, OSD_C_PURP0, OSD_C_ACCENT);
    }
    float vThumb = (float)pad + (float)(tw - th) * (float)effVol / 100.0f + (float)th * 0.5f;
    osd_fill_circle(&s, vThumb, (float)vTy + th * 0.5f, 19.0f, muted ? OSD_C_VAL : OSD_C_TEXT);

    // --- Divider ---
    for (int x = pad; x < OSD_M_W - pad; x++) osd_put(&s, x, 278, OSD_C_TRACK, 255);

    // --- 3. Exit VNC Button (68 px tall) ---
    const int eY = 304, eH = 68;
    osd_fill_rrect(&s, pad, eY, tw, eH, 12, osd.exit_pressed ? OSD_C_EXIT_PR : OSD_C_EXIT_BG, OSD_C_EXIT_BD, 2.0f);
    const char *exit_str = "Exit VNC";
    int ew = osd_text_width(UI_VALUE, exit_str);
    osd_draw_text(&s, UI_VALUE, exit_str, pad + (tw - ew) / 2, eY + (eH - UI_VALUE->line_height) / 2, OSD_C_EXIT_TX);

    osd.r_bright = bright;
    osd.r_vol = vol;
    osd.r_muted = muted;
    osd.r_exit_pr = osd.exit_pressed;
    osd.menu_dirty = false;
}

static void osd_render_hud(void) {
    if (!osd.hud_buf) return;
    OsdSurface s = { .rw = OSD_H_W, .rh = OSD_H_H, .buf = osd.hud_buf };
    PanelPixel bg = osd_pack(OSD_C_BG);
    for (int i = 0; i < OSD_H_W * OSD_H_H; i++) s.buf[i] = bg;

    osd_fill_rrect(&s, 0, 0, OSD_H_W, OSD_H_H, OSD_H_R, OSD_C_BG, OSD_C_BORDER, 2.0f);

    const int vol = hmi_get_volume();
    const bool muted = hmi_get_muted();
    osd_draw_speaker(&s, 22, OSD_H_H / 2, muted || vol == 0, muted ? OSD_C_MUTED_F : OSD_C_ACCENT);

    const int bx = 66, by = 24, bw = 196, bh = 14;
    osd_fill_rrect(&s, bx, by, bw, bh, bh / 2, OSD_C_TRACK, 0, 0);
    int effVol = muted ? 0 : vol;
    if (effVol > 0) {
        int fw = (bw * effVol) / 100;
        if (fw < bh) fw = bh;
        osd_fill_rrect_grad(&s, bx, by, fw, bh, bh / 2, OSD_C_PURP0, OSD_C_ACCENT);
    }

    char num[16];
    if (muted) snprintf(num, sizeof num, "Muted");
    else snprintf(num, sizeof num, "%d%%", vol);
    int nw = osd_text_width(UI_BODY, num);
    osd_draw_text(&s, UI_BODY, num, OSD_H_W - 20 - nw, (OSD_H_H - UI_BODY->line_height) / 2,
                  muted ? OSD_C_WARN : OSD_C_TEXT);

    osd.h_vol = vol;
    osd.h_muted = muted;
    osd.hud_dirty = false;
}

// Fast row-aligned blit skipping rounded exterior corners so rounded cards sit
// cleanly on top of live 60 FPS scanout without black square corners.
static void osd_blit_rect(const PanelPixel *buf, int rx, int ry, int rw, int rh, int radius) {
    if (!scanout || !buf) return;
    if (turbo_active) clean_tiles(ry, WIDTH - (rx + rw), rh, rw);
    int row0 = WIDTH - rx - rw;
    for (int r = 0; r < rw; r++) {
        int skip = 0;
        int dist = r < radius ? (radius - r) : (r >= rw - radius ? (r - (rw - 1 - radius)) : 0);
        if (dist > 0) {
            int dy = radius - (int)sqrtf((float)(radius * radius - dist * dist));
            if (dy > 0) skip = dy;
        }
        int len = rh - skip * 2;
        if (len > 0) {
            memcpy(scanout + (row0 + r) * HEIGHT + ry + skip,
                   buf + r * rh + skip, (size_t)len * sizeof(PanelPixel));
        }
    }
    esp_cache_msync(scanout + row0 * HEIGHT + ry,
                    (size_t)((rw - 1) * HEIGHT + rh) * PANEL_BYTES,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

static void osd_restore_rect(int rx, int ry, int rw, int rh) {
    if (!scanout) return;
    if (turbo_active) {
        clean_tiles(ry, WIDTH - (rx + rw), rh, rw);
        int row0 = WIDTH - rx - rw;
        for (int r = 0; r < rw; r++) {
            memcpy(scanout + (row0 + r) * HEIGHT + ry,
                   turbo_pixels() + (row0 + r) * HEIGHT + ry, (size_t)rh * sizeof(PanelPixel));
        }
        esp_cache_msync(scanout + row0 * HEIGHT + ry,
                        (size_t)((rw - 1) * HEIGHT + rh) * PANEL_BYTES,
                        ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    } else if (direct_active) {
        direct_paint(rx, ry, rx + rw, ry + rh);
    }
}

static void osd_init(void) {
    if (!osd.menu_buf) osd.menu_buf = heap_caps_aligned_alloc(64, OSD_M_W * OSD_M_H * sizeof(PanelPixel), MALLOC_CAP_SPIRAM);
    if (!osd.hud_buf) osd.hud_buf = heap_caps_aligned_alloc(64, OSD_H_W * OSD_H_H * sizeof(PanelPixel), MALLOC_CAP_SPIRAM);
}

static void osd_session_reset(void) {
    __atomic_store_n(&osd.menu_open, false, __ATOMIC_RELEASE);
    osd.menu_was_open = false;
    osd.hud_open = false;
    osd.hud_was_open = false;
    osd.exit_pressed = false;
    osd.drag_mode = 0;
    osd.touch_swallow = false;
    // Drop any stale button presses from before session start.
    (void)__atomic_exchange_n(&hmi.pending_btn_a, false, __ATOMIC_ACQ_REL);
    (void)__atomic_exchange_n(&hmi.pending_btn_b, false, __ATOMIC_ACQ_REL);
    (void)__atomic_exchange_n(&hmi.pending_btn_s, false, __ATOMIC_ACQ_REL);
    hmi_set_leds(false, hmi_get_muted());
}

// Called from __wrap_esp_lcd_touch_get_data (LVGL task) in logical 1280x720 coords.
// Returns true if the touch is owned by the OSD menu and must NOT reach VNC/Mac.
static bool osd_touch_intercept(Contacts c) {
    bool open = osd_menu_is_open();
    if (!open) {
        if (osd.touch_swallow) {
            if (!c.n) osd.touch_swallow = false;
            return true;
        }
        return false;
    }
    if (c.n > 0) {
        osd.touch_x = c.p[0].x;
        osd.touch_y = c.p[0].y;
        osd.touch_down = true;
    } else {
        osd.touch_down = false;
    }
    __atomic_add_fetch(&osd.touch_seq, 1, __ATOMIC_RELEASE);
    return true;
}

static void osd_composite(void) {
    if (!direct_active) return;
    if (osd_menu_is_open()) {
        if (osd.menu_dirty || osd.r_bright != hmi_get_brightness() ||
            osd.r_vol != hmi_get_volume() || osd.r_muted != hmi_get_muted() ||
            osd.r_exit_pr != osd.exit_pressed) {
            osd_render_menu();
        }
        osd_blit_rect(osd.menu_buf, OSD_M_X, OSD_M_Y, OSD_M_W, OSD_M_H, OSD_M_R);
    } else if (osd.hud_open) {
        if (osd.hud_dirty || osd.h_vol != hmi_get_volume() || osd.h_muted != hmi_get_muted()) {
            osd_render_hud();
        }
        osd_blit_rect(osd.hud_buf, OSD_H_X, OSD_H_Y, OSD_H_W, OSD_H_H, OSD_H_R);
    }
}

// Called from main task (pump_inputs during session, and periodically while idle).
static void osd_poll(void) {
    hmi_nvs_poll();
    bool need_blit = false;

    // 1. Rotary encoder -> volume control (always active!)
    int steps = __atomic_exchange_n(&hmi.pending_vol_steps, 0, __ATOMIC_ACQ_REL);
    if (steps != 0) {
        int vol = hmi_get_volume() + steps * HMI_VOL_STEP;
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        __atomic_store_n(&hmi.volume, vol, __ATOMIC_RELEASE);
        __atomic_store_n(&hmi.muted, false, __ATOMIC_RELEASE);
        sound_apply_volume(vol, false);
        hmi_set_leds(osd_menu_is_open(), false);
        hmi_nvs_mark_dirty();
        if (streaming && direct_active) {
            if (osd_menu_is_open()) { osd.menu_dirty = true; need_blit = true; }
            else { osd.hud_open = true; osd.hud_dirty = true; osd.hud_until = now() + 1500000; need_blit = true; }
        }
    }

    // 2. Encoder push (Button S) -> toggle mute (always active!)
    if (__atomic_exchange_n(&hmi.pending_btn_s, false, __ATOMIC_ACQ_REL)) {
        bool muted = !hmi_get_muted();
        __atomic_store_n(&hmi.muted, muted, __ATOMIC_RELEASE);
        sound_apply_volume(hmi_get_volume(), muted);
        hmi_set_leds(osd_menu_is_open(), muted);
        hmi_nvs_mark_dirty();
        if (streaming && direct_active) {
            if (osd_menu_is_open()) { osd.menu_dirty = true; need_blit = true; }
            else { osd.hud_open = true; osd.hud_dirty = true; osd.hud_until = now() + 1500000; need_blit = true; }
        }
    }

    // 3. Button A -> toggle Quick Menu in VNC session
    if (__atomic_exchange_n(&hmi.pending_btn_a, false, __ATOMIC_ACQ_REL)) {
        if (streaming && direct_active) {
            bool next = !osd_menu_is_open();
            __atomic_store_n(&osd.menu_open, next, __ATOMIC_RELEASE);
            osd.exit_pressed = false;
            osd.drag_mode = 0;
            hmi_set_leds(next, hmi_get_muted());
            if (next) {
                if (osd.hud_open) {
                    osd.hud_open = false;
                    osd.hud_was_open = false;
                    osd_restore_rect(OSD_H_X, OSD_H_Y, OSD_H_W, OSD_H_H);
                }
                osd.menu_dirty = true;
                need_blit = true;
            }
        }
    }

    // 4. Button B -> cycle comfortable brightness levels (25% -> 60% -> 95%)
    if (__atomic_exchange_n(&hmi.pending_btn_b, false, __ATOMIC_ACQ_REL)) {
        int cur = hmi_get_brightness();
        int next = cur < 45 ? 60 : (cur < 80 ? 95 : 25);
        hmi_apply_brightness(next);
        if (streaming && direct_active && osd_menu_is_open()) {
            osd.menu_dirty = true;
            need_blit = true;
        }
    }

    // 5. Process touch events while Quick Menu is open
    uint32_t seq = __atomic_load_n(&osd.touch_seq, __ATOMIC_ACQUIRE);
    if (seq != osd.touch_seen) {
        osd.touch_seen = seq;
        bool down = osd.touch_down;
        int tx = osd.touch_x, ty = osd.touch_y;
        int lx = tx - OSD_M_X, ly = ty - OSD_M_Y;
        bool inside = lx >= 0 && lx < OSD_M_W && ly >= 0 && ly < OSD_M_H;

        if (down) {
            if (osd.drag_mode == 0) {
                if (!inside) {
                    // Tap outside closes menu cleanly; swallow until finger lifts.
                    osd.touch_swallow = true;
                    __atomic_store_n(&osd.menu_open, false, __ATOMIC_RELEASE);
                    hmi_set_leds(false, hmi_get_muted());
                } else if (ly >= 16 && ly < 146) {
                    osd.drag_mode = 1; // Brightness slider
                } else if (ly >= 146 && ly < 276) {
                    if (lx < OSD_M_PAD + 44 && ly < 204) {
                        // Tapped speaker icon -> toggle mute
                        bool muted = !hmi_get_muted();
                        __atomic_store_n(&hmi.muted, muted, __ATOMIC_RELEASE);
                        sound_apply_volume(hmi_get_volume(), muted);
                        hmi_set_leds(true, muted);
                        hmi_nvs_mark_dirty();
                        osd.menu_dirty = true; need_blit = true;
                        osd.drag_mode = 4; // icon tap latch
                    } else {
                        osd.drag_mode = 2; // Volume slider
                    }
                } else if (ly >= 292 && ly < 384 && lx >= OSD_M_PAD && lx < OSD_M_W - OSD_M_PAD) {
                    osd.drag_mode = 3; // Exit VNC button
                    osd.exit_pressed = true;
                    osd.menu_dirty = true; need_blit = true;
                }
            }
            if (osd.drag_mode == 1) {
                int tw = OSD_M_W - OSD_M_PAD * 2;
                int pct = ((lx - OSD_M_PAD) * 100 + tw / 2) / tw;
                if (pct < HMI_BRIGHT_MIN) pct = HMI_BRIGHT_MIN;
                if (pct > HMI_BRIGHT_MAX) pct = HMI_BRIGHT_MAX;
                if (pct != hmi_get_brightness()) {
                    hmi_apply_brightness(pct);
                    osd.menu_dirty = true; need_blit = true;
                }
            } else if (osd.drag_mode == 2) {
                int tw = OSD_M_W - OSD_M_PAD * 2;
                int pct = ((lx - OSD_M_PAD) * 100 + tw / 2) / tw;
                if (pct < 0) pct = 0;
                if (pct > 100) pct = 100;
                if (pct != hmi_get_volume() || hmi_get_muted()) {
                    __atomic_store_n(&hmi.volume, pct, __ATOMIC_RELEASE);
                    __atomic_store_n(&hmi.muted, false, __ATOMIC_RELEASE);
                    sound_apply_volume(pct, false);
                    hmi_set_leds(true, false);
                    hmi_nvs_mark_dirty();
                    osd.menu_dirty = true; need_blit = true;
                }
            } else if (osd.drag_mode == 3) {
                bool on_exit = (ly >= 292 && ly < 384 && lx >= OSD_M_PAD && lx < OSD_M_W - OSD_M_PAD);
                if (on_exit != osd.exit_pressed) {
                    osd.exit_pressed = on_exit;
                    osd.menu_dirty = true; need_blit = true;
                }
            }
        } else {
            if (osd.drag_mode == 3 && osd.exit_pressed) {
                osd.exit_pressed = false;
                __atomic_store_n(&osd.menu_open, false, __ATOMIC_RELEASE);
                hmi_set_leds(false, hmi_get_muted());
                __atomic_store_n(&exit_requested, true, __ATOMIC_RELEASE);
            }
            osd.drag_mode = 0;
        }
    }

    // 6. Auto-hide Volume HUD after 1.5s
    if (osd.hud_open && now() >= osd.hud_until) {
        osd.hud_open = false;
    }

    // 7. Restore clean desktop pixels immediately when menu or HUD closes
    bool open_now = osd_menu_is_open();
    if (osd.menu_was_open && !open_now) {
        osd_restore_rect(OSD_M_X, OSD_M_Y, OSD_M_W, OSD_M_H);
    }
    osd.menu_was_open = open_now;

    if (osd.hud_was_open && !osd.hud_open) {
        osd_restore_rect(OSD_H_X, OSD_H_Y, OSD_H_W, OSD_H_H);
    }
    osd.hud_was_open = osd.hud_open;

    if (need_blit) osd_composite();
}
