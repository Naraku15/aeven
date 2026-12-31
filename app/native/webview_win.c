#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define UNICODE
#define _UNICODE
#define COBJMACROS

#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <WebView2.h>

#include "webview_win.h"

// ---------------------------------------------------------------------------
// Shields hot-box handle storage (read by @export callback on UI thread)
// ---------------------------------------------------------------------------
static uint64_t g_shields_box_id = 0uLL;

void wv_set_shields_box_id(uint64_t box_id) {
    g_shields_box_id = box_id;
}

uint64_t wv_get_shields_box_id(void) {
    return g_shields_box_id;
}

uint64_t wv_now_unix_ms(void) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t u64 = ((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime;
    const uint64_t EPOCH_DIFF_100NS = 116444736000000000ULL;
    return (u64 >= EPOCH_DIFF_100NS) ? ((u64 - EPOCH_DIFF_100NS) / 10000ULL) : 0ULL;
}

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

static const wchar_t *k_orig_wndproc_prop = L"AevenOrigWndProc";
static const wchar_t *k_regained_focus_prop = L"AevenRegainedFocus";
static const wchar_t *k_win_icon_id_prop = L"AevenWinIconId";
static const wchar_t *k_win_icon_small_prop = L"AevenWinIconSmall";
static const wchar_t *k_win_icon_big_prop = L"AevenWinIconBig";

static HWND g_tooltip_hwnd = NULL;
static HWND g_tooltip_owner = NULL;

static uint32_t apply_window_icon_for_hwnd(HWND hwnd, uint32_t icon_id, uint32_t dpi);

static LRESULT CALLBACK parent_focus_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC orig = (WNDPROC)GetPropW(hwnd, k_orig_wndproc_prop);
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN) {
        if (g_tooltip_owner == hwnd) {
            wv_hide_tooltip();
        }
        if (GetFocus() != hwnd) {
            SetFocus(hwnd);
            SetPropW(hwnd, k_regained_focus_prop, (HANDLE)(uintptr_t)1u);
        }
    } else if (msg == WM_ACTIVATE) {
        if (LOWORD(wp) == WA_INACTIVE && g_tooltip_owner == hwnd) {
            wv_hide_tooltip();
        }
    } else if (msg == WM_NCACTIVATE) {
        if (wp == FALSE && g_tooltip_owner == hwnd) {
            wv_hide_tooltip();
        }
    } else if (msg == WM_KILLFOCUS) {
        HWND next_focus = (HWND)wp;
        if (g_tooltip_owner == hwnd &&
            (!next_focus || (next_focus != hwnd && !IsChild(hwnd, next_focus)))) {
            wv_hide_tooltip();
        }
    } else if (msg == WM_MOUSELEAVE || msg == WM_MOVE || msg == WM_SIZE || msg == WM_MOUSEWHEEL) {
        if (g_tooltip_owner == hwnd) {
            wv_hide_tooltip();
        }
    } else if (msg == WM_DPICHANGED) {
        uintptr_t stored_id = (uintptr_t)GetPropW(hwnd, k_win_icon_id_prop);
        if (stored_id > 0u) {
            uint32_t new_dpi = (uint32_t)HIWORD(wp);
            if (new_dpi == 0u) new_dpi = (uint32_t)LOWORD(wp);
            (void)apply_window_icon_for_hwnd(hwnd, (uint32_t)(stored_id - 1u), new_dpi);
        }
    } else if (msg == WM_DESTROY) {
        if (g_tooltip_owner == hwnd) {
            wv_hide_tooltip();
        }
        if (g_tooltip_hwnd && IsWindow(g_tooltip_hwnd) &&
            (HWND)GetWindowLongPtrW(g_tooltip_hwnd, GWLP_HWNDPARENT) == hwnd) {
            SetWindowLongPtrW(g_tooltip_hwnd, GWLP_HWNDPARENT, 0);
        }
    } else if (msg == WM_NCDESTROY) {
        if (g_tooltip_owner == hwnd) {
            wv_hide_tooltip();
        }
        HICON h_sm = (HICON)RemovePropW(hwnd, k_win_icon_small_prop);
        HICON h_big = (HICON)RemovePropW(hwnd, k_win_icon_big_prop);
        RemovePropW(hwnd, k_win_icon_id_prop);
        if (h_sm) DestroyIcon(h_sm);
        if (h_big) DestroyIcon(h_big);
        RemovePropW(hwnd, k_orig_wndproc_prop);
        RemovePropW(hwnd, k_regained_focus_prop);
    }
    return orig ? CallWindowProcW(orig, hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

static void ensure_parent_focus_hook(HWND hwnd) {
    if (!hwnd) return;
    if (GetPropW(hwnd, k_orig_wndproc_prop) != NULL) return;
    WNDPROC orig = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)parent_focus_wndproc);
    if (orig && orig != parent_focus_wndproc) {
        SetPropW(hwnd, k_orig_wndproc_prop, (HANDLE)orig);
    }
}

uint32_t wv_set_titlebar_for_host(uint64_t host, float height_pt, uint32_t flags, const float *rects, size_t rects_len) {
    void *hwnd = blood_win_hwnd_for_host(host);
    if (!hwnd) return 0u;
    ensure_parent_focus_hook((HWND)hwnd);
    uint32_t count = (uint32_t)(rects_len / 4u);
    return blood_win_set_titlebar(hwnd, height_pt, flags, count > 0u ? rects : NULL, count);
}

uint32_t wv_focus_host(uint64_t parent_host) {
    HWND hwnd = (HWND)blood_win_hwnd_for_host(parent_host);
    if (!hwnd) return 0u;
    ensure_parent_focus_hook(hwnd);
    if (GetFocus() != hwnd) {
        SetFocus(hwnd);
    }
    return 1u;
}

uint32_t wv_take_host_regained_focus(uint64_t parent_host) {
    HWND hwnd = (HWND)blood_win_hwnd_for_host(parent_host);
    if (!hwnd) return 0u;
    if (GetPropW(hwnd, k_regained_focus_prop) != NULL) {
        RemovePropW(hwnd, k_regained_focus_prop);
        return 1u;
    }
    return 0u;
}

uint32_t wv_bring_host_to_front(uint64_t parent_host) {
    HWND hwnd = (HWND)blood_win_hwnd_for_host(parent_host);
    if (!hwnd) return 0u;
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    }
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    return 1u;
}

uint32_t wv_get_host_dpi(uint64_t parent_host) {
    HWND hwnd = (HWND)blood_win_hwnd_for_host(parent_host);
    if (!hwnd) return 96u;
    UINT dpi = GetDpiForWindow(hwnd);
    return dpi > 0u ? (uint32_t)dpi : 96u;
}

uint32_t wv_copy_app_icon_rgba(uint32_t icon_id, uint8_t *out_rgba, size_t out_cap) {
    const size_t need = 128u * 128u * 4u;
    if (!out_rgba || out_cap < need) return 0u;
    const uint8_t *src = aeven_icon_rgba_ptr(icon_id);
    if (!src) return 0u;
    memcpy(out_rgba, src, need);
    return 128u;
}

uint32_t wv_copy_app_icon_rgba_ex(uint32_t icon_id, uint32_t slot_kind, uint32_t dpi, uint8_t *out_rgba, size_t out_cap) {
    if (!out_rgba) return 0u;
    uint32_t sz = 0u;
    const uint8_t *src = aeven_icon_rgba_for_slot(icon_id, slot_kind, dpi, &sz);
    if (!src || sz == 0u) return 0u;
    size_t need = (size_t)sz * (size_t)sz * 4u;
    if (out_cap < need) return 0u;
    memcpy(out_rgba, src, need);
    return sz;
}

uint32_t wv_copy_shield_icon_rgba(uint32_t level_id, uint8_t *out_rgba, size_t out_cap) {
    const size_t need = 64u * 64u * 4u;
    if (!out_rgba || out_cap < need) return 0u;
    const uint8_t *src = aeven_shield_rgba_ptr(level_id);
    if (!src) return 0u;
    memcpy(out_rgba, src, need);
    return 64u;
}

uint32_t wv_copy_shield_icon_rgba_ex(uint32_t level_id, uint32_t dpi, uint8_t *out_rgba, size_t out_cap) {
    if (!out_rgba) return 0u;
    uint32_t sz = 0u;
    const uint8_t *src = aeven_shield_rgba_for_dpi(level_id, dpi, &sz);
    if (!src || sz == 0u) return 0u;
    size_t need = (size_t)sz * (size_t)sz * 4u;
    if (out_cap < need) return 0u;
    memcpy(out_rgba, src, need);
    return sz;
}

uint32_t wv_copy_ui_icon_rgba(uint32_t style_id, uint32_t icon_id, uint32_t dpi, uint8_t *out_rgba, size_t out_cap) {
    if (!out_rgba) return 0u;
    uint32_t sz = 0u;
    const uint8_t *src = aeven_ui_icon_rgba_for_dpi(style_id, icon_id, dpi, &sz);
    if (!src || sz == 0u) return 0u;
    size_t need = (size_t)sz * (size_t)sz * 4u;
    if (out_cap < need) return 0u;
    memcpy(out_rgba, src, need);
    return sz;
}

static HICON create_hicon_from_rgba(const uint8_t *rgba, uint32_t w, uint32_t h) {
    if (!rgba || w == 0u || h == 0u) return NULL;
    BITMAPINFO bmi = { 0 };
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = (LONG)w;
    bmi.bmiHeader.biHeight = -(LONG)h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    HDC hdc = GetDC(NULL);
    HBITMAP hcolor = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0u);
    if (hdc) ReleaseDC(NULL, hdc);
    if (!hcolor || !bits) {
        if (hcolor) DeleteObject(hcolor);
        return NULL;
    }

    uint8_t *dst = (uint8_t *)bits;
    size_t px_count = (size_t)w * (size_t)h;
    for (size_t i = 0u; i < px_count; i++) {
        dst[i * 4u + 0u] = rgba[i * 4u + 2u];
        dst[i * 4u + 1u] = rgba[i * 4u + 1u];
        dst[i * 4u + 2u] = rgba[i * 4u + 0u];
        dst[i * 4u + 3u] = rgba[i * 4u + 3u];
    }

    HBITMAP hmask = CreateBitmap((int)w, (int)h, 1u, 1u, NULL);
    if (!hmask) {
        DeleteObject(hcolor);
        return NULL;
    }

    ICONINFO ii = { 0 };
    ii.fIcon = TRUE;
    ii.hbmMask = hmask;
    ii.hbmColor = hcolor;
    HICON hicon = CreateIconIndirect(&ii);
    DeleteObject(hmask);
    DeleteObject(hcolor);
    return hicon;
}

static uint32_t apply_window_icon_for_hwnd(HWND hwnd, uint32_t icon_id, uint32_t dpi) {
    if (!hwnd) return 0u;
    if (dpi == 0u) {
        UINT d = GetDpiForWindow(hwnd);
        dpi = d > 0u ? (uint32_t)d : 96u;
    }

    uint32_t sz_sm = 0u;
    const uint8_t *rgba_sm = aeven_icon_rgba_for_slot(icon_id, 2u, dpi, &sz_sm);
    uint32_t sz_big = 0u;
    const uint8_t *rgba_big = aeven_icon_rgba_for_slot(icon_id, 3u, dpi, &sz_big);
    if (!rgba_big || sz_big == 0u) {
        rgba_big = aeven_icon_rgba_for_slot(icon_id, 1u, dpi, &sz_big);
    }

    HICON h_sm = (rgba_sm && sz_sm > 0u) ? create_hicon_from_rgba(rgba_sm, sz_sm, sz_sm) : NULL;
    HICON h_big = (rgba_big && sz_big > 0u) ? create_hicon_from_rgba(rgba_big, sz_big, sz_big) : NULL;
    if (!h_sm && !h_big) return 0u;

    HICON prev_sm = (HICON)GetPropW(hwnd, k_win_icon_small_prop);
    HICON prev_big = (HICON)GetPropW(hwnd, k_win_icon_big_prop);

    if (h_sm) {
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)h_sm);
        SetPropW(hwnd, k_win_icon_small_prop, (HANDLE)h_sm);
        if (prev_sm && prev_sm != h_sm) DestroyIcon(prev_sm);
    }
    if (h_big) {
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)h_big);
        SetPropW(hwnd, k_win_icon_big_prop, (HANDLE)h_big);
        if (prev_big && prev_big != h_big) DestroyIcon(prev_big);
    }
    SetPropW(hwnd, k_win_icon_id_prop, (HANDLE)(uintptr_t)(icon_id + 1u));
    return 1u;
}

uint32_t wv_set_window_icon_for_host(uint64_t parent_host, uint32_t icon_id) {
    HWND hwnd = (HWND)blood_win_hwnd_for_host(parent_host);
    if (!hwnd) return 0u;
    ensure_parent_focus_hook(hwnd);
    UINT dpi = GetDpiForWindow(hwnd);
    return apply_window_icon_for_hwnd(hwnd, icon_id, dpi > 0u ? (uint32_t)dpi : 96u);
}

// ---------------------------------------------------------------------------
// Dynamic WebView2Loader.dll loading (avoids MSVC static CRT mismatch)
// ---------------------------------------------------------------------------
typedef HRESULT (STDAPICALLTYPE *PFN_CreateCoreWebView2EnvironmentWithOptions)(
    PCWSTR browserExecutableFolder,
    PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions *environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *environmentCreatedHandler
);

static HMODULE g_wv2_dll = NULL;
static PFN_CreateCoreWebView2EnvironmentWithOptions g_pfn_create_env = NULL;

