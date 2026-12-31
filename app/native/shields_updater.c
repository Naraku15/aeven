#include <windows.h>
#include <winhttp.h>
#include <shlobj.h>
#include <stdlib.h>
#include <string.h>
#include "webview_win.h"

static volatile LONG g_updating = 0;

static wchar_t *join_wide_path(const wchar_t *dir, const wchar_t *name) {
    size_t dlen = wcslen(dir);
    size_t nlen = wcslen(name);
    int need_sep = (dlen > 0 && dir[dlen - 1] != L'\\' && dir[dlen - 1] != L'/') ? 1 : 0;
    size_t total = dlen + (size_t)need_sep + nlen + 1;
    wchar_t *out = (wchar_t *)malloc(total * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, dir, dlen * sizeof(wchar_t));
    if (need_sep) out[dlen] = L'\\';
    memcpy(out + dlen + (size_t)need_sep, name, (nlen + 1) * sizeof(wchar_t));
    return out;
}

static int download_url_to_file(
    HINTERNET hSession,
    const wchar_t *host,
    const wchar_t *path,
    const wchar_t *dest_path,
    uint64_t *out_bytes
) {
    if (out_bytes) *out_bytes = 0;

    HINTERNET hConnect = NULL;
    HINTERNET hRequest = NULL;
    HANDLE hFile = INVALID_HANDLE_VALUE;
    wchar_t *tmp_path = NULL;
    uint8_t *buf = NULL;
    int ok = 0;

    hConnect = WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) goto cleanup;

    hRequest = WinHttpOpenRequest(
        hConnect,
        L"GET",
        path,
        NULL,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!hRequest) goto cleanup;

    WinHttpSetTimeouts(hRequest, 15000, 15000, 30000, 30000);

    if (!WinHttpSendRequest(
            hRequest,
            WINHTTP_NO_ADDITIONAL_HEADERS,
            0,
            WINHTTP_NO_REQUEST_DATA,
            0,
            0,
            0)) {
        goto cleanup;
    }

    if (!WinHttpReceiveResponse(hRequest, NULL)) {
        goto cleanup;
    }

    DWORD status_code = 0;
    DWORD status_size = sizeof(status_code);
    if (!WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status_code,
            &status_size,
            WINHTTP_NO_HEADER_INDEX) || status_code != 200) {
        goto cleanup;
    }

    size_t dlen = wcslen(dest_path);
    tmp_path = (wchar_t *)malloc((dlen + 5) * sizeof(wchar_t));
    if (!tmp_path) goto cleanup;
    memcpy(tmp_path, dest_path, dlen * sizeof(wchar_t));
    memcpy(tmp_path + dlen, L".tmp", 5 * sizeof(wchar_t));

    hFile = CreateFileW(
        tmp_path,
        GENERIC_WRITE,
        0,
        NULL,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );
    if (hFile == INVALID_HANDLE_VALUE) goto cleanup;

    const DWORD chunk_cap = 32768u;
    buf = (uint8_t *)malloc(chunk_cap);
    if (!buf) goto cleanup;

    uint64_t total = 0;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
            goto cleanup;
        }
        if (avail == 0) {
            break;
        }
        while (avail > 0) {
            DWORD to_read = avail > chunk_cap ? chunk_cap : avail;
            DWORD got = 0;
            if (!WinHttpReadData(hRequest, buf, to_read, &got)) {
                goto cleanup;
            }
            if (got == 0) {
                break;
            }
            DWORD written = 0;
            if (!WriteFile(hFile, buf, got, &written, NULL) || written != got) {
                goto cleanup;
            }
            total += (uint64_t)written;
            avail -= got;
        }
    }

    if (total < 1024u) {
        goto cleanup;
    }

    CloseHandle(hFile);
    hFile = INVALID_HANDLE_VALUE;

    if (!MoveFileExW(tmp_path, dest_path, MOVEFILE_REPLACE_EXISTING)) {
        goto cleanup;
    }

    if (out_bytes) *out_bytes = total;
    ok = 1;

cleanup:
    if (buf) free(buf);
    if (hFile != INVALID_HANDLE_VALUE) CloseHandle(hFile);
    if (!ok && tmp_path) DeleteFileW(tmp_path);
    if (tmp_path) free(tmp_path);
    if (hRequest) WinHttpCloseHandle(hRequest);
    if (hConnect) WinHttpCloseHandle(hConnect);
    return ok;
}

