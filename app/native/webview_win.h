#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Event kinds emitted from WebView2 callbacks to Blood UI loop
#define WV_EV_NONE            0u
#define WV_EV_ENV_READY       1u
#define WV_EV_TAB_READY       2u
#define WV_EV_NAV_START       3u
#define WV_EV_NAV_DONE        4u
#define WV_EV_SOURCE_CHANGED  5u
#define WV_EV_TITLE_CHANGED   6u
#define WV_EV_HISTORY_CHANGED 7u
#define WV_EV_AUDIO_CHANGED   8u
#define WV_EV_NEW_WINDOW      9u
#define WV_EV_ACCELERATOR     10u
#define WV_EV_BLOCKED           11u
#define WV_EV_ERROR             12u
#define WV_EV_FAVICON_CHANGED   13u
#define WV_EV_OPEN_EXTERNAL_URL 14u
#define WV_EV_MUTED_CHANGED     15u
#define WV_EV_ZOOM_CHANGED      16u
#define WV_EV_DOWNLOAD_STARTED  17u
#define WV_EV_DOWNLOAD_PROGRESS 18u
#define WV_EV_DOWNLOAD_STATE    19u
#define WV_EV_SHIELDS_LISTS_UPDATED 20u

// Default browser protocol flags & status bitmask
#define WV_PROTO_HTTP        1u
#define WV_PROTO_HTTPS       2u
#define WV_PROTO_HTML        4u

#define WV_DEF_REG_APP       (1u << 0)
#define WV_DEF_REG_HTTP      (1u << 1)
#define WV_DEF_REG_HTTPS     (1u << 2)
#define WV_DEF_REG_HTML      (1u << 3)
#define WV_DEF_IS_DEF_HTTP   (1u << 4)
#define WV_DEF_IS_DEF_HTTPS  (1u << 5)
#define WV_DEF_IS_DEF_HTML   (1u << 6)

// Accelerator action codes (in WvEventHeader.a for WV_EV_ACCELERATOR)
#define WV_ACCEL_NEW_TAB        1
#define WV_ACCEL_CLOSE_TAB      2
#define WV_ACCEL_FOCUS_OMNIBOX  3
#define WV_ACCEL_RELOAD         4
#define WV_ACCEL_NEW_PRIVATE    5
#define WV_ACCEL_TOGGLE_SIDEBAR 6
#define WV_ACCEL_BOOKMARK       7
#define WV_ACCEL_NEXT_TAB       8
#define WV_ACCEL_PREV_TAB       9
#define WV_ACCEL_BACK           10
#define WV_ACCEL_FORWARD              11
#define WV_ACCEL_DEVTOOLS             12
#define WV_ACCEL_REOPEN_TAB           13
#define WV_ACCEL_FIND                 14
#define WV_ACCEL_ZOOM_IN              15
#define WV_ACCEL_ZOOM_OUT             16
#define WV_ACCEL_ZOOM_RESET           17
#define WV_ACCEL_TOGGLE_MUTE          18
#define WV_ACCEL_TOGGLE_BOOKMARKS_BAR 19
#define WV_ACCEL_TOGGLE_DOWNLOADS     20
#define WV_ACCEL_NEW_WINDOW           21
#define WV_ACCEL_PRINT                22
#define WV_ACCEL_ESCAPE               23

typedef struct WvEventHeader {
    uint32_t kind;
    uint32_t text_len;
    uint64_t tab_id;
    int64_t  a;
    uint64_t b;
} WvEventHeader;

// Implemented by Blood via @export("aeven_shields_check_request")
extern uint32_t aeven_shields_check_request(
    uint64_t tab_id,
    const uint8_t *req_url, size_t req_len,
    const uint8_t *doc_url, size_t doc_len,
    uint32_t resource_ctx
);

// Exported by pkg/ui/win/shell_win.c
extern void *blood_win_hwnd_for_host(uint64_t host);
extern void blood_win_wake_ui(void);
extern uint32_t blood_win_set_titlebar(
    void *hwnd, float height_pt, uint32_t flags,
    const float *client_rects_xywh, uint32_t rect_count
);
extern uint32_t blood_win_set_window_icon(void *hwnd, const uint8_t *rgba, uint32_t w, uint32_t h);
extern const uint8_t *aeven_icon_rgba_ptr(uint32_t icon_id);
extern const uint8_t *aeven_icon_rgba_for_slot(uint32_t icon_id, uint32_t slot_kind, uint32_t dpi, uint32_t *out_size);
extern const uint8_t *aeven_shield_rgba_ptr(uint32_t level_id);
extern const uint8_t *aeven_shield_rgba_for_dpi(uint32_t level_id, uint32_t dpi, uint32_t *out_size);
extern const uint8_t *aeven_ui_icon_rgba_for_dpi(uint32_t style_id, uint32_t icon_id, uint32_t dpi, uint32_t *out_size);