static bool load_wv2_loader(void) {
    if (g_pfn_create_env) return true;

    wchar_t exe_dir[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe_dir, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        PathRemoveFileSpecW(exe_dir);
        wchar_t cand[MAX_PATH];
        wsprintfW(cand, L"%s\\WebView2Loader.dll", exe_dir);
        g_wv2_dll = LoadLibraryW(cand);
        if (!g_wv2_dll) {
            wsprintfW(cand, L"%s\\..\\vendor\\webview2\\x64\\WebView2Loader.dll", exe_dir);
            g_wv2_dll = LoadLibraryW(cand);
        }
    }
    if (!g_wv2_dll) {
        g_wv2_dll = LoadLibraryW(L"WebView2Loader.dll");
    }
    if (!g_wv2_dll) return false;

    g_pfn_create_env = (PFN_CreateCoreWebView2EnvironmentWithOptions)
        GetProcAddress(g_wv2_dll, "CreateCoreWebView2EnvironmentWithOptions");
    return g_pfn_create_env != NULL;
}

// ---------------------------------------------------------------------------
// UTF-8 <-> UTF-16 helpers
// ---------------------------------------------------------------------------
static wchar_t *utf8_to_wide_alloc(const uint8_t *s, size_t len) {
    if (!s || len == 0) {
        return (wchar_t *)calloc(1, sizeof(wchar_t));
    }
    int need = MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)len, NULL, 0);
    if (need <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)(need + 1) * sizeof(wchar_t));
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)len, w, need);
    w[need] = L'\0';
    return w;
}

static uint8_t *wide_to_utf8_alloc(PCWSTR ws, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!ws || ws[0] == L'\0') return NULL;
    int need = WideCharToMultiByte(CP_UTF8, 0, ws, -1, NULL, 0, NULL, NULL);
    if (need <= 1) return NULL;
    uint8_t *buf = (uint8_t *)malloc((size_t)need);
    if (!buf) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, (char *)buf, need, NULL, NULL);
    if (out_len) *out_len = (size_t)(need - 1);
    return buf;
}

// ---------------------------------------------------------------------------
// Event Ring Buffer (SRWLOCK protected)
// ---------------------------------------------------------------------------
#define WV_EVENT_CAP 512u

typedef struct WvQueuedEvent {
    WvEventHeader hdr;
    uint8_t *text;
} WvQueuedEvent;

static SRWLOCK g_ev_lock = SRWLOCK_INIT;
static WvQueuedEvent g_ev_ring[WV_EVENT_CAP];
static uint32_t g_ev_head = 0;
static uint32_t g_ev_tail = 0;

static void push_event_utf8(uint32_t kind, uint64_t tab_id, int64_t a, uint64_t b, const uint8_t *text, size_t len) {
    uint8_t *copy = NULL;
    if (text && len > 0) {
        copy = (uint8_t *)malloc(len);
        if (copy) memcpy(copy, text, len);
        else len = 0;
    }
    AcquireSRWLockExclusive(&g_ev_lock);
    uint32_t next = (g_ev_tail + 1u) % WV_EVENT_CAP;
    if (next == g_ev_head) {
        free(g_ev_ring[g_ev_head].text);
        g_ev_ring[g_ev_head].text = NULL;
        g_ev_head = (g_ev_head + 1u) % WV_EVENT_CAP;
    }
    g_ev_ring[g_ev_tail].hdr = (WvEventHeader){
        .kind = kind,
        .text_len = (uint32_t)len,
        .tab_id = tab_id,
        .a = a,
        .b = b,
    };
    g_ev_ring[g_ev_tail].text = copy;
    g_ev_tail = next;
    ReleaseSRWLockExclusive(&g_ev_lock);
    blood_win_wake_ui();
}

static void push_event_wide(uint32_t kind, uint64_t tab_id, int64_t a, uint64_t b, PCWSTR ws) {
    size_t len = 0;
    uint8_t *u8 = wide_to_utf8_alloc(ws, &len);
    push_event_utf8(kind, tab_id, a, b, u8, len);
    free(u8);
}

void wv_push_external_url_event(const uint8_t *url_utf8, size_t url_len) {
    push_event_utf8(WV_EV_OPEN_EXTERNAL_URL, 0, 0, 0, url_utf8, url_len);
}

void wv_push_shields_updated_event(uint32_t ok, uint64_t total_bytes, const char *msg_utf8) {
    size_t len = msg_utf8 ? strlen(msg_utf8) : 0;
    push_event_utf8(WV_EV_SHIELDS_LISTS_UPDATED, 0, (int64_t)ok, total_bytes, (const uint8_t *)msg_utf8, len);
}

uint32_t wv_poll_event(WvEventHeader *out_ev, uint8_t *text_buf, size_t text_cap) {
    if (!out_ev) return 0u;
    AcquireSRWLockExclusive(&g_ev_lock);
    if (g_ev_head == g_ev_tail) {
        ReleaseSRWLockExclusive(&g_ev_lock);
        return 0u;
    }
    WvQueuedEvent q = g_ev_ring[g_ev_head];
    g_ev_ring[g_ev_head].text = NULL;
    g_ev_head = (g_ev_head + 1u) % WV_EVENT_CAP;
    ReleaseSRWLockExclusive(&g_ev_lock);

    *out_ev = q.hdr;
    if (q.text && q.hdr.text_len > 0) {
        size_t copy_n = (size_t)q.hdr.text_len;
        if (text_buf && text_cap > 0) {
            if (copy_n > text_cap) copy_n = text_cap;
            memcpy(text_buf, q.text, copy_n);
            out_ev->text_len = (uint32_t)copy_n;
        } else {
            out_ev->text_len = 0u;
        }
        free(q.text);
    } else {
        out_ev->text_len = 0u;
    }
    return 1u;
}

// ---------------------------------------------------------------------------
// Tab & Environment State
// ---------------------------------------------------------------------------
#define MAX_WV_TABS 128u

typedef struct WvTab {
    bool used;
    bool ready;
    bool in_private;
    bool pending_create;
    bool pending_is_html;
    bool visible;
    uint64_t tab_id;
    HWND parent_hwnd;
    HWND host_hwnd;
    float x_pt, y_pt, w_pt, h_pt;
    wchar_t *pending_url_or_html;
    wchar_t *pending_script;
    wchar_t *doc_script_id;
    char *doc_url_utf8;
    ICoreWebView2Controller *controller;
    ICoreWebView2 *webview;
    ICoreWebView2_4 *webview4;
    ICoreWebView2_8 *webview8;
    ICoreWebView2_15 *webview15;
    EventRegistrationToken tok_req;
    EventRegistrationToken tok_nav_start;
    EventRegistrationToken tok_nav_done;
    EventRegistrationToken tok_source;
    EventRegistrationToken tok_title;
    EventRegistrationToken tok_history;
    EventRegistrationToken tok_newwin;
    EventRegistrationToken tok_audio;
    EventRegistrationToken tok_muted;
    EventRegistrationToken tok_zoom;
    EventRegistrationToken tok_download;
    EventRegistrationToken tok_accel;
    EventRegistrationToken tok_favicon;
    bool has_pending_muted;
    bool pending_muted;
    bool last_audible;
    bool last_muted;
    uint32_t pending_zoom_pct;
    uint64_t favicon_gen;
    bool has_favicon;
    uint32_t favicon_size;
    uint8_t favicon_rgba[64u * 64u * 4u];
} WvTab;

#define MAX_WV_DOWNLOADS 64u

typedef struct WvDownload {
    bool used;
    uint64_t native_id;
    uint64_t tab_id;
    ICoreWebView2DownloadOperation *op;
    EventRegistrationToken tok_bytes;
    EventRegistrationToken tok_state;
} WvDownload;

static ICoreWebView2Environment *g_env = NULL;
static IWICImagingFactory *g_wic_factory = NULL;
static bool g_env_initializing = false;
static bool g_child_class_reg = false;
static WvTab g_tabs[MAX_WV_TABS];
static WvDownload g_downloads[MAX_WV_DOWNLOADS];
static uint64_t g_next_download_id = 1uLL;

static const wchar_t k_child_class[] = L"AevenWebViewHostChild";

static LRESULT CALLBACK child_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static bool ensure_child_class(void) {
    if (g_child_class_reg) return true;
    WNDCLASSEXW wc = { 0 };
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = child_wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = k_child_class;
    if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        g_child_class_reg = true;
        return true;
    }
    return false;
}

static WvTab *find_tab(uint64_t tab_id) {
    for (uint32_t i = 0; i < MAX_WV_TABS; i++) {
        if (g_tabs[i].used && g_tabs[i].tab_id == tab_id) return &g_tabs[i];
    }
    return NULL;
}

static WvDownload *find_download(uint64_t native_id) {
    if (native_id == 0uLL) return NULL;
    for (uint32_t i = 0; i < MAX_WV_DOWNLOADS; i++) {
        if (g_downloads[i].used && g_downloads[i].native_id == native_id) return &g_downloads[i];
    }
    return NULL;
}

static void release_download_slot(WvDownload *d) {
    if (!d || !d->used) return;
    if (d->op) {
        if (d->tok_bytes.value != 0) {
            (void)ICoreWebView2DownloadOperation_remove_BytesReceivedChanged(d->op, d->tok_bytes);
        }
        if (d->tok_state.value != 0) {
            (void)ICoreWebView2DownloadOperation_remove_StateChanged(d->op, d->tok_state);
        }
        ICoreWebView2DownloadOperation_Release(d->op);
    }
    memset(d, 0, sizeof(*d));
}

static void update_doc_url(WvTab *t, PCWSTR ws) {
    if (!t || !ws) return;
    size_t len = 0;
    uint8_t *u8 = wide_to_utf8_alloc(ws, &len);
    free(t->doc_url_utf8);
    t->doc_url_utf8 = (char *)malloc(len + 1);
    if (t->doc_url_utf8) {
        if (u8 && len > 0) memcpy(t->doc_url_utf8, u8, len);
        t->doc_url_utf8[len] = '\0';
    }
    free(u8);
}

