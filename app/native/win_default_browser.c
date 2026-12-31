#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define UNICODE
#define _UNICODE
#define COBJMACROS

#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "webview_win.h"

// ---------------------------------------------------------------------------
// Windows Default Browser Registration (HKCU, zero UAC required)
// ---------------------------------------------------------------------------
static const wchar_t k_app_name[] = L"Aeven";
static const wchar_t k_app_desc[] = L"Aeven Lightweight Browser";
static const wchar_t k_prog_url[] = L"AevenURL";
static const wchar_t k_prog_html[] = L"AevenHTML";
static const wchar_t k_caps_rel[] = L"Software\\Clients\\StartMenuInternet\\Aeven\\Capabilities";
static const wchar_t k_client_root[] = L"Software\\Clients\\StartMenuInternet\\Aeven";
static const wchar_t k_url_assoc[] = L"Software\\Clients\\StartMenuInternet\\Aeven\\Capabilities\\URLAssociations";
static const wchar_t k_file_assoc[] = L"Software\\Clients\\StartMenuInternet\\Aeven\\Capabilities\\FileAssociations";
static const wchar_t k_reg_apps[] = L"Software\\RegisteredApplications";

static bool reg_set_sz(HKEY root, const wchar_t *subkey, const wchar_t *val_name, const wchar_t *data) {
    HKEY hk = NULL;
    LONG r = RegCreateKeyExW(root, subkey, 0, NULL, 0, KEY_SET_VALUE, NULL, &hk, NULL);
    if (r != ERROR_SUCCESS || !hk) return false;
    DWORD cb = (DWORD)((wcslen(data) + 1u) * sizeof(wchar_t));
    r = RegSetValueExW(hk, val_name, 0, REG_SZ, (const BYTE *)data, cb);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS;
}

static bool reg_get_sz(HKEY root, const wchar_t *subkey, const wchar_t *val_name, wchar_t *out, size_t out_cch) {
    if (!out || out_cch == 0) return false;
    out[0] = L'\0';
    HKEY hk = NULL;
    if (RegOpenKeyExW(root, subkey, 0, KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS || !hk) return false;
    DWORD type = 0;
    DWORD cb = (DWORD)(out_cch * sizeof(wchar_t));
    LONG r = RegQueryValueExW(hk, val_name, NULL, &type, (LPBYTE)out, &cb);
    RegCloseKey(hk);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        out[0] = L'\0';
        return false;
    }
    out[out_cch - 1] = L'\0';
    return true;
}

static void reg_delete_val(HKEY root, const wchar_t *subkey, const wchar_t *val_name) {
    HKEY hk = NULL;
    if (RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS || !hk) return;
    (void)RegDeleteValueW(hk, val_name);
    RegCloseKey(hk);
}

static bool write_progid(
    const wchar_t *progid,
    const wchar_t *friendly_name,
    bool is_url_proto,
    const wchar_t *icon_val,
    const wchar_t *open_cmd
) {
    wchar_t key[256];
    _snwprintf_s(key, _countof(key), _TRUNCATE, L"Software\\Classes\\%s", progid);
    if (!reg_set_sz(HKEY_CURRENT_USER, key, NULL, friendly_name)) return false;
    if (is_url_proto) {
        if (!reg_set_sz(HKEY_CURRENT_USER, key, L"URL Protocol", L"")) return false;
    }

    _snwprintf_s(key, _countof(key), _TRUNCATE, L"Software\\Classes\\%s\\DefaultIcon", progid);
    if (!reg_set_sz(HKEY_CURRENT_USER, key, NULL, icon_val)) return false;

    _snwprintf_s(key, _countof(key), _TRUNCATE, L"Software\\Classes\\%s\\Application", progid);
    if (!reg_set_sz(HKEY_CURRENT_USER, key, L"ApplicationName", k_app_name)) return false;
    if (!reg_set_sz(HKEY_CURRENT_USER, key, L"ApplicationDescription", k_app_desc)) return false;
    if (!reg_set_sz(HKEY_CURRENT_USER, key, L"ApplicationIcon", icon_val)) return false;

    _snwprintf_s(key, _countof(key), _TRUNCATE, L"Software\\Classes\\%s\\shell\\open\\command", progid);
    if (!reg_set_sz(HKEY_CURRENT_USER, key, NULL, open_cmd)) return false;
    return true;
}

