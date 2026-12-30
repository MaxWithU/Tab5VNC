#pragma once
// Full-screen LVGL Wi-Fi manager matching Tab5's native flat indigo design.
// Uses AX900 scan/profile/link APIs non-blockingly and keeps PSRAM allocations bounded.
#include "ax900_networks.h"
#include "ax900_profiles.h"

typedef enum { WM_LIST = 0, WM_MANAGE = 1, WM_JOIN = 2 } WmView;
typedef enum { WM_OP_NONE = 0, WM_OP_SCAN, WM_OP_CONNECT_SAVED, WM_OP_CONNECT_PASS } WmOp;

static struct {
    bool open, done, startup_mode, use_internal;
    WmView view;
    int tab; // 0 = Nearby, 1 = Saved
    lv_obj_t *list_page, *manage_page, *join_page;
    lv_obj_t *tab_btns[2], *scan_btn, *scan_lbl, *list_box;
    lv_obj_t *mg_title, *mg_sub, *mg_ip, *mg_sig, *mg_auto_row, *mg_auto_sw;
    lv_obj_t *mg_btn_l, *mg_btn_l_lbl, *mg_btn_r, *mg_btn_r_lbl;
    lv_obj_t *jn_ssid, *jn_entry, *jn_eye_lbl, *jn_btn, *jn_btn_lbl, *jn_kb;
    bool jn_secret_shown;

    ax900_network_t nets[AX900_MAX_APS];
    size_t net_count;
    ax900_saved_network_t saved[AX900_PROFILE_LIMIT];
    size_t saved_count;

    ax900_ap_t sel_ap;
    bool sel_saved, sel_auto, sel_connected, sel_in_range;
    int8_t sel_rssi;

    WmOp pending_op;
    ax900_ap_t pending_ap;
    char pending_pass[65];
    char connecting_ssid[33];
    bool restore_after_scan;
    ax900_ap_t restore_ap;

    uint32_t last_scan_gen;
    bool last_scanning, last_connecting, last_associated, last_has_ip;
    uint8_t last_saved_n;
    uint16_t last_disc_reason;
    char last_ip[16];
    char last_ssid[33];
    char err_msg[96];
} wm;

static void wm_refresh_list(void);
static void wm_refresh_manage(void);
static void wm_set_view(WmView v);

static const char *wm_signal_word(int8_t rssi) {
    if (rssi >= -55) return "Strong";
    if (rssi >= -68) return "Good";
    if (rssi >= -78) return "Fair";
    return "Weak";
}

static bool wm_ap_is_supported(const ax900_ap_t *ap) {
    if (!ap->secured) return true;
    return ap->wpa2_psk && !ap->pmf_required;
}

static bool wm_ssid_matches_ap(const char *ssid, const ax900_ap_t *ap) {
    if (!ssid || !ssid[0] || !ap->ssid_len) return false;
    return strlen(ssid) == ap->ssid_len && memcmp(ssid, ap->raw_ssid, ap->ssid_len) == 0;
}

static void wm_set_error(const char *msg) {
    if (msg && msg[0]) {
        strlcpy(wm.err_msg, msg, sizeof wm.err_msg);
        ui_status(wm.err_msg, true);
    } else {
        wm.err_msg[0] = 0;
        ui_status(NULL, false);
    }
}

static void wm_format_net_bar(const ax900_link_status_t *s, char *out, size_t cap) {
    if (s->has_ip && s->authenticated) {
        ax900_capabilities_t caps;
        ax900_get_capabilities(&caps);
        const char *band = s->connected_frequency > 5000 ? "5 GHz" : "2.4 GHz";
        if (caps.channel_mhz)
            snprintf(out, cap, "%s  /  %u MHz  /  %s", band, (unsigned)caps.channel_mhz, s->ip);
        else
            snprintf(out, cap, "AX900  /  %s  /  %s", band, s->ip);
    } else if (s->connecting || s->associated || wm.pending_op == WM_OP_CONNECT_SAVED ||
               wm.pending_op == WM_OP_CONNECT_PASS) {
        snprintf(out, cap, "AX900  /  Connecting...");
    } else if (s->scanning || wm.pending_op == WM_OP_SCAN) {
        snprintf(out, cap, "AX900  /  Scanning...");
    } else {
        snprintf(out, cap, "AX900  /  Not connected");
    }
}

static void wm_update_tabs(void) {
    char buf[24];
    snprintf(buf, sizeof buf, "Saved (%u)", (unsigned)wm.saved_count);
    lv_label_set_text(lv_obj_get_child(wm.tab_btns[1], 0), buf);
    for (int i = 0; i < 2; i++) {
        bool sel = (i == wm.tab);
        lv_obj_t *b = wm.tab_btns[i];
        lv_obj_set_style_bg_color(b, lv_color_hex(sel ? UI_TINT : UI_BG), 0);
        lv_obj_set_style_border_width(b, sel ? 2 : 0, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(UI_ACCENT), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(b, 0),
                                    lv_color_hex(sel ? UI_ACCENT : UI_MUTED), 0);
    }
}