static bool extract_host_utf8(const char *url, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return false;
    out[0] = '\0';
    if (!url) return false;
    const char *p = strstr(url, "://");
    if (!p) return false;
    p += 3;
    size_t i = 0;
    while (p[i] && p[i] != '/' && p[i] != ':' && p[i] != '?' && p[i] != '#' && i + 1 < out_cap) {
        char c = p[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        out[i++] = c;
    }
    out[i] = '\0';
    return i > 0;
}

static bool ensure_wic_factory(void) {
    if (g_wic_factory) return true;
    HRESULT hr = CoCreateInstance(
        &CLSID_WICImagingFactory,
        NULL,
        CLSCTX_INPROC_SERVER,
        &IID_IWICImagingFactory,
        (void **)&g_wic_factory
    );
    return SUCCEEDED(hr) && g_wic_factory != NULL;
}

static bool decode_stream_to_rgba(IStream *stream, uint32_t target_sz, uint8_t *out_rgba) {
    if (!stream || !out_rgba || target_sz < 16u || target_sz > 64u || !ensure_wic_factory()) return false;
    STATSTG st = { 0 };
    if (SUCCEEDED(IStream_Stat(stream, &st, STATFLAG_NONAME)) && st.cbSize.QuadPart == 0) {
        return false;
    }
    LARGE_INTEGER zero = { .QuadPart = 0 };
    (void)IStream_Seek(stream, zero, STREAM_SEEK_SET, NULL);

    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *conv = NULL;
    bool ok = false;

    HRESULT hr = IWICImagingFactory_CreateDecoderFromStream(
        g_wic_factory, stream, NULL, WICDecodeMetadataCacheOnDemand, &decoder
    );
    if (SUCCEEDED(hr) && decoder) {
        hr = IWICBitmapDecoder_GetFrame(decoder, 0u, &frame);
    }
    UINT sw = 0, sh = 0;
    if (SUCCEEDED(hr) && frame) {
        hr = IWICBitmapFrameDecode_GetSize(frame, &sw, &sh);
        if (SUCCEEDED(hr) && (sw == 0u || sh == 0u)) hr = E_FAIL;
    }
    if (SUCCEEDED(hr)) {
        hr = IWICImagingFactory_CreateBitmapScaler(g_wic_factory, &scaler);
    }
    if (SUCCEEDED(hr) && scaler) {
        hr = IWICBitmapScaler_Initialize(
            scaler, (IWICBitmapSource *)frame, target_sz, target_sz, WICBitmapInterpolationModeFant
        );
    }
    if (SUCCEEDED(hr)) {
        hr = IWICImagingFactory_CreateFormatConverter(g_wic_factory, &conv);
    }
    if (SUCCEEDED(hr) && conv) {
        hr = IWICFormatConverter_Initialize(
            conv,
            (IWICBitmapSource *)scaler,
            &GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            NULL,
            0.0,
            WICBitmapPaletteTypeCustom
        );
    }
    if (SUCCEEDED(hr) && conv) {
        hr = IWICFormatConverter_CopyPixels(
            conv, NULL, target_sz * 4u, target_sz * target_sz * 4u, out_rgba
        );
        if (SUCCEEDED(hr)) {
            ok = true;
            // 2-pass RGB edge-bleed for transparent pixels (alpha <= 8) to avoid dark fringes
            uint8_t tmp[64u * 64u * 4u];
            uint8_t valid_prev[64u * 64u];
            uint8_t valid_next[64u * 64u];
            size_t px_count = (size_t)target_sz * (size_t)target_sz;
            size_t total_bytes = px_count * 4u;
            for (size_t i = 0u; i < px_count; i++) {
                valid_prev[i] = (out_rgba[i * 4u + 3u] > 8u) ? 1u : 0u;
            }
            for (int pass = 0; pass < 2; pass++) {
                memcpy(tmp, out_rgba, total_bytes);
                memcpy(valid_next, valid_prev, px_count);
                for (uint32_t y = 0u; y < target_sz; y++) {
                    for (uint32_t x = 0u; x < target_sz; x++) {
                        size_t idx = (size_t)y * (size_t)target_sz + (size_t)x;
                        if (valid_prev[idx] != 0u) continue;
                        uint32_t sr = 0u, sg = 0u, sb = 0u, cnt = 0u;
                        if (x > 0u && valid_prev[idx - 1u]) {
                            const uint8_t *nb = tmp + (idx - 1u) * 4u;
                            sr += nb[0]; sg += nb[1]; sb += nb[2]; cnt++;
                        }
                        if (x + 1u < target_sz && valid_prev[idx + 1u]) {
                            const uint8_t *nb = tmp + (idx + 1u) * 4u;
                            sr += nb[0]; sg += nb[1]; sb += nb[2]; cnt++;
                        }
                        if (y > 0u && valid_prev[idx - (size_t)target_sz]) {
                            const uint8_t *nb = tmp + (idx - (size_t)target_sz) * 4u;
                            sr += nb[0]; sg += nb[1]; sb += nb[2]; cnt++;
                        }
                        if (y + 1u < target_sz && valid_prev[idx + (size_t)target_sz]) {
                            const uint8_t *nb = tmp + (idx + (size_t)target_sz) * 4u;
                            sr += nb[0]; sg += nb[1]; sb += nb[2]; cnt++;
                        }
                        if (cnt > 0u) {
                            uint8_t *dst = out_rgba + idx * 4u;
                            dst[0] = (uint8_t)((sr + cnt / 2u) / cnt);
                            dst[1] = (uint8_t)((sg + cnt / 2u) / cnt);
                            dst[2] = (uint8_t)((sb + cnt / 2u) / cnt);
                            valid_next[idx] = 1u;
                        }
                    }
                }
                memcpy(valid_prev, valid_next, px_count);
            }
        }
    }

    if (conv) IWICFormatConverter_Release(conv);
    if (scaler) IWICBitmapScaler_Release(scaler);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    return ok;
}

typedef struct getfavHandler {
    ICoreWebView2GetFaviconCompletedHandler iface;
    LONG ref;
    uint64_t tab_id;
    uint64_t gen;
} getfavHandler;

static HRESULT STDMETHODCALLTYPE getfav_qi(
    ICoreWebView2GetFaviconCompletedHandler *self,
    REFIID riid,
    void **ppv
) {
    if (!ppv) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_ICoreWebView2GetFaviconCompletedHandler)) {
        *ppv = self;
        IUnknown_AddRef((IUnknown *)self);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE getfav_addref(ICoreWebView2GetFaviconCompletedHandler *self) {
    return (ULONG)InterlockedIncrement(&((getfavHandler *)self)->ref);
}

static ULONG STDMETHODCALLTYPE getfav_release(ICoreWebView2GetFaviconCompletedHandler *self) {
    LONG c = InterlockedDecrement(&((getfavHandler *)self)->ref);
    if (c == 0) free(self);
    return (ULONG)c;
}

static HRESULT STDMETHODCALLTYPE getfav_invoke(
    ICoreWebView2GetFaviconCompletedHandler *self,
    HRESULT err,
    IStream *stream
) {
    getfavHandler *h = (getfavHandler *)self;
    WvTab *t = find_tab(h->tab_id);
    if (!t || t->favicon_gen != h->gen) return S_OK;
    UINT dpi = t->parent_hwnd ? GetDpiForWindow(t->parent_hwnd) : 96u;
    if (dpi == 0u) dpi = 96u;
    uint32_t sz = (uint32_t)((16u * dpi + 48u) / 96u);
    if (sz < 16u) sz = 16u;
    if (sz > 64u) sz = 64u;
    if (SUCCEEDED(err) && stream && decode_stream_to_rgba(stream, sz, t->favicon_rgba)) {
        t->has_favicon = true;
        t->favicon_size = sz;
        push_event_utf8(WV_EV_FAVICON_CHANGED, t->tab_id, 1, 0, NULL, 0);
    } else if (t->has_favicon) {
        t->has_favicon = false;
        t->favicon_size = 0u;
        push_event_utf8(WV_EV_FAVICON_CHANGED, t->tab_id, 0, 0, NULL, 0);
    }
    return S_OK;
}

static ICoreWebView2GetFaviconCompletedHandlerVtbl g_getfav_vtbl = {
    .QueryInterface = getfav_qi,
    .AddRef = getfav_addref,
    .Release = getfav_release,
    .Invoke = getfav_invoke,
};

static void request_tab_favicon(WvTab *t) {
    if (!t || !t->webview15) return;
    LPWSTR uri_w = NULL;
    HRESULT hr = ICoreWebView2_15_get_FaviconUri(t->webview15, &uri_w);
    bool empty = FAILED(hr) || !uri_w || uri_w[0] == L'\0';
    if (uri_w) CoTaskMemFree(uri_w);
    t->favicon_gen++;
    if (empty) {
        if (t->has_favicon) {
            t->has_favicon = false;
            t->favicon_size = 0u;
            push_event_utf8(WV_EV_FAVICON_CHANGED, t->tab_id, 0, 0, NULL, 0);
        }
        return;
    }
    getfavHandler *gfh = (getfavHandler *)calloc(1, sizeof(getfavHandler));
    if (!gfh) return;
    gfh->iface.lpVtbl = &g_getfav_vtbl;
    gfh->ref = 1;
    gfh->tab_id = t->tab_id;
    gfh->gen = t->favicon_gen;
    (void)ICoreWebView2_15_GetFavicon(t->webview15, COREWEBVIEW2_FAVICON_IMAGE_FORMAT_PNG, &gfh->iface);
    getfav_release(&gfh->iface);
}

static void apply_tab_bounds(WvTab *t) {
    if (!t || !t->host_hwnd || !t->parent_hwnd) return;
    UINT dpi = GetDpiForWindow(t->parent_hwnd);
    float scale = dpi >= 48u ? ((float)dpi / 96.0f) : 1.0f;
    int px = (int)lroundf(t->x_pt * scale);
    int py = (int)lroundf(t->y_pt * scale);
    int pw = (int)lroundf(t->w_pt * scale);
    int ph = (int)lroundf(t->h_pt * scale);
    if (pw < 0) pw = 0;
    if (ph < 0) ph = 0;

    if (t->visible && pw > 0 && ph > 0) {
        MoveWindow(t->host_hwnd, px, py, pw, ph, TRUE);
        ShowWindow(t->host_hwnd, SW_SHOWNA);
        if (t->controller) {
            RECT r = { 0, 0, pw, ph };
            ICoreWebView2Controller_put_Bounds(t->controller, r);
            ICoreWebView2Controller_put_IsVisible(t->controller, TRUE);
        }
    } else {
        if (t->controller) {
            ICoreWebView2Controller_put_IsVisible(t->controller, FALSE);
        }
        ShowWindow(t->host_hwnd, SW_HIDE);
    }
}

// ---------------------------------------------------------------------------
// Generic COM boilerplate macro for pure C WebView2 event handlers
// ---------------------------------------------------------------------------
#define DEFINE_SIMPLE_COM_METHODS(PREFIX, IFACE, IID_REF) \
    typedef struct PREFIX##Handler { \
        IFACE iface; \
        LONG ref; \
        uint64_t tab_id; \
    } PREFIX##Handler; \
    static HRESULT STDMETHODCALLTYPE PREFIX##_qi(IFACE *self, REFIID riid, void **ppv) { \
        if (!ppv) return E_POINTER; \
        if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &(IID_REF))) { \
            *ppv = self; \
            IUnknown_AddRef((IUnknown *)self); \
            return S_OK; \
        } \
        *ppv = NULL; \
        return E_NOINTERFACE; \
    } \
    static ULONG STDMETHODCALLTYPE PREFIX##_addref(IFACE *self) { \
        return (ULONG)InterlockedIncrement(&((PREFIX##Handler *)self)->ref); \
    } \
    static ULONG STDMETHODCALLTYPE PREFIX##_release(IFACE *self) { \
        LONG c = InterlockedDecrement(&((PREFIX##Handler *)self)->ref); \
        if (c == 0) free(self); \
        return (ULONG)c; \
    }

// 1) WebResourceRequested
DEFINE_SIMPLE_COM_METHODS(req, ICoreWebView2WebResourceRequestedEventHandler, IID_ICoreWebView2WebResourceRequestedEventHandler)

static HRESULT STDMETHODCALLTYPE req_invoke(
    ICoreWebView2WebResourceRequestedEventHandler *self,
    ICoreWebView2 *sender,
    ICoreWebView2WebResourceRequestedEventArgs *args
) {
    (void)sender;
    reqHandler *h = (reqHandler *)self;
    WvTab *t = find_tab(h->tab_id);
    if (!t || !args) return S_OK;

    ICoreWebView2WebResourceRequest *req = NULL;
    if (FAILED(ICoreWebView2WebResourceRequestedEventArgs_get_Request(args, &req)) || !req) {
        return S_OK;
    }
    LPWSTR uri_w = NULL;
    HRESULT hr = ICoreWebView2WebResourceRequest_get_Uri(req, &uri_w);
    ICoreWebView2WebResourceRequest_Release(req);
    if (FAILED(hr) || !uri_w) return S_OK;

    COREWEBVIEW2_WEB_RESOURCE_CONTEXT rctx = COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL;
    (void)ICoreWebView2WebResourceRequestedEventArgs_get_ResourceContext(args, &rctx);

    size_t req_len = 0;
    uint8_t *req_u8 = wide_to_utf8_alloc(uri_w, &req_len);
    CoTaskMemFree(uri_w);

    const uint8_t *doc_ptr = (const uint8_t *)t->doc_url_utf8;
    size_t doc_len = t->doc_url_utf8 ? strlen(t->doc_url_utf8) : 0;

    uint32_t block = aeven_shields_check_request(
        h->tab_id, req_u8, req_len, doc_ptr, doc_len, (uint32_t)rctx
    );

    if (block != 0u && g_env) {
        ICoreWebView2WebResourceResponse *resp = NULL;
        if (SUCCEEDED(ICoreWebView2Environment_CreateWebResourceResponse(
                g_env, NULL, 204, L"Blocked by Aeven Shields", L"", &resp)) && resp) {
            ICoreWebView2WebResourceRequestedEventArgs_put_Response(args, resp);
            ICoreWebView2WebResourceResponse_Release(resp);
        }
        push_event_utf8(WV_EV_BLOCKED, h->tab_id, (int64_t)rctx, 0, req_u8, req_len);
    }

    free(req_u8);
    return S_OK;
}

static ICoreWebView2WebResourceRequestedEventHandlerVtbl g_req_vtbl = {
    .QueryInterface = req_qi, .AddRef = req_addref, .Release = req_release, .Invoke = req_invoke,
};

// 2) NavigationStarting
DEFINE_SIMPLE_COM_METHODS(navstart, ICoreWebView2NavigationStartingEventHandler, IID_ICoreWebView2NavigationStartingEventHandler)

static HRESULT STDMETHODCALLTYPE navstart_invoke(
    ICoreWebView2NavigationStartingEventHandler *self,
    ICoreWebView2 *sender,
    ICoreWebView2NavigationStartingEventArgs *args
) {
    (void)sender;
    navstartHandler *h = (navstartHandler *)self;
    LPWSTR uri_w = NULL;
    if (args) (void)ICoreWebView2NavigationStartingEventArgs_get_Uri(args, &uri_w);
    WvTab *t = find_tab(h->tab_id);
    if (t && uri_w) {
        char prev_host[256];
        char next_host[256];
        bool had_prev = extract_host_utf8(t->doc_url_utf8, prev_host, sizeof(prev_host));
        update_doc_url(t, uri_w);
        bool has_next = extract_host_utf8(t->doc_url_utf8, next_host, sizeof(next_host));
        if (t->has_favicon && (!had_prev || !has_next || strcmp(prev_host, next_host) != 0)) {
            t->favicon_gen++;
            t->has_favicon = false;
            t->favicon_size = 0u;
            push_event_utf8(WV_EV_FAVICON_CHANGED, t->tab_id, 0, 0, NULL, 0);
        }
    }
    push_event_wide(WV_EV_NAV_START, h->tab_id, 0, 0, uri_w);
    if (uri_w) CoTaskMemFree(uri_w);
    return S_OK;
}

static ICoreWebView2NavigationStartingEventHandlerVtbl g_navstart_vtbl = {
    .QueryInterface = navstart_qi, .AddRef = navstart_addref, .Release = navstart_release, .Invoke = navstart_invoke,
};

// 3) NavigationCompleted
DEFINE_SIMPLE_COM_METHODS(navdone, ICoreWebView2NavigationCompletedEventHandler, IID_ICoreWebView2NavigationCompletedEventHandler)

static HRESULT STDMETHODCALLTYPE navdone_invoke(
    ICoreWebView2NavigationCompletedEventHandler *self,
    ICoreWebView2 *sender,
    ICoreWebView2NavigationCompletedEventArgs *args
) {
    navdoneHandler *h = (navdoneHandler *)self;
    BOOL ok = FALSE;
    if (args) (void)ICoreWebView2NavigationCompletedEventArgs_get_IsSuccess(args, &ok);
    LPWSTR src_w = NULL;
    if (sender) (void)ICoreWebView2_get_Source(sender, &src_w);
    WvTab *t = find_tab(h->tab_id);
    if (t && src_w) update_doc_url(t, src_w);
    push_event_wide(WV_EV_NAV_DONE, h->tab_id, ok ? 1 : 0, 0, src_w);
    if (t && t->webview8) {
        BOOL playing = FALSE;
        if (SUCCEEDED(ICoreWebView2_8_get_IsDocumentPlayingAudio(t->webview8, &playing))) {
            bool now = (playing != FALSE);
            if (now != t->last_audible) {
                t->last_audible = now;
                push_event_utf8(WV_EV_AUDIO_CHANGED, t->tab_id, now ? 1 : 0, 0, NULL, 0);
            }
        }
        BOOL muted = FALSE;
        if (SUCCEEDED(ICoreWebView2_8_get_IsMuted(t->webview8, &muted))) {
            bool now_m = (muted != FALSE);
            if (now_m != t->last_muted) {
                t->last_muted = now_m;
                push_event_utf8(WV_EV_MUTED_CHANGED, t->tab_id, now_m ? 1 : 0, 0, NULL, 0);
            }
        }
    }
    if (ok && t && !t->has_favicon && t->webview15) {
        request_tab_favicon(t);
    }
    if (src_w) CoTaskMemFree(src_w);
    return S_OK;
}

static ICoreWebView2NavigationCompletedEventHandlerVtbl g_navdone_vtbl = {
    .QueryInterface = navdone_qi, .AddRef = navdone_addref, .Release = navdone_release, .Invoke = navdone_invoke,
};

// 4) SourceChanged
DEFINE_SIMPLE_COM_METHODS(srcchg, ICoreWebView2SourceChangedEventHandler, IID_ICoreWebView2SourceChangedEventHandler)

static HRESULT STDMETHODCALLTYPE srcchg_invoke(
    ICoreWebView2SourceChangedEventHandler *self,
    ICoreWebView2 *sender,
    ICoreWebView2SourceChangedEventArgs *args
) {
    (void)args;
    srcchgHandler *h = (srcchgHandler *)self;
    LPWSTR src_w = NULL;
    if (sender) (void)ICoreWebView2_get_Source(sender, &src_w);
    WvTab *t = find_tab(h->tab_id);
    if (t && src_w) update_doc_url(t, src_w);
    push_event_wide(WV_EV_SOURCE_CHANGED, h->tab_id, 0, 0, src_w);
    if (src_w) CoTaskMemFree(src_w);
    return S_OK;
}

static ICoreWebView2SourceChangedEventHandlerVtbl g_srcchg_vtbl = {
    .QueryInterface = srcchg_qi, .AddRef = srcchg_addref, .Release = srcchg_release, .Invoke = srcchg_invoke,
};

// 5) DocumentTitleChanged
DEFINE_SIMPLE_COM_METHODS(titlechg, ICoreWebView2DocumentTitleChangedEventHandler, IID_ICoreWebView2DocumentTitleChangedEventHandler)

static HRESULT STDMETHODCALLTYPE titlechg_invoke(
    ICoreWebView2DocumentTitleChangedEventHandler *self,
    ICoreWebView2 *sender,
    IUnknown *args
) {
    (void)args;
    titlechgHandler *h = (titlechgHandler *)self;
    LPWSTR title_w = NULL;
    if (sender) (void)ICoreWebView2_get_DocumentTitle(sender, &title_w);
    push_event_wide(WV_EV_TITLE_CHANGED, h->tab_id, 0, 0, title_w);
    if (title_w) CoTaskMemFree(title_w);
    return S_OK;
}

static ICoreWebView2DocumentTitleChangedEventHandlerVtbl g_titlechg_vtbl = {
    .QueryInterface = titlechg_qi, .AddRef = titlechg_addref, .Release = titlechg_release, .Invoke = titlechg_invoke,
};

// 6) HistoryChanged
DEFINE_SIMPLE_COM_METHODS(histchg, ICoreWebView2HistoryChangedEventHandler, IID_ICoreWebView2HistoryChangedEventHandler)

static HRESULT STDMETHODCALLTYPE histchg_invoke(
    ICoreWebView2HistoryChangedEventHandler *self,
    ICoreWebView2 *sender,
    IUnknown *args
) {
    (void)args;
    histchgHandler *h = (histchgHandler *)self;
    BOOL can_back = FALSE, can_fwd = FALSE;
    if (sender) {
        (void)ICoreWebView2_get_CanGoBack(sender, &can_back);
        (void)ICoreWebView2_get_CanGoForward(sender, &can_fwd);
    }
    push_event_utf8(WV_EV_HISTORY_CHANGED, h->tab_id, can_back ? 1 : 0, can_fwd ? 1uLL : 0uLL, NULL, 0);
    return S_OK;
}

static ICoreWebView2HistoryChangedEventHandlerVtbl g_histchg_vtbl = {
    .QueryInterface = histchg_qi, .AddRef = histchg_addref, .Release = histchg_release, .Invoke = histchg_invoke,
};

// 7) NewWindowRequested (open in new Aeven tab)
DEFINE_SIMPLE_COM_METHODS(newwin, ICoreWebView2NewWindowRequestedEventHandler, IID_ICoreWebView2NewWindowRequestedEventHandler)

static HRESULT STDMETHODCALLTYPE newwin_invoke(
    ICoreWebView2NewWindowRequestedEventHandler *self,
    ICoreWebView2 *sender,
    ICoreWebView2NewWindowRequestedEventArgs *args
) {
    (void)sender;
    newwinHandler *h = (newwinHandler *)self;
    if (!args) return S_OK;
    LPWSTR uri_w = NULL;
    (void)ICoreWebView2NewWindowRequestedEventArgs_get_Uri(args, &uri_w);
    (void)ICoreWebView2NewWindowRequestedEventArgs_put_Handled(args, TRUE);
    if (uri_w && uri_w[0] != L'\0') {
        push_event_wide(WV_EV_NEW_WINDOW, h->tab_id, 0, 0, uri_w);
    }
    if (uri_w) CoTaskMemFree(uri_w);
    return S_OK;
}

static ICoreWebView2NewWindowRequestedEventHandlerVtbl g_newwin_vtbl = {
    .QueryInterface = newwin_qi, .AddRef = newwin_addref, .Release = newwin_release, .Invoke = newwin_invoke,
};

// 8) IsDocumentPlayingAudioChanged (ICoreWebView2_8)
DEFINE_SIMPLE_COM_METHODS(audio, ICoreWebView2IsDocumentPlayingAudioChangedEventHandler, IID_ICoreWebView2IsDocumentPlayingAudioChangedEventHandler)

static HRESULT STDMETHODCALLTYPE audio_invoke(
    ICoreWebView2IsDocumentPlayingAudioChangedEventHandler *self,
    ICoreWebView2 *sender,
    IUnknown *args
) {
    (void)args;
    audioHandler *h = (audioHandler *)self;
    WvTab *t = find_tab(h->tab_id);
    BOOL playing = FALSE;
    if (t && t->webview8) {
        (void)ICoreWebView2_8_get_IsDocumentPlayingAudio(t->webview8, &playing);
    } else if (sender) {
        ICoreWebView2_8 *w8 = NULL;
        if (SUCCEEDED(ICoreWebView2_QueryInterface(sender, &IID_ICoreWebView2_8, (void **)&w8)) && w8) {
            (void)ICoreWebView2_8_get_IsDocumentPlayingAudio(w8, &playing);
            ICoreWebView2_8_Release(w8);
        }
    }
    if (t) {
        t->last_audible = (playing != FALSE);
    }
    push_event_utf8(WV_EV_AUDIO_CHANGED, h->tab_id, playing ? 1 : 0, 0, NULL, 0);
    return S_OK;
}

static ICoreWebView2IsDocumentPlayingAudioChangedEventHandlerVtbl g_audio_vtbl = {
    .QueryInterface = audio_qi, .AddRef = audio_addref, .Release = audio_release, .Invoke = audio_invoke,
};

// 8a) IsMutedChanged (ICoreWebView2_8)
DEFINE_SIMPLE_COM_METHODS(muted, ICoreWebView2IsMutedChangedEventHandler, IID_ICoreWebView2IsMutedChangedEventHandler)

static HRESULT STDMETHODCALLTYPE muted_invoke(
    ICoreWebView2IsMutedChangedEventHandler *self,
    ICoreWebView2 *sender,
    IUnknown *args
) {
    (void)args;
    mutedHandler *h = (mutedHandler *)self;
    WvTab *t = find_tab(h->tab_id);
    BOOL is_muted = FALSE;
    if (t && t->webview8) {
        (void)ICoreWebView2_8_get_IsMuted(t->webview8, &is_muted);
    } else if (sender) {
        ICoreWebView2_8 *w8 = NULL;
        if (SUCCEEDED(ICoreWebView2_QueryInterface(sender, &IID_ICoreWebView2_8, (void **)&w8)) && w8) {
            (void)ICoreWebView2_8_get_IsMuted(w8, &is_muted);
            ICoreWebView2_8_Release(w8);
        }
    }
    if (t) {
        t->last_muted = (is_muted != FALSE);
    }
    push_event_utf8(WV_EV_MUTED_CHANGED, h->tab_id, is_muted ? 1 : 0, 0, NULL, 0);
    return S_OK;
}

static ICoreWebView2IsMutedChangedEventHandlerVtbl g_muted_vtbl = {
    .QueryInterface = muted_qi, .AddRef = muted_addref, .Release = muted_release, .Invoke = muted_invoke,
};

// 8a2) ZoomFactorChanged (ICoreWebView2Controller)
DEFINE_SIMPLE_COM_METHODS(zoom, ICoreWebView2ZoomFactorChangedEventHandler, IID_ICoreWebView2ZoomFactorChangedEventHandler)

static HRESULT STDMETHODCALLTYPE zoom_invoke(
    ICoreWebView2ZoomFactorChangedEventHandler *self,
    ICoreWebView2Controller *sender,
    IUnknown *args
) {
    (void)args;
    zoomHandler *h = (zoomHandler *)self;
    double zf = 1.0;
    if (sender) {
        (void)ICoreWebView2Controller_get_ZoomFactor(sender, &zf);
    }
    int64_t pct = (int64_t)llround(zf * 100.0);
    push_event_utf8(WV_EV_ZOOM_CHANGED, h->tab_id, pct, 0, NULL, 0);
    return S_OK;
}

static ICoreWebView2ZoomFactorChangedEventHandlerVtbl g_zoom_vtbl = {
    .QueryInterface = zoom_qi, .AddRef = zoom_addref, .Release = zoom_release, .Invoke = zoom_invoke,
};

// 8a3) Downloads (ICoreWebView2_4 + ICoreWebView2DownloadOperation)
DEFINE_SIMPLE_COM_METHODS(dlbytes, ICoreWebView2BytesReceivedChangedEventHandler, IID_ICoreWebView2BytesReceivedChangedEventHandler)

static HRESULT STDMETHODCALLTYPE dlbytes_invoke(
    ICoreWebView2BytesReceivedChangedEventHandler *self,
    ICoreWebView2DownloadOperation *sender,
    IUnknown *args
) {
    (void)args;
    dlbytesHandler *h = (dlbytesHandler *)self;
    INT64 received = 0;
    INT64 total = 0;
    if (sender) {
        (void)ICoreWebView2DownloadOperation_get_BytesReceived(sender, &received);
        (void)ICoreWebView2DownloadOperation_get_TotalBytesToReceive(sender, &total);
    }
    push_event_utf8(WV_EV_DOWNLOAD_PROGRESS, h->tab_id, (int64_t)received, (uint64_t)total, NULL, 0);
    return S_OK;
}

static ICoreWebView2BytesReceivedChangedEventHandlerVtbl g_dlbytes_vtbl = {
    .QueryInterface = dlbytes_qi, .AddRef = dlbytes_addref, .Release = dlbytes_release, .Invoke = dlbytes_invoke,
};

DEFINE_SIMPLE_COM_METHODS(dlstate, ICoreWebView2StateChangedEventHandler, IID_ICoreWebView2StateChangedEventHandler)

static HRESULT STDMETHODCALLTYPE dlstate_invoke(
    ICoreWebView2StateChangedEventHandler *self,
    ICoreWebView2DownloadOperation *sender,
    IUnknown *args
) {
    (void)args;
    dlstateHandler *h = (dlstateHandler *)self;
    COREWEBVIEW2_DOWNLOAD_STATE st = COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS;
    INT64 received = 0;
    int64_t ev_state = 0;
    if (sender) {
        (void)ICoreWebView2DownloadOperation_get_State(sender, &st);
        (void)ICoreWebView2DownloadOperation_get_BytesReceived(sender, &received);
        ev_state = (int64_t)st;
        if (st == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED) {
            COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON reason = COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NONE;
            if (SUCCEEDED(ICoreWebView2DownloadOperation_get_InterruptReason(sender, &reason)) &&
                reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_CANCELED) {
                ev_state = 3;
            }
        }
    }
    push_event_utf8(WV_EV_DOWNLOAD_STATE, h->tab_id, ev_state, (uint64_t)received, NULL, 0);
    if (st != COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS) {
        WvDownload *d = find_download(h->tab_id);
        if (d) release_download_slot(d);
    }
    return S_OK;
}

static ICoreWebView2StateChangedEventHandlerVtbl g_dlstate_vtbl = {
    .QueryInterface = dlstate_qi, .AddRef = dlstate_addref, .Release = dlstate_release, .Invoke = dlstate_invoke,
};

DEFINE_SIMPLE_COM_METHODS(dlstart, ICoreWebView2DownloadStartingEventHandler, IID_ICoreWebView2DownloadStartingEventHandler)

static HRESULT STDMETHODCALLTYPE dlstart_invoke(
    ICoreWebView2DownloadStartingEventHandler *self,
    ICoreWebView2 *sender,
    ICoreWebView2DownloadStartingEventArgs *args
) {
    (void)sender;
    dlstartHandler *h = (dlstartHandler *)self;
    if (!args) return S_OK;

    (void)ICoreWebView2DownloadStartingEventArgs_put_Handled(args, TRUE);

    ICoreWebView2DownloadOperation *op = NULL;
    if (FAILED(ICoreWebView2DownloadStartingEventArgs_get_DownloadOperation(args, &op)) || !op) {
        return S_OK;
    }

    WvDownload *slot = NULL;
    for (uint32_t i = 0; i < MAX_WV_DOWNLOADS; i++) {
        if (!g_downloads[i].used) {
            slot = &g_downloads[i];
            break;
        }
    }
    if (!slot) {
        ICoreWebView2DownloadOperation_Release(op);
        return S_OK;
    }

    uint64_t native_id = g_next_download_id++;
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->native_id = native_id;
    slot->tab_id = h->tab_id;
    ICoreWebView2DownloadOperation_AddRef(op);
    slot->op = op;

    dlbytesHandler *bh = (dlbytesHandler *)calloc(1, sizeof(dlbytesHandler));
    if (bh) {
        bh->iface.lpVtbl = &g_dlbytes_vtbl;
        bh->ref = 1;
        bh->tab_id = native_id;
        (void)ICoreWebView2DownloadOperation_add_BytesReceivedChanged(op, &bh->iface, &slot->tok_bytes);
        dlbytes_release(&bh->iface);
    }

    dlstateHandler *sh = (dlstateHandler *)calloc(1, sizeof(dlstateHandler));
    if (sh) {
        sh->iface.lpVtbl = &g_dlstate_vtbl;
        sh->ref = 1;
        sh->tab_id = native_id;
        (void)ICoreWebView2DownloadOperation_add_StateChanged(op, &sh->iface, &slot->tok_state);
        dlstate_release(&sh->iface);
    }

    LPWSTR uri_w = NULL;
    LPWSTR path_w = NULL;
    INT64 total_bytes = 0;
    (void)ICoreWebView2DownloadOperation_get_Uri(op, &uri_w);
    (void)ICoreWebView2DownloadStartingEventArgs_get_ResultFilePath(args, &path_w);
    if (!path_w || path_w[0] == L'\0') {
        if (path_w) { CoTaskMemFree(path_w); path_w = NULL; }
        (void)ICoreWebView2DownloadOperation_get_ResultFilePath(op, &path_w);
    }
    (void)ICoreWebView2DownloadOperation_get_TotalBytesToReceive(op, &total_bytes);

    size_t u_len = 0, p_len = 0;
    uint8_t *u_u8 = wide_to_utf8_alloc(uri_w, &u_len);
    uint8_t *p_u8 = wide_to_utf8_alloc(path_w, &p_len);
    if (uri_w) CoTaskMemFree(uri_w);
    if (path_w) CoTaskMemFree(path_w);

    size_t comb_len = u_len + 1u + p_len;
    uint8_t *comb = (uint8_t *)malloc(comb_len);
    if (comb) {
        if (u_u8 && u_len > 0) memcpy(comb, u_u8, u_len);
        comb[u_len] = (uint8_t)'\n';
        if (p_u8 && p_len > 0) memcpy(comb + u_len + 1u, p_u8, p_len);
        push_event_utf8(WV_EV_DOWNLOAD_STARTED, h->tab_id, (int64_t)total_bytes, native_id, comb, comb_len);
        free(comb);
    } else {
        push_event_utf8(WV_EV_DOWNLOAD_STARTED, h->tab_id, (int64_t)total_bytes, native_id, NULL, 0);
    }
    free(u_u8);
    free(p_u8);

    ICoreWebView2DownloadOperation_Release(op);
    return S_OK;
}

static ICoreWebView2DownloadStartingEventHandlerVtbl g_dlstart_vtbl = {
    .QueryInterface = dlstart_qi, .AddRef = dlstart_addref, .Release = dlstart_release, .Invoke = dlstart_invoke,
};

// 8b) FaviconChanged (ICoreWebView2_15)
DEFINE_SIMPLE_COM_METHODS(favchg, ICoreWebView2FaviconChangedEventHandler, IID_ICoreWebView2FaviconChangedEventHandler)

static HRESULT STDMETHODCALLTYPE favchg_invoke(
    ICoreWebView2FaviconChangedEventHandler *self,
    ICoreWebView2 *sender,
    IUnknown *args
) {
    (void)sender;
    (void)args;
    favchgHandler *h = (favchgHandler *)self;
    WvTab *t = find_tab(h->tab_id);
    if (t) request_tab_favicon(t);
    return S_OK;
}

static ICoreWebView2FaviconChangedEventHandlerVtbl g_favchg_vtbl = {
    .QueryInterface = favchg_qi, .AddRef = favchg_addref, .Release = favchg_release, .Invoke = favchg_invoke,
};

// 9) AcceleratorKeyPressed (forward browser shortcuts even when WebView2 has focus)
DEFINE_SIMPLE_COM_METHODS(accel, ICoreWebView2AcceleratorKeyPressedEventHandler, IID_ICoreWebView2AcceleratorKeyPressedEventHandler)

static HRESULT STDMETHODCALLTYPE accel_invoke(
    ICoreWebView2AcceleratorKeyPressedEventHandler *self,
    ICoreWebView2Controller *sender,
    ICoreWebView2AcceleratorKeyPressedEventArgs *args
) {
    (void)sender;
    accelHandler *h = (accelHandler *)self;
    if (!args) return S_OK;
    COREWEBVIEW2_KEY_EVENT_KIND kind = COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN;
    (void)ICoreWebView2AcceleratorKeyPressedEventArgs_get_KeyEventKind(args, &kind);
    if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) {
        return S_OK;
    }
    UINT vk = 0;
    (void)ICoreWebView2AcceleratorKeyPressedEventArgs_get_VirtualKey(args, &vk);
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;

    int action = 0;
    if (ctrl && shift && !alt && vk == 'T') action = WV_ACCEL_REOPEN_TAB;
    else if (ctrl && !alt && !shift && vk == 'T') action = WV_ACCEL_NEW_TAB;
    else if (ctrl && !alt && !shift && vk == 'W') action = WV_ACCEL_CLOSE_TAB;
    else if (ctrl && !alt && !shift && vk == 'L') action = WV_ACCEL_FOCUS_OMNIBOX;
    else if (alt && !ctrl && !shift && vk == 'D') action = WV_ACCEL_FOCUS_OMNIBOX;
    else if ((ctrl && !alt && !shift && vk == 'R') || (!ctrl && !alt && vk == VK_F5)) action = WV_ACCEL_RELOAD;
    else if (ctrl && shift && !alt && vk == 'N') action = WV_ACCEL_NEW_PRIVATE;
    else if (ctrl && !alt && !shift && vk == 'N') action = WV_ACCEL_NEW_WINDOW;
    else if (ctrl && !alt && !shift && vk == 'P') action = WV_ACCEL_PRINT;
    else if (ctrl && shift && !alt && vk == 'B') action = WV_ACCEL_TOGGLE_BOOKMARKS_BAR;
    else if (ctrl && !alt && !shift && vk == 'B') action = WV_ACCEL_TOGGLE_SIDEBAR;
    else if (ctrl && !alt && !shift && vk == 'D') action = WV_ACCEL_BOOKMARK;
    else if (ctrl && !alt && !shift && vk == 'F') action = WV_ACCEL_FIND;
    else if (ctrl && !alt && (vk == VK_OEM_PLUS || vk == VK_ADD)) action = WV_ACCEL_ZOOM_IN;
    else if (ctrl && !alt && (vk == VK_OEM_MINUS || vk == VK_SUBTRACT)) action = WV_ACCEL_ZOOM_OUT;
    else if (ctrl && !alt && !shift && (vk == '0' || vk == VK_NUMPAD0)) action = WV_ACCEL_ZOOM_RESET;
    else if (ctrl && !alt && !shift && vk == 'M') action = WV_ACCEL_TOGGLE_MUTE;
    else if (ctrl && !alt && !shift && vk == 'J') action = WV_ACCEL_TOGGLE_DOWNLOADS;
    else if (ctrl && !alt && !shift && vk == VK_TAB) action = WV_ACCEL_NEXT_TAB;
    else if (ctrl && shift && !alt && vk == VK_TAB) action = WV_ACCEL_PREV_TAB;
    else if (alt && !ctrl && !shift && vk == VK_LEFT) action = WV_ACCEL_BACK;
    else if (alt && !ctrl && !shift && vk == VK_RIGHT) action = WV_ACCEL_FORWARD;
    else if (!ctrl && !alt && !shift && vk == VK_F12) action = WV_ACCEL_DEVTOOLS;
    else if (!ctrl && !alt && !shift && vk == VK_ESCAPE) action = WV_ACCEL_ESCAPE;

    if (action != 0) {
        if (action != WV_ACCEL_ESCAPE) {
            (void)ICoreWebView2AcceleratorKeyPressedEventArgs_put_Handled(args, TRUE);
        }
        push_event_utf8(WV_EV_ACCELERATOR, h->tab_id, (int64_t)action, 0, NULL, 0);
    }
    return S_OK;
}

static ICoreWebView2AcceleratorKeyPressedEventHandlerVtbl g_accel_vtbl = {
    .QueryInterface = accel_qi, .AddRef = accel_addref, .Release = accel_release, .Invoke = accel_invoke,
};

// 10) AddScriptToExecuteOnDocumentCreatedCompletedHandler
DEFINE_SIMPLE_COM_METHODS(addscr, ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler, IID_ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler)

static HRESULT STDMETHODCALLTYPE addscr_invoke(
    ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler *self,
    HRESULT err,
    LPCWSTR id
) {
    addscrHandler *h = (addscrHandler *)self;
    if (SUCCEEDED(err) && id && id[0] != L'\0') {
        WvTab *t = find_tab(h->tab_id);
        if (t) {
            free(t->doc_script_id);
            size_t len = wcslen(id);
            t->doc_script_id = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
            if (t->doc_script_id) memcpy(t->doc_script_id, id, (len + 1) * sizeof(wchar_t));
        }
    }
    return S_OK;
}

static ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandlerVtbl g_addscr_vtbl = {
    .QueryInterface = addscr_qi, .AddRef = addscr_addref, .Release = addscr_release, .Invoke = addscr_invoke,
};

static void apply_tab_script(WvTab *t, PCWSTR js_w) {
    if (!t || !t->webview) return;
    if (t->doc_script_id && t->doc_script_id[0] != L'\0') {
        (void)ICoreWebView2_RemoveScriptToExecuteOnDocumentCreated(t->webview, t->doc_script_id);
        free(t->doc_script_id);
        t->doc_script_id = NULL;
    }
    if (!js_w || js_w[0] == L'\0') return;
    addscrHandler *sh = (addscrHandler *)calloc(1, sizeof(addscrHandler));
    if (sh) {
        sh->iface.lpVtbl = &g_addscr_vtbl;
        sh->ref = 1;
        sh->tab_id = t->tab_id;
        (void)ICoreWebView2_AddScriptToExecuteOnDocumentCreated(t->webview, js_w, &sh->iface);
        addscr_release(&sh->iface);
    }
    (void)ICoreWebView2_ExecuteScript(t->webview, js_w, NULL);
}

// 11) ControllerCompleted handler
DEFINE_SIMPLE_COM_METHODS(ctrl, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)

static HRESULT STDMETHODCALLTYPE ctrl_invoke(
    ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *self,
    HRESULT err,
    ICoreWebView2Controller *ctrl
) {
    ctrlHandler *h = (ctrlHandler *)self;
    WvTab *t = find_tab(h->tab_id);
    if (!t || !t->host_hwnd) {
        if (ctrl) {
            (void)ICoreWebView2Controller_Close(ctrl);
        }
        return S_OK;
    }
    if (FAILED(err) || !ctrl) {
        push_event_utf8(WV_EV_ERROR, h->tab_id, (int64_t)err, 2, (const uint8_t *)"controller_failed", 17);
        return S_OK;
    }

    ICoreWebView2Controller_AddRef(ctrl);
    t->controller = ctrl;

    // Register AcceleratorKeyPressed on controller
    accelHandler *ah = (accelHandler *)calloc(1, sizeof(accelHandler));
    if (ah) {
        ah->iface.lpVtbl = &g_accel_vtbl;
        ah->ref = 1;
        ah->tab_id = t->tab_id;
        (void)ICoreWebView2Controller_add_AcceleratorKeyPressed(ctrl, &ah->iface, &t->tok_accel);
        accel_release(&ah->iface);
    }

    // Register ZoomFactorChanged on controller
    zoomHandler *zh = (zoomHandler *)calloc(1, sizeof(zoomHandler));
    if (zh) {
        zh->iface.lpVtbl = &g_zoom_vtbl;
        zh->ref = 1;
        zh->tab_id = t->tab_id;
        (void)ICoreWebView2Controller_add_ZoomFactorChanged(ctrl, &zh->iface, &t->tok_zoom);
        zoom_release(&zh->iface);
    }

    ICoreWebView2 *wv = NULL;
    if (SUCCEEDED(ICoreWebView2Controller_get_CoreWebView2(ctrl, &wv)) && wv) {
        t->webview = wv;

        // WebResourceRequested
        (void)ICoreWebView2_AddWebResourceRequestedFilter(wv, L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        reqHandler *rh = (reqHandler *)calloc(1, sizeof(reqHandler));
        if (rh) {
            rh->iface.lpVtbl = &g_req_vtbl; rh->ref = 1; rh->tab_id = t->tab_id;
            (void)ICoreWebView2_add_WebResourceRequested(wv, &rh->iface, &t->tok_req);
            req_release(&rh->iface);
        }

        // NavigationStarting
        navstartHandler *ns = (navstartHandler *)calloc(1, sizeof(navstartHandler));
        if (ns) {
            ns->iface.lpVtbl = &g_navstart_vtbl; ns->ref = 1; ns->tab_id = t->tab_id;
            (void)ICoreWebView2_add_NavigationStarting(wv, &ns->iface, &t->tok_nav_start);
            navstart_release(&ns->iface);
        }

        // NavigationCompleted
        navdoneHandler *nd = (navdoneHandler *)calloc(1, sizeof(navdoneHandler));
        if (nd) {
            nd->iface.lpVtbl = &g_navdone_vtbl; nd->ref = 1; nd->tab_id = t->tab_id;
            (void)ICoreWebView2_add_NavigationCompleted(wv, &nd->iface, &t->tok_nav_done);
            navdone_release(&nd->iface);
        }

        // SourceChanged
        srcchgHandler *sc = (srcchgHandler *)calloc(1, sizeof(srcchgHandler));
        if (sc) {
            sc->iface.lpVtbl = &g_srcchg_vtbl; sc->ref = 1; sc->tab_id = t->tab_id;
            (void)ICoreWebView2_add_SourceChanged(wv, &sc->iface, &t->tok_source);
            srcchg_release(&sc->iface);
        }

        // DocumentTitleChanged
        titlechgHandler *tc = (titlechgHandler *)calloc(1, sizeof(titlechgHandler));
        if (tc) {
            tc->iface.lpVtbl = &g_titlechg_vtbl; tc->ref = 1; tc->tab_id = t->tab_id;
            (void)ICoreWebView2_add_DocumentTitleChanged(wv, &tc->iface, &t->tok_title);
            titlechg_release(&tc->iface);
        }

        // HistoryChanged
        histchgHandler *hc = (histchgHandler *)calloc(1, sizeof(histchgHandler));
        if (hc) {
            hc->iface.lpVtbl = &g_histchg_vtbl; hc->ref = 1; hc->tab_id = t->tab_id;
            (void)ICoreWebView2_add_HistoryChanged(wv, &hc->iface, &t->tok_history);
            histchg_release(&hc->iface);
        }

        // NewWindowRequested
        newwinHandler *nw = (newwinHandler *)calloc(1, sizeof(newwinHandler));
        if (nw) {
            nw->iface.lpVtbl = &g_newwin_vtbl; nw->ref = 1; nw->tab_id = t->tab_id;
            (void)ICoreWebView2_add_NewWindowRequested(wv, &nw->iface, &t->tok_newwin);
            newwin_release(&nw->iface);
        }

        // DownloadStarting (ICoreWebView2_4)
        ICoreWebView2_4 *w4 = NULL;
        if (SUCCEEDED(ICoreWebView2_QueryInterface(wv, &IID_ICoreWebView2_4, (void **)&w4)) && w4) {
            t->webview4 = w4;
            dlstartHandler *ds = (dlstartHandler *)calloc(1, sizeof(dlstartHandler));
            if (ds) {
                ds->iface.lpVtbl = &g_dlstart_vtbl; ds->ref = 1; ds->tab_id = t->tab_id;
                (void)ICoreWebView2_4_add_DownloadStarting(w4, &ds->iface, &t->tok_download);
                dlstart_release(&ds->iface);
            }
        }

        // IsDocumentPlayingAudioChanged & IsMutedChanged (ICoreWebView2_8)
        ICoreWebView2_8 *w8 = NULL;
        if (SUCCEEDED(ICoreWebView2_QueryInterface(wv, &IID_ICoreWebView2_8, (void **)&w8)) && w8) {
            t->webview8 = w8;
            audioHandler *au = (audioHandler *)calloc(1, sizeof(audioHandler));
            if (au) {
                au->iface.lpVtbl = &g_audio_vtbl; au->ref = 1; au->tab_id = t->tab_id;
                (void)ICoreWebView2_8_add_IsDocumentPlayingAudioChanged(w8, &au->iface, &t->tok_audio);
                audio_release(&au->iface);
            }
            mutedHandler *mu = (mutedHandler *)calloc(1, sizeof(mutedHandler));
            if (mu) {
                mu->iface.lpVtbl = &g_muted_vtbl; mu->ref = 1; mu->tab_id = t->tab_id;
                (void)ICoreWebView2_8_add_IsMutedChanged(w8, &mu->iface, &t->tok_muted);
                muted_release(&mu->iface);
            }
        }

        // FaviconChanged (ICoreWebView2_15)
        ICoreWebView2_15 *w15 = NULL;
        if (SUCCEEDED(ICoreWebView2_QueryInterface(wv, &IID_ICoreWebView2_15, (void **)&w15)) && w15) {
            t->webview15 = w15;
            favchgHandler *fc = (favchgHandler *)calloc(1, sizeof(favchgHandler));
            if (fc) {
                fc->iface.lpVtbl = &g_favchg_vtbl; fc->ref = 1; fc->tab_id = t->tab_id;
                (void)ICoreWebView2_15_add_FaviconChanged(w15, &fc->iface, &t->tok_favicon);
                favchg_release(&fc->iface);
            }
        }

        t->ready = true;
        apply_tab_bounds(t);

        if (t->has_pending_muted && t->webview8) {
            (void)ICoreWebView2_8_put_IsMuted(t->webview8, t->pending_muted ? TRUE : FALSE);
            t->has_pending_muted = false;
        }
        if (t->pending_zoom_pct >= 25u && t->controller) {
            (void)ICoreWebView2Controller_put_ZoomFactor(t->controller, (double)t->pending_zoom_pct / 100.0);
            t->pending_zoom_pct = 0u;
        }

        if (t->pending_script && t->pending_script[0] != L'\0') {
            apply_tab_script(t, t->pending_script);
            free(t->pending_script);
            t->pending_script = NULL;
        }

        if (t->pending_url_or_html && t->pending_url_or_html[0] != L'\0') {
            if (t->pending_is_html) {
                (void)ICoreWebView2_NavigateToString(wv, t->pending_url_or_html);
            } else {
                (void)ICoreWebView2_Navigate(wv, t->pending_url_or_html);
            }
            free(t->pending_url_or_html);
            t->pending_url_or_html = NULL;
        }
        push_event_utf8(WV_EV_TAB_READY, t->tab_id, 1, 0, NULL, 0);
    }
    return S_OK;
}

static ICoreWebView2CreateCoreWebView2ControllerCompletedHandlerVtbl g_ctrl_vtbl = {
    .QueryInterface = ctrl_qi, .AddRef = ctrl_addref, .Release = ctrl_release, .Invoke = ctrl_invoke,
};

static void start_controller_for_tab(WvTab *t) {
    if (!g_env || !t || !t->host_hwnd) return;
    t->pending_create = false;
    ctrlHandler *ch = (ctrlHandler *)calloc(1, sizeof(ctrlHandler));
    if (!ch) return;
    ch->iface.lpVtbl = &g_ctrl_vtbl;
    ch->ref = 1;
    ch->tab_id = t->tab_id;

    HRESULT hr = E_FAIL;
    if (t->in_private) {
        ICoreWebView2Environment10 *env10 = NULL;
        if (SUCCEEDED(ICoreWebView2Environment_QueryInterface(g_env, &IID_ICoreWebView2Environment10, (void **)&env10)) && env10) {
            ICoreWebView2ControllerOptions *opts = NULL;
            if (SUCCEEDED(ICoreWebView2Environment10_CreateCoreWebView2ControllerOptions(env10, &opts)) && opts) {
                hr = ICoreWebView2ControllerOptions_put_IsInPrivateModeEnabled(opts, TRUE);
                if (SUCCEEDED(hr)) {
                    hr = ICoreWebView2Environment10_CreateCoreWebView2ControllerWithOptions(env10, t->host_hwnd, opts, &ch->iface);
                }
                ICoreWebView2ControllerOptions_Release(opts);
            }
            ICoreWebView2Environment10_Release(env10);
        }
        ctrl_release(&ch->iface);
        if (FAILED(hr)) {
            push_event_utf8(WV_EV_ERROR, t->tab_id, (int64_t)hr, 3, (const uint8_t *)"private_ctrl_failed", 19);
        }
        return;
    }
    hr = ICoreWebView2Environment_CreateCoreWebView2Controller(g_env, t->host_hwnd, &ch->iface);
    ctrl_release(&ch->iface);
    if (FAILED(hr)) {
        push_event_utf8(WV_EV_ERROR, t->tab_id, (int64_t)hr, 3, (const uint8_t *)"create_ctrl_call_failed", 23);
    }
}

// 12) EnvironmentCompleted handler
DEFINE_SIMPLE_COM_METHODS(env, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)

static HRESULT STDMETHODCALLTYPE env_invoke(
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *self,
    HRESULT err,
    ICoreWebView2Environment *env
) {
    (void)self;
    g_env_initializing = false;
    if (FAILED(err) || !env) {
        push_event_utf8(WV_EV_ERROR, 0, (int64_t)err, 1, (const uint8_t *)"env_failed", 10);
        return S_OK;
    }
    ICoreWebView2Environment_AddRef(env);
    g_env = env;
    push_event_utf8(WV_EV_ENV_READY, 0, 1, 0, NULL, 0);

    for (uint32_t i = 0; i < MAX_WV_TABS; i++) {
        if (g_tabs[i].used && g_tabs[i].pending_create) {
            start_controller_for_tab(&g_tabs[i]);
        }
    }
    return S_OK;
}

static ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandlerVtbl g_env_vtbl = {
    .QueryInterface = env_qi, .AddRef = env_addref, .Release = env_release, .Invoke = env_invoke,
};

// ---------------------------------------------------------------------------
// Public C API
// ---------------------------------------------------------------------------
uint32_t wv_init_env(const uint8_t *user_data_utf8, size_t user_data_len) {
    if (g_env) return 1u;
    if (g_env_initializing) return 1u;
    if (!load_wv2_loader()) {
        push_event_utf8(WV_EV_ERROR, 0, -1, 0, (const uint8_t *)"loader_dll_missing", 18);
        return 0u;
    }

    wchar_t *ud_w = (user_data_utf8 && user_data_len > 0) ? utf8_to_wide_alloc(user_data_utf8, user_data_len) : NULL;
    envHandler *eh = (envHandler *)calloc(1, sizeof(envHandler));
    if (!eh) {
        free(ud_w);
        return 0u;
    }
    eh->iface.lpVtbl = &g_env_vtbl;
    eh->ref = 1;
    g_env_initializing = true;

    HRESULT hr = g_pfn_create_env(NULL, ud_w, NULL, &eh->iface);
    env_release(&eh->iface);
    free(ud_w);
    if (FAILED(hr)) {
        g_env_initializing = false;
        push_event_utf8(WV_EV_ERROR, 0, (int64_t)hr, 0, (const uint8_t *)"create_env_call_failed", 22);
        return 0u;
    }
    return 1u;
}

uint32_t wv_is_env_ready(void) {
    return g_env != NULL ? 1u : 0u;
}

uint32_t wv_create_tab(uint64_t parent_host, uint64_t tab_id, uint32_t in_private, const uint8_t *url_utf8, size_t url_len) {
    if (tab_id == 0 || find_tab(tab_id) != NULL) return 0u;
    HWND parent = (HWND)blood_win_hwnd_for_host(parent_host);
    if (!parent || !ensure_child_class()) return 0u;
    ensure_parent_focus_hook(parent);

    WvTab *slot = NULL;
    for (uint32_t i = 0; i < MAX_WV_TABS; i++) {
        if (!g_tabs[i].used) { slot = &g_tabs[i]; break; }
    }
    if (!slot) return 0u;

    HWND child = CreateWindowExW(
        0,
        k_child_class,
        L"",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, 1, 1,
        parent,
        NULL,
        GetModuleHandleW(NULL),
        NULL
    );
    if (!child) return 0u;

    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->in_private = in_private != 0u;
    slot->tab_id = tab_id;
    slot->parent_hwnd = parent;
    slot->host_hwnd = child;
    slot->visible = false;
    if (url_utf8 && url_len > 0) {
        slot->pending_url_or_html = utf8_to_wide_alloc(url_utf8, url_len);
        slot->pending_is_html = false;
    }

    if (g_env) {
        start_controller_for_tab(slot);
    } else {
        slot->pending_create = true;
    }
    return 1u;
}

uint32_t wv_navigate(uint64_t tab_id, const uint8_t *url_utf8, size_t url_len) {
    WvTab *t = find_tab(tab_id);
    if (!t || !url_utf8 || url_len == 0) return 0u;
    wchar_t *w = utf8_to_wide_alloc(url_utf8, url_len);
    if (!w) return 0u;
    if (t->ready && t->webview) {
        HRESULT hr = ICoreWebView2_Navigate(t->webview, w);
        free(w);
        return SUCCEEDED(hr) ? 1u : 0u;
    }
    free(t->pending_url_or_html);
    t->pending_url_or_html = w;
    t->pending_is_html = false;
    return 1u;
}

uint32_t wv_navigate_html(uint64_t tab_id, const uint8_t *html_utf8, size_t html_len) {
    WvTab *t = find_tab(tab_id);
    if (!t || !html_utf8 || html_len == 0) return 0u;
    wchar_t *w = utf8_to_wide_alloc(html_utf8, html_len);
    if (!w) return 0u;
    if (t->ready && t->webview) {
        HRESULT hr = ICoreWebView2_NavigateToString(t->webview, w);
        free(w);
        return SUCCEEDED(hr) ? 1u : 0u;
    }
    free(t->pending_url_or_html);
    t->pending_url_or_html = w;
    t->pending_is_html = true;
    return 1u;
}

uint32_t wv_reload(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->webview) return 0u;
    return SUCCEEDED(ICoreWebView2_Reload(t->webview)) ? 1u : 0u;
}

uint32_t wv_stop(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->webview) return 0u;
    return SUCCEEDED(ICoreWebView2_Stop(t->webview)) ? 1u : 0u;
}

uint32_t wv_go_back(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->webview) return 0u;
    return SUCCEEDED(ICoreWebView2_GoBack(t->webview)) ? 1u : 0u;
}

uint32_t wv_go_forward(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->webview) return 0u;
    return SUCCEEDED(ICoreWebView2_GoForward(t->webview)) ? 1u : 0u;
}