uint32_t wv_default_browser_unregister(void) {
    reg_delete_val(HKEY_CURRENT_USER, k_reg_apps, k_app_name);
    (void)RegDeleteTreeW(HKEY_CURRENT_USER, k_client_root);
    (void)RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\AevenURL");
    (void)RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\AevenHTML");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    return 1u;
}

uint32_t wv_default_browser_register(uint32_t proto_mask) {
    if (proto_mask == 0u) {
        return wv_default_browser_unregister();
    }

    wchar_t exe_path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return 0u;

    wchar_t icon_val[MAX_PATH + 16];
    wchar_t open_url_cmd[MAX_PATH + 32];
    wchar_t open_app_cmd[MAX_PATH + 16];
    _snwprintf_s(icon_val, _countof(icon_val), _TRUNCATE, L"%s,0", exe_path);
    _snwprintf_s(open_url_cmd, _countof(open_url_cmd), _TRUNCATE, L"\"%s\" \"%%1\"", exe_path);
    _snwprintf_s(open_app_cmd, _countof(open_app_cmd), _TRUNCATE, L"\"%s\"", exe_path);

    if (!write_progid(k_prog_url, L"Aeven URL", true, icon_val, open_url_cmd)) return 0u;
    if (!write_progid(k_prog_html, L"Aeven HTML Document", false, icon_val, open_url_cmd)) return 0u;

    if (!reg_set_sz(HKEY_CURRENT_USER, k_client_root, NULL, k_app_name)) return 0u;
    if (!reg_set_sz(HKEY_CURRENT_USER, L"Software\\Clients\\StartMenuInternet\\Aeven\\DefaultIcon", NULL, icon_val)) return 0u;
    if (!reg_set_sz(HKEY_CURRENT_USER, L"Software\\Clients\\StartMenuInternet\\Aeven\\shell\\open\\command", NULL, open_app_cmd)) return 0u;

    if (!reg_set_sz(HKEY_CURRENT_USER, k_caps_rel, L"ApplicationName", k_app_name)) return 0u;
    if (!reg_set_sz(HKEY_CURRENT_USER, k_caps_rel, L"ApplicationDescription", k_app_desc)) return 0u;
    if (!reg_set_sz(HKEY_CURRENT_USER, k_caps_rel, L"ApplicationIcon", icon_val)) return 0u;
    if (!reg_set_sz(HKEY_CURRENT_USER, L"Software\\Clients\\StartMenuInternet\\Aeven\\Capabilities\\Startmenu", L"StartMenuInternet", k_app_name)) return 0u;

    if ((proto_mask & WV_PROTO_HTTP) != 0u) {
        (void)reg_set_sz(HKEY_CURRENT_USER, k_url_assoc, L"http", k_prog_url);
    } else {
        reg_delete_val(HKEY_CURRENT_USER, k_url_assoc, L"http");
    }

    if ((proto_mask & WV_PROTO_HTTPS) != 0u) {
        (void)reg_set_sz(HKEY_CURRENT_USER, k_url_assoc, L"https", k_prog_url);
    } else {
        reg_delete_val(HKEY_CURRENT_USER, k_url_assoc, L"https");
    }

    if ((proto_mask & WV_PROTO_HTML) != 0u) {
        (void)reg_set_sz(HKEY_CURRENT_USER, k_file_assoc, L".htm", k_prog_html);
        (void)reg_set_sz(HKEY_CURRENT_USER, k_file_assoc, L".html", k_prog_html);
    } else {
        reg_delete_val(HKEY_CURRENT_USER, k_file_assoc, L".htm");
        reg_delete_val(HKEY_CURRENT_USER, k_file_assoc, L".html");
    }

    if (!reg_set_sz(HKEY_CURRENT_USER, k_reg_apps, k_app_name, k_caps_rel)) return 0u;
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    return 1u;
}