void wv_set_shields_box_id(uint64_t box_id);
uint64_t wv_get_shields_box_id(void);
uint64_t wv_now_unix_ms(void);
uint32_t wv_get_host_dpi(uint64_t parent_host);
uint32_t wv_set_titlebar_for_host(uint64_t host, float height_pt, uint32_t flags, const float *rects, size_t rects_len);
uint32_t wv_focus_host(uint64_t parent_host);
uint32_t wv_take_host_regained_focus(uint64_t parent_host);
uint32_t wv_set_window_icon_for_host(uint64_t parent_host, uint32_t icon_id);
uint32_t wv_copy_app_icon_rgba(uint32_t icon_id, uint8_t *out_rgba, size_t out_cap);
uint32_t wv_copy_app_icon_rgba_ex(uint32_t icon_id, uint32_t slot_kind, uint32_t dpi, uint8_t *out_rgba, size_t out_cap);
uint32_t wv_copy_shield_icon_rgba(uint32_t level_id, uint8_t *out_rgba, size_t out_cap);
uint32_t wv_copy_shield_icon_rgba_ex(uint32_t level_id, uint32_t dpi, uint8_t *out_rgba, size_t out_cap);
uint32_t wv_copy_ui_icon_rgba(uint32_t style_id, uint32_t icon_id, uint32_t dpi, uint8_t *out_rgba, size_t out_cap);
uint32_t wv_copy_tab_favicon_rgba(uint64_t tab_id, uint8_t *out_rgba, size_t out_cap);
uint32_t wv_poll_audio_states(void);
uint32_t wv_show_tooltip(
    uint64_t parent_host,
    float anchor_x_pt, float anchor_y_pt, float anchor_w_pt, float anchor_h_pt,
    const uint8_t *title_utf8, size_t title_len,
    const uint8_t *shortcut_utf8, size_t shortcut_len,
    uint32_t is_light
);
void wv_hide_tooltip(void);
uint32_t wv_bring_host_to_front(uint64_t parent_host);
void wv_push_external_url_event(const uint8_t *url_utf8, size_t url_len);
void wv_push_shields_updated_event(uint32_t ok, uint64_t total_bytes, const char *msg_utf8);
uint32_t wv_shields_update_lists(const uint8_t *dir_utf8, size_t dir_len);
uint32_t wv_shields_update_in_progress(void);

uint32_t wv_default_browser_status(void);
uint32_t wv_default_browser_register(uint32_t proto_mask);
uint32_t wv_default_browser_unregister(void);
uint32_t wv_default_browser_open_settings(void);

uint32_t wv_ipc_try_forward_url(const uint8_t *data_dir_utf8, size_t data_dir_len, const uint8_t *url_utf8, size_t url_len);
uint32_t wv_ipc_start_server(const uint8_t *data_dir_utf8, size_t data_dir_len);
void wv_ipc_stop_server(void);

uint32_t wv_init_env(const uint8_t *user_data_utf8, size_t user_data_len);
uint32_t wv_is_env_ready(void);
uint32_t wv_create_tab(uint64_t parent_host, uint64_t tab_id, uint32_t in_private, const uint8_t *url_utf8, size_t url_len);
uint32_t wv_navigate(uint64_t tab_id, const uint8_t *url_utf8, size_t url_len);
uint32_t wv_navigate_html(uint64_t tab_id, const uint8_t *html_utf8, size_t html_len);
uint32_t wv_reload(uint64_t tab_id);
uint32_t wv_stop(uint64_t tab_id);
uint32_t wv_go_back(uint64_t tab_id);
uint32_t wv_go_forward(uint64_t tab_id);
uint32_t wv_open_devtools(uint64_t tab_id);
uint32_t wv_focus(uint64_t tab_id);
uint32_t wv_set_tab_script(uint64_t tab_id, const uint8_t *js_utf8, size_t js_len);
uint32_t wv_set_bounds(uint64_t tab_id, float x_pt, float y_pt, float w_pt, float h_pt, uint32_t visible);
uint32_t wv_set_muted(uint64_t tab_id, uint32_t muted);
uint32_t wv_set_zoom(uint64_t tab_id, uint32_t zoom_pct);
uint32_t wv_find_in_page(uint64_t tab_id, const uint8_t *query, size_t len, uint32_t forward);
uint32_t wv_find_clear(uint64_t tab_id);
uint32_t wv_print_page(uint64_t tab_id);
uint32_t wv_download_cancel(uint64_t native_id);
uint32_t wv_open_file_path(const uint8_t *path, size_t len, uint32_t reveal_in_folder);
uint32_t wv_destroy_tab(uint64_t tab_id);
uint32_t wv_poll_event(WvEventHeader *out_ev, uint8_t *text_buf, size_t text_cap);
void wv_shutdown(void);

#ifdef __cplusplus
}
#endif