uint32_t wv_open_devtools(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->webview) return 0u;
    return SUCCEEDED(ICoreWebView2_OpenDevToolsWindow(t->webview)) ? 1u : 0u;
}

uint32_t wv_focus(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->controller) return 0u;
    return SUCCEEDED(ICoreWebView2Controller_MoveFocus(t->controller, COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC)) ? 1u : 0u;
}

uint32_t wv_set_tab_script(uint64_t tab_id, const uint8_t *js_utf8, size_t js_len) {
    WvTab *t = find_tab(tab_id);
    if (!t) return 0u;
    wchar_t *w = (js_utf8 && js_len > 0) ? utf8_to_wide_alloc(js_utf8, js_len) : NULL;
    if (t->ready && t->webview) {
        apply_tab_script(t, w);
        free(w);
        return 1u;
    }
    free(t->pending_script);
    t->pending_script = w;
    return 1u;
}

uint32_t wv_set_bounds(uint64_t tab_id, float x_pt, float y_pt, float w_pt, float h_pt, uint32_t visible) {
    WvTab *t = find_tab(tab_id);
    if (!t) return 0u;
    t->x_pt = x_pt;
    t->y_pt = y_pt;
    t->w_pt = w_pt;
    t->h_pt = h_pt;
    t->visible = visible != 0u;
    apply_tab_bounds(t);
    return 1u;
}

