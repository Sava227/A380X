/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380X Installer for Windows (FlightCore Simulations), Win32. Same engine and tabs as the Mac app:
 *   Aircraft  X-Plane 12 folder, installed / latest version, Install / Update / Repair / Reinstall / Uninstall,
 *             progress and an activity log
 *   Liveries  GitHub liveries to install (check boxes), the user's own liveries, add / recycle / open folder
 *   Help      what each button does, links
 */
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "../core/a3i.h"
#include "../core/a3i_platform.h"

int a3i_win_recycle(const char *path);   /* a3i_win.c */

enum {
    ID_TABS = 100, ID_FOLDER, ID_BROWSE, ID_SHOW, ID_INSTALL, ID_UPDATE, ID_REPAIR, ID_REINSTALL, ID_UNINSTALL, ID_CANCEL,
    ID_LIST, ID_ADD, ID_TRASH, ID_OPEN, ID_REFRESH, ID_APPLY, ID_GITHUB, ID_ISSUES, ID_TEXTURES, ID_TIMER = 1
};
#define WM_INFO (WM_APP + 1)
#define THUMB_W 64
#define THUMB_H 40

typedef struct {
    char name[256], preview[A3I_PATH_MAX];
    int github, installed, excluded, wanted;
    long long size;
} Row;

static HWND window, tabs;
static HWND pages[3][40];
static int page_count[3], current_tab;
static HWND textures_box, textures_note, install_note;
static char textures_folder[A3I_PATH_MAX];
static int textures_picked;                 /* the user chose for this folder; else the box shows what is installed */
static HWND folder_box, browse_button, show_button, installed_value, latest_value, badge_value, location_value;
static HWND install_button, update_button, repair_button, reinstall_button, uninstall_button, cancel_button, bar, status_value, detail_value, log_edit;
static HWND list, add_button, trash_button, open_button, refresh_button, apply_button, help_edit;
static HWND secondary[16];
static int secondary_count;
static HFONT font, bold_font, title_font, small_font, heading_font, mono_font;
static HICON logo_small, logo_large;
static double k = 1.0;
static A3iProgress progress;
static A3iOptions run_options;
static char run_dir[A3I_PATH_MAX], folders[16][2048];
static volatile LONG worker_running;
static A3iInfo *info;
static int checking, filling, status_error, close_after, badge_color, shown_log, keep_result;
static unsigned check_serial;
static Row rows[A3I_MAX_LIVERIES];
static int row_count;
static HIMAGELIST images;
static double last_time, speed;
static long long last_bytes;

/* ---- helpers ------------------------------------------------------------------------------------------ */
static int S(double v) { return (int)(v * k + 0.5); }
static void set_text(HWND control, const char *utf8)
{
    wchar_t text[1400];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, text, 1400)) text[0] = 0;
    SetWindowTextW(control, text);
}
static void widen_path(const char *utf8, wchar_t *out, int count)
{
    wchar_t *c;
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, count)) out[0] = 0;
    for (c = out; *c; ++c) if (*c == L'/') *c = L'\\';
}
static HWND make(int tab, const wchar_t *cls, const wchar_t *text, DWORD style, double x, double y, double w, double h, int id, HFONT f)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | (tab <= 0 ? WS_VISIBLE : 0) | style, S(x), S(y), S(w), S(h), window,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
    if (tab >= 0 && page_count[tab] < 40) pages[tab][page_count[tab]++] = c;
    return c;
}
static HWND note(int tab, const wchar_t *text, double x, double y, double w, double h, DWORD style)
{
    HWND c = make(tab, L"STATIC", text, SS_LEFT | style, x, y, w, h, 0, small_font);
    if (secondary_count < 16) secondary[secondary_count++] = c;
    return c;
}
static int is_secondary(HWND c)
{
    int i;
    for (i = 0; i < secondary_count; ++i) if (secondary[i] == c) return 1;
    return 0;
}
static void selected_folder(char *out, size_t size)
{
    wchar_t text[A3I_PATH_MAX];
    size_t n;
    GetWindowTextW(folder_box, text, A3I_PATH_MAX);
    if (!WideCharToMultiByte(CP_UTF8, 0, text, -1, out, (int)size, NULL, NULL)) out[0] = 0;
    n = strlen(out);
    while (n > 3 && (out[n - 1] == '\\' || out[n - 1] == '/' || out[n - 1] == ' ')) out[--n] = 0;
}
static void target_folder(char *out, size_t size)
{
    char path[A3I_PATH_MAX];
    selected_folder(path, sizeof(path));
    if (!a3i_is_xplane_dir(path)) { out[0] = 0; return; }
    a3i_target_path(path, out, size);
}
static void open_path(const char *utf8)
{
    wchar_t wide[A3I_PATH_MAX];
    widen_path(utf8, wide, A3I_PATH_MAX);
    ShellExecuteW(window, L"open", wide, NULL, NULL, SW_SHOWNORMAL);
}
static void append_log(const char *utf8)
{
    wchar_t line[600];
    SYSTEMTIME t;
    int len;
    GetLocalTime(&t);
    _snwprintf(line, 599, L"%02d:%02d:%02d  ", t.wHour, t.wMinute, t.wSecond);
    line[599] = 0;
    len = (int)wcslen(line);
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, line + len, 560 - len)) line[len] = 0;
    wcscat(line, L"\r\n");
    len = GetWindowTextLengthW(log_edit);
    SendMessageW(log_edit, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    SendMessageW(log_edit, EM_REPLACESEL, FALSE, (LPARAM)line);
}
static void show_tab(int tab)
{
    int t, i;
    current_tab = tab;
    for (t = 0; t < 3; ++t)
        for (i = 0; i < page_count[t]; ++i) ShowWindow(pages[t][i], t == tab ? SW_SHOW : SW_HIDE);
    TabCtrl_SetCurSel(tabs, tab);
    InvalidateRect(window, NULL, TRUE);
}