static DWORD WINAPI shields_update_thread(LPVOID param) {
    char *dir_utf8 = (char *)param;
    wchar_t *wdir = NULL;
    wchar_t *easylist_path = NULL;
    wchar_t *easyprivacy_path = NULL;
    HINTERNET hSession = NULL;

    uint32_t ok = 0;
    uint64_t total_bytes = 0;
    const char *msg = "Falha ao atualizar listas";

    int wlen = MultiByteToWideChar(CP_UTF8, 0, dir_utf8, -1, NULL, 0);
    if (wlen <= 0) {
        msg = "Diretorio invalido";
        goto done;
    }
    wdir = (wchar_t *)malloc((size_t)wlen * sizeof(wchar_t));
    if (!wdir) {
        msg = "Sem memoria";
        goto done;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, dir_utf8, -1, wdir, wlen) <= 0) {
        msg = "Falha ao converter caminho";
        goto done;
    }

    // Normalize forward slashes to backslashes for SHCreateDirectoryExW
    for (int i = 0; i < wlen - 1; i++) {
        if (wdir[i] == L'/') wdir[i] = L'\\';
    }

    int mk_res = SHCreateDirectoryExW(NULL, wdir, NULL);
    if (mk_res != ERROR_SUCCESS && mk_res != ERROR_ALREADY_EXISTS && mk_res != ERROR_FILE_EXISTS) {
        msg = "Falha ao criar diretorio de filtros";
        goto done;
    }

    easylist_path = join_wide_path(wdir, L"easylist.txt");
    easyprivacy_path = join_wide_path(wdir, L"easyprivacy.txt");
    if (!easylist_path || !easyprivacy_path) {
        msg = "Sem memoria";
        goto done;
    }

    hSession = WinHttpOpen(
        L"Aeven/1.0",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) {
        hSession = WinHttpOpen(
            L"Aeven/1.0",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0
        );
    }
    if (!hSession) {
        msg = "Falha ao iniciar WinHTTP";
        goto done;
    }

    uint64_t bytes_el = 0;
    if (!download_url_to_file(hSession, L"easylist.to", L"/easylist/easylist.txt", easylist_path, &bytes_el)) {
        msg = "Falha ao baixar EasyList";
        goto done;
    }
    total_bytes += bytes_el;

    uint64_t bytes_ep = 0;
    if (!download_url_to_file(hSession, L"easylist.to", L"/easylist/easyprivacy.txt", easyprivacy_path, &bytes_ep)) {
        msg = "Falha ao baixar EasyPrivacy";
        goto done;
    }
    total_bytes += bytes_ep;

    ok = 1;
    msg = "EasyList + EasyPrivacy atualizadas";

done:
    if (hSession) WinHttpCloseHandle(hSession);
    if (easyprivacy_path) free(easyprivacy_path);
    if (easylist_path) free(easylist_path);
    if (wdir) free(wdir);
    free(dir_utf8);

    InterlockedExchange(&g_updating, 0);
    wv_push_shields_updated_event(ok, total_bytes, msg);
    return 0;
}

uint32_t wv_shields_update_in_progress(void) {
    return (uint32_t)InterlockedCompareExchange(&g_updating, 0, 0);
}

uint32_t wv_shields_update_lists(const uint8_t *dir_utf8, size_t dir_len) {
    if (!dir_utf8 || dir_len == 0) {
        return 0u;
    }
    if (InterlockedCompareExchange(&g_updating, 1, 0) != 0) {
        return 2u;
    }

    char *dir_copy = (char *)malloc(dir_len + 1);
    if (!dir_copy) {
        InterlockedExchange(&g_updating, 0);
        return 0u;
    }
    memcpy(dir_copy, dir_utf8, dir_len);
    dir_copy[dir_len] = '\0';

    HANDLE hThread = CreateThread(NULL, 0, shields_update_thread, dir_copy, 0, NULL);
    if (!hThread) {
        free(dir_copy);
        InterlockedExchange(&g_updating, 0);
        return 0u;
    }
    CloseHandle(hThread);
    return 1u;
}