uint32_t wv_set_muted(uint64_t tab_id, uint32_t muted) {
    WvTab *t = find_tab(tab_id);
    if (!t) return 0u;
    if (t->ready && t->webview8) {
        HRESULT hr = ICoreWebView2_8_put_IsMuted(t->webview8, muted != 0u ? TRUE : FALSE);
        return SUCCEEDED(hr) ? 1u : 0u;
    }
    t->has_pending_muted = true;
    t->pending_muted = (muted != 0u);
    return 1u;
}

uint32_t wv_set_zoom(uint64_t tab_id, uint32_t zoom_pct) {
    WvTab *t = find_tab(tab_id);
    if (!t) return 0u;
    if (zoom_pct < 25u) zoom_pct = 25u;
    if (zoom_pct > 500u) zoom_pct = 500u;
    if (t->ready && t->controller) {
        HRESULT hr = ICoreWebView2Controller_put_ZoomFactor(t->controller, (double)zoom_pct / 100.0);
        return SUCCEEDED(hr) ? 1u : 0u;
    }
    t->pending_zoom_pct = zoom_pct;
    return 1u;
}

uint32_t wv_find_in_page(uint64_t tab_id, const uint8_t *query, size_t len, uint32_t forward) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->webview || !query || len == 0) return 0u;

    // Worst case each byte expands to 6 bytes (\u00XX), plus wrapper overhead
    size_t max_esc = len * 6u;
    size_t cap = max_esc + 128u;
    char *js = (char *)malloc(cap);
    if (!js) return 0u;

    const char *prefix = "try{window.find(\"";
    size_t pos = strlen(prefix);
    memcpy(js, prefix, pos);

    for (size_t i = 0; i < len; i++) {
        uint8_t c = query[i];
        if (c == '\\') {
            js[pos++] = '\\'; js[pos++] = '\\';
        } else if (c == '"') {
            js[pos++] = '\\'; js[pos++] = '"';
        } else if (c == '\n') {
            js[pos++] = '\\'; js[pos++] = 'n';
        } else if (c == '\r') {
            js[pos++] = '\\'; js[pos++] = 'r';
        } else if (c == '\t') {
            js[pos++] = '\\'; js[pos++] = 't';
        } else if (c < 0x20u) {
            pos += (size_t)snprintf(js + pos, cap - pos, "\\u%04x", (unsigned)c);
        } else if (c == 0xE2u && i + 2u < len && query[i + 1u] == 0x80u &&
                   (query[i + 2u] == 0xA8u || query[i + 2u] == 0xA9u)) {
            pos += (size_t)snprintf(js + pos, cap - pos, "\\u202%c", query[i + 2u] == 0xA8u ? '8' : '9');
            i += 2u;
        } else {
            js[pos++] = (char)c;
        }
    }

    const char *suffix = forward != 0u
        ? "\",false,false,true,false,false,false);}catch(e){}"
        : "\",false,true,true,false,false,false);}catch(e){}";
    size_t slen = strlen(suffix);
    memcpy(js + pos, suffix, slen);
    pos += slen;

    wchar_t *js_w = utf8_to_wide_alloc((const uint8_t *)js, pos);
    free(js);
    if (!js_w) return 0u;

    HRESULT hr = ICoreWebView2_ExecuteScript(t->webview, js_w, NULL);
    free(js_w);
    return SUCCEEDED(hr) ? 1u : 0u;
}