static void wm_queue_op(WmOp op, const ax900_ap_t *ap, const char *pass) {
    mbedtls_platform_zeroize(wm.pending_pass, sizeof wm.pending_pass);
    wm.pending_op = op;
    if (ap) wm.pending_ap = *ap;
    if (pass && pass[0]) strlcpy(wm.pending_pass, pass, sizeof wm.pending_pass);
    if (op == WM_OP_CONNECT_SAVED || op == WM_OP_CONNECT_PASS) {
        wm.restore_after_scan = false;
        if (ap) strlcpy(wm.connecting_ssid, ap->ssid, sizeof wm.connecting_ssid);
    }
    ax900_link_status_t s;
    ax900_get_link_status(&s);
    if (s.associated || s.connecting) {
        ax900_disconnect();
    }
}

static void wm_load_data(void) {
    ax900_ap_t *aps = heap_caps_calloc(AX900_MAX_APS, sizeof(*aps), MALLOC_CAP_SPIRAM);
    if (aps) {
        uint32_t gen = 0;
        size_t n = ax900_get_scan_results(aps, AX900_MAX_APS, &gen);
        wm.net_count = ax900_group_networks(aps, n, wm.nets, AX900_MAX_APS);
        wm.last_scan_gen = gen;
        free(aps);
    }
    wm.saved_count = ax900_list_saved(wm.saved, AX900_PROFILE_LIMIT);
}

static const ax900_network_t *wm_find_in_scan(const ax900_ap_t *ap) {
    for (size_t i = 0; i < wm.net_count; i++) {
        if (ax900_same_network(&wm.nets[i].preferred, ap) ||
            wm_ssid_matches_ap(ap->ssid, &wm.nets[i].preferred)) {
            return &wm.nets[i];
        }
    }
    return NULL;
}

static const ax900_saved_network_t *wm_find_saved(const ax900_ap_t *ap) {
    for (size_t i = 0; i < wm.saved_count; i++) {
        if (ax900_same_network(&wm.saved[i].network, ap) ||
            wm_ssid_matches_ap(ap->ssid, &wm.saved[i].network)) {
            return &wm.saved[i];
        }
    }
    return NULL;
}

static void wm_open_manage(const ax900_ap_t *ap) {
    ax900_link_status_t s;
    ax900_get_link_status(&s);
    wm.sel_ap = *ap;
    const ax900_network_t *sc = wm_find_in_scan(ap);
    if (sc) {
        wm.sel_ap = sc->preferred;
        wm.sel_in_range = true;
        wm.sel_rssi = sc->preferred.rssi;
    } else {
        wm.sel_in_range = false;
        wm.sel_rssi = 0;
    }
    const ax900_saved_network_t *sv = wm_find_saved(ap);
    wm.sel_saved = sv != NULL || ax900_has_saved(&wm.sel_ap);
    wm.sel_auto = sv ? sv->auto_connect : true;
    wm.sel_connected = s.has_ip && s.authenticated && wm_ssid_matches_ap(s.connected_ssid, &wm.sel_ap);
    wm_set_error(NULL);
    wm_set_view(WM_MANAGE);
    wm_refresh_manage();
}

static void wm_open_join(const ax900_ap_t *ap) {
    wm.sel_ap = *ap;
    wm.jn_secret_shown = false;
    lv_label_set_text(wm.jn_ssid, ap->ssid[0] ? ap->ssid : "(Hidden network)");
    lv_textarea_set_text(wm.jn_entry, "");
    lv_textarea_set_password_mode(wm.jn_entry, true);
    lv_label_set_text(wm.jn_eye_lbl, LV_SYMBOL_EYE_OPEN);
    lv_label_set_text(wm.jn_btn_lbl,
                      ap->frequency > 5000 ? "Join 5 GHz    " LV_SYMBOL_RIGHT
                                           : "Join 2.4 GHz    " LV_SYMBOL_RIGHT);
    wm_set_error(NULL);
    wm_set_view(WM_JOIN);
    active_field = wm.jn_entry;
    ui_focus(wm.jn_entry, true, false);
    if (wm.jn_kb) lv_obj_set_hidden(wm.jn_kb, keyboard_online);
}

static void wm_submit_join(void) {
    if (wm.view != WM_JOIN) return;
    const char *pass = lv_textarea_get_text(wm.jn_entry);
    size_t len = strlen(pass);
    if (wm.sel_ap.secured && (len < 8 || len > 63)) {
        ui_focus(wm.jn_entry, true, true);
        wm_set_error("Enter 8 to 63 characters");
        return;
    }
    wm_set_error(NULL);
    wm_queue_op(WM_OP_CONNECT_PASS, &wm.sel_ap, pass);
    lv_textarea_set_text(wm.jn_entry, "");
    wm_set_view(WM_LIST);
    wm_refresh_list();
}

static void wm_back_action(void) {
    wm_set_error(NULL);
    if (wm.view != WM_LIST) {
        if (wm.jn_entry) lv_textarea_set_text(wm.jn_entry, "");
        wm_set_view(WM_LIST);
        wm_refresh_list();
    } else {
        wm.done = true;
        xSemaphoreGive(submitted);
    }
}

static void wm_on_done(lv_event_t *e) {
    (void)e;
    wm.done = true;
    xSemaphoreGive(submitted);
}

static void wm_on_back(lv_event_t *e) {
    (void)e;
    wm_back_action();
}

static void wm_on_tab(lv_event_t *e) {
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    if (wm.tab == t) return;
    wm.tab = t;
    wm_set_error(NULL);
    wm_update_tabs();
    wm_refresh_list();
}

