/* SPDX-License-Identifier: GPL-3.0-or-later
 * Windows platform layer of the A380X installer: WinHTTP, wide-character files, X-Plane 12 detection.
 * Internal paths are UTF-8 with '/' or '\'; they are converted to UTF-16 '\' paths here.
 */
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "../core/a3i.h"
#include "../core/a3i_platform.h"

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif

/* ---- lock / threads ---- */
static CRITICAL_SECTION section;
static INIT_ONCE section_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK section_init(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    (void)once; (void)parameter; (void)context;
    InitializeCriticalSection(&section);
    return TRUE;
}
void a3i_lock(void) { InitOnceExecuteOnce(&section_once, section_init, NULL, NULL); EnterCriticalSection(&section); }
void a3i_unlock(void) { LeaveCriticalSection(&section); }

struct A3iThreadData { HANDLE handle; void (*fn)(void *); void *arg; };
static unsigned __stdcall trampoline(void *data) { A3iThread t = data; t->fn(t->arg); return 0; }
int a3i_thread_start(void (*fn)(void *), void *arg, A3iThread *thread)
{
    A3iThread t = calloc(1, sizeof(*t));
    if (!t) return -1;
    t->fn = fn; t->arg = arg;
    t->handle = (HANDLE)_beginthreadex(NULL, 0, trampoline, t, 0, NULL);
    if (!t->handle) { free(t); return -1; }
    *thread = t;
    return 0;
}
void a3i_thread_join(A3iThread t) { WaitForSingleObject(t->handle, INFINITE); CloseHandle(t->handle); free(t); }
void a3i_sleep_ms(int ms) { Sleep((DWORD)ms); }

/* ---- UTF-8 / UTF-16 paths ---- */
static int widen(const char *s, wchar_t *out, int count) { return MultiByteToWideChar(CP_UTF8, 0, s, -1, out, count) > 0; }
static void narrow(const wchar_t *s, char *out, int count)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, out, count, NULL, NULL)) out[0] = 0;
}
/* '\' separators, and the \\?\ prefix for long absolute drive paths. */
static int wpath(const char *utf8, wchar_t *out, size_t count)
{
    wchar_t tmp[A3I_PATH_MAX];
    size_t n, i;
    if (!widen(utf8, tmp, A3I_PATH_MAX)) return 0;
    for (i = 0; tmp[i]; ++i) if (tmp[i] == L'/') tmp[i] = L'\\';
    n = wcslen(tmp);
    if (n >= 240 && tmp[1] == L':' && tmp[2] == L'\\') {
        if (n + 5 > count) return 0;
        wcscpy(out, L"\\\\?\\");
        wcscat(out, tmp);
    } else {
        if (n + 1 > count) return 0;
        wcscpy(out, tmp);
    }
    return 1;
}