uint32_t wv_find_clear(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->webview) return 0u;
    HRESULT hr = ICoreWebView2_ExecuteScript(
        t->webview,
        L"try{window.getSelection().removeAllRanges();}catch(e){}",
        NULL
    );
    return SUCCEEDED(hr) ? 1u : 0u;
}

uint32_t wv_print_page(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->webview) return 0u;
    HRESULT hr = ICoreWebView2_ExecuteScript(
        t->webview,
        L"try{window.print();}catch(e){}",
        NULL
    );
    return SUCCEEDED(hr) ? 1u : 0u;
}

uint32_t wv_download_cancel(uint64_t native_id) {
    WvDownload *d = find_download(native_id);
    if (!d || !d->op) return 0u;
    HRESULT hr = ICoreWebView2DownloadOperation_Cancel(d->op);
    return SUCCEEDED(hr) ? 1u : 0u;
}

uint32_t wv_open_file_path(const uint8_t *path, size_t len, uint32_t reveal_in_folder) {
    if (!path || len == 0) return 0u;
    wchar_t *wpath = utf8_to_wide_alloc(path, len);
    if (!wpath) return 0u;

    HINSTANCE res = NULL;
    if (reveal_in_folder != 0u) {
        size_t wlen = wcslen(wpath);
        wchar_t *params = (wchar_t *)malloc((wlen + 16u) * sizeof(wchar_t));
        if (params) {
            swprintf(params, wlen + 16u, L"/select,\"%ls\"", wpath);
            res = ShellExecuteW(NULL, L"open", L"explorer.exe", params, NULL, SW_SHOWNORMAL);
            free(params);
        }
    } else {
        res = ShellExecuteW(NULL, L"open", wpath, NULL, NULL, SW_SHOWNORMAL);
    }
    free(wpath);
    return ((INT_PTR)res > 32) ? 1u : 0u;
}

