#define COBJMACROS
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#include "settings.h"

#define SETTINGS_CLASS L"Jotilla.Settings"
#define SETTINGS_PAPER RGB(244, 238, 226)
#define SETTINGS_INK   RGB(58, 52, 43)

enum {
    IDC_SET_SYNC_HDR = 101,
    IDC_SET_SYNC_PATH,
    IDC_SET_CHOOSE_SYNC,
    IDC_SET_OPEN_SYNC,
    IDC_SET_INBOX_HDR,
    IDC_SET_INBOX_PATH,
    IDC_SET_CHOOSE_INBOX,
    IDC_SET_OPEN_INBOX,
    IDC_SET_ROUTES_HDR,
    IDC_SET_HINT,
    IDC_SET_TAG_EDIT,
    IDC_SET_ASSIGN_BTN,
    IDC_SET_LIST,
    IDC_SET_STATUS,
    IDC_SET_OPEN_ROUTE,
    IDC_SET_REMOVE_ROUTE
};

typedef struct SettingsWnd {
    HWND window;
    HWND sync_hdr, sync_path, choose_sync, open_sync;
    HWND inbox_hdr, inbox_path, choose_inbox, open_inbox;
    HWND routes_hdr, hint, tag_edit, assign_btn;
    HWND list, status, open_route, remove_route;
    HFONT font, bold, small_font;
    HBRUSH bg_brush;
    int dpi;
    Store *store;
    SettingsActions actions;
    wchar_t status_text[512];
} SettingsWnd;

static HWND settings_window;

static int sscale(const SettingsWnd *s, int v) { return MulDiv(v, s->dpi, 96); }

HRESULT settings_pick_folder(HWND owner, const wchar_t *initial, const wchar_t *title,
                             const wchar_t *ok_label, wchar_t out_path[STORE_PATH_CAP]) {
    IFileDialog *dialog = NULL;
    IShellItem *folder = NULL, *sel = NULL;
    PWSTR name = NULL;
    HRESULT hr_com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HRESULT hr;
    if (FAILED(hr_com) && hr_com != RPC_E_CHANGED_MODE) return hr_com;
    hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileDialog, (void **)&dialog);
    if (SUCCEEDED(hr)) {
        hr = IFileDialog_SetOptions(dialog, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT);
    }
    if (SUCCEEDED(hr) && title) hr = IFileDialog_SetTitle(dialog, title);
    if (SUCCEEDED(hr) && ok_label) hr = IFileDialog_SetOkButtonLabel(dialog, ok_label);
    if (SUCCEEDED(hr) && initial && *initial) {
        if (SUCCEEDED(SHCreateItemFromParsingName(initial, NULL, &IID_IShellItem, (void **)&folder))) {
            IFileDialog_SetFolder(dialog, folder);
        }
    }
    if (SUCCEEDED(hr)) hr = IFileDialog_Show(dialog, owner);
    if (SUCCEEDED(hr)) hr = IFileDialog_GetResult(dialog, &sel);
    if (SUCCEEDED(hr)) hr = IShellItem_GetDisplayName(sel, SIGDN_FILESYSPATH, &name);
    if (SUCCEEDED(hr)) {
        if (!name || wcslen(name) >= STORE_PATH_CAP - 32) hr = HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
        else wcscpy_s(out_path, STORE_PATH_CAP, name);
    }
    CoTaskMemFree(name);
    if (sel) IShellItem_Release(sel);
    if (folder) IShellItem_Release(folder);
    if (dialog) IFileDialog_Release(dialog);
    if (SUCCEEDED(hr_com)) CoUninitialize();
    return hr;
}

static void settings_update_buttons(SettingsWnd *s) {
    int sel = ListView_GetNextItem(s->list, -1, LVNI_SELECTED);
    BOOL valid = (sel >= 0 && (size_t)sel < s->store->configured_route_count);
    EnableWindow(s->open_route, valid);
    EnableWindow(s->remove_route, valid);
    EnableWindow(s->open_sync, s->store->has_sync_root);
    EnableWindow(s->choose_inbox, s->store->has_sync_root);
    EnableWindow(s->open_inbox, s->store->active_dir[0] != L'\0');
}