static bool progid_is_aeven(const wchar_t *progid) {
    if (!progid || progid[0] == L'\0') return false;
    return _wcsicmp(progid, k_prog_url) == 0 || _wcsicmp(progid, k_prog_html) == 0;
}

static bool query_url_default_fallback(const wchar_t *scheme) {
    wchar_t sub[256];
    wchar_t val[128];
    _snwprintf_s(sub, _countof(sub), _TRUNCATE, L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\%s\\UserChoiceLatest", scheme);
    if (reg_get_sz(HKEY_CURRENT_USER, sub, L"ProgId", val, _countof(val))) {
        return progid_is_aeven(val);
    }
    _snwprintf_s(sub, _countof(sub), _TRUNCATE, L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\%s\\UserChoice", scheme);
    if (reg_get_sz(HKEY_CURRENT_USER, sub, L"ProgId", val, _countof(val))) {
        return progid_is_aeven(val);
    }
    return false;
}

static bool query_file_default_fallback(const wchar_t *ext) {
    wchar_t sub[256];
    wchar_t val[128];
    _snwprintf_s(sub, _countof(sub), _TRUNCATE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\%s\\UserChoiceLatest", ext);
    if (reg_get_sz(HKEY_CURRENT_USER, sub, L"ProgId", val, _countof(val))) {
        return progid_is_aeven(val);
    }
    _snwprintf_s(sub, _countof(sub), _TRUNCATE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\%s\\UserChoice", ext);
    if (reg_get_sz(HKEY_CURRENT_USER, sub, L"ProgId", val, _countof(val))) {
        return progid_is_aeven(val);
    }
    return false;
}

uint32_t wv_default_browser_status(void) {
    uint32_t bits = 0u;
    wchar_t buf[256];

    if (reg_get_sz(HKEY_CURRENT_USER, k_reg_apps, k_app_name, buf, _countof(buf)) && _wcsicmp(buf, k_caps_rel) == 0) {
        bits |= WV_DEF_REG_APP;
    }
    if (reg_get_sz(HKEY_CURRENT_USER, k_url_assoc, L"http", buf, _countof(buf)) && _wcsicmp(buf, k_prog_url) == 0) {
        bits |= WV_DEF_REG_HTTP;
    }
    if (reg_get_sz(HKEY_CURRENT_USER, k_url_assoc, L"https", buf, _countof(buf)) && _wcsicmp(buf, k_prog_url) == 0) {
        bits |= WV_DEF_REG_HTTPS;
    }
    if (reg_get_sz(HKEY_CURRENT_USER, k_file_assoc, L".html", buf, _countof(buf)) && _wcsicmp(buf, k_prog_html) == 0) {
        bits |= WV_DEF_REG_HTML;
    }

    IApplicationAssociationRegistration *aar = NULL;
    HRESULT hr = CoCreateInstance(
        &CLSID_ApplicationAssociationRegistration,
        NULL,
        CLSCTX_INPROC_SERVER,
        &IID_IApplicationAssociationRegistration,
        (void **)&aar
    );
    if (SUCCEEDED(hr) && aar) {
        BOOL is_def = FALSE;
        if (SUCCEEDED(IApplicationAssociationRegistration_QueryAppIsDefault(aar, L"http", AT_URLPROTOCOL, AL_EFFECTIVE, k_app_name, &is_def)) && is_def) {
            bits |= WV_DEF_IS_DEF_HTTP;
        }
        is_def = FALSE;
        if (SUCCEEDED(IApplicationAssociationRegistration_QueryAppIsDefault(aar, L"https", AT_URLPROTOCOL, AL_EFFECTIVE, k_app_name, &is_def)) && is_def) {
            bits |= WV_DEF_IS_DEF_HTTPS;
        }
        is_def = FALSE;
        if (SUCCEEDED(IApplicationAssociationRegistration_QueryAppIsDefault(aar, L".html", AT_FILEEXTENSION, AL_EFFECTIVE, k_app_name, &is_def)) && is_def) {
            bits |= WV_DEF_IS_DEF_HTML;
        }
        IApplicationAssociationRegistration_Release(aar);
    } else {
        if (query_url_default_fallback(L"http")) bits |= WV_DEF_IS_DEF_HTTP;
        if (query_url_default_fallback(L"https")) bits |= WV_DEF_IS_DEF_HTTPS;
        if (query_file_default_fallback(L".html")) bits |= WV_DEF_IS_DEF_HTML;
    }
    return bits;
}

uint32_t wv_default_browser_open_settings(void) {
    HINSTANCE res = ShellExecuteW(
        NULL, L"open", L"ms-settings:defaultapps?registeredAppUser=Aeven", NULL, NULL, SW_SHOWNORMAL
    );
    if ((intptr_t)res <= 32) {
        res = ShellExecuteW(NULL, L"open", L"ms-settings:defaultapps", NULL, NULL, SW_SHOWNORMAL);
    }
    return (intptr_t)res > 32 ? 1u : 0u;
}

// ---------------------------------------------------------------------------
// Single-Instance IPC (HWND_MESSAGE + WM_COPYDATA)
// ---------------------------------------------------------------------------
static const wchar_t k_ipc_class[] = L"AevenSingleInstanceIpc";
static const ULONG_PTR k_ipc_magic = 0x4145564Eu; // 'AEVN'
static HWND g_ipc_hwnd = NULL;
static bool g_ipc_class_reg = false;

static void build_ipc_title(const uint8_t *data_dir, size_t len, wchar_t *out, size_t out_cch) {
    uint64_t h = 14695981039346656037uLL;
    for (size_t i = 0; i < len; i++) {
        uint8_t b = data_dir[i];
        if (b >= 'A' && b <= 'Z') b = (uint8_t)(b + 32u);
        if (b == '/') b = '\\';
        h ^= (uint64_t)b;
        h *= 1099511628211uLL;
    }
    _snwprintf_s(out, out_cch, _TRUNCATE, L"AevenIpc_%016llx", (unsigned long long)h);
}

static LRESULT CALLBACK ipc_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COPYDATA) {
        const COPYDATASTRUCT *cds = (const COPYDATASTRUCT *)lp;
        if (cds && cds->dwData == k_ipc_magic && cds->cbData <= 8192u) {
            wv_push_external_url_event((const uint8_t *)cds->lpData, (size_t)cds->cbData);
            return 1;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

uint32_t wv_ipc_try_forward_url(
    const uint8_t *data_dir_utf8,
    size_t data_dir_len,
    const uint8_t *url_utf8,
    size_t url_len
) {
    if (!data_dir_utf8 || data_dir_len == 0) return 0u;
    wchar_t title[64];
    build_ipc_title(data_dir_utf8, data_dir_len, title, _countof(title));
    HWND target = FindWindowExW(HWND_MESSAGE, NULL, k_ipc_class, title);
    if (!target) return 0u;

    COPYDATASTRUCT cds = {
        .dwData = k_ipc_magic,
        .cbData = (DWORD)url_len,
        .lpData = (PVOID)url_utf8,
    };
    DWORD_PTR res = 0;
    LRESULT ok = SendMessageTimeoutW(target, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, 1500u, &res);
    return ok != 0 ? 1u : 0u;
}

uint32_t wv_ipc_start_server(const uint8_t *data_dir_utf8, size_t data_dir_len) {
    if (g_ipc_hwnd) return 1u;
    if (!data_dir_utf8 || data_dir_len == 0) return 0u;
    if (!g_ipc_class_reg) {
        WNDCLASSEXW wc = { 0 };
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = ipc_wndproc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = k_ipc_class;
        if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            g_ipc_class_reg = true;
        } else {
            return 0u;
        }
    }
    wchar_t title[64];
    build_ipc_title(data_dir_utf8, data_dir_len, title, _countof(title));
    g_ipc_hwnd = CreateWindowExW(
        0, k_ipc_class, title, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, GetModuleHandleW(NULL), NULL
    );
    return g_ipc_hwnd != NULL ? 1u : 0u;
}

void wv_ipc_stop_server(void) {
    if (g_ipc_hwnd) {
        DestroyWindow(g_ipc_hwnd);
        g_ipc_hwnd = NULL;
    }
}