uint32_t wv_copy_tab_favicon_rgba(uint64_t tab_id, uint8_t *out_rgba, size_t out_cap) {
    WvTab *t = find_tab(tab_id);
    if (!t || !t->has_favicon || t->favicon_size < 16u || t->favicon_size > 64u) return 0u;
    size_t need = (size_t)t->favicon_size * (size_t)t->favicon_size * 4u;
    if (!out_rgba || out_cap < need) return 0u;
    memcpy(out_rgba, t->favicon_rgba, need);
    return t->favicon_size;
}

uint32_t wv_poll_audio_states(void) {
    uint32_t changed = 0u;
    for (uint32_t i = 0u; i < MAX_WV_TABS; i++) {
        WvTab *t = &g_tabs[i];
        if (!t->used || !t->webview8) continue;
        BOOL playing = FALSE;
        HRESULT hr = ICoreWebView2_8_get_IsDocumentPlayingAudio(t->webview8, &playing);
        if (SUCCEEDED(hr)) {
            bool now = (playing != FALSE);
            if (now != t->last_audible) {
                t->last_audible = now;
                push_event_utf8(WV_EV_AUDIO_CHANGED, t->tab_id, now ? 1 : 0, 0, NULL, 0);
                changed++;
            }
        }
        BOOL muted = FALSE;
        HRESULT hr_m = ICoreWebView2_8_get_IsMuted(t->webview8, &muted);
        if (SUCCEEDED(hr_m)) {
            bool now_m = (muted != FALSE);
            if (now_m != t->last_muted) {
                t->last_muted = now_m;
                push_event_utf8(WV_EV_MUTED_CHANGED, t->tab_id, now_m ? 1 : 0, 0, NULL, 0);
                changed++;
            }
        }
    }
    return changed;
}

// ---------------------------------------------------------------------------
// Native Win32 Owned Non-Activating Hover Tooltip Popup
// ---------------------------------------------------------------------------
typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);

#define AEVEN_TOOLTIP_GUARD_TIMER_ID 0xAE01u

static const wchar_t k_tooltip_class[] = L"AevenNativeTooltip";
static bool g_tooltip_class_reg = false;
static HMODULE g_dwmapi_dll = NULL;
static PFN_DwmSetWindowAttribute g_pfn_dwm_set_attr = NULL;
static bool g_dwmapi_tried = false;

static bool is_host_foreground(HWND parent) {
    if (!parent || !IsWindow(parent) || !IsWindowVisible(parent) || IsIconic(parent)) return false;
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    return (fg == parent) || IsChild(parent, fg) || (GetAncestor(fg, GA_ROOT) == parent);
}

static wchar_t *g_tip_title = NULL;
static wchar_t *g_tip_shortcut = NULL;
static uint32_t g_tip_dpi = 96u;
static bool g_tip_is_light = false;
static HFONT g_tip_font_title = NULL;
static HFONT g_tip_font_shortcut = NULL;
static uint32_t g_tip_font_dpi = 0u;

static int g_tip_pad_x = 9;
static int g_tip_pad_y = 5;
static int g_tip_title_w = 0;
static int g_tip_title_h = 0;
static int g_tip_gap_sc = 8;
static int g_tip_pill_w = 0;
static int g_tip_pill_h = 0;
static int g_tip_content_h = 0;