/* ---- liveries list ------------------------------------------------------------------------------------ */
static const char *row_status(const Row *r)
{
    int have = r->installed && !r->excluded;
    if (!r->github) return "Installed";
    if (r->wanted && !have) return info && info->state == A3I_TARGET_OURS ? "Will be installed" : "Installed with the A380X";
    if (!r->wanted && r->installed) return "Will be removed";
    if (!r->wanted) return "Not installed";
    return "Installed";
}
static int pending_changes(void)
{
    int i, n = 0;
    for (i = 0; i < row_count; ++i) if (rows[i].github && rows[i].wanted != (rows[i].installed && !rows[i].excluded)) ++n;
    return n;
}
static void set_subitem(int item, int column, const char *utf8)
{
    wchar_t text[300];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, text, 300)) text[0] = 0;
    ListView_SetItemText(list, item, column, text);
}
/* Preview image scaled into a THUMB_W x THUMB_H tile (Windows' own thumbnail of the file). */
static int thumbnail(const char *utf8)
{
    static const GUID iid_factory = {0xbcc18b79, 0xba16, 0x442f, {0x80, 0xc4, 0x8a, 0x59, 0xc3, 0x0c, 0x46, 0x3b}};
    wchar_t path[A3I_PATH_MAX];
    IShellItemImageFactory *factory = NULL;
    HBITMAP picture = NULL;
    SIZE size = {THUMB_W * 2, THUMB_H * 2};
    int index = 0;
    if (!utf8[0]) return 0;
    widen_path(utf8, path, A3I_PATH_MAX);
    if (FAILED(SHCreateItemFromParsingName(path, NULL, &iid_factory, (void **)&factory)) || !factory) return 0;
    if (SUCCEEDED(factory->lpVtbl->GetImage(factory, size, SIIGBF_RESIZETOFIT, &picture)) && picture) {
        BITMAP shape;
        HDC screen = GetDC(NULL), from = CreateCompatibleDC(screen), to = CreateCompatibleDC(screen);
        HBITMAP tile = CreateCompatibleBitmap(screen, THUMB_W, THUMB_H);
        HGDIOBJ old_from, old_to;
        RECT all = {0, 0, THUMB_W, THUMB_H};
        double scale = 1, sx, sy;
        int w, h;
        GetObjectW(picture, sizeof(shape), &shape);
        old_from = SelectObject(from, picture);
        old_to = SelectObject(to, tile);
        FillRect(to, &all, GetSysColorBrush(COLOR_WINDOW));
        if (shape.bmWidth > 0 && shape.bmHeight > 0) {
            sx = THUMB_W / (double)shape.bmWidth;
            sy = THUMB_H / (double)shape.bmHeight;
            scale = sx < sy ? sx : sy;
        }
        w = (int)(shape.bmWidth * scale); h = (int)(shape.bmHeight * scale);
        SetStretchBltMode(to, HALFTONE);
        StretchBlt(to, (THUMB_W - w) / 2, (THUMB_H - h) / 2, w, h, from, 0, 0, shape.bmWidth, shape.bmHeight, SRCCOPY);
        SelectObject(from, old_from);
        SelectObject(to, old_to);
        index = ImageList_Add(images, tile, NULL);
        if (index < 0) index = 0;
        DeleteObject(tile);
        DeleteDC(from); DeleteDC(to);
        ReleaseDC(NULL, screen);
        DeleteObject(picture);
    }
    factory->lpVtbl->Release(factory);
    return index;
}
static void placeholder_image(void)
{
    HDC screen = GetDC(NULL), dc = CreateCompatibleDC(screen);
    HBITMAP tile = CreateCompatibleBitmap(screen, THUMB_W, THUMB_H);
    HGDIOBJ old = SelectObject(dc, tile);
    RECT all = {0, 0, THUMB_W, THUMB_H}, inner = {6, 6, THUMB_W - 6, THUMB_H - 6};
    HBRUSH grey = CreateSolidBrush(RGB(222, 224, 228));
    FillRect(dc, &all, GetSysColorBrush(COLOR_WINDOW));
    FillRect(dc, &inner, grey);
    SelectObject(dc, old);
    ImageList_Add(images, tile, NULL);
    DeleteObject(grey); DeleteObject(tile); DeleteDC(dc);
    ReleaseDC(NULL, screen);
}
static void fill_list(void)
{
    int i;
    filling = 1;
    ListView_DeleteAllItems(list);
    ImageList_RemoveAll(images);
    placeholder_image();
    for (i = 0; i < row_count; ++i) {
        LVITEMW item;
        wchar_t name[256];
        char size[32];
        if (!MultiByteToWideChar(CP_UTF8, 0, rows[i].name, -1, name, 256)) name[0] = 0;
        memset(&item, 0, sizeof(item));
        item.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        item.iItem = i;
        item.pszText = name;
        item.iImage = thumbnail(rows[i].preview);
        item.lParam = i;
        ListView_InsertItem(list, &item);
        set_subitem(i, 1, rows[i].github ? "GitHub" : "Your livery");
        set_subitem(i, 2, row_status(&rows[i]));
        if (rows[i].size >= 0) a3i_format_bytes(rows[i].size, size, sizeof(size)); else snprintf(size, sizeof(size), "-");
        set_subitem(i, 3, size);
        ListView_SetCheckState(list, i, rows[i].wanted);
    }
    filling = 0;
}
static void refresh_statuses(void)
{
    int i;
    for (i = 0; i < row_count; ++i) set_subitem(i, 2, row_status(&rows[i]));
}