static void wm_on_scan(lv_event_t *e) {
    (void)e;
    ax900_link_status_t s;
    ax900_get_link_status(&s);
    if (s.scanning || wm.pending_op == WM_OP_SCAN) return;
    wm_set_error(NULL);
    // Remember active network so pressing Done without switching restores it.
    if (s.has_ip && s.authenticated && s.connected_ssid[0]) {
        for (size_t i = 0; i < wm.net_count; i++) {
            if (wm_ssid_matches_ap(s.connected_ssid, &wm.nets[i].preferred)) {
                wm.restore_ap = wm.nets[i].preferred;
                wm.restore_after_scan = true;
                break;
            }
        }
    }
    wm.connecting_ssid[0] = 0;
    wm_queue_op(WM_OP_SCAN, NULL, NULL);
    lv_label_set_text(wm.scan_lbl, LV_SYMBOL_REFRESH "  Scanning");
    char bar[64];
    wm_format_net_bar(&s, bar, sizeof bar);
    ui_set_network_text(bar);
}

static void wm_on_nearby_click(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || (size_t)idx >= wm.net_count) return;
    const ax900_ap_t *ap = &wm.nets[idx].preferred;
    ax900_link_status_t s;
    ax900_get_link_status(&s);
    bool is_conn = s.has_ip && s.authenticated && wm_ssid_matches_ap(s.connected_ssid, ap);
    if (is_conn) {
        wm_open_manage(ap);
        return;
    }
    if (!wm_ap_is_supported(ap)) {
        wm_set_error("Only WPA2-PSK and open networks supported");
        return;
    }
    wm_set_error(NULL);
    if (ax900_has_saved(ap)) {
        wm_queue_op(WM_OP_CONNECT_SAVED, ap, NULL);
        wm_refresh_list();
    } else if (!ap->secured) {
        wm_queue_op(WM_OP_CONNECT_PASS, ap, "");
        wm_refresh_list();
    } else {
        wm_open_join(ap);
    }
}

static void wm_on_saved_click(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || (size_t)idx >= wm.saved_count) return;
    wm_open_manage(&wm.saved[idx].network);
}

static void wm_on_conn_fallback_click(lv_event_t *e) {
    (void)e;
    ax900_link_status_t s;
    ax900_get_link_status(&s);
    if (!s.connected_ssid[0]) return;
    for (size_t i = 0; i < wm.saved_count; i++) {
        if (wm_ssid_matches_ap(s.connected_ssid, &wm.saved[i].network)) {
            wm_open_manage(&wm.saved[i].network);
            return;
        }
    }
    ax900_ap_t ap = {0};
    size_t len = strnlen(s.connected_ssid, 32);
    memcpy(ap.ssid, s.connected_ssid, len);
    memcpy(ap.raw_ssid, s.connected_ssid, len);
    ap.ssid_len = (uint8_t)len;
    ap.frequency = s.connected_frequency;
    wm_open_manage(&ap);
}

static void wm_on_auto_toggle(lv_event_t *e) {
    (void)e;
    bool checked = lv_obj_has_state(wm.mg_auto_sw, LV_STATE_CHECKED);
    wm.sel_auto = checked;
    esp_err_t rc = ax900_set_auto_connect(&wm.sel_ap, checked);
    if (rc != ESP_OK) wm_set_error("Could not update auto-join");
    else wm_set_error(NULL);
}

static void wm_on_mg_left(lv_event_t *e) {
    (void)e;
    wm_set_error(NULL);
    if (wm.sel_connected) {
        wm.restore_after_scan = false;
        wm.connecting_ssid[0] = 0;
        ax900_disconnect();
        wm_set_view(WM_LIST);
        wm_refresh_list();
    } else if (wm.sel_in_range && wm.sel_saved) {
        wm_queue_op(WM_OP_CONNECT_SAVED, &wm.sel_ap, NULL);
        wm_set_view(WM_LIST);
        wm_refresh_list();
    }
}

static void wm_on_mg_forget(lv_event_t *e) {
    (void)e;
    wm_set_error(NULL);
    if (wm.restore_after_scan && wm_ssid_matches_ap(wm.restore_ap.ssid, &wm.sel_ap))
        wm.restore_after_scan = false;
    ax900_forget_network(&wm.sel_ap);
    if (wm.sel_connected) {
        wm.connecting_ssid[0] = 0;
        ax900_disconnect();
    }
    wm_set_view(WM_LIST);
    wm_refresh_list();
}

static void wm_on_eye(lv_event_t *e) {
    (void)e;
    wm.jn_secret_shown = !wm.jn_secret_shown;
    lv_textarea_set_password_mode(wm.jn_entry, !wm.jn_secret_shown);
    lv_label_set_text(wm.jn_eye_lbl, wm.jn_secret_shown ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN);
}

static void wm_on_join_btn(lv_event_t *e) {
    (void)e;
    wm_submit_join();
}

static void wm_on_field_tap(lv_event_t *e) {
    (void)e;
    ui_focus(wm.jn_entry, true, false);
    wm_set_error(NULL);
    if (wm.jn_kb) lv_obj_set_hidden(wm.jn_kb, false);
}

static void wm_on_kb_event(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) wm_submit_join();
    else if (code == LV_EVENT_CANCEL && wm.jn_kb) lv_obj_set_hidden(wm.jn_kb, true);
}

static void wm_on_entry_edit(lv_event_t *e) {
    (void)e;
    ui_focus(wm.jn_entry, true, false);
    wm_set_error(NULL);
}