static void ensure_tooltip_fonts(uint32_t dpi) {
    if (dpi == 0u) dpi = 96u;
    if (g_tip_font_title && g_tip_font_shortcut && g_tip_font_dpi == dpi) return;
    if (g_tip_font_title) {
        DeleteObject(g_tip_font_title);
        g_tip_font_title = NULL;
    }
    if (g_tip_font_shortcut) {
        DeleteObject(g_tip_font_shortcut);
        g_tip_font_shortcut = NULL;
    }
    g_tip_font_title = CreateFontW(
        -MulDiv(9, (int)dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"
    );
    g_tip_font_shortcut = CreateFontW(
        -MulDiv(8, (int)dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"
    );
    g_tip_font_dpi = dpi;
}

static void apply_tooltip_rounded_corners(HWND hwnd) {
    if (!hwnd) return;
    if (!g_dwmapi_tried) {
        g_dwmapi_tried = true;
        g_dwmapi_dll = LoadLibraryW(L"dwmapi.dll");
        if (g_dwmapi_dll) {
            g_pfn_dwm_set_attr = (PFN_DwmSetWindowAttribute)GetProcAddress(g_dwmapi_dll, "DwmSetWindowAttribute");
        }
    }
    if (g_pfn_dwm_set_attr) {
        DWORD pref = 3u; // DWMWCP_ROUNDSMALL
        (void)g_pfn_dwm_set_attr(hwnd, 33u /* DWMWA_WINDOW_CORNER_PREFERENCE */, &pref, sizeof(pref));
    }
}

static void paint_tooltip_to_dc(HDC dc, const RECT *rc) {
    COLORREF c_bg = g_tip_is_light ? RGB(252, 253, 255) : RGB(26, 28, 34);
    COLORREF c_border = g_tip_is_light ? RGB(205, 210, 218) : RGB(62, 66, 78);
    COLORREF c_text = g_tip_is_light ? RGB(32, 33, 36) : RGB(242, 244, 248);
    COLORREF c_pill_bg = g_tip_is_light ? RGB(235, 238, 244) : RGB(42, 45, 54);
    COLORREF c_pill_text = g_tip_is_light ? RGB(85, 90, 100) : RGB(190, 198, 212);

    HBRUSH br_bg = CreateSolidBrush(c_bg);
    HPEN pen_border = CreatePen(PS_SOLID, 1, c_border);
    HGDIOBJ old_br = SelectObject(dc, br_bg);
    HGDIOBJ old_pen = SelectObject(dc, pen_border);
    Rectangle(dc, rc->left, rc->top, rc->right, rc->bottom);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_br);
    DeleteObject(pen_border);
    DeleteObject(br_bg);

    SetBkMode(dc, TRANSPARENT);
    ensure_tooltip_fonts(g_tip_dpi);

    if (g_tip_title && g_tip_title[0] != L'\0') {
        HGDIOBJ old_font = SelectObject(dc, g_tip_font_title);
        SetTextColor(dc, c_text);
        int ty = g_tip_pad_y + (g_tip_content_h - g_tip_title_h) / 2;
        RECT rt = { g_tip_pad_x, ty, g_tip_pad_x + g_tip_title_w, ty + g_tip_title_h };
        DrawTextW(dc, g_tip_title, -1, &rt, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old_font);
    }

    if (g_tip_shortcut && g_tip_shortcut[0] != L'\0' && g_tip_pill_w > 0 && g_tip_pill_h > 0) {
        float scale = (float)g_tip_dpi / 96.0f;
        int rad = (int)lroundf(4.0f * scale);
        if (rad < 2) rad = 2;
        int px = g_tip_pad_x + g_tip_title_w + g_tip_gap_sc;
        int py = g_tip_pad_y + (g_tip_content_h - g_tip_pill_h) / 2;
        RECT rp = { px, py, px + g_tip_pill_w, py + g_tip_pill_h };

        HBRUSH br_pill = CreateSolidBrush(c_pill_bg);
        HGDIOBJ prev_br = SelectObject(dc, br_pill);
        HGDIOBJ prev_pen = SelectObject(dc, GetStockObject(NULL_PEN));
        RoundRect(dc, rp.left, rp.top, rp.right + 1, rp.bottom + 1, rad * 2, rad * 2);
        SelectObject(dc, prev_pen);
        SelectObject(dc, prev_br);
        DeleteObject(br_pill);

        HGDIOBJ old_font = SelectObject(dc, g_tip_font_shortcut);
        SetTextColor(dc, c_pill_text);
        DrawTextW(dc, g_tip_shortcut, -1, &rp, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old_font);
    }
}

static LRESULT CALLBACK tooltip_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (wp == AEVEN_TOOLTIP_GUARD_TIMER_ID) {
                HWND owner = g_tooltip_owner;
                if (!owner || !is_host_foreground(owner)) {
                    wv_hide_tooltip();
                } else {
                    POINT pt = { 0 };
                    if (!GetCursorPos(&pt)) {
                        wv_hide_tooltip();
                    } else {
                        HWND under = WindowFromPoint(pt);
                        if (under == g_tooltip_hwnd) {
                            RECT wr = { 0 };
                            if (!GetWindowRect(owner, &wr) || !PtInRect(&wr, pt)) {
                                wv_hide_tooltip();
                            }
                        } else {
                            HWND root = under ? GetAncestor(under, GA_ROOT) : NULL;
                            if (!under || (under != owner && root != owner && !IsChild(owner, under))) {
                                wv_hide_tooltip();
                            }
                        }
                    }
                }
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                HDC memdc = CreateCompatibleDC(hdc);
                HBITMAP bmp = memdc ? CreateCompatibleBitmap(hdc, w, h) : NULL;
                if (memdc && bmp) {
                    HGDIOBJ old_bmp = SelectObject(memdc, bmp);
                    paint_tooltip_to_dc(memdc, &rc);
                    BitBlt(hdc, 0, 0, w, h, memdc, 0, 0, SRCCOPY);
                    SelectObject(memdc, old_bmp);
                    DeleteObject(bmp);
                    DeleteDC(memdc);
                } else {
                    if (bmp) DeleteObject(bmp);
                    if (memdc) DeleteDC(memdc);
                    paint_tooltip_to_dc(hdc, &rc);
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static bool ensure_tooltip_window(void) {
    if (g_tooltip_hwnd && IsWindow(g_tooltip_hwnd)) return true;
    g_tooltip_hwnd = NULL;
    if (!g_tooltip_class_reg) {
        WNDCLASSEXW wc = { 0 };
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = tooltip_wndproc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = k_tooltip_class;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        g_tooltip_class_reg = true;
    }
    g_tooltip_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        k_tooltip_class,
        L"",
        WS_POPUP,
        0, 0, 1, 1,
        NULL,
        NULL,
        GetModuleHandleW(NULL),
        NULL
    );
    if (!g_tooltip_hwnd) return false;
    apply_tooltip_rounded_corners(g_tooltip_hwnd);
    return true;
}

static void destroy_tooltip_resources(void) {
    if (g_tooltip_hwnd) {
        if (IsWindow(g_tooltip_hwnd)) {
            KillTimer(g_tooltip_hwnd, AEVEN_TOOLTIP_GUARD_TIMER_ID);
            DestroyWindow(g_tooltip_hwnd);
        }
        g_tooltip_hwnd = NULL;
    }
    g_tooltip_owner = NULL;
    if (g_tip_font_title) {
        DeleteObject(g_tip_font_title);
        g_tip_font_title = NULL;
    }
    if (g_tip_font_shortcut) {
        DeleteObject(g_tip_font_shortcut);
        g_tip_font_shortcut = NULL;
    }
    g_tip_font_dpi = 0u;
    free(g_tip_title);
    g_tip_title = NULL;
    free(g_tip_shortcut);
    g_tip_shortcut = NULL;
    if (g_dwmapi_dll) {
        FreeLibrary(g_dwmapi_dll);
        g_dwmapi_dll = NULL;
        g_pfn_dwm_set_attr = NULL;
        g_dwmapi_tried = false;
    }
}

uint32_t wv_show_tooltip(
    uint64_t parent_host,
    float anchor_x_pt, float anchor_y_pt, float anchor_w_pt, float anchor_h_pt,
    const uint8_t *title_utf8, size_t title_len,
    const uint8_t *shortcut_utf8, size_t shortcut_len,
    uint32_t is_light
) {
    if (!title_utf8 || title_len == 0u) {
        wv_hide_tooltip();
        return 0u;
    }
    HWND parent = (HWND)blood_win_hwnd_for_host(parent_host);
    if (!parent || !is_host_foreground(parent)) {
        wv_hide_tooltip();
        return 0u;
    }
    ensure_parent_focus_hook(parent);
    if (!ensure_tooltip_window()) return 0u;

    UINT dpi = GetDpiForWindow(parent);
    if (dpi == 0u) dpi = 96u;
    float scale = (float)dpi / 96.0f;

    wchar_t *w_title = utf8_to_wide_alloc(title_utf8, title_len);
    if (!w_title || w_title[0] == L'\0') {
        free(w_title);
        wv_hide_tooltip();
        return 0u;
    }
    wchar_t *w_sc = (shortcut_utf8 && shortcut_len > 0u)
        ? utf8_to_wide_alloc(shortcut_utf8, shortcut_len)
        : NULL;

    free(g_tip_title);
    g_tip_title = w_title;
    free(g_tip_shortcut);
    g_tip_shortcut = w_sc;
    g_tip_dpi = (uint32_t)dpi;
    g_tip_is_light = (is_light != 0u);

    ensure_tooltip_fonts(g_tip_dpi);

    g_tip_pad_x = (int)lroundf(9.0f * scale);
    g_tip_pad_y = (int)lroundf(5.0f * scale);
    g_tip_gap_sc = (int)lroundf(8.0f * scale);
    int max_title_w = (int)lroundf(320.0f * scale);
    if (max_title_w < 64) max_title_w = 64;

    HDC hdc = GetDC(g_tooltip_hwnd);
    RECT rt = { 0, 0, max_title_w, 0 };
    if (hdc) {
        HGDIOBJ old_f = SelectObject(hdc, g_tip_font_title);
        DrawTextW(hdc, g_tip_title, -1, &rt, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(hdc, old_f);
    }
    g_tip_title_w = rt.right - rt.left;
    g_tip_title_h = rt.bottom - rt.top;
    if (g_tip_title_w < 1) g_tip_title_w = 1;
    if (g_tip_title_h < 1) g_tip_title_h = (int)lroundf(14.0f * scale);

    bool has_sc = (g_tip_shortcut && g_tip_shortcut[0] != L'\0');
    g_tip_pill_w = 0;
    g_tip_pill_h = 0;
    if (has_sc && hdc) {
        RECT rsc = { 0, 0, 0, 0 };
        HGDIOBJ old_f = SelectObject(hdc, g_tip_font_shortcut);
        DrawTextW(hdc, g_tip_shortcut, -1, &rsc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(hdc, old_f);
        int pill_px = (int)lroundf(5.0f * scale);
        int pill_py = (int)lroundf(2.0f * scale);
        g_tip_pill_w = (rsc.right - rsc.left) + pill_px * 2;
        g_tip_pill_h = (rsc.bottom - rsc.top) + pill_py * 2;
    }
    if (hdc) ReleaseDC(g_tooltip_hwnd, hdc);

    g_tip_content_h = (g_tip_pill_h > g_tip_title_h) ? g_tip_pill_h : g_tip_title_h;
    int tip_w = g_tip_pad_x * 2 + g_tip_title_w + (has_sc && g_tip_pill_w > 0 ? (g_tip_gap_sc + g_tip_pill_w) : 0);
    int tip_h = g_tip_pad_y * 2 + g_tip_content_h;

    POINT pt = { (LONG)lroundf(anchor_x_pt * scale), (LONG)lroundf(anchor_y_pt * scale) };
    ClientToScreen(parent, &pt);
    int ax = pt.x;
    int ay = pt.y;
    int aw = (int)lroundf(anchor_w_pt * scale);
    int ah = (int)lroundf(anchor_h_pt * scale);
    int gap = (int)lroundf(6.0f * scale);
    const int margin = 4;

    HMONITOR mon = MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { 0 };
    mi.cbSize = sizeof(mi);
    RECT work = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    if (mon && GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    }

    int x = ax + (aw - tip_w) / 2;
    int y = ay + ah + gap;
    if (y + tip_h > work.bottom - margin) {
        y = ay - tip_h - gap;
    }
    if (x + tip_w > work.right - margin) x = work.right - margin - tip_w;
    if (x < work.left + margin) x = work.left + margin;
    if (y + tip_h > work.bottom - margin) y = work.bottom - margin - tip_h;
    if (y < work.top + margin) y = work.top + margin;

    if (g_tooltip_owner != parent) {
        SetWindowLongPtrW(g_tooltip_hwnd, GWLP_HWNDPARENT, (LONG_PTR)parent);
        g_tooltip_owner = parent;
    }

    SetWindowPos(g_tooltip_hwnd, HWND_TOP, x, y, tip_w, tip_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_tooltip_hwnd, NULL, TRUE);

    TRACKMOUSEEVENT tme = { 0 };
    tme.cbSize = sizeof(tme);
    tme.dwFlags = TME_LEAVE;
    tme.hwndTrack = parent;
    (void)TrackMouseEvent(&tme);
    SetTimer(g_tooltip_hwnd, AEVEN_TOOLTIP_GUARD_TIMER_ID, 250u, NULL);
    return 1u;
}

void wv_hide_tooltip(void) {
    if (g_tooltip_hwnd) {
        if (IsWindow(g_tooltip_hwnd)) {
            KillTimer(g_tooltip_hwnd, AEVEN_TOOLTIP_GUARD_TIMER_ID);
            ShowWindow(g_tooltip_hwnd, SW_HIDE);
        } else {
            g_tooltip_hwnd = NULL;
        }
    }
    g_tooltip_owner = NULL;
}

uint32_t wv_destroy_tab(uint64_t tab_id) {
    WvTab *t = find_tab(tab_id);
    if (!t) return 0u;
    if (t->webview15) {
        if (t->tok_favicon.value != 0) {
            (void)ICoreWebView2_15_remove_FaviconChanged(t->webview15, t->tok_favicon);
        }
        ICoreWebView2_15_Release(t->webview15);
        t->webview15 = NULL;
    }
    if (t->webview8) {
        if (t->tok_audio.value != 0) {
            (void)ICoreWebView2_8_remove_IsDocumentPlayingAudioChanged(t->webview8, t->tok_audio);
        }
        if (t->tok_muted.value != 0) {
            (void)ICoreWebView2_8_remove_IsMutedChanged(t->webview8, t->tok_muted);
        }
        ICoreWebView2_8_Release(t->webview8);
        t->webview8 = NULL;
    }
    if (t->webview4) {
        if (t->tok_download.value != 0) {
            (void)ICoreWebView2_4_remove_DownloadStarting(t->webview4, t->tok_download);
        }
        ICoreWebView2_4_Release(t->webview4);
        t->webview4 = NULL;
    }
    if (t->webview) {
        if (t->tok_req.value != 0) {
            (void)ICoreWebView2_remove_WebResourceRequested(t->webview, t->tok_req);
        }
        if (t->tok_nav_start.value != 0) {
            (void)ICoreWebView2_remove_NavigationStarting(t->webview, t->tok_nav_start);
        }
        if (t->tok_nav_done.value != 0) {
            (void)ICoreWebView2_remove_NavigationCompleted(t->webview, t->tok_nav_done);
        }
        if (t->tok_source.value != 0) {
            (void)ICoreWebView2_remove_SourceChanged(t->webview, t->tok_source);
        }
        if (t->tok_title.value != 0) {
            (void)ICoreWebView2_remove_DocumentTitleChanged(t->webview, t->tok_title);
        }
        if (t->tok_history.value != 0) {
            (void)ICoreWebView2_remove_HistoryChanged(t->webview, t->tok_history);
        }
        if (t->tok_newwin.value != 0) {
            (void)ICoreWebView2_remove_NewWindowRequested(t->webview, t->tok_newwin);
        }
        ICoreWebView2_Release(t->webview);
        t->webview = NULL;
    }
    if (t->controller) {
        if (t->tok_accel.value != 0) {
            (void)ICoreWebView2Controller_remove_AcceleratorKeyPressed(t->controller, t->tok_accel);
        }
        if (t->tok_zoom.value != 0) {
            (void)ICoreWebView2Controller_remove_ZoomFactorChanged(t->controller, t->tok_zoom);
        }
        ICoreWebView2Controller_Close(t->controller);
        ICoreWebView2Controller_Release(t->controller);
        t->controller = NULL;
    }
    if (t->host_hwnd) {
        DestroyWindow(t->host_hwnd);
        t->host_hwnd = NULL;
    }
    free(t->pending_url_or_html);
    free(t->pending_script);
    free(t->doc_script_id);
    free(t->doc_url_utf8);
    memset(t, 0, sizeof(*t));
    return 1u;
}

void wv_shutdown(void) {
    destroy_tooltip_resources();
    wv_ipc_stop_server();
    for (uint32_t i = 0; i < MAX_WV_DOWNLOADS; i++) {
        if (g_downloads[i].used) {
            release_download_slot(&g_downloads[i]);
        }
    }
    for (uint32_t i = 0; i < MAX_WV_TABS; i++) {
        if (g_tabs[i].used) {
            (void)wv_destroy_tab(g_tabs[i].tab_id);
        }
    }
    if (g_wic_factory) {
        IWICImagingFactory_Release(g_wic_factory);
        g_wic_factory = NULL;
    }
    if (g_env) {
        ICoreWebView2Environment_Release(g_env);
        g_env = NULL;
    }
    AcquireSRWLockExclusive(&g_ev_lock);
    while (g_ev_head != g_ev_tail) {
        free(g_ev_ring[g_ev_head].text);
        g_ev_ring[g_ev_head].text = NULL;
        g_ev_head = (g_ev_head + 1u) % WV_EVENT_CAP;
    }
    ReleaseSRWLockExclusive(&g_ev_lock);
}