/* ---- state ---------------------------------------------------------------------------------------------- */
static const wchar_t *download_size(void)
{
    return SendMessageW(textures_box, CB_GETCURSEL, 0, 0) == 1 ? L"" A3I_SIZE_2K : L"" A3I_SIZE_FULL;
}
static void update_buttons(void)
{
    int busy = worker_running || checking;
    int state = info ? info->state : A3I_TARGET_BAD_XP;
    int usable = state == A3I_TARGET_NEW || state == A3I_TARGET_OURS || state == A3I_TARGET_FOREIGN;
    int ours = state == A3I_TARGET_OURS, pending = pending_changes(), selected = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    wchar_t apply[64], size[64];
    EnableWindow(install_button, !busy && state == A3I_TARGET_NEW);
    EnableWindow(update_button, !busy && (ours || state == A3I_TARGET_FOREIGN));
    /* the highlighted button: Install for a new folder, Update otherwise */
    SendMessageW(install_button, BM_SETSTYLE, state == A3I_TARGET_NEW ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
    SendMessageW(update_button, BM_SETSTYLE, state == A3I_TARGET_NEW ? BS_PUSHBUTTON : BS_DEFPUSHBUTTON, TRUE);
    EnableWindow(repair_button, !busy && ours);
    EnableWindow(reinstall_button, !busy && (ours || state == A3I_TARGET_FOREIGN));
    EnableWindow(uninstall_button, !busy && ours);
    EnableWindow(folder_box, !worker_running);
    EnableWindow(browse_button, !worker_running);
    EnableWindow(cancel_button, worker_running != 0);
    EnableWindow(show_button, state != A3I_TARGET_BAD_XP);
    EnableWindow(textures_box, !worker_running && usable);   /* not "busy": leaving the folder box starts a check */
    set_text(textures_note, !busy && ours && (SendMessageW(textures_box, CB_GETCURSEL, 0, 0) == 1) != (info->textures == A3I_TEXTURES_2K) ?
             "Press Update to change the textures" : "");
    _snwprintf(size, 63, L"Download the A380X (%ls)", download_size());
    size[63] = 0;
    SetWindowTextW(install_note, size);
    if (pending) _snwprintf(apply, 63, L"Apply Changes (%d)", pending); else wcscpy(apply, L"Apply Changes");
    apply[63] = 0;
    SetWindowTextW(apply_button, apply);
    EnableWindow(apply_button, !busy && ours && pending > 0);
    EnableWindow(add_button, !worker_running && usable && state != A3I_TARGET_NEW);
    EnableWindow(open_button, usable && state != A3I_TARGET_NEW);
    EnableWindow(refresh_button, !busy);
    EnableWindow(trash_button, !worker_running && selected >= 0 && selected < row_count && !rows[selected].github && rows[selected].installed);
}
static unsigned __stdcall check_worker(void *arg)
{
    char *job = arg;   /* "<serial>\n<folder>" */
    unsigned serial = (unsigned)strtoul(job, NULL, 10);
    A3iInfo *result = calloc(1, sizeof(A3iInfo));
    if (result) a3i_check(strchr(job, '\n') + 1, result);
    if (!PostMessageW(window, WM_INFO, serial, (LPARAM)result)) free(result);
    free(job);
    return 0;
}
static void refresh_info(void)
{
    char path[A3I_PATH_MAX], *job;
    HANDLE thread;
    if (worker_running) return;
    selected_folder(path, sizeof(path));
    if (strcmp(path, textures_folder)) { textures_picked = 0; snprintf(textures_folder, sizeof(textures_folder), "%s", path); }
    ++check_serial;
    if (!a3i_is_xplane_dir(path)) {
        free(info); info = NULL;
        row_count = 0; fill_list();
        set_text(installed_value, path[0] ? "This is not an X-Plane 12 folder" : "Choose your X-Plane 12 folder");
        set_text(latest_value, "-"); set_text(badge_value, ""); set_text(location_value, "");
        checking = 0;
        update_buttons();
        return;
    }
    job = malloc(strlen(path) + 32);
    if (!job) return;
    sprintf(job, "%u\n%s", check_serial, path);
    checking = 1;
    set_text(latest_value, "Checking GitHub...");
    set_text(badge_value, "");
    update_buttons();
    thread = (HANDLE)_beginthreadex(NULL, 0, check_worker, job, 0, NULL);
    if (thread) CloseHandle(thread); else { free(job); checking = 0; update_buttons(); }
}
static void apply_info(A3iInfo *fresh)
{
    char text[700], size[32], target[A3I_PATH_MAX];
    int i, current;
    free(info);
    info = fresh;
    checking = 0;
    if (!info) { update_buttons(); return; }
    switch (info->state) {
    case A3I_TARGET_OURS:
        a3i_format_bytes(info->installed_bytes, size, sizeof(size));
        snprintf(text, sizeof(text), "Version %.7s - %s - %s%s", info->installed, info->installed_date, size,
                 info->installed_complete ? "" : " - unfinished: press Update");
        break;
    case A3I_TARGET_FOREIGN: snprintf(text, sizeof(text), "An A380X-XP12 folder not made by this installer: press Update"); break;
    case A3I_TARGET_LINK: snprintf(text, sizeof(text), "Aircraft\\A380X-XP12 is a link to another folder: rename or remove it first"); break;
    case A3I_TARGET_BAD_XP: snprintf(text, sizeof(text), "This is not an X-Plane 12 folder"); break;
    default: snprintf(text, sizeof(text), "Not installed"); break;
    }
    set_text(installed_value, text);
    current = info->online && info->state == A3I_TARGET_OURS && !strcmp(info->installed, info->latest) && info->installed_complete;
    if (!info->online) {
        set_text(latest_value, "Offline");
        set_text(badge_value, "GitHub cannot be reached"); badge_color = 3;
    } else {
        snprintf(text, sizeof(text), "Version %.7s", info->latest);
        set_text(latest_value, text);
        if (info->newer) { set_text(badge_value, "Older than yours"); badge_color = 2; }
        else if (current) { set_text(badge_value, "Up to date"); badge_color = 1; }
        else if (info->state == A3I_TARGET_OURS) {
            set_text(badge_value, strcmp(info->installed, info->latest) ? "Update available" : "Not finished"); badge_color = 2;
        }
        else { set_text(badge_value, ""); badge_color = 0; }
    }
    target_folder(target, sizeof(target));
    for (i = 0; target[i]; ++i) if (target[i] == '/') target[i] = '\\';
    set_text(location_value, target);
    if (!textures_picked) SendMessageW(textures_box, CB_SETCURSEL, info->textures == A3I_TEXTURES_2K, 0);
    row_count = 0;
    for (i = 0; i < info->livery_count && row_count < A3I_MAX_LIVERIES; ++i) {
        A3iLivery *l = &info->liveries[i];
        Row *r = &rows[row_count++];
        memset(r, 0, sizeof(*r));
        snprintf(r->name, sizeof(r->name), "%s", l->name);
        snprintf(r->preview, sizeof(r->preview), "%s", l->preview);
        r->github = l->on_github; r->installed = l->installed; r->excluded = l->excluded;
        r->wanted = r->github ? !r->excluded : 1;
        r->size = l->size;
    }
    fill_list();
    if (info->message[0]) append_log(info->message);
    if (keep_result) keep_result = 0;        /* the finished task's result stays */
    else if (!worker_running) {
        status_error = 0;
        if (info->newer) {
            snprintf(text, sizeof(text), "Your A380X (%s) is newer than the one on GitHub (%s): there is nothing to update.",
                     info->installed_version, info->latest_version);
            set_text(status_value, text);
        } else switch (info->state) {
        case A3I_TARGET_OURS:
            set_text(status_value, current ? "The A380X is installed and up to date." :
                     !info->installed_complete ? "The last run was not finished: press Update to go on." :
                     info->online ? "A new version is available: press Update." : "Installed. Connect to the internet to look for updates.");
            break;
        case A3I_TARGET_NEW: set_text(status_value, "Ready to install: choose the textures, then press Install."); break;
        case A3I_TARGET_FOREIGN: set_text(status_value, "An A380X-XP12 folder is there already: press Update to bring it to the latest version (only what changed is downloaded)."); break;
        case A3I_TARGET_LINK: set_text(status_value, "Aircraft\\A380X-XP12 is a link: the installer will not write into it."); break;
        default: set_text(status_value, "Choose your X-Plane 12 folder."); break;
        }
    }
    InvalidateRect(badge_value, NULL, TRUE);
    update_buttons();
}

/* ---- running a task -------------------------------------------------------------------------------------- */
static unsigned __stdcall install_worker(void *arg)
{
    (void)arg;
    a3i_install(run_dir, &progress, &run_options);
    InterlockedExchange(&worker_running, 0);
    return 0;
}
static void bar_marquee(int on)
{
    LONG_PTR style = GetWindowLongPtrW(bar, GWL_STYLE);
    if (on) {
        SetWindowLongPtrW(bar, GWL_STYLE, style | PBS_MARQUEE);
        SendMessageW(bar, PBM_SETMARQUEE, TRUE, 30);
    } else if (style & PBS_MARQUEE) {
        SendMessageW(bar, PBM_SETMARQUEE, FALSE, 0);
        SetWindowLongPtrW(bar, GWL_STYLE, style & ~PBS_MARQUEE);
        SendMessageW(bar, PBM_SETRANGE32, 0, 1000);
    }
}
static void bar_value(double fraction)
{
    bar_marquee(0);
    SendMessageW(bar, PBM_SETPOS, (WPARAM)(fraction < 0 ? 0 : fraction > 1 ? 1000 : fraction * 1000), 0);
}
static void start(void)
{
    HANDLE thread;
    if (a3i_xplane_running()) {
        MessageBoxW(window, L"X-Plane is running. Quit it, then try again.", L"Quit X-Plane first", MB_ICONINFORMATION);
        return;
    }
    memset(&progress, 0, sizeof(progress));
    progress.phase = A3I_LISTING;
    shown_log = 0; last_time = 0; last_bytes = 0; speed = 0;
    InterlockedExchange(&worker_running, 1);
    thread = (HANDLE)_beginthreadex(NULL, 0, install_worker, NULL, 0, NULL);
    if (!thread) { InterlockedExchange(&worker_running, 0); return; }
    CloseHandle(thread);
    show_tab(0);
    bar_marquee(1);
    update_buttons();
    SetTimer(window, ID_TIMER, 200, NULL);
}
static void run(int mode)
{
    char path[A3I_PATH_MAX];
    int i, n = 0;
    selected_folder(path, sizeof(path));
    if (worker_running || !a3i_is_xplane_dir(path)) return;
    memset(&run_options, 0, sizeof(run_options));
    run_options.mode = mode;
    run_options.textures = SendMessageW(textures_box, CB_GETCURSEL, 0, 0) == 1 ? A3I_TEXTURES_2K : A3I_TEXTURES_FULL;
    run_options.set_exclusions = 1;
    for (i = 0; i < row_count; ++i)
        if (rows[i].github && !rows[i].wanted && n < A3I_MAX_EXCLUDED) snprintf(run_options.excluded[n++], 256, "%s", rows[i].name);
    run_options.excluded_count = n;
    snprintf(run_dir, sizeof(run_dir), "%s", path);
    start();
}
/* The run has found a newer A380X here than on GitHub and changed nothing. 1 = go back to GitHub's all the same; "No" is the default. */
static int ask_older(const char *found)
{
    wchar_t text[900], wide[600];
    if (!MultiByteToWideChar(CP_UTF8, 0, found, -1, wide, 600)) wide[0] = 0;
    _snwprintf(text, 899, L"Replace your A380X with an older version?\n\n%ls\n\nChoose No to keep yours. Yes brings every file to the "
               L"version on GitHub. Your own liveries and X-Plane's preferences for the aircraft stay.", wide);
    text[899] = 0;
    return MessageBoxW(window, text, L"Older version on GitHub", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES;
}
static void show_progress(const A3iProgress *s)
{
    char text[900], detail[300] = "", done[32], total[32];
    snprintf(text, sizeof(text), "%s", s->message);
    if (s->phase == A3I_CHECKING && s->files_total > 0) {
        bar_value((double)s->files_checked / s->files_total);
        snprintf(text, sizeof(text), "Checking files: %d of %d", s->files_checked, s->files_total);
        snprintf(detail, sizeof(detail), "%s", s->current);
    } else if (s->phase == A3I_DOWNLOADING) {
        double now = GetTickCount64() / 1000.0;
        if (s->bytes_total > 0) bar_value((double)s->bytes_done / (double)s->bytes_total);
        else bar_value(s->files_needed > 0 ? (double)s->files_done / s->files_needed : 0);
        if (last_time > 0 && now - last_time >= 1.0) {
            double rate = (double)(s->bytes_done - last_bytes) / (now - last_time);
            speed = speed > 0 ? speed * 0.7 + rate * 0.3 : rate;
            last_bytes = s->bytes_done; last_time = now;
        } else if (last_time == 0) { last_bytes = s->bytes_done; last_time = now; }
        if (s->bytes_total > 0) {
            a3i_format_bytes(s->bytes_done, done, sizeof(done));
            a3i_format_bytes(s->bytes_total, total, sizeof(total));
            snprintf(text, sizeof(text), "Downloading: %s of %s (file %d of %d)", done, total,
                     s->files_done + 1 > s->files_needed ? s->files_needed : s->files_done + 1, s->files_needed);
            if (speed > 1000) {
                char rate[32], more[96];
                double left = (double)(s->bytes_total - s->bytes_done) / speed;
                a3i_format_bytes((long long)speed, rate, sizeof(rate));
                if (left >= 90) snprintf(more, sizeof(more), " - %s/s - %.0f min left", rate, left / 60);
                else snprintf(more, sizeof(more), " - %s/s - %.0f s left", rate, left);
                strncat(text, more, sizeof(text) - strlen(text) - 1);
            }
        } else if (s->files_needed > 0) {
            snprintf(text, sizeof(text), "%s %d of %d", s->message, s->files_done, s->files_needed);
        }
        snprintf(detail, sizeof(detail), "%s", s->current);
    } else if (s->phase >= A3I_DONE) {
        bar_value(s->phase == A3I_DONE ? 1.0 : (s->bytes_total > 0 ? (double)s->bytes_done / (double)s->bytes_total : 0));
        if (s->phase == A3I_DONE && run_options.mode != A3I_MODE_UNINSTALL)
            snprintf(detail, sizeof(detail), "Start X-Plane and pick the A380X in the aircraft list.");
    }
    status_error = s->phase == A3I_FAILED;
    set_text(status_value, text);
    set_text(detail_value, detail);
    for (; shown_log < s->log_count; ++shown_log)
        if (s->log_count - shown_log <= A3I_LOG_LINES) append_log(s->log[shown_log % A3I_LOG_LINES]);
}
static void tick(void)
{
    A3iProgress s;
    a3i_progress_copy(&s, &progress);
    show_progress(&s);
    if (worker_running) return;
    KillTimer(window, ID_TIMER);
    if (s.phase != A3I_DONE) append_log(s.message);
    else textures_picked = 0;               /* done: show what is installed; after a failure the choice stays */
    if (close_after) { DestroyWindow(window); return; }
    keep_result = 1;
    update_buttons();
    if (s.phase == A3I_OLDER && ask_older(s.message)) {
        run_options.allow_older = 1;        /* the same run again, with the liveries and textures chosen for it */
        start();
    } else refresh_info();
}

/* ---- commands --------------------------------------------------------------------------------------------- */
static int ask(const wchar_t *title, const wchar_t *text, UINT icon)
{
    return MessageBoxW(window, text, title, MB_YESNO | icon) == IDYES;
}
static int pick_folder(const wchar_t *title, wchar_t *out)
{
    BROWSEINFOW browse;
    PIDLIST_ABSOLUTE item;
    int ok;
    memset(&browse, 0, sizeof(browse));
    browse.hwndOwner = window;
    browse.lpszTitle = title;
    browse.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    item = SHBrowseForFolderW(&browse);
    if (!item) return 0;
    ok = SHGetPathFromIDListW(item, out) != 0;
    CoTaskMemFree(item);
    return ok;
}
static void browse_xplane(void)
{
    wchar_t path[MAX_PATH];
    char utf8[A3I_PATH_MAX];
    LRESULT index;
    if (!pick_folder(L"Select your X-Plane 12 folder (the one with Aircraft, Resources and X-Plane.exe)", path)) return;
    WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof(utf8), NULL, NULL);
    if (!a3i_is_xplane_dir(utf8)) {
        MessageBoxW(window, L"Choose the folder that contains Aircraft, Resources and X-Plane.exe.", L"That is not an X-Plane 12 folder", MB_ICONWARNING);
        return;
    }
    index = SendMessageW(folder_box, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)path);
    if (index == CB_ERR) index = SendMessageW(folder_box, CB_ADDSTRING, 0, (LPARAM)path);
    SendMessageW(folder_box, CB_SETCURSEL, (WPARAM)index, 0);
    refresh_info();
}
static void add_livery(void)
{
    wchar_t path[MAX_PATH];
    char utf8[A3I_PATH_MAX], xplane[A3I_PATH_MAX], err[512], line[700];
    if (!pick_folder(L"Select a livery folder (with an objects or textures folder inside)", path)) return;
    WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof(utf8), NULL, NULL);
    selected_folder(xplane, sizeof(xplane));
    if (a3i_import_livery(xplane, utf8, err, sizeof(err)) == 0) {
        snprintf(line, sizeof(line), "Added livery %s", strrchr(utf8, '\\') ? strrchr(utf8, '\\') + 1 : utf8);
        append_log(line);
    } else {
        wchar_t wide[512];
        MultiByteToWideChar(CP_UTF8, 0, err, -1, wide, 512);
        MessageBoxW(window, wide, L"The livery was not added", MB_ICONWARNING);
    }
    refresh_info();
}
static void trash_livery(void)
{
    int selected = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    char target[A3I_PATH_MAX], folder[A3I_PATH_MAX], line[400];
    wchar_t question[400], name[300];
    if (selected < 0 || selected >= row_count || rows[selected].github) return;
    MultiByteToWideChar(CP_UTF8, 0, rows[selected].name, -1, name, 300);
    _snwprintf(question, 399, L"Move \"%ls\" to the Recycle Bin? You can restore it from there.", name);
    question[399] = 0;
    if (!ask(L"Remove livery", question, MB_ICONWARNING)) return;
    target_folder(target, sizeof(target));
    snprintf(folder, sizeof(folder), "%s/liveries/%s", target, rows[selected].name);
    if (a3i_win_recycle(folder) == 0) { snprintf(line, sizeof(line), "Moved livery %s to the Recycle Bin", rows[selected].name); append_log(line); }
    else MessageBoxW(window, L"The livery could not be moved to the Recycle Bin.", L"Remove livery", MB_ICONWARNING);
    refresh_info();
}
static void command(int id)
{
    char target[A3I_PATH_MAX], liveries[A3I_PATH_MAX];
    wchar_t question[400];
    switch (id) {
    case ID_BROWSE: browse_xplane(); break;
    case ID_SHOW:
        target_folder(target, sizeof(target));
        if (target[0] && a3i_is_dir(target)) open_path(target);
        else { selected_folder(target, sizeof(target)); if (target[0]) open_path(target); }
        break;
    case ID_INSTALL: run(A3I_MODE_UPDATE); break;
    case ID_UPDATE:
        if (info && info->state == A3I_TARGET_FOREIGN &&
            !ask(L"Update", L"Update this A380X-XP12 folder?\n\nIt was not installed by this installer. Update compares every file with "
                 L"GitHub (this reads the whole folder once) and downloads only the ones that are missing or different. Your liveries, "
                 L"X-Plane's preferences, settings you edited and other extra files stay.", MB_ICONQUESTION)) break;
        run(A3I_MODE_UPDATE);
        break;
    case ID_REPAIR: run(A3I_MODE_REPAIR); break;
    case ID_REINSTALL:
        _snwprintf(question, 399, L"Install the A380X again?\n\nEvery file is downloaded again (%ls) and replaces the installed one, "
                   L"also fcu-calibration.ini and door_timing.ini if you edited them. Your liveries and X-Plane's preferences for the "
                   L"aircraft are kept.", download_size());
        question[399] = 0;
        if (ask(L"Reinstall", question, MB_ICONQUESTION)) run(A3I_MODE_REINSTALL);
        break;
    case ID_UNINSTALL:
        if (ask(L"Uninstall", L"Uninstall the A380X?\n\nAll A380X files this installer installed are deleted. Your own liveries stay. "
                L"You can install it again at any time.", MB_ICONWARNING)) run(A3I_MODE_UNINSTALL);
        break;
    case ID_CANCEL:
        if (worker_running) { progress.cancel = 1; SetWindowTextW(status_value, L"Cancelling..."); }
        break;
    case ID_APPLY: run(A3I_MODE_UPDATE); break;
    case ID_ADD: add_livery(); break;
    case ID_TRASH: trash_livery(); break;
    case ID_OPEN:
        target_folder(target, sizeof(target));
        if (!target[0]) break;
        snprintf(liveries, sizeof(liveries), "%s/liveries", target);
        a3i_mkdirs(liveries);
        open_path(liveries);
        break;
    case ID_REFRESH: refresh_info(); break;
    case ID_GITHUB: ShellExecuteW(window, L"open", L"https://github.com/" A3I_OWNER L"/" A3I_REPO, NULL, NULL, SW_SHOWNORMAL); break;
    case ID_ISSUES: ShellExecuteW(window, L"open", L"https://github.com/" A3I_OWNER L"/" A3I_REPO L"/issues", NULL, NULL, SW_SHOWNORMAL); break;
    default: break;
    }
}