static void settings_populate(SettingsWnd *s) {
    size_t i;
    if (!s || !s->store) return;
    if (s->store->has_sync_root) {
        SetWindowTextW(s->sync_path, s->store->sync_root);
        SetWindowTextW(s->inbox_path, s->store->default_rel[0] ? s->store->default_rel : s->store->active_dir);
        if (!s->status_text[0]) {
            swprintf_s(s->status_text, 512, L"Sync root: %s", s->store->sync_root);
        }
    } else {
        SetWindowTextW(s->sync_path, L"Not configured (notes stored in local folder)");
        SetWindowTextW(s->inbox_path, s->store->active_dir);
        if (!s->status_text[0]) {
            swprintf_s(s->status_text, 512, L"Local archive: %s", s->store->active_dir);
        }
    }
    SetWindowTextW(s->status, s->status_text);

    SendMessageW(s->list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(s->list);
    for (i = 0; i < s->store->configured_route_count; ++i) {
        const StoreFolder *r = &s->store->configured_routes[i];
        LVITEMW item = {0};
        wchar_t tag_buf[TAG_NAME_CAP + 4], folder_buf[STORE_PATH_CAP + 32];
        item.mask = LVIF_TEXT;
        item.iItem = (int)i;
        item.pszText = (r->origin == CFG_ORIGIN_SHARED) ? L"Cloud" : L"Local";
        ListView_InsertItem(s->list, &item);

        swprintf_s(tag_buf, ARRAYSIZE(tag_buf), L"#%s", r->tag);
        ListView_SetItemText(s->list, (int)i, 1, tag_buf);

        if (r->origin == CFG_ORIGIN_SHARED) {
            swprintf_s(folder_buf, ARRAYSIZE(folder_buf), L"%s%s",
                       r->rel_path[0] ? r->rel_path : r->dir,
                       r->shadowed ? L" (overridden locally)" : L"");
        } else {
            wcscpy_s(folder_buf, ARRAYSIZE(folder_buf), r->dir);
        }
        ListView_SetItemText(s->list, (int)i, 2, folder_buf);
    }
    SendMessageW(s->list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(s->list, NULL, TRUE);
    settings_update_buttons(s);
}

static void settings_layout(SettingsWnd *s) {
    RECT rc;
    int m = sscale(s, 16), w, h, y;
    int btn_sync_w = sscale(s, 150), btn_open_w = sscale(s, 72);
    int btn_assign_w = sscale(s, 130), btn_bot_w = sscale(s, 108);
    int list_h;
    GetClientRect(s->window, &rc);
    w = rc.right; h = rc.bottom;
    y = m;

    MoveWindow(s->sync_hdr, m, y, max(100, w - 2 * m), sscale(s, 18), TRUE);
    y += sscale(s, 22);
    MoveWindow(s->sync_path, m, y + sscale(s, 4), max(80, w - 2 * m - btn_sync_w - btn_open_w - sscale(s, 14)), sscale(s, 20), TRUE);
    MoveWindow(s->choose_sync, w - m - btn_sync_w - btn_open_w - sscale(s, 6), y, btn_sync_w, sscale(s, 28), TRUE);
    MoveWindow(s->open_sync, w - m - btn_open_w, y, btn_open_w, sscale(s, 28), TRUE);

    y += sscale(s, 36);
    MoveWindow(s->inbox_hdr, m, y, max(100, w - 2 * m), sscale(s, 18), TRUE);
    y += sscale(s, 22);
    MoveWindow(s->inbox_path, m, y + sscale(s, 4), max(80, w - 2 * m - btn_sync_w - btn_open_w - sscale(s, 14)), sscale(s, 20), TRUE);
    MoveWindow(s->choose_inbox, w - m - btn_sync_w - btn_open_w - sscale(s, 6), y, btn_sync_w, sscale(s, 28), TRUE);
    MoveWindow(s->open_inbox, w - m - btn_open_w, y, btn_open_w, sscale(s, 28), TRUE);

    y += sscale(s, 42);
    MoveWindow(s->routes_hdr, m, y, max(100, w - 2 * m), sscale(s, 18), TRUE);
    y += sscale(s, 20);
    MoveWindow(s->hint, m, y, max(100, w - 2 * m), sscale(s, 18), TRUE);
    y += sscale(s, 24);

    MoveWindow(s->tag_edit, m, y + sscale(s, 2), max(120, w - 2 * m - btn_assign_w - sscale(s, 8)), sscale(s, 24), TRUE);
    MoveWindow(s->assign_btn, w - m - btn_assign_w, y, btn_assign_w, sscale(s, 28), TRUE);
    y += sscale(s, 36);

    list_h = max(sscale(s, 90), h - y - sscale(s, 52));
    MoveWindow(s->list, m, y, max(100, w - 2 * m), list_h, TRUE);
    {
        RECT lrc;
        int col0 = sscale(s, 62), col1 = sscale(s, 130), col2;
        GetClientRect(s->list, &lrc);
        col2 = max(sscale(s, 140), lrc.right - col0 - col1 - sscale(s, 4));
        ListView_SetColumnWidth(s->list, 0, col0);
        ListView_SetColumnWidth(s->list, 1, col1);
        ListView_SetColumnWidth(s->list, 2, col2);
    }

    y = h - sscale(s, 40);
    MoveWindow(s->status, m, y + sscale(s, 5), max(80, w - 2 * m - btn_bot_w * 2 - sscale(s, 16)), sscale(s, 20), TRUE);
    MoveWindow(s->open_route, w - m - btn_bot_w * 2 - sscale(s, 8), y, btn_bot_w, sscale(s, 28), TRUE);
    MoveWindow(s->remove_route, w - m - btn_bot_w, y, btn_bot_w, sscale(s, 28), TRUE);
}

static void settings_fonts(SettingsWnd *s) {
    HFONT old_f = s->font, old_b = s->bold, old_s = s->small_font;
    HWND ctrls[12];
    int i;
    s->dpi = (int)GetDpiForWindow(s->window);
    if (!s->dpi) s->dpi = 96;
    s->font = CreateFontW(-MulDiv(9, s->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    s->bold = CreateFontW(-MulDiv(9, s->dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    s->small_font = CreateFontW(-MulDiv(8, s->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    ctrls[0] = s->sync_path; ctrls[1] = s->choose_sync; ctrls[2] = s->open_sync;
    ctrls[3] = s->inbox_path; ctrls[4] = s->choose_inbox; ctrls[5] = s->open_inbox;
    ctrls[6] = s->tag_edit; ctrls[7] = s->assign_btn; ctrls[8] = s->list;
    ctrls[9] = s->open_route; ctrls[10] = s->remove_route;
    for (i = 0; i < 11; ++i) if (ctrls[i]) SendMessageW(ctrls[i], WM_SETFONT, (WPARAM)s->font, TRUE);
    SendMessageW(s->sync_hdr, WM_SETFONT, (WPARAM)s->bold, TRUE);
    SendMessageW(s->inbox_hdr, WM_SETFONT, (WPARAM)s->bold, TRUE);
    SendMessageW(s->routes_hdr, WM_SETFONT, (WPARAM)s->bold, TRUE);
    SendMessageW(s->hint, WM_SETFONT, (WPARAM)s->small_font, TRUE);
    SendMessageW(s->status, WM_SETFONT, (WPARAM)s->small_font, TRUE);
    if (old_f) DeleteObject(old_f);
    if (old_b) DeleteObject(old_b);
    if (old_s) DeleteObject(old_s);
}

static void on_choose_sync_root(SettingsWnd *s) {
    wchar_t picked[STORE_PATH_CAP];
    HRESULT hr = settings_pick_folder(s->window, s->store->has_sync_root ? s->store->sync_root : s->store->active_dir,
                                      L"Select your Cloud Sync root folder (Google Drive, OneDrive, Dropbox)",
                                      L"Use Sync Folder", picked);
    BOOL detected = FALSE;
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
    if (FAILED(hr)) {
        MessageBoxW(s->window, L"The folder chooser could not be opened.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    if (s->actions.flush_all && !s->actions.flush_all()) {
        MessageBoxW(s->window, L"Pending notes could not be saved before changing sync root.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_set_sync_root(s->store, picked, &detected)) {
        MessageBoxW(s->window, L"The selected sync folder could not be configured. Check permissions or routes.json syntax.",
                    L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    wcscpy_s(s->status_text, 512, detected
             ? L"Detected existing routes.json \x2014 loaded shared folders and notes."
             : L"Sync root configured (Inbox created at Jotilla/Inbox).");
    if (s->actions.on_sync_root_changed) s->actions.on_sync_root_changed(detected);
    settings_populate(s);
}

static void on_choose_default_inbox(SettingsWnd *s) {
    wchar_t picked[STORE_PATH_CAP], stored[STORE_PATH_CAP];
    CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
    HRESULT hr;
    if (!s->store->has_sync_root) return;
    hr = settings_pick_folder(s->window, s->store->active_dir,
                              L"Choose Default Inbox folder (must be inside your Cloud Sync Root)",
                              L"Use Inbox Folder", picked);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
    if (FAILED(hr)) {
        MessageBoxW(s->window, L"The folder chooser could not be opened.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_classify_folder(s->store, picked, &origin, stored) || origin != CFG_ORIGIN_SHARED || !stored[0]) {
        wchar_t msg[STORE_PATH_CAP + 256];
        swprintf_s(msg, ARRAYSIZE(msg),
                   L"Default Inbox must stay inside your Cloud Sync Root:\n%s\n\n"
                   L"To put your Inbox elsewhere in your cloud drive, first set Cloud Sync Root to a higher folder (such as your Google Drive or OneDrive root).",
                   s->store->sync_root);
        MessageBoxW(s->window, msg, L"Folder outside Sync Root", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (s->actions.flush_all && !s->actions.flush_all()) {
        MessageBoxW(s->window, L"Pending notes could not be saved before changing Default Inbox.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_set_default_dir(s->store, picked)) {
        MessageBoxW(s->window, L"Could not update Default Inbox. Check folder permissions.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    swprintf_s(s->status_text, 512, L"Saved Default Inbox -> %s", s->store->default_rel);
    if (s->actions.on_routes_changed) s->actions.on_routes_changed();
    settings_populate(s);
}

static void on_assign_route(SettingsWnd *s) {
    wchar_t raw_tag[TAG_NAME_CAP], norm_tag[TAGS_CAP], picked[STORE_PATH_CAP], stored[STORE_PATH_CAP];
    wchar_t title[160];
    CfgRouteOrigin preview_origin = CFG_ORIGIN_LOCAL, final_origin = CFG_ORIGIN_LOCAL;
    unsigned moved = 0;
    HRESULT hr;

    GetWindowTextW(s->tag_edit, raw_tag, TAG_NAME_CAP);
    if (!store_normalize_tags(raw_tag, norm_tag) || !norm_tag[0] || wcschr(norm_tag, L';')) {
        MessageBoxW(s->window, L"Enter a single valid tag name (1\x2013" L"63 chars, no quotes, # or ;).",
                    L"Jotilla", MB_OK | MB_ICONINFORMATION);
        SetFocus(s->tag_edit);
        return;
    }
    swprintf_s(title, ARRAYSIZE(title), L"Choose the folder for #%s", norm_tag);
    hr = settings_pick_folder(s->window, s->store->has_sync_root ? s->store->sync_root : s->store->active_dir,
                              title, L"Assign Folder", picked);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
    if (FAILED(hr)) {
        MessageBoxW(s->window, L"The folder chooser could not be opened.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    if (store_classify_folder(s->store, picked, &preview_origin, stored) && preview_origin == CFG_ORIGIN_LOCAL) {
        wchar_t msg[STORE_PATH_CAP + 256];
        if (s->store->has_sync_root) {
            swprintf_s(msg, ARRAYSIZE(msg),
                       L"This folder is outside your configured Sync Root:\n%s\n\n"
                       L"It will be saved as a local-only route on this PC in local_config.json and will NOT sync to other devices.\n\nUse this local folder?",
                       s->store->sync_root);
        } else {
            wcscpy_s(msg, ARRAYSIZE(msg),
                     L"This folder is local and will not sync to other devices.\n"
                     L"It will be saved only on this PC in local_config.json.\n\nUse this local folder?");
        }
        if (MessageBoxW(s->window, msg, L"Local folder (not synced)", MB_YESNO | MB_ICONINFORMATION) != IDYES) return;
    }
    if (s->actions.flush_all && !s->actions.flush_all()) {
        MessageBoxW(s->window, L"Pending notes could not be saved before updating routes.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_assign_tag_route(s->store, norm_tag, picked, &final_origin, &moved)) {
        MessageBoxW(s->window, L"Could not assign tag route. Check folder permissions.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    if (final_origin == CFG_ORIGIN_SHARED) {
        swprintf_s(s->status_text, 512, L"Saved cloud route #%s -> %s%s",
                   norm_tag, stored[0] ? stored : picked, moved ? L"" : L"");
    } else {
        swprintf_s(s->status_text, 512, L"Saved local route #%s -> %s", norm_tag, picked);
    }
    if (moved > 0) {
        wchar_t suffix[64];
        swprintf_s(suffix, ARRAYSIZE(suffix), L" \x2014 moved %u %s", moved, moved == 1 ? L"note" : L"notes");
        wcscat_s(s->status_text, 512, suffix);
    }
    SetWindowTextW(s->tag_edit, L"");
    if (s->actions.on_routes_changed) s->actions.on_routes_changed();
    settings_populate(s);
}

static void on_remove_route(SettingsWnd *s) {
    int sel = ListView_GetNextItem(s->list, -1, LVNI_SELECTED);
    wchar_t tag_copy[TAG_NAME_CAP];
    CfgRouteOrigin origin;
    if (sel < 0 || (size_t)sel >= s->store->configured_route_count) return;
    wcscpy_s(tag_copy, TAG_NAME_CAP, s->store->configured_routes[sel].tag);
    origin = s->store->configured_routes[sel].origin;
    if (s->actions.flush_all && !s->actions.flush_all()) {
        MessageBoxW(s->window, L"Pending notes could not be saved before removing route.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_remove_tag_route(s->store, tag_copy, origin)) {
        MessageBoxW(s->window, L"Could not remove the selected route.", L"Jotilla", MB_OK | MB_ICONERROR);
        return;
    }
    swprintf_s(s->status_text, 512, L"Removed route for #%s", tag_copy);
    if (s->actions.on_routes_changed) s->actions.on_routes_changed();
    settings_populate(s);
}

static LRESULT CALLBACK settings_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    SettingsWnd *s = (SettingsWnd *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (message == WM_NCCREATE) {
        s = (SettingsWnd *)((CREATESTRUCTW *)lparam)->lpCreateParams;
        s->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)s);
    }
    if (!s) return DefWindowProcW(window, message, wparam, lparam);
    switch (message) {
    case WM_CREATE: {
        HINSTANCE app = GetModuleHandleW(NULL);
        COLORREF cap = SETTINGS_PAPER, ink = SETTINGS_INK;
        LVCOLUMNW col = {0};
        s->bg_brush = CreateSolidBrush(SETTINGS_PAPER);
        DwmSetWindowAttribute(window, DWMWA_CAPTION_COLOR, &cap, sizeof(cap));
        DwmSetWindowAttribute(window, DWMWA_TEXT_COLOR, &ink, sizeof(ink));

        s->sync_hdr = CreateWindowExW(0, L"STATIC",
            L"Cloud Sync Root (top folder of Google Drive / OneDrive / Dropbox \x2014 syncs any subfolder inside it)",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_SYNC_HDR, app, NULL);
        s->sync_path = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_SYNC_PATH, app, NULL);
        s->choose_sync = CreateWindowExW(0, L"BUTTON", L"Choose Sync Folder...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_CHOOSE_SYNC, app, NULL);
        s->open_sync = CreateWindowExW(0, L"BUTTON", L"Open",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_OPEN_SYNC, app, NULL);

        s->inbox_hdr = CreateWindowExW(0, L"STATIC", L"Default Inbox Folder (where untagged notes are saved)",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_INBOX_HDR, app, NULL);
        s->inbox_path = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_INBOX_PATH, app, NULL);
        s->choose_inbox = CreateWindowExW(0, L"BUTTON", L"Choose Inbox...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_CHOOSE_INBOX, app, NULL);
        s->open_inbox = CreateWindowExW(0, L"BUTTON", L"Open",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_OPEN_INBOX, app, NULL);

        s->routes_hdr = CreateWindowExW(0, L"STATIC", L"Tag-to-Folder Routes",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_ROUTES_HDR, app, NULL);
        s->hint = CreateWindowExW(0, L"STATIC",
            L"Inside sync root: synced via routes.json (Cloud). Outside sync root: local-only on this PC.",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_HINT, app, NULL);
        s->tag_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_TAG_EDIT, app, NULL);
        SendMessageW(s->tag_edit, EM_SETLIMITTEXT, TAG_NAME_CAP - 1, 0);
        SendMessageW(s->tag_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Tag (e.g. cliente-a)");
        s->assign_btn = CreateWindowExW(0, L"BUTTON", L"Assign Folder...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_ASSIGN_BTN, app, NULL);

        s->list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_LIST, app, NULL);
        ListView_SetExtendedListViewStyle(s->list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = L"Origin"; col.cx = 62; ListView_InsertColumn(s->list, 0, &col);
        col.pszText = L"Tag";    col.cx = 130; ListView_InsertColumn(s->list, 1, &col);
        col.pszText = L"Folder"; col.cx = 360; ListView_InsertColumn(s->list, 2, &col);

        s->status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_STATUS, app, NULL);
        s->open_route = CreateWindowExW(0, L"BUTTON", L"Open Folder",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_OPEN_ROUTE, app, NULL);
        s->remove_route = CreateWindowExW(0, L"BUTTON", L"Remove Route",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_REMOVE_ROUTE, app, NULL);

        settings_fonts(s);
        settings_layout(s);
        settings_populate(s);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(window, &rc);
        FillRect((HDC)wparam, &rc, s->bg_brush);
        return 1;
    }
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wparam, SETTINGS_INK);
        SetBkColor((HDC)wparam, SETTINGS_PAPER);
        return (LRESULT)s->bg_brush;
    case WM_SIZE:
        settings_layout(s);
        return 0;
    case WM_DPICHANGED: {
        RECT *rc = (RECT *)lparam;
        settings_fonts(s);
        SetWindowPos(window, NULL, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE);
        settings_layout(s);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *info = (MINMAXINFO *)lparam;
        info->ptMinTrackSize.x = sscale(s, 520);
        info->ptMinTrackSize.y = sscale(s, 425);
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR *hdr = (NMHDR *)lparam;
        if (hdr->hwndFrom == s->list && hdr->code == LVN_ITEMCHANGED) {
            settings_update_buttons(s);
        }
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case IDC_SET_CHOOSE_SYNC:
            on_choose_sync_root(s);
            return 0;
        case IDC_SET_OPEN_SYNC:
            if (s->store->has_sync_root) ShellExecuteW(window, L"open", s->store->sync_root, NULL, NULL, SW_SHOWNORMAL);
            return 0;
        case IDC_SET_CHOOSE_INBOX:
            on_choose_default_inbox(s);
            return 0;
        case IDC_SET_OPEN_INBOX:
            if (s->store->active_dir[0]) ShellExecuteW(window, L"open", s->store->active_dir, NULL, NULL, SW_SHOWNORMAL);
            return 0;
        case IDC_SET_ASSIGN_BTN:
            on_assign_route(s);
            return 0;
        case IDC_SET_OPEN_ROUTE: {
            int sel = ListView_GetNextItem(s->list, -1, LVNI_SELECTED);
            if (sel >= 0 && (size_t)sel < s->store->configured_route_count) {
                ShellExecuteW(window, L"open", s->store->configured_routes[sel].dir, NULL, NULL, SW_SHOWNORMAL);
            }
            return 0;
        }
        case IDC_SET_REMOVE_ROUTE:
            on_remove_route(s);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_NCDESTROY:
        if (s->font) DeleteObject(s->font);
        if (s->bold) DeleteObject(s->bold);
        if (s->small_font) DeleteObject(s->small_font);
        if (s->bg_brush) DeleteObject(s->bg_brush);
        settings_window = NULL;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        free(s);
        return DefWindowProcW(window, message, wparam, lparam);
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

HWND settings_show(HWND owner, Store *store, const SettingsActions *actions) {
    static ATOM cls_atom;
    SettingsWnd *s;
    MONITORINFO mi = {sizeof(mi)};
    int dpi, w, h, x, y;
    if (settings_window && IsWindow(settings_window)) {
        s = (SettingsWnd *)GetWindowLongPtrW(settings_window, GWLP_USERDATA);
        if (s) settings_populate(s);
        ShowWindow(settings_window, IsIconic(settings_window) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(settings_window);
        return settings_window;
    }
    if (!cls_atom) {
        WNDCLASSW cls = {0};
        INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        cls.lpfnWndProc = settings_proc;
        cls.hInstance = GetModuleHandleW(NULL);
        cls.hIcon = owner ? (HICON)GetClassLongPtrW(owner, GCLP_HICON) : NULL;
        cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
        cls.lpszClassName = SETTINGS_CLASS;
        cls_atom = RegisterClassW(&cls);
        if (!cls_atom) return NULL;
    }
    s = (SettingsWnd *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->store = store;
    if (actions) s->actions = *actions;
    dpi = owner ? (int)GetDpiForWindow(owner) : 96;
    if (!dpi) dpi = 96;
    s->dpi = dpi;
    GetMonitorInfoW(MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST), &mi);
    w = min(MulDiv(640, dpi, 96), mi.rcWork.right - mi.rcWork.left);
    h = min(MulDiv(515, dpi, 96), mi.rcWork.bottom - mi.rcWork.top);
    x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
    y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;

    settings_window = CreateWindowExW(0, SETTINGS_CLASS, L"Sync & Folders",
                                      WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                      x, y, w, h, owner, NULL, GetModuleHandleW(NULL), s);
    if (!settings_window) return NULL;
    ShowWindow(settings_window, SW_SHOWNORMAL);
    SetForegroundWindow(settings_window);
    return settings_window;
}

void settings_refresh(void) {
    if (settings_window && IsWindow(settings_window)) {
        SettingsWnd *s = (SettingsWnd *)GetWindowLongPtrW(settings_window, GWLP_USERDATA);
        if (s) settings_populate(s);
    }
}

void settings_close(void) {
    if (settings_window && IsWindow(settings_window)) DestroyWindow(settings_window);
}