/* ---- HTTP (WinHTTP) ---- */
static HINTERNET session;
static INIT_ONCE http_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK http_init(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    (void)once; (void)parameter; (void)context;
    session = WinHttpOpen(L"" A3I_USER_AGENT, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)   /* before Windows 8.1 */
        session = WinHttpOpen(L"" A3I_USER_AGENT, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session) {
        if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
            protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
            WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
        }
        WinHttpSetTimeouts(session, 30000, 30000, 60000, 60000);
    }
    return TRUE;
}
static void http_error(char *err, size_t size, const char *what)
{
    DWORD code = GetLastError();
    const char *text = code == ERROR_WINHTTP_TIMEOUT ? "timed out" :
                       code == ERROR_WINHTTP_NAME_NOT_RESOLVED ? "server name not found (no internet?)" :
                       code == ERROR_WINHTTP_CANNOT_CONNECT ? "cannot connect" :
                       code == ERROR_WINHTTP_SECURE_FAILURE ? "secure connection failed" :
                       code == ERROR_WINHTTP_CONNECTION_ERROR ? "connection lost" : "network error";
    snprintf(err, size, "%s: %s (%lu)", what, text, (unsigned long)code);
}
/* One header of the answer as text, for a3i_head_field; nothing when the server did not send it. */
static void read_header(HINTERNET request, DWORD which, const char *name, A3iHead *head)
{
    wchar_t wide[128];
    char value[128];
    DWORD size = sizeof(wide);
    if (!WinHttpQueryHeaders(request, which, WINHTTP_HEADER_NAME_BY_INDEX, wide, &size, WINHTTP_NO_HEADER_INDEX)) return;
    narrow(wide, value, sizeof(value));
    a3i_head_field(head, name, value);
}
int a3i_http_get(const A3iRequest *what, A3iHead *head, char *err, size_t err_size)
{
    wchar_t wurl[4096], host[256], path[4096], extra[1024], object[5120], headers[256], range[80];
    URL_COMPONENTS parts;
    HINTERNET connection = NULL, request = NULL;
    DWORD code = 0, size = sizeof(code);
    char chunk[1 << 15], text[80];
    int result = -1;
    a3i_head_start(head, 0);
    InitOnceExecuteOnce(&http_once, http_init, NULL, NULL);
    if (!session) { snprintf(err, err_size, "WinHTTP is unavailable"); return -1; }
    if (!widen(what->url, wurl, 4096)) { snprintf(err, err_size, "bad URL"); return -1; }
    memset(&parts, 0, sizeof(parts));
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = host; parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path; parts.dwUrlPathLength = 4096;
    parts.lpszExtraInfo = extra; parts.dwExtraInfoLength = 1024;
    if (!WinHttpCrackUrl(wurl, 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
        snprintf(err, err_size, "bad URL"); return -1;
    }
    if (wcslen(path) + wcslen(extra) + 1 > 5120) { snprintf(err, err_size, "URL too long"); return -1; }
    wcscpy(object, path);
    wcscat(object, extra);
    connection = WinHttpConnect(session, host, parts.nPort, 0);
    if (!connection) { http_error(err, err_size, "connect"); return -1; }
    request = WinHttpOpenRequest(connection, L"GET", object, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE | WINHTTP_FLAG_ESCAPE_DISABLE_QUERY);
    if (!request) { http_error(err, err_size, "request"); goto done; }
    headers[0] = 0;
    if (what->accept) {
        wchar_t waccept[160];
        if (widen(what->accept, waccept, 160)) _snwprintf(headers, 255, L"Accept: %ls\r\n", waccept);
        headers[255] = 0;
    }
    if (what->end) {                    /* "Headers are transferred across redirects" (documentation of WinHttpAddRequestHeaders) */
        snprintf(text, sizeof(text), "Range: bytes=%lld-%lld", what->first, what->end - 1);
        if (!widen(text, range, 80) || !WinHttpAddRequestHeaders(request, range, (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
            http_error(err, err_size, "range"); goto done;
        }
    }
    if (!WinHttpSendRequest(request, headers[0] ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers[0] ? (DWORD)-1L : 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request, NULL)) {
        http_error(err, err_size, "send"); goto done;
    }
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &code, &size, WINHTTP_NO_HEADER_INDEX)) {
        http_error(err, err_size, "status"); goto done;
    }
    a3i_head_start(head, (int)code);
    read_header(request, WINHTTP_QUERY_CONTENT_LENGTH, "content-length", head);
    read_header(request, WINHTTP_QUERY_CONTENT_RANGE, "content-range", head);
    read_header(request, WINHTTP_QUERY_RETRY_AFTER, "retry-after", head);
    if (what->head && !what->head(what->context, head)) { result = 1; goto done; }
    for (;;) {
        DWORD available = 0, read = 0;
        if (what->cancel && *what->cancel) { snprintf(err, err_size, "cancelled"); goto done; }
        if (!WinHttpQueryDataAvailable(request, &available)) { http_error(err, err_size, "receive"); goto done; }
        if (available == 0) break;
        if (available > sizeof(chunk)) available = sizeof(chunk);
        if (!WinHttpReadData(request, chunk, available, &read)) { http_error(err, err_size, "read"); goto done; }
        if (read == 0) break;
        if (!what->sink(what->context, chunk, read)) { snprintf(err, err_size, "aborted"); goto done; }
    }
    result = 0;
done:
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    return result;
}

/* ---- files ---- */
FILE *a3i_fopen(const char *path, const char *mode)
{
    wchar_t wp[A3I_PATH_MAX + 8], wm[8];
    if (!wpath(path, wp, A3I_PATH_MAX + 8) || !widen(mode, wm, 8)) return NULL;
    return _wfopen(wp, wm);
}
static DWORD attributes(const char *path)
{
    wchar_t wp[A3I_PATH_MAX + 8];
    return wpath(path, wp, A3I_PATH_MAX + 8) ? GetFileAttributesW(wp) : INVALID_FILE_ATTRIBUTES;
}
int a3i_is_dir(const char *path) { DWORD a = attributes(path); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
int a3i_is_file(const char *path) { DWORD a = attributes(path); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
int a3i_is_link(const char *path) { DWORD a = attributes(path); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT); }
int a3i_mkdirs(const char *dir)
{
    wchar_t wp[A3I_PATH_MAX + 8];
    size_t i, start = 0;
    if (!wpath(dir, wp, A3I_PATH_MAX + 8)) return -1;
    if (!wcsncmp(wp, L"\\\\?\\", 4)) start = 4;
    if (wp[start] && wp[start + 1] == L':') start += 3;                 /* C:\ */
    else if (wp[0] == L'\\' && wp[1] == L'\\') {                        /* \\server\share\ */
        int slashes = 0;
        for (start = 2; wp[start] && slashes < 2; ++start) if (wp[start] == L'\\') ++slashes;
    }
    for (i = start; wp[i]; ++i) {
        if (wp[i] != L'\\') continue;
        wp[i] = 0;
        if (!CreateDirectoryW(wp, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) { wp[i] = L'\\'; return -1; }
        wp[i] = L'\\';
    }
    if (!CreateDirectoryW(wp, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return -1;
    return a3i_is_dir(dir) ? 0 : -1;
}
int a3i_replace(const char *from, const char *to)
{
    wchar_t a[A3I_PATH_MAX + 8], b[A3I_PATH_MAX + 8];
    if (!wpath(from, a, A3I_PATH_MAX + 8) || !wpath(to, b, A3I_PATH_MAX + 8)) return -1;
    return MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1;
}
int a3i_remove(const char *path)
{
    wchar_t wp[A3I_PATH_MAX + 8];
    return wpath(path, wp, A3I_PATH_MAX + 8) && DeleteFileW(wp) ? 0 : -1;
}
long long a3i_file_size(const char *path)
{
    wchar_t wp[A3I_PATH_MAX + 8];
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!wpath(path, wp, A3I_PATH_MAX + 8) || !GetFileAttributesExW(wp, GetFileExInfoStandard, &data) ||
        (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return -1;
    return ((long long)data.nFileSizeHigh << 32) | data.nFileSizeLow;
}
long long a3i_free_space(const char *dir)
{
    wchar_t wp[A3I_PATH_MAX + 8];
    ULARGE_INTEGER available;
    if (!wpath(dir, wp, A3I_PATH_MAX + 8) || !GetDiskFreeSpaceExW(wp, &available, NULL, NULL)) return -1;
    return (long long)available.QuadPart;
}
void a3i_finish_file(const char *path, int executable) { (void)path; (void)executable; }

int a3i_rmdir(const char *dir)
{
    wchar_t wp[A3I_PATH_MAX + 8];
    return wpath(dir, wp, A3I_PATH_MAX + 8) && RemoveDirectoryW(wp) ? 0 : -1;
}
int a3i_list_dirs(const char *dir, char names[][256], int max)
{
    wchar_t wp[A3I_PATH_MAX + 8];
    WIN32_FIND_DATAW found;
    HANDLE find;
    int n = 0;
    size_t len;
    if (!wpath(dir, wp, A3I_PATH_MAX + 4)) return 0;
    len = wcslen(wp);
    wcscpy(wp + len, L"\\*");
    find = FindFirstFileW(wp, &found);
    if (find == INVALID_HANDLE_VALUE) return 0;
    do {
        char name[256];
        if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || found.cFileName[0] == L'.') continue;
        if (!WideCharToMultiByte(CP_UTF8, 0, found.cFileName, -1, name, sizeof(name), NULL, NULL)) continue;
        snprintf(names[n++], 256, "%s", name);
    } while (n < max && FindNextFileW(find, &found));
    FindClose(find);
    return n;
}
/* SHFileOperation wants double-NUL-terminated paths without the \\?\ prefix. */
static int shell_path(const char *utf8, wchar_t *out, size_t count)
{
    size_t n, i;
    if (!widen(utf8, out, (int)count - 1)) return 0;
    for (i = 0; out[i]; ++i) if (out[i] == L'/') out[i] = L'\\';
    n = wcslen(out);
    if (n + 2 > count) return 0;
    out[n + 1] = 0;
    return 1;
}
int a3i_copy_tree(const char *from, const char *to)
{
    wchar_t a[A3I_PATH_MAX + 2], b[A3I_PATH_MAX + 2];
    SHFILEOPSTRUCTW op;
    if (!shell_path(from, a, A3I_PATH_MAX + 2) || !shell_path(to, b, A3I_PATH_MAX + 2)) return -1;
    memset(&op, 0, sizeof(op));
    op.wFunc = FO_COPY;
    op.pFrom = a;
    op.pTo = b;
    op.fFlags = FOF_NOCONFIRMATION | FOF_NOCONFIRMMKDIR | FOF_NOERRORUI | FOF_SILENT;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted ? 0 : -1;
}
/* Sends a folder to the Recycle Bin (the Windows installer UI). */
int a3i_win_recycle(const char *path)
{
    wchar_t a[A3I_PATH_MAX + 2];
    SHFILEOPSTRUCTW op;
    if (!shell_path(path, a, A3I_PATH_MAX + 2)) return -1;
    memset(&op, 0, sizeof(op));
    op.wFunc = FO_DELETE;
    op.pFrom = a;
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted ? 0 : -1;
}
void a3i_cache_dir(char *out, size_t size)
{
    PWSTR known = NULL;
    out[0] = 0;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &known))) {
        char base[A3I_PATH_MAX];
        narrow(known, base, A3I_PATH_MAX);
        snprintf(out, size, "%s/FlightCore/A380X Installer", base);
        if (a3i_mkdirs(out) != 0) out[0] = 0;
    }
    CoTaskMemFree(known);
}

/* ---- X-Plane 12 ---- */
static char *slurp(const wchar_t *path)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, read = 0;
    char *text;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    size = GetFileSize(f, NULL);
    if (size == INVALID_FILE_SIZE || size > (4u << 20) || !(text = malloc(size + 1))) { CloseHandle(f); return NULL; }
    if (!ReadFile(f, text, size, &read, NULL)) read = 0;
    text[read] = 0;
    CloseHandle(f);
    return text;
}
static int add_wide(const wchar_t *dir, char list[][2048], int n, int max)
{
    char utf8[A3I_PATH_MAX];
    narrow(dir, utf8, A3I_PATH_MAX);
    return utf8[0] ? a3i_add_candidate(utf8, list, n, max) : n;
}
static int add_steam(const wchar_t *steam, char list[][2048], int n, int max)
{
    wchar_t path[A3I_PATH_MAX];
    char *text;
    _snwprintf(path, A3I_PATH_MAX - 1, L"%ls\\steamapps\\common\\X-Plane 12", steam); path[A3I_PATH_MAX - 1] = 0;
    n = add_wide(path, list, n, max);
    _snwprintf(path, A3I_PATH_MAX - 1, L"%ls\\steamapps\\libraryfolders.vdf", steam); path[A3I_PATH_MAX - 1] = 0;
    if ((text = slurp(path))) { n = a3i_parse_steam_libraries(text, list, n, max); free(text); }
    return n;
}
int a3i_detect_xplane(char list[][2048], int max)
{
    wchar_t path[A3I_PATH_MAX], value[A3I_PATH_MAX];
    PWSTR known = NULL;
    DWORD size;
    char *text;
    int n = 0;
    const wchar_t *drives = L"CDEFGH";
    /* the X-Plane installer's list of installs */
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &known))) {
        _snwprintf(path, A3I_PATH_MAX - 1, L"%ls\\x-plane_install_12.txt", known); path[A3I_PATH_MAX - 1] = 0;
        if ((text = slurp(path))) { n = a3i_parse_install_txt(text, list, n, max); free(text); }
    }
    CoTaskMemFree(known); known = NULL;
    /* Steam */
    size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, NULL, value, &size) == ERROR_SUCCESS)
        n = add_steam(value, list, n, max);
    size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath", RRF_RT_REG_SZ, NULL, value, &size) == ERROR_SUCCESS)
        n = add_steam(value, list, n, max);
    n = add_steam(L"C:\\Program Files (x86)\\Steam", list, n, max);
    /* usual places of the standalone version */
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Desktop, 0, NULL, &known))) {
        _snwprintf(path, A3I_PATH_MAX - 1, L"%ls\\X-Plane 12", known); path[A3I_PATH_MAX - 1] = 0;
        n = add_wide(path, list, n, max);
    }
    CoTaskMemFree(known); known = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Profile, 0, NULL, &known))) {
        _snwprintf(path, A3I_PATH_MAX - 1, L"%ls\\X-Plane 12", known); path[A3I_PATH_MAX - 1] = 0;
        n = add_wide(path, list, n, max);
    }
    CoTaskMemFree(known);
    for (; *drives; ++drives) {
        wchar_t root[32];
        _snwprintf(root, 31, L"%lc:\\X-Plane 12", *drives); root[31] = 0;
        n = add_wide(root, list, n, max);
    }
    return n;
}
int a3i_xplane_running(void)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry;
    int found = 0;
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (!_wcsicmp(entry.szExeFile, L"X-Plane.exe")) found = 1;
        } while (!found && Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}