static lv_obj_t *wm_add_card(const char *ssid, const char *sub, int icon_col,
                             int sub_col, bool active, lv_event_cb_t cb, int idx) {
    lv_obj_t *row = lv_button_create(wm.list_box);
    lv_obj_set_size(row, 528, 84);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_radius(row, 12, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(active ? UI_TINT : UI_BAR), 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(UI_PRESS), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, active ? 2 : 1, 0);
    lv_obj_set_style_border_color(row, lv_color_hex(active ? UI_ACCENT : UI_LINE), 0);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_set_style_outline_width(row, 0, LV_STATE_FOCUS_KEY);
    lv_obj_set_scrollable(row, false);

    ui_text(row, LV_SYMBOL_WIFI, 18, 28, UI_VALUE, icon_col);
    lv_obj_t *t = ui_text(row, ssid[0] ? ssid : "(Hidden)", 64, 11, UI_VALUE, UI_TEXT);
    ui_single_line(t, 412);
    lv_obj_t *d = ui_text(row, sub, 64, 49, UI_BODY, sub_col);
    ui_single_line(d, 412);
    ui_text(row, LV_SYMBOL_RIGHT, 492, 31, UI_BODY, active ? UI_ACCENT : UI_DIM);
    lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return row;
}

static void wm_refresh_list(void) {
    if (!wm.list_box) return;
    wm_load_data();
    wm_update_tabs();

    ax900_link_status_t s;
    ax900_get_link_status(&s);
    lv_label_set_text(wm.scan_lbl,
                      (s.scanning || wm.pending_op == WM_OP_SCAN)
                          ? LV_SYMBOL_REFRESH "  Scanning"
                          : LV_SYMBOL_REFRESH "  Scan");

    lv_obj_clean(wm.list_box);

    if (wm.tab == 0) {
        // Order: connected AP pinned first, then scan order (5 GHz + strongest RSSI).
        int conn_idx = -1;
        if (s.has_ip && s.authenticated && s.connected_ssid[0]) {
            for (size_t i = 0; i < wm.net_count; i++) {
                if (wm_ssid_matches_ap(s.connected_ssid, &wm.nets[i].preferred)) {
                    conn_idx = (int)i;
                    break;
                }
            }
        }
        // If connected network wasn't in scan buffer, synthesize a top card from link status.
        if (conn_idx < 0 && s.has_ip && s.authenticated && s.connected_ssid[0]) {
            char sub[80];
            const char *band = s.connected_frequency > 5000 ? "5 GHz" : "2.4 GHz";
            snprintf(sub, sizeof sub, "Connected  ·  %s  ·  %s", band, s.ip);
            wm_add_card(s.connected_ssid, sub, UI_ACCENT, UI_ACCENT, true, wm_on_conn_fallback_click, -1);
        }
        int shown = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (size_t i = 0; i < wm.net_count; i++) {
                bool is_conn = ((int)i == conn_idx);
                if ((pass == 0) != is_conn) continue;
                const ax900_ap_t *ap = &wm.nets[i].preferred;
                if (!ap->ssid_len) continue;
                bool is_saved = ax900_has_saved(ap);
                bool is_trying = (s.connecting || wm.pending_op == WM_OP_CONNECT_SAVED ||
                                  wm.pending_op == WM_OP_CONNECT_PASS) &&
                                 wm.connecting_ssid[0] &&
                                 wm_ssid_matches_ap(wm.connecting_ssid, ap);
                const char *band = ap->frequency > 5000 ? "5 GHz" : "2.4 GHz";
                char sub[80];
                int icon_col = ap->rssi >= -68 ? UI_TEXT : (ap->rssi >= -78 ? UI_MUTED : UI_DIM);
                int sub_col = UI_DIM;
                if (is_conn) {
                    snprintf(sub, sizeof sub, "Connected  ·  %s  ·  %s", band, s.ip);
                    icon_col = UI_ACCENT;
                    sub_col = UI_ACCENT;
                } else if (is_trying) {
                    snprintf(sub, sizeof sub, "Connecting...  ·  %s", band);
                    icon_col = UI_WARN;
                    sub_col = UI_WARN;
                } else if (is_saved) {
                    snprintf(sub, sizeof sub, "Saved  ·  %s", band);
                    sub_col = UI_MUTED;
                } else if (!wm_ap_is_supported(ap)) {
                    snprintf(sub, sizeof sub, "%s  ·  Unsupported", band);
                } else {
                    snprintf(sub, sizeof sub, "%s  ·  %s", band, ap->secured ? "WPA2" : "Open");
                }
                wm_add_card(ap->ssid, sub, icon_col, sub_col, is_conn, wm_on_nearby_click, (int)i);
                shown++;
            }
        }
        if (shown == 0 && conn_idx < 0 && !(s.has_ip && s.authenticated)) {
            lv_obj_t *empty = ui_text(wm.list_box,
                (s.scanning || wm.pending_op == WM_OP_SCAN)
                    ? "Scanning for Wi-Fi networks..."
                    : "No networks found  —  tap Scan",
                0, 0, UI_BODY, UI_MUTED);
            lv_obj_set_style_pad_top(empty, 36, 0);
        }
    } else {
        if (wm.saved_count == 0) {
            lv_obj_t *empty = ui_text(wm.list_box, "No saved networks yet", 0, 0, UI_BODY, UI_MUTED);
            lv_obj_set_style_pad_top(empty, 36, 0);
        } else {
            for (size_t i = 0; i < wm.saved_count; i++) {
                const ax900_ap_t *ap = &wm.saved[i].network;
                bool is_conn = s.has_ip && s.authenticated && wm_ssid_matches_ap(s.connected_ssid, ap);
                const ax900_network_t *sc = wm_find_in_scan(ap);
                char sub[80];
                int icon_col = is_conn ? UI_ACCENT : (sc ? UI_TEXT : UI_DIM);
                int sub_col = is_conn ? UI_ACCENT : (sc ? UI_MUTED : UI_DIM);
                if (is_conn) {
                    const char *band = s.connected_frequency > 5000 ? "5 GHz" : "2.4 GHz";
                    snprintf(sub, sizeof sub, "Connected  ·  %s  ·  %s", band, s.ip);
                } else if (sc) {
                    const char *band = sc->preferred.frequency > 5000 ? "5 GHz" : "2.4 GHz";
                    snprintf(sub, sizeof sub, "%s  ·  %s",
                             band, wm.saved[i].auto_connect ? "Auto-join" : "Manual");
                } else {
                    snprintf(sub, sizeof sub, "Out of range  ·  %s",
                             wm.saved[i].auto_connect ? "Auto-join" : "Manual");
                }
                wm_add_card(ap->ssid, sub, icon_col, sub_col, is_conn, wm_on_saved_click, (int)i);
            }
        }
    }
}