/* ---- layout ------------------------------------------------------------------------------------------------ */
static void create_controls(void)
{
    NONCLIENTMETRICSW metrics;
    LOGFONTW lf;
    TCITEMW tab;
    LVCOLUMNW column;
    static const wchar_t *tab_names[3] = {L"Aircraft", L"Liveries", L"Help"};
    static const wchar_t *captions[5] = {L"", L"Download only what changed",
                                         L"Check every file, fix broken ones", L"Download everything again", L"Remove the A380X files"};
    static const wchar_t *titles[5] = {L"Install", L"Update", L"Repair", L"Reinstall", L"Uninstall"};
    static const int ids[5] = {ID_INSTALL, ID_UPDATE, ID_REPAIR, ID_REINSTALL, ID_UNINSTALL};
    HWND made[5], made_note, icon;
    int i;
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    lf = metrics.lfMessageFont;
    lf.lfHeight = -S(13); font = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(11.5); small_font = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(13); lf.lfWeight = FW_SEMIBOLD; bold_font = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(17); lf.lfWeight = FW_SEMIBOLD; heading_font = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(24); lf.lfWeight = FW_BOLD; title_font = CreateFontIndirectW(&lf);
    lf = metrics.lfMessageFont; lf.lfHeight = -S(12); wcscpy(lf.lfFaceName, L"Consolas"); mono_font = CreateFontIndirectW(&lf);
    logo_small = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(2), IMAGE_ICON, S(56), S(56), 0);
    logo_large = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(2), IMAGE_ICON, S(96), S(96), 0);

    /* header (all tabs) */
    make(-1, L"STATIC", L"A380X for X-Plane 12", SS_LEFT, 90, 14, 560, 34, 0, title_font);
    note(-1, L"FlightCore Simulations", 91, 52, 400, 20, 0);
    note(-1, L"Installer " A3I_VERSION A3I_STAGE, 700, 22, 176, 18, SS_RIGHT);

    /* Aircraft */
    make(0, L"STATIC", L"X-Plane 12 folder", SS_LEFT, 30, 126, 300, 20, 0, bold_font);
    folder_box = make(0, WC_COMBOBOXW, L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL | WS_TABSTOP, 30, 150, 690, 300, ID_FOLDER, font);
    browse_button = make(0, L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, 730, 148, 140, 30, ID_BROWSE, font);
    make(0, L"BUTTON", L"Status", BS_GROUPBOX, 30, 188, 840, 160, 0, bold_font);
    make(0, L"STATIC", L"Installed", SS_LEFT, 46, 214, 140, 20, 0, bold_font);
    installed_value = make(0, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 190, 214, 664, 20, 0, font);
    make(0, L"STATIC", L"Latest on GitHub", SS_LEFT, 46, 242, 140, 20, 0, bold_font);
    latest_value = make(0, L"STATIC", L"", SS_LEFT, 190, 242, 200, 20, 0, font);
    badge_value = make(0, L"STATIC", L"", SS_LEFT, 400, 242, 450, 20, 0, bold_font);
    make(0, L"STATIC", L"Textures", SS_LEFT, 46, 274, 140, 20, 0, bold_font);
    textures_box = make(0, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP, 190, 270, 360, 120, ID_TEXTURES, font);
    SendMessageW(textures_box, CB_ADDSTRING, 0, (LPARAM)L"Full size");
    SendMessageW(textures_box, CB_ADDSTRING, 0, (LPARAM)L"2K: for 8 GB of video memory or less");
    SendMessageW(textures_box, CB_SETCURSEL, 0, 0);
    textures_note = make(0, L"STATIC", L"", SS_LEFT, 560, 274, 296, 20, 0, font);
    make(0, L"STATIC", L"Location", SS_LEFT, 46, 308, 140, 20, 0, bold_font);
    location_value = make(0, L"STATIC", L"", SS_LEFT | SS_PATHELLIPSIS, 190, 308, 500, 20, 0, font);
    show_button = make(0, L"BUTTON", L"Open Folder", BS_PUSHBUTTON | WS_TABSTOP, 710, 302, 150, 30, ID_SHOW, font);
    for (i = 0; i < 5; ++i) {
        made[i] = make(0, L"BUTTON", titles[i], (i == 1 ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON) | WS_TABSTOP, 30 + 170 * i, 360, 160, 40, ids[i], heading_font);
        made_note = note(0, captions[i], 32 + 170 * i, 404, 156, 34, SS_CENTER);
        if (i == 0) install_note = made_note;
    }
    install_button = made[0]; update_button = made[1]; repair_button = made[2]; reinstall_button = made[3]; uninstall_button = made[4];
    make(0, L"BUTTON", L"Progress", BS_GROUPBOX, 30, 442, 840, 116, 0, bold_font);
    bar = make(0, PROGRESS_CLASSW, L"", PBS_SMOOTH, 46, 470, 650, 20, 0, font);
    SendMessageW(bar, PBM_SETRANGE32, 0, 1000);
    cancel_button = make(0, L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, 720, 464, 136, 30, ID_CANCEL, font);
    status_value = make(0, L"STATIC", L"", SS_LEFT, 46, 498, 810, 36, 0, font);
    detail_value = note(0, L"", 46, 534, 810, 18, SS_PATHELLIPSIS);
    make(0, L"STATIC", L"Activity", SS_LEFT, 30, 566, 200, 20, 0, bold_font);
    log_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                               S(30), S(588), S(840), S(88), window, NULL, GetModuleHandleW(NULL), NULL);
    SendMessageW(log_edit, WM_SETFONT, (WPARAM)mono_font, TRUE);
    SendMessageW(log_edit, EM_SETLIMITTEXT, 4u << 20, 0);
    pages[0][page_count[0]++] = log_edit;

    /* Liveries */
    make(1, L"STATIC", L"Liveries", SS_LEFT, 30, 126, 300, 26, 0, heading_font);
    note(1, L"Tick the liveries to install. Unticked ones are not downloaded, and are removed if installed, when you press "
            L"Apply Changes (or Install / Update). Your own liveries are never touched.", 30, 154, 840, 36, 0);
    list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", WS_CHILD | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                           S(30), S(196), S(840), S(432), window, (HMENU)(INT_PTR)ID_LIST, GetModuleHandleW(NULL), NULL);
    SendMessageW(list, WM_SETFONT, (WPARAM)font, TRUE);
    ListView_SetExtendedListViewStyle(list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    pages[1][page_count[1]++] = list;
    images = ImageList_Create(THUMB_W, THUMB_H, ILC_COLOR24, 8, 8);
    ListView_SetImageList(list, images, LVSIL_SMALL);
    {
        static const wchar_t *names[4] = {L"Livery", L"Source", L"Status", L"Size"};
        static const int widths[4] = {390, 140, 180, 110};
        for (i = 0; i < 4; ++i) {
            memset(&column, 0, sizeof(column));
            column.mask = LVCF_TEXT | LVCF_WIDTH;
            column.pszText = (wchar_t *)names[i];
            column.cx = S(widths[i]);
            ListView_InsertColumn(list, i, &column);
        }
    }
    add_button = make(1, L"BUTTON", L"Add Livery...", BS_PUSHBUTTON | WS_TABSTOP, 30, 640, 140, 32, ID_ADD, font);
    trash_button = make(1, L"BUTTON", L"Move to Recycle Bin", BS_PUSHBUTTON | WS_TABSTOP, 178, 640, 170, 32, ID_TRASH, font);
    open_button = make(1, L"BUTTON", L"Open Folder", BS_PUSHBUTTON | WS_TABSTOP, 356, 640, 130, 32, ID_OPEN, font);
    refresh_button = make(1, L"BUTTON", L"Refresh", BS_PUSHBUTTON | WS_TABSTOP, 494, 640, 110, 32, ID_REFRESH, font);
    apply_button = make(1, L"BUTTON", L"Apply Changes", BS_PUSHBUTTON | WS_TABSTOP, 690, 640, 180, 32, ID_APPLY, bold_font);

    /* Help */
    icon = make(2, L"STATIC", L"", SS_ICON | SS_REALSIZECONTROL, 40, 130, 96, 96, 0, font);
    if (logo_large) SendMessageW(icon, STM_SETICON, (WPARAM)logo_large, 0);
    make(2, L"STATIC", L"FlightCore Simulations", SS_LEFT, 150, 132, 500, 30, 0, heading_font);
    note(2, L"A380X for X-Plane 12 - Installer " A3I_VERSION A3I_STAGE L" - downloads from github.com/" A3I_OWNER L"/" A3I_REPO, 151, 166, 700, 20, 0);
    make(2, L"BUTTON", L"GitHub Page", BS_PUSHBUTTON | WS_TABSTOP, 150, 194, 150, 30, ID_GITHUB, font);
    make(2, L"BUTTON", L"Report a Problem", BS_PUSHBUTTON | WS_TABSTOP, 310, 194, 170, 30, ID_ISSUES, font);
    help_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT",
        L"INSTALL\r\nDownloads the A380X from GitHub into X-Plane 12\\Aircraft\\A380X-XP12 (" A3I_SIZE_FULL L", with 2K textures "
        A3I_SIZE_2K L"). Every file is checked against GitHub's checksum.\r\n\r\n"
        L"UPDATE\r\nBrings an installed A380X to the latest version without installing it again: only the files that changed on GitHub "
        L"are downloaded. Your liveries, X-Plane's preferences for the aircraft and the settings you edited (fcu-calibration.ini, "
        L"plugins\\A380XDoors\\door_timing.ini) stay. It also works on an A380X-XP12 folder installed by hand: the first update compares "
        L"every file with GitHub (this reads the whole folder once) and then downloads only the ones that differ. If your A380X is newer "
        L"than the one on GitHub, the installer asks before it changes anything.\r\n\r\n"
        L"REPAIR\r\nChecks the checksum of every installed file and downloads the ones that are missing or damaged. Settings you edited "
        L"stay. Use it if the aircraft behaves oddly after a crash or an interrupted download.\r\n\r\n"
        L"REINSTALL\r\nInstalls again: downloads every file and replaces what is there, also the settings you edited. X-Plane's "
        L"preferences for the aircraft and your own liveries are kept.\r\n\r\n"
        L"UNINSTALL\r\nRemoves every file this installer installed. Your own liveries stay; the folder is removed when nothing else is in it.\r\n\r\n"
        L"TEXTURES\r\nFull size is for graphics cards with more than 8 GB of video memory. With 8 GB or less choose 2K: it needs about "
        L"0.7 GB less video memory and a smaller download. The cockpit lettering looks the same from the seat; only very close views and "
        L"small notes on the fuselage are softer. Choose it and press Update; you can change back at any time. With 2K leave X-Plane's "
        L"texture quality in the middle or higher. Liveries you added yourself keep their size.\r\n\r\n"
        L"LIVERIES\r\nTick the liveries to install and press Apply Changes. Add Livery... copies a livery folder (with objects or textures "
        L"inside) into the aircraft; Move to Recycle Bin removes one of your own liveries (it can be restored from the Recycle Bin).\r\n\r\n"
        L"GOOD TO KNOW\r\n"
        L"- Quit X-Plane before installing, updating or removing anything.\r\n"
        L"- If Aircraft\\A380X-XP12 is a link to another folder, the installer does not write into it.\r\n"
        L"- GitHub limits how often one network can ask for the file list (60 times an hour). The installer needs it once per new version "
        L"and remembers it; if the limit is reached it tells you when to try again.\r\n"
        L"- Large files that are in no release of the A380X on GitHub have a monthly download limit for all players together. When it is "
        L"used up, the installer says so and keeps what it has: get the complete zip from the forum post, or press Update again "
        L"later.\r\n"
        L"- You can stop a download with Cancel and continue later with Update: what was already downloaded is kept.\r\n"
        L"- Windows SmartScreen may warn about this app (it is not code-signed): click More info, then Run anyway.",
        WS_CHILD | WS_VSCROLL | ES_MULTILINE | ES_READONLY, S(30), S(240), S(840), S(436), window, NULL, GetModuleHandleW(NULL), NULL);
    SendMessageW(help_edit, WM_SETFONT, (WPARAM)font, TRUE);
    pages[2][page_count[2]++] = help_edit;

    /* the tab control last, sent to the back: the pages' controls are drawn over its display area */
    tabs = make(-1, WC_TABCONTROLW, L"", WS_CLIPSIBLINGS | WS_TABSTOP, 14, 84, 872, 604, ID_TABS, font);
    for (i = 0; i < 3; ++i) {
        memset(&tab, 0, sizeof(tab));
        tab.mask = TCIF_TEXT;
        tab.pszText = (wchar_t *)tab_names[i];
        TabCtrl_InsertItem(tabs, i, &tab);
    }
    SetWindowPos(tabs, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
static void load_folders(void)
{
    int i, n = a3i_detect_xplane(folders, 16);
    for (i = 0; i < n; ++i) {
        wchar_t text[A3I_PATH_MAX];
        widen_path(folders[i], text, A3I_PATH_MAX);
        SendMessageW(folder_box, CB_ADDSTRING, 0, (LPARAM)text);
    }
    if (n) SendMessageW(folder_box, CB_SETCURSEL, 0, 0);
}

/* ---- window procedure --------------------------------------------------------------------------------------- */
static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_COMMAND:
        if (LOWORD(wparam) == ID_FOLDER) {
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                LRESULT index = SendMessageW(folder_box, CB_GETCURSEL, 0, 0);
                wchar_t text[A3I_PATH_MAX];
                if (index != CB_ERR && SendMessageW(folder_box, CB_GETLBTEXTLEN, (WPARAM)index, 0) < A3I_PATH_MAX) {
                    SendMessageW(folder_box, CB_GETLBTEXT, (WPARAM)index, (LPARAM)text);
                    SetWindowTextW(folder_box, text);
                }
                refresh_info();
            } else if (HIWORD(wparam) == CBN_KILLFOCUS) refresh_info();
            return 0;
        }
        if (LOWORD(wparam) == ID_TEXTURES) {
            if (HIWORD(wparam) == CBN_SELCHANGE) { textures_picked = 1; update_buttons(); }
            return 0;
        }
        if (HIWORD(wparam) == BN_CLICKED) command(LOWORD(wparam));
        return 0;
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)lparam;
        if (n->hwndFrom == tabs && n->code == TCN_SELCHANGE) { show_tab(TabCtrl_GetCurSel(tabs)); return 0; }
        if (n->hwndFrom == list && (n->code == LVN_ITEMCHANGING || n->code == LVN_ITEMCHANGED)) {
            NMLISTVIEW *v = (NMLISTVIEW *)lparam;
            int changed_check = (v->uChanged & LVIF_STATE) && ((v->uNewState ^ v->uOldState) & LVIS_STATEIMAGEMASK);
            if (n->code == LVN_ITEMCHANGING && changed_check && !filling && v->iItem >= 0 && v->iItem < row_count &&
                (!rows[v->iItem].github || worker_running))
                return TRUE;   /* your own liveries are always kept; no changes while a task runs */
            if (n->code == LVN_ITEMCHANGED && !filling && v->iItem >= 0 && v->iItem < row_count) {
                if (changed_check) {
                    rows[v->iItem].wanted = ListView_GetCheckState(list, v->iItem) != 0;
                    refresh_statuses();
                }
                update_buttons();
            }
        }
        return 0;
    }
    case WM_TIMER:
        if (wparam == ID_TIMER) tick();
        return 0;
    case WM_INFO:
        if ((unsigned)wparam == check_serial && !worker_running) apply_info((A3iInfo *)lparam);
        else free((void *)lparam);
        return 0;
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wparam;
        HWND c = (HWND)lparam;
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        if (c == badge_value) SetTextColor(dc, badge_color == 1 ? RGB(20, 140, 60) : badge_color == 2 ? RGB(200, 110, 0) :
                                                badge_color == 3 ? RGB(200, 30, 30) : GetSysColor(COLOR_WINDOWTEXT));
        else if (c == status_value && status_error) SetTextColor(dc, RGB(200, 30, 30));
        else if (c == textures_note) SetTextColor(dc, RGB(200, 110, 0));
        else if (is_secondary(c)) SetTextColor(dc, RGB(96, 96, 104));
        else SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (logo_small) DrawIconEx(dc, S(22), S(16), logo_small, S(56), S(56), 0, NULL, DI_NORMAL);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CLOSE:
        if (worker_running) {
            progress.cancel = 1;
            close_after = 1;
            SetWindowTextW(status_value, L"Cancelling...");
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command_line, int show_command)
{
    INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES};
    WNDCLASSEXW cls;
    RECT rect;
    HDC screen;
    MSG msg;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    (void)previous; (void)command_line;
    InitCommonControlsEx(&controls);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    screen = GetDC(NULL);
    k = GetDeviceCaps(screen, LOGPIXELSY) / 96.0;
    ReleaseDC(NULL, screen);
    memset(&cls, 0, sizeof(cls));
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = window_proc;
    cls.hInstance = instance;
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    cls.hIconSm = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    cls.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    cls.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    cls.lpszClassName = L"A380XInstaller";
    RegisterClassExW(&cls);
    rect.left = 0; rect.top = 0; rect.right = S(900); rect.bottom = S(700);
    AdjustWindowRectEx(&rect, style, FALSE, 0);
    window = CreateWindowExW(0, cls.lpszClassName, L"A380X Installer - FlightCore Simulations", style,
                             CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top, NULL, NULL, instance, NULL);
    if (!window) return 1;
    create_controls();
    load_folders();
    show_tab(0);
    ShowWindow(window, show_command);
    UpdateWindow(window);
    refresh_info();
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(window, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    CoUninitialize();
    return 0;
}