static void wm_refresh_manage(void) {
    ax900_link_status_t s;
    ax900_get_link_status(&s);
    wm.sel_connected = s.has_ip && s.authenticated && wm_ssid_matches_ap(s.connected_ssid, &wm.sel_ap);

    lv_label_set_text(wm.mg_title, wm.sel_ap.ssid[0] ? wm.sel_ap.ssid : "(Hidden)");

    if (wm.sel_connected) {
        const char *band = s.connected_frequency > 5000 ? "5 GHz" : "2.4 GHz";
        lv_label_set_text_fmt(wm.mg_sub, "Connected  ·  %s", band);
        lv_obj_set_style_text_color(wm.mg_sub, lv_color_hex(UI_ACCENT), 0);
        lv_label_set_text(wm.mg_ip, s.ip[0] ? s.ip : "--");
        ax900_sta_info_t sta = {0};
        int8_t rssi = (ax900_get_sta_info(&sta) && sta.valid && sta.rssi < 0) ? sta.rssi : wm.sel_rssi;
        if (rssi < 0) lv_label_set_text_fmt(wm.mg_sig, "%s (%d dBm)", wm_signal_word(rssi), (int)rssi);
        else lv_label_set_text(wm.mg_sig, band);
    } else if (wm.sel_in_range) {
        const char *band = wm.sel_ap.frequency > 5000 ? "5 GHz" : "2.4 GHz";
        lv_label_set_text_fmt(wm.mg_sub, "Saved  ·  %s", band);
        lv_obj_set_style_text_color(wm.mg_sub, lv_color_hex(UI_MUTED), 0);
        lv_label_set_text(wm.mg_ip, "Not connected");
        lv_label_set_text_fmt(wm.mg_sig, "%s (%d dBm)", wm_signal_word(wm.sel_rssi), (int)wm.sel_rssi);
    } else {
        lv_label_set_text(wm.mg_sub, "Saved  ·  Out of range");
        lv_obj_set_style_text_color(wm.mg_sub, lv_color_hex(UI_DIM), 0);
        lv_label_set_text(wm.mg_ip, "--");
        lv_label_set_text(wm.mg_sig, "Out of range");
    }

    lv_obj_set_hidden(wm.mg_auto_row, !wm.sel_saved);
    if (wm.sel_saved) lv_obj_set_checked(wm.mg_auto_sw, wm.sel_auto);

    if (wm.sel_connected) {
        lv_obj_set_hidden(wm.mg_btn_l, false);
        lv_obj_set_pos(wm.mg_btn_l, 88, 520);
        lv_obj_set_size(wm.mg_btn_l, 254, 72);
        lv_obj_set_style_bg_color(wm.mg_btn_l, lv_color_hex(UI_KEY), 0);
        lv_obj_set_style_border_width(wm.mg_btn_l, 1, 0);
        lv_obj_set_style_border_color(wm.mg_btn_l, lv_color_hex(UI_LINE), 0);
        lv_obj_set_style_text_color(wm.mg_btn_l_lbl, lv_color_hex(UI_TEXT), 0);
        lv_label_set_text(wm.mg_btn_l_lbl, "Disconnect");

        lv_obj_set_hidden(wm.mg_btn_r, !wm.sel_saved);
        lv_obj_set_pos(wm.mg_btn_r, 362, 520);
        lv_obj_set_size(wm.mg_btn_r, 254, 72);
        lv_label_set_text(wm.mg_btn_r_lbl, "Forget");
    } else if (wm.sel_in_range && wm.sel_saved) {
        lv_obj_set_hidden(wm.mg_btn_l, false);
        lv_obj_set_pos(wm.mg_btn_l, 88, 520);
        lv_obj_set_size(wm.mg_btn_l, 254, 72);
        lv_obj_set_style_bg_color(wm.mg_btn_l, lv_color_hex(UI_ACCENT), 0);
        lv_obj_set_style_border_width(wm.mg_btn_l, 0, 0);
        lv_obj_set_style_text_color(wm.mg_btn_l_lbl, lv_color_hex(UI_INK), 0);
        lv_label_set_text(wm.mg_btn_l_lbl, "Connect");

        lv_obj_set_hidden(wm.mg_btn_r, false);
        lv_obj_set_pos(wm.mg_btn_r, 362, 520);
        lv_obj_set_size(wm.mg_btn_r, 254, 72);
        lv_label_set_text(wm.mg_btn_r_lbl, "Forget");
    } else {
        lv_obj_set_hidden(wm.mg_btn_l, true);
        lv_obj_set_hidden(wm.mg_btn_r, !wm.sel_saved);
        lv_obj_set_pos(wm.mg_btn_r, 88, 520);
        lv_obj_set_size(wm.mg_btn_r, 528, 72);
        lv_label_set_text(wm.mg_btn_r_lbl, "Forget Network");
    }
}

static void wm_set_view(WmView v) {
    wm.view = v;
    lv_obj_set_hidden(wm.list_page, v != WM_LIST);
    lv_obj_set_hidden(wm.manage_page, v != WM_MANAGE);
    lv_obj_set_hidden(wm.join_page, v != WM_JOIN);
    if (wm.jn_kb) lv_obj_set_hidden(wm.jn_kb, v != WM_JOIN || keyboard_online);
    active_field = (v == WM_JOIN) ? wm.jn_entry : NULL;
    if (key_hint) lv_obj_set_hidden(key_hint, true);
    if (hint) lv_obj_set_pos(hint, SCENE_W + UI_MARGIN, v == WM_JOIN ? 404 : 676);
    lv_obj_move_foreground(hint);
}

static void wm_style_keyboard(lv_obj_t *kb) {
    lv_obj_set_pos(kb, 0, 434);
    lv_obj_set_size(kb, 1280, 286);
    lv_obj_set_style_bg_color(kb, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(kb, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(kb, 2, 0);
    lv_obj_set_style_border_color(kb, lv_color_hex(UI_LINE), 0);
    lv_obj_set_style_pad_all(kb, 8, 0);
    lv_obj_set_style_pad_row(kb, 8, 0);
    lv_obj_set_style_pad_column(kb, 8, 0);

    lv_obj_set_style_bg_color(kb, lv_color_hex(UI_KEY), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(UI_PRESS), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(UI_SPECIAL), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(kb, lv_color_hex(UI_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, UI_BODY, LV_PART_ITEMS);
    lv_obj_set_style_radius(kb, 10, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(kb, 0, LV_PART_ITEMS);
}

static void wm_build(void) {
    ax900_link_status_t s;
    ax900_get_link_status(&s);
    char bar[64];
    wm_format_net_bar(&s, bar, sizeof bar);

    form = lv_obj_create(lv_screen_active());
    ui_header(form, "Remote Desktop", bar);
    if (key_hint) lv_obj_set_hidden(key_hint, true);
    lv_obj_set_pos(hint, SCENE_W + UI_MARGIN, 676);

    wm.list_page = page;
    wm.manage_page = ui_page();
    wm.join_page = ui_page();

    // ---- VIEW 1: LIST ----
    ui_text(wm.list_page, "Wi-Fi", 88, 42, UI_HEADING, UI_TEXT);

    wm.scan_btn = lv_button_create(wm.list_page);
    ui_surface(wm.scan_btn, 354, 38, 144, 52, UI_BAR, 12);
    lv_obj_set_style_bg_color(wm.scan_btn, lv_color_hex(UI_PRESS), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(wm.scan_btn, 1, 0);
    lv_obj_set_style_border_color(wm.scan_btn, lv_color_hex(UI_LINE), 0);
    wm.scan_lbl = ui_text(wm.scan_btn, LV_SYMBOL_REFRESH "  Scan", 0, 0, UI_BODY, UI_ACCENT);
    lv_obj_center(wm.scan_lbl);
    lv_obj_add_event_cb(wm.scan_btn, wm_on_scan, LV_EVENT_CLICKED, NULL);

    lv_obj_t *done = ui_link(wm.list_page, "Done", 508, 34, 108);
    lv_obj_add_event_cb(done, wm_on_done, LV_EVENT_CLICKED, NULL);

    // Segmented Tab Bar (Nearby / Saved)
    ui_block(wm.list_page, 88, 118, 528, 60, UI_BAR, 14);
    wm.tab_btns[0] = ui_button(wm.list_page, "Nearby", 92, 122, 258, 52, false);
    wm.tab_btns[1] = ui_button(wm.list_page, "Saved (0)", 354, 122, 258, 52, false);
    for (int i = 0; i < 2; i++)
        lv_obj_add_event_cb(wm.tab_btns[i], wm_on_tab, LV_EVENT_CLICKED, (void *)(intptr_t)i);

    // Scrollable Network List Container
    wm.list_box = lv_obj_create(wm.list_page);
    ui_surface(wm.list_box, 88, 198, 540, 470, UI_BG, 0);
    lv_obj_set_scrollable(wm.list_box, true);
    lv_obj_set_scroll_dir(wm.list_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(wm.list_box, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(wm.list_box, lv_color_hex(UI_LINE), LV_PART_SCROLLBAR);
    lv_obj_set_style_width(wm.list_box, 4, LV_PART_SCROLLBAR);
    lv_obj_set_flex_flow(wm.list_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(wm.list_box, 10, 0);
    lv_obj_set_style_pad_bottom(wm.list_box, 12, 0);

    // ---- VIEW 2: MANAGE ----
    lv_obj_t *mg_back = ui_link(wm.manage_page, LV_SYMBOL_LEFT "   Wi-Fi", 68, 34, 150);
    lv_obj_add_event_cb(mg_back, wm_on_back, LV_EVENT_CLICKED, NULL);

    wm.mg_title = ui_text(wm.manage_page, "", 88, 120, UI_HEADING, UI_TEXT);
    ui_single_line(wm.mg_title, 528);
    wm.mg_sub = ui_text(wm.manage_page, "", 88, 172, UI_BODY, UI_ACCENT);
    ui_single_line(wm.mg_sub, 528);

    // Info Card (IP + Signal)
    lv_obj_t *card = ui_block(wm.manage_page, 88, 224, 528, 136, UI_BAR, 12);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(UI_LINE), 0);
    ui_text(card, "IP Address", 24, 22, UI_BODY, UI_MUTED);
    wm.mg_ip = ui_text(card, "--", 220, 22, UI_BODY, UI_TEXT);
    lv_obj_set_width(wm.mg_ip, 284);
    lv_obj_set_style_text_align(wm.mg_ip, LV_TEXT_ALIGN_RIGHT, 0);

    ui_block(card, 24, 68, 480, 1, 0x2a3048, 0);

    ui_text(card, "Signal", 24, 90, UI_BODY, UI_MUTED);
    wm.mg_sig = ui_text(card, "--", 220, 90, UI_BODY, UI_TEXT);
    lv_obj_set_width(wm.mg_sig, 284);
    lv_obj_set_style_text_align(wm.mg_sig, LV_TEXT_ALIGN_RIGHT, 0);

    // Auto-join toggle (reuses Settings ui_toggle)
    wm.mg_auto_sw = ui_toggle(wm.manage_page, "Auto-join", "Reconnect automatically", 386, true);
    wm.mg_auto_row = lv_obj_get_parent(wm.mg_auto_sw);
    lv_obj_add_event_cb(wm.mg_auto_row, wm_on_auto_toggle, LV_EVENT_CLICKED, NULL);

    // Left action button (Disconnect or Connect)
    wm.mg_btn_l = ui_button(wm.manage_page, "Disconnect", 88, 520, 254, 72, false);
    wm.mg_btn_l_lbl = lv_obj_get_child(wm.mg_btn_l, 0);
    lv_obj_set_style_text_font(wm.mg_btn_l_lbl, UI_VALUE, 0);
    lv_obj_add_event_cb(wm.mg_btn_l, wm_on_mg_left, LV_EVENT_CLICKED, NULL);

    // Right destructive button (Forget)
    wm.mg_btn_r = ui_button(wm.manage_page, "Forget", 362, 520, 254, 72, false);
    lv_obj_set_style_bg_color(wm.mg_btn_r, lv_color_hex(UI_DANGER_BG), 0);
    lv_obj_set_style_bg_color(wm.mg_btn_r, lv_color_hex(0x3a202c), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(wm.mg_btn_r, 1, 0);
    lv_obj_set_style_border_color(wm.mg_btn_r, lv_color_hex(UI_DANGER_LINE), 0);
    wm.mg_btn_r_lbl = lv_obj_get_child(wm.mg_btn_r, 0);
    lv_obj_set_style_text_font(wm.mg_btn_r_lbl, UI_VALUE, 0);
    lv_obj_set_style_text_color(wm.mg_btn_r_lbl, lv_color_hex(UI_ERROR), 0);
    lv_obj_add_event_cb(wm.mg_btn_r, wm_on_mg_forget, LV_EVENT_CLICKED, NULL);

    // ---- VIEW 3: JOIN (PASSWORD) ----
    lv_obj_t *jn_back = ui_link(wm.join_page, LV_SYMBOL_LEFT "   Wi-Fi", 68, 34, 150);
    lv_obj_add_event_cb(jn_back, wm_on_back, LV_EVENT_CLICKED, NULL);

    ui_text(wm.join_page, "Join network", 88, 102, UI_BODY, UI_MUTED);
    wm.jn_ssid = ui_text(wm.join_page, "", 88, 134, UI_HEADING, UI_TEXT);
    ui_single_line(wm.jn_ssid, 528);

    wm.jn_entry = ui_field(wm.join_page, 88, 232, 444, "Wi-Fi password", "Enter network password", 63, true);
    lv_obj_add_event_cb(wm.jn_entry, wm_on_field_tap, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(wm.jn_entry, wm_on_entry_edit, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *eye = ui_button(wm.join_page, LV_SYMBOL_EYE_OPEN, 544, 232, 72, UI_FIELD_H, false);
    lv_obj_set_style_bg_color(eye, lv_color_hex(UI_BAR), 0);
    lv_obj_set_style_border_width(eye, 1, 0);
    lv_obj_set_style_border_color(eye, lv_color_hex(UI_LINE), 0);
    wm.jn_eye_lbl = lv_obj_get_child(eye, 0);
    lv_obj_set_style_text_color(wm.jn_eye_lbl, lv_color_hex(UI_ACCENT), 0);
    lv_obj_add_event_cb(eye, wm_on_eye, LV_EVENT_CLICKED, NULL);

    wm.jn_btn = ui_button(wm.join_page, "Join 5 GHz    " LV_SYMBOL_RIGHT, 88, 324, 528, 72, true);
    wm.jn_btn_lbl = lv_obj_get_child(wm.jn_btn, 0);
    lv_obj_add_event_cb(wm.jn_btn, wm_on_join_btn, LV_EVENT_CLICKED, NULL);

    wm.jn_kb = lv_keyboard_create(form);
    lv_keyboard_set_textarea(wm.jn_kb, wm.jn_entry);
    wm_style_keyboard(wm.jn_kb);
    lv_obj_add_event_cb(wm.jn_kb, wm_on_kb_event, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(wm.jn_kb, wm_on_kb_event, LV_EVENT_CANCEL, NULL);

    wm_set_view(WM_LIST);
    wm_refresh_list();
}

static void wm_tick(void) {
    ax900_link_status_t s;
    ax900_get_link_status(&s);

    // Execute queued operation once adapter is idle (unassociated, not scanning/connecting).
    if (wm.pending_op != WM_OP_NONE && s.ready && !s.associated && !s.connecting && !s.scanning) {
        WmOp op = wm.pending_op;
        wm.pending_op = WM_OP_NONE;
        esp_err_t rc = ESP_OK;
        if (op == WM_OP_SCAN) {
            rc = ax900_request_scan();
            if (rc != ESP_OK) {
                bsp_display_lock(0);
                wm_set_error("Scan busy, try again");
                bsp_display_unlock();
            }
        } else if (op == WM_OP_CONNECT_SAVED) {
            rc = ax900_connect_saved(&wm.pending_ap);
            if (rc != ESP_OK) {
                wm.connecting_ssid[0] = 0;
                bsp_display_lock(0);
                wm_set_error("Saved profile unavailable");
                wm_refresh_list();
                bsp_display_unlock();
            }
        } else if (op == WM_OP_CONNECT_PASS) {
            rc = ax900_connect(&wm.pending_ap, wm.pending_pass);
            mbedtls_platform_zeroize(wm.pending_pass, sizeof wm.pending_pass);
            if (rc != ESP_OK) {
                wm.connecting_ssid[0] = 0;
                bsp_display_lock(0);
                wm_set_error("Could not start connection");
                wm_refresh_list();
                bsp_display_unlock();
            }
        }
        ax900_get_link_status(&s);
    }

    bool changed = (s.scan_generation != wm.last_scan_gen) ||
                   (s.scanning != wm.last_scanning) ||
                   (s.connecting != wm.last_connecting) ||
                   (s.associated != wm.last_associated) ||
                   (s.has_ip != wm.last_has_ip) ||
                   (s.saved_networks != wm.last_saved_n) ||
                   (strcmp(s.ip, wm.last_ip) != 0) ||
                   (strcmp(s.connected_ssid, wm.last_ssid) != 0);

    bool failed_join = wm.connecting_ssid[0] && wm.last_connecting && !s.connecting &&
                       !s.associated && !s.has_ip && wm.pending_op == WM_OP_NONE;
    if (s.has_ip && s.authenticated) {
        wm.connecting_ssid[0] = 0;
        wm.restore_after_scan = false;
    }

    wm.last_scanning = s.scanning;
    wm.last_connecting = s.connecting;
    wm.last_associated = s.associated;
    wm.last_has_ip = s.has_ip;
    wm.last_saved_n = s.saved_networks;
    wm.last_disc_reason = s.disconnect_reason;
    strlcpy(wm.last_ip, s.ip, sizeof wm.last_ip);
    strlcpy(wm.last_ssid, s.connected_ssid, sizeof wm.last_ssid);

    if (changed || failed_join) {
        bsp_display_lock(0);
        char bar[64];
        wm_format_net_bar(&s, bar, sizeof bar);
        ui_set_network_text(bar);
        if (failed_join) {
            wm.connecting_ssid[0] = 0;
            wm_set_error("Connection failed — check password");
        } else if (s.has_ip && s.authenticated) {
            wm_set_error(NULL);
        }
        if (wm.view == WM_LIST) wm_refresh_list();
        else if (wm.view == WM_MANAGE) wm_refresh_manage();
        bsp_display_unlock();
    }
}

static void wifi_manager_run(bool startup) {
    memset(&wm, 0, sizeof wm);
    wm.open = true;
    wm.startup_mode = startup;

    bsp_display_lock(0);
    if (!submitted) submitted = xSemaphoreCreateBinary();
    xSemaphoreTake(submitted, 0);
    wm_build();
    form_enter_cb = wm_submit_join;
    form_esc_cb = wm_back_action;
    bsp_display_unlock();

    LOG("Wi-Fi manager open (startup=%d)", (int)startup);
    while (!wm.done) {
        if (xSemaphoreTake(submitted, pdMS_TO_TICKS(80)) == pdTRUE) break;
#ifdef TAB5_HAS_HMI
        osd_poll();
#endif
        wm_tick();
    }

    // If Scan interrupted a previous connection and user pressed Done without switching, restore it.
    if (wm.restore_after_scan && wm.pending_op == WM_OP_NONE) {
        ax900_link_status_t s;
        ax900_get_link_status(&s);
        if (!s.associated && !s.connecting && !s.has_ip && ax900_has_saved(&wm.restore_ap)) {
            ax900_connect_saved(&wm.restore_ap);
        }
    }

    mbedtls_platform_zeroize(wm.pending_pass, sizeof wm.pending_pass);
    bsp_display_lock(0);
    form_enter_cb = NULL;
    form_esc_cb = NULL;
    if (wm.jn_entry) lv_textarea_set_text(wm.jn_entry, "");
    ui_close_form();
    bsp_display_unlock();
    wm.open = false;
    LOG("Wi-Fi manager closed");
}
