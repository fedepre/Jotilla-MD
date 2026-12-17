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
#include "resource.h"

#define SETTINGS_CLASS L"Jotilla.Settings"
#define ABOUT_CLASS    L"Jotilla.About"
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
    IDC_SET_ACTION_BTN,
    IDC_SET_OPEN_ROUTE,
    IDC_SET_REMOVE_ROUTE
};

typedef enum SettingsRowKind {
    SETTINGS_ROW_CLOUD_OK = 0,
    SETTINGS_ROW_CLOUD_MISSING = 1,
    SETTINGS_ROW_LOCAL_PROMOTABLE = 2,
    SETTINGS_ROW_LOCAL_ONLY = 3,
    SETTINGS_ROW_SHARED_TAG_ONLY = 4
} SettingsRowKind;

typedef struct SettingsRow {
    SettingsRowKind kind;
    CfgRouteOrigin origin;
    BOOL has_route;
    BOOL shadowed;
    wchar_t tag[TAG_NAME_CAP];
    wchar_t dir[STORE_PATH_CAP];
    wchar_t rel_path[STORE_PATH_CAP];
} SettingsRow;

typedef struct SettingsWnd {
    HWND window;
    HWND sync_hdr, sync_path, choose_sync, open_sync;
    HWND inbox_hdr, inbox_path, choose_inbox, open_inbox;
    HWND routes_hdr, hint, tag_edit, assign_btn;
    HWND list, status, action_btn, open_route, remove_route;
    HFONT font, bold, small_font;
    HBRUSH bg_brush;
    HIMAGELIST icons;
    int dpi;
    Store *store;
    SettingsActions actions;
    SettingsRow *rows;
    size_t row_count;
    size_t promotable_count;
    wchar_t status_text[512];
} SettingsWnd;

static HWND settings_window;

static int sscale(const SettingsWnd *s, int v) { return MulDiv(v, s->dpi, 96); }

static BOOL is_existing_dir(const wchar_t *path) {
    DWORD attr;
    if (!path || !*path) return FALSE;
    attr = GetFileAttributesW(path);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

static int CALLBACK font_enum_cb(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lparam) {
    (void)lf; (void)tm; (void)type;
    *(BOOL *)lparam = TRUE;
    return 0;
}

static BOOL system_font_exists(HDC hdc, const wchar_t *face) {
    LOGFONTW lf = {0};
    BOOL found = FALSE;
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, LF_FACESIZE, face);
    EnumFontFamiliesExW(hdc, &lf, font_enum_cb, (LPARAM)&found, 0);
    return found;
}

static HBITMAP create_glyph_icon_bitmap(HDC ref_dc, int sz, HFONT icon_font, wchar_t glyph, COLORREF tint) {
    BITMAPINFO bmi = {0};
    void *bits = NULL;
    HDC mem_dc;
    HBITMAP bmp;
    HGDIOBJ old_bmp, old_font = NULL;
    RECT rc = {0, 0, sz, sz};
    DWORD *px;
    int i, total = sz * sz;
    BYTE tr = GetRValue(tint), tg = GetGValue(tint), tb = GetBValue(tint);

    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = sz;
    bmi.bmiHeader.biHeight = -sz;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    mem_dc = CreateCompatibleDC(ref_dc);
    if (!mem_dc) return NULL;
    bmp = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem_dc);
        return NULL;
    }
    memset(bits, 0, (size_t)total * 4);
    old_bmp = SelectObject(mem_dc, bmp);
    SetBkMode(mem_dc, TRANSPARENT);
    SetTextColor(mem_dc, RGB(255, 255, 255));
    if (icon_font) {
        wchar_t ch[2] = {glyph, L'\0'};
        old_font = SelectObject(mem_dc, icon_font);
        DrawTextW(mem_dc, ch, 1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mem_dc, old_font);
    } else {
        HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
        HPEN wp = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
        HGDIOBJ ob = SelectObject(mem_dc, wb);
        HGDIOBJ op = SelectObject(mem_dc, wp);
        Ellipse(mem_dc, sz / 5, sz / 5, sz - sz / 5, sz - sz / 5);
        SelectObject(mem_dc, ob);
        SelectObject(mem_dc, op);
        DeleteObject(wb);
        DeleteObject(wp);
    }
    GdiFlush();
    SelectObject(mem_dc, old_bmp);
    DeleteDC(mem_dc);

    px = (DWORD *)bits;
    for (i = 0; i < total; ++i) {
        DWORD v = px[i];
        BYTE a = (BYTE)(v & 0xFFu);
        if (a == 0) {
            px[i] = 0;
        } else {
            BYTE r = (BYTE)(((unsigned)tr * (unsigned)a + 127u) / 255u);
            BYTE g = (BYTE)(((unsigned)tg * (unsigned)a + 127u) / 255u);
            BYTE b = (BYTE)(((unsigned)tb * (unsigned)a + 127u) / 255u);
            px[i] = ((DWORD)a << 24) | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
        }
    }
    return bmp;
}

static void settings_build_icons(SettingsWnd *s) {
    static const wchar_t GLYPHS[5] = {
        0xE753, /* Cloud (CLOUD_OK) */
        0xE7BA, /* Warning (CLOUD_MISSING) */
        0xE898, /* Upload (LOCAL_PROMOTABLE) */
        0xE8B7, /* Folder (LOCAL_ONLY) */
        0xE8EC  /* Tag (SHARED_TAG_ONLY) */
    };
    static const COLORREF TINTS[5] = {
        RGB(0, 120, 212),  /* Blue */
        RGB(216, 108, 0),  /* Orange */
        RGB(216, 108, 0),  /* Orange */
        RGB(96, 88, 76),   /* Warm gray */
        RGB(122, 112, 98)  /* Muted gray */
    };
    int sz = max(16, sscale(s, 16));
    HDC hdc;
    HIMAGELIST himl;
    HFONT icon_font = NULL;
    const wchar_t *face = NULL;
    int i;

    if (!s || !s->list) return;
    hdc = GetDC(s->window);
    if (!hdc) return;
    if (system_font_exists(hdc, L"Segoe Fluent Icons")) face = L"Segoe Fluent Icons";
    else if (system_font_exists(hdc, L"Segoe MDL2 Assets")) face = L"Segoe MDL2 Assets";
    if (face) {
        icon_font = CreateFontW(-MulDiv(12, s->dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    }
    himl = ImageList_Create(sz, sz, ILC_COLOR32, 5, 0);
    if (himl) {
        for (i = 0; i < 5; ++i) {
            HBITMAP bmp = create_glyph_icon_bitmap(hdc, sz, icon_font, GLYPHS[i], TINTS[i]);
            if (bmp) {
                ImageList_Add(himl, bmp, NULL);
                DeleteObject(bmp);
            }
        }
        ListView_SetImageList(s->list, himl, LVSIL_SMALL);
        if (s->icons) ImageList_Destroy(s->icons);
        s->icons = himl;
    }
    if (icon_font) DeleteObject(icon_font);
    ReleaseDC(s->window, hdc);
}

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
    const SettingsRow *row = (sel >= 0 && (size_t)sel < s->row_count) ? &s->rows[sel] : NULL;
    wchar_t action_label[64];

    if (row && row->kind == SETTINGS_ROW_LOCAL_PROMOTABLE) {
        SetWindowTextW(s->action_btn, L"Move to Cloud");
        EnableWindow(s->action_btn, TRUE);
    } else if (row && row->kind == SETTINGS_ROW_CLOUD_MISSING) {
        SetWindowTextW(s->action_btn, L"Create Folder");
        EnableWindow(s->action_btn, TRUE);
    } else if (row && row->kind == SETTINGS_ROW_SHARED_TAG_ONLY) {
        SetWindowTextW(s->action_btn, L"Assign Folder...");
        EnableWindow(s->action_btn, TRUE);
    } else if (s->promotable_count > 0) {
        if (s->promotable_count == 1) wcscpy_s(action_label, ARRAYSIZE(action_label), L"Move 1 to Cloud");
        else swprintf_s(action_label, ARRAYSIZE(action_label), L"Move %zu to Cloud", s->promotable_count);
        SetWindowTextW(s->action_btn, action_label);
        EnableWindow(s->action_btn, TRUE);
    } else {
        SetWindowTextW(s->action_btn, L"Move to Cloud");
        EnableWindow(s->action_btn, FALSE);
    }

    EnableWindow(s->open_route, row && row->has_route && is_existing_dir(row->dir));
    EnableWindow(s->remove_route, row && row->has_route);
    EnableWindow(s->open_sync, s->store->has_sync_root);
    EnableWindow(s->choose_inbox, s->store->has_sync_root);
    EnableWindow(s->open_inbox, s->store->active_dir[0] != L'\0');
}

static BOOL row_list_has_tag(const SettingsRow *rows, size_t count, const wchar_t *tag) {
    size_t i;
    for (i = 0; i < count; ++i) {
        if (_wcsicmp(rows[i].tag, tag) == 0) return TRUE;
    }
    return FALSE;
}

static void settings_populate(SettingsWnd *s) {
    size_t i, cap, count = 0, promotable = 0;
    SettingsRow *rows = NULL;
    if (!s || !s->store) return;

    if (s->store->has_sync_root) {
        SetWindowTextW(s->sync_path, s->store->sync_root);
        SetWindowTextW(s->inbox_path, s->store->default_rel[0] ? s->store->default_rel : L"Jotilla-MD/Inbox");
        if (!s->status_text[0]) {
            swprintf_s(s->status_text, 512, L"Cloud Drive: %s", s->store->sync_root);
        }
    } else {
        SetWindowTextW(s->sync_path, L"Not connected (notes are saved only on this PC)");
        SetWindowTextW(s->inbox_path, s->store->active_dir);
        if (!s->status_text[0]) {
            swprintf_s(s->status_text, 512, L"Local folder: %s", s->store->active_dir);
        }
    }
    SetWindowTextW(s->status, s->status_text);

    cap = s->store->configured_route_count + s->store->shared_cfg.tag_count;
    if (cap > 0) {
        rows = (SettingsRow *)calloc(cap, sizeof(*rows));
    }

    if (rows) {
        for (i = 0; i < s->store->configured_route_count; ++i) {
            const StoreFolder *r = &s->store->configured_routes[i];
            SettingsRow *row;
            if (!r->tag[0]) continue;
            row = &rows[count++];
            row->has_route = TRUE;
            row->origin = r->origin;
            row->shadowed = r->shadowed;
            wcscpy_s(row->tag, TAG_NAME_CAP, r->tag);
            wcscpy_s(row->dir, STORE_PATH_CAP, r->dir);
            wcscpy_s(row->rel_path, STORE_PATH_CAP, r->rel_path);
            if (r->origin == CFG_ORIGIN_SHARED) {
                row->kind = is_existing_dir(r->dir) ? SETTINGS_ROW_CLOUD_OK : SETTINGS_ROW_CLOUD_MISSING;
            } else {
                CfgRouteOrigin cls = CFG_ORIGIN_LOCAL;
                wchar_t rel[STORE_PATH_CAP] = L"";
                if (s->store->has_sync_root && r->dir[0] &&
                    store_classify_folder(s->store, r->dir, &cls, rel) &&
                    cls == CFG_ORIGIN_SHARED && rel[0]) {
                    row->kind = SETTINGS_ROW_LOCAL_PROMOTABLE;
                    wcscpy_s(row->rel_path, STORE_PATH_CAP, rel);
                    ++promotable;
                } else {
                    row->kind = SETTINGS_ROW_LOCAL_ONLY;
                }
            }
        }
        for (i = 0; i < s->store->shared_cfg.tag_count; ++i) {
            const char *t_u8 = s->store->shared_cfg.tags[i];
            wchar_t *t_w = NULL;
            if (!t_u8 || !t_u8[0]) continue;
            if (!store_utf8_to_utf16(t_u8, strlen(t_u8), &t_w, NULL) || !t_w) continue;
            if (t_w[0] && !row_list_has_tag(rows, count, t_w) && count < cap) {
                SettingsRow *row = &rows[count++];
                row->kind = SETTINGS_ROW_SHARED_TAG_ONLY;
                row->origin = CFG_ORIGIN_DEFAULT;
                row->has_route = FALSE;
                wcsncpy_s(row->tag, TAG_NAME_CAP, t_w, TAG_NAME_CAP - 1);
            }
            free(t_w);
        }
    }

    free(s->rows);
    s->rows = rows;
    s->row_count = count;
    s->promotable_count = promotable;

    SendMessageW(s->list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(s->list);
    for (i = 0; i < s->row_count; ++i) {
        const SettingsRow *row = &s->rows[i];
        LVITEMW item = {0};
        wchar_t tag_buf[TAG_NAME_CAP + 4], folder_buf[STORE_PATH_CAP + 64];
        const wchar_t *status_col = L"Local";
        if (row->kind == SETTINGS_ROW_CLOUD_OK) status_col = L"Cloud";
        else if (row->kind == SETTINGS_ROW_CLOUD_MISSING) status_col = L"Missing";
        else if (row->kind == SETTINGS_ROW_LOCAL_PROMOTABLE) status_col = L"Local*";
        else if (row->kind == SETTINGS_ROW_SHARED_TAG_ONLY) status_col = L"Tag only";

        item.mask = LVIF_TEXT | LVIF_IMAGE;
        item.iItem = (int)i;
        item.iImage = (int)row->kind;
        item.pszText = (LPWSTR)status_col;
        ListView_InsertItem(s->list, &item);

        swprintf_s(tag_buf, ARRAYSIZE(tag_buf), L"#%s", row->tag);
        ListView_SetItemText(s->list, (int)i, 1, tag_buf);

        if (row->kind == SETTINGS_ROW_CLOUD_OK) {
            swprintf_s(folder_buf, ARRAYSIZE(folder_buf), L"%s%s",
                       row->rel_path[0] ? row->rel_path : row->dir,
                       row->shadowed ? L" (overridden locally)" : L"");
        } else if (row->kind == SETTINGS_ROW_CLOUD_MISSING) {
            swprintf_s(folder_buf, ARRAYSIZE(folder_buf), L"%s \x2014 folder missing on this PC",
                       row->rel_path[0] ? row->rel_path : row->dir);
        } else if (row->kind == SETTINGS_ROW_LOCAL_PROMOTABLE) {
            swprintf_s(folder_buf, ARRAYSIZE(folder_buf), L"%s (Local \x2014 inside Cloud Drive)",
                       row->rel_path[0] ? row->rel_path : row->dir);
        } else if (row->kind == SETTINGS_ROW_SHARED_TAG_ONLY) {
            wcscpy_s(folder_buf, ARRAYSIZE(folder_buf), L"Uses Default Inbox (no dedicated folder)");
        } else {
            wcscpy_s(folder_buf, ARRAYSIZE(folder_buf), row->dir);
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
    int btn_sync_w = sscale(s, 146), btn_open_w = sscale(s, 68);
    int btn_assign_w = sscale(s, 130);
    int btn_act_w = sscale(s, 126), btn_open_r_w = sscale(s, 96), btn_rem_w = sscale(s, 80);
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
        int col0 = sscale(s, 96), col1 = sscale(s, 126), col2;
        GetClientRect(s->list, &lrc);
        col2 = max(sscale(s, 140), lrc.right - col0 - col1 - sscale(s, 4));
        ListView_SetColumnWidth(s->list, 0, col0);
        ListView_SetColumnWidth(s->list, 1, col1);
        ListView_SetColumnWidth(s->list, 2, col2);
    }

    y = h - sscale(s, 40);
    MoveWindow(s->status, m, y + sscale(s, 5), max(60, w - 2 * m - btn_act_w - btn_open_r_w - btn_rem_w - sscale(s, 24)), sscale(s, 20), TRUE);
    MoveWindow(s->action_btn, w - m - btn_act_w - btn_open_r_w - btn_rem_w - sscale(s, 12), y, btn_act_w, sscale(s, 28), TRUE);
    MoveWindow(s->open_route, w - m - btn_open_r_w - btn_rem_w - sscale(s, 6), y, btn_open_r_w, sscale(s, 28), TRUE);
    MoveWindow(s->remove_route, w - m - btn_rem_w, y, btn_rem_w, sscale(s, 28), TRUE);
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
    ctrls[9] = s->action_btn; ctrls[10] = s->open_route; ctrls[11] = s->remove_route;
    for (i = 0; i < 12; ++i) if (ctrls[i]) SendMessageW(ctrls[i], WM_SETFONT, (WPARAM)s->font, TRUE);
    SendMessageW(s->sync_hdr, WM_SETFONT, (WPARAM)s->bold, TRUE);
    SendMessageW(s->inbox_hdr, WM_SETFONT, (WPARAM)s->bold, TRUE);
    SendMessageW(s->routes_hdr, WM_SETFONT, (WPARAM)s->bold, TRUE);
    SendMessageW(s->hint, WM_SETFONT, (WPARAM)s->small_font, TRUE);
    SendMessageW(s->status, WM_SETFONT, (WPARAM)s->small_font, TRUE);
    if (old_f) DeleteObject(old_f);
    if (old_b) DeleteObject(old_b);
    if (old_s) DeleteObject(old_s);
}

static BOOL assign_tag_to_picked_folder(SettingsWnd *s, const wchar_t *norm_tag, const wchar_t *picked) {
    wchar_t stored[STORE_PATH_CAP] = L"";
    CfgRouteOrigin preview_origin = CFG_ORIGIN_LOCAL, final_origin = CFG_ORIGIN_LOCAL;
    unsigned moved = 0;

    if (store_classify_folder(s->store, picked, &preview_origin, stored) && preview_origin == CFG_ORIGIN_LOCAL) {
        wchar_t msg[STORE_PATH_CAP + 256];
        if (s->store->has_sync_root) {
            swprintf_s(msg, ARRAYSIZE(msg),
                       L"This folder is outside your Cloud Drive folder:\n%s\n\n"
                       L"Notes tagged #%s will only be saved on this PC and will not sync to other devices.\n\nUse this local folder?",
                       s->store->sync_root, norm_tag);
        } else {
            swprintf_s(msg, ARRAYSIZE(msg),
                       L"No Cloud Drive folder is connected yet.\n\n"
                       L"Notes tagged #%s will only be saved on this PC until you connect a Cloud Drive folder.\n\nUse this local folder?",
                       norm_tag);
        }
        if (MessageBoxW(s->window, msg, L"Local folder (not synced)", MB_YESNO | MB_ICONINFORMATION) != IDYES) return FALSE;
    }
    if (s->actions.flush_all && !s->actions.flush_all()) {
        MessageBoxW(s->window, L"Pending notes could not be saved before updating folders.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return FALSE;
    }
    if (!store_assign_tag_route(s->store, norm_tag, picked, &final_origin, &moved)) {
        MessageBoxW(s->window, L"Could not assign tag folder. Check folder permissions.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return FALSE;
    }
    if (final_origin == CFG_ORIGIN_SHARED) {
        swprintf_s(s->status_text, 512, L"Synced #%s -> %s", norm_tag, stored[0] ? stored : picked);
    } else {
        swprintf_s(s->status_text, 512, L"Saved local folder #%s -> %s", norm_tag, picked);
    }
    if (moved > 0) {
        wchar_t suffix[64];
        swprintf_s(suffix, ARRAYSIZE(suffix), L" \x2014 moved %u %s", moved, moved == 1 ? L"note" : L"notes");
        wcscat_s(s->status_text, 512, suffix);
    }
    if (s->actions.on_routes_changed) s->actions.on_routes_changed();
    settings_populate(s);
    return TRUE;
}

static void on_choose_sync_root(SettingsWnd *s) {
    wchar_t picked[STORE_PATH_CAP];
    HRESULT hr = settings_pick_folder(s->window, s->store->has_sync_root ? s->store->sync_root : s->store->active_dir,
                                      L"Select your Cloud Drive folder (Google Drive, OneDrive, or Dropbox)",
                                      L"Use Cloud Folder", picked);
    BOOL detected = FALSE;
    size_t promotable = 0;
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
    if (FAILED(hr)) {
        MessageBoxW(s->window, L"The folder chooser could not be opened.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    if (s->actions.flush_all && !s->actions.flush_all()) {
        MessageBoxW(s->window, L"Pending notes could not be saved before changing Cloud Drive folder.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_set_sync_root(s->store, picked, &detected)) {
        MessageBoxW(s->window, L"The selected Cloud Drive folder could not be configured. Check folder permissions.",
                    L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    if (s->actions.on_sync_root_changed) s->actions.on_sync_root_changed(detected);

    promotable = store_count_promotable_local_routes(s->store);
    if (promotable > 0) {
        wchar_t msg[512];
        swprintf_s(msg, ARRAYSIZE(msg),
                   L"%zu local tag %s inside your Cloud Drive folder.\n\n"
                   L"Move %s to Cloud Sync so your other devices (PC/Mac) see them automatically?",
                   promotable, promotable == 1 ? L"folder is" : L"folders are",
                   promotable == 1 ? L"it" : L"them");
        if (MessageBoxW(s->window, msg, L"Sync local tag folders to Cloud Drive?", MB_YESNO | MB_ICONQUESTION) == IDYES) {
            size_t promoted = 0;
            if (!store_promote_local_routes(s->store, NULL, &promoted)) {
                MessageBoxW(s->window, L"Could not move local tag folders to Cloud Drive.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            } else {
                swprintf_s(s->status_text, 512, L"Moved %zu tag %s to Cloud Drive.",
                           promoted, promoted == 1 ? L"folder" : L"folders");
                if (s->actions.on_routes_changed) s->actions.on_routes_changed();
                settings_populate(s);
                return;
            }
        }
    }

    settings_populate(s);
    if (detected) {
        size_t i, cloud_ok = 0, cloud_missing = 0, tag_only = 0;
        for (i = 0; i < s->row_count; ++i) {
            if (s->rows[i].kind == SETTINGS_ROW_CLOUD_OK) ++cloud_ok;
            else if (s->rows[i].kind == SETTINGS_ROW_CLOUD_MISSING) ++cloud_missing;
            else if (s->rows[i].kind == SETTINGS_ROW_SHARED_TAG_ONLY) ++tag_only;
        }
        swprintf_s(s->status_text, 512, L"Connected Cloud Drive: %zu synced %s%s%s.",
                   cloud_ok + cloud_missing,
                   (cloud_ok + cloud_missing) == 1 ? L"folder" : L"folders",
                   cloud_missing > 0 ? L" (some missing)" : L"",
                   tag_only > 0 ? L", tags in Inbox" : L"");
    } else {
        wcscpy_s(s->status_text, 512, L"Cloud Drive connected (Inbox created at Jotilla-MD/Inbox).");
    }
    SetWindowTextW(s->status, s->status_text);
}

static void on_choose_default_inbox(SettingsWnd *s) {
    wchar_t picked[STORE_PATH_CAP], stored[STORE_PATH_CAP];
    CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
    HRESULT hr;
    if (!s->store->has_sync_root) return;
    hr = settings_pick_folder(s->window, s->store->active_dir,
                              L"Choose your Default Notes Folder (Inbox) inside your Cloud Drive folder",
                              L"Use Inbox Folder", picked);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
    if (FAILED(hr)) {
        MessageBoxW(s->window, L"The folder chooser could not be opened.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_classify_folder(s->store, picked, &origin, stored) || origin != CFG_ORIGIN_SHARED || !stored[0]) {
        wchar_t msg[STORE_PATH_CAP + 256];
        swprintf_s(msg, ARRAYSIZE(msg),
                   L"Your Default Notes Folder (Inbox) must be inside your Cloud Drive folder:\n%s\n\n"
                   L"To place your Inbox elsewhere, first select a higher Cloud Drive folder (such as your Google Drive or OneDrive root).",
                   s->store->sync_root);
        MessageBoxW(s->window, msg, L"Folder outside Cloud Drive", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (s->actions.flush_all && !s->actions.flush_all()) {
        MessageBoxW(s->window, L"Pending notes could not be saved before changing Default Inbox.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_set_default_dir(s->store, picked)) {
        MessageBoxW(s->window, L"Could not update Default Inbox. Check folder permissions.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    swprintf_s(s->status_text, 512, L"Default Inbox updated -> %s", s->store->default_rel);
    if (s->actions.on_routes_changed) s->actions.on_routes_changed();
    settings_populate(s);
}

static void on_assign_route(SettingsWnd *s) {
    wchar_t raw_tag[TAG_NAME_CAP], norm_tag[TAGS_CAP], picked[STORE_PATH_CAP];
    wchar_t title[160];
    HRESULT hr;

    GetWindowTextW(s->tag_edit, raw_tag, TAG_NAME_CAP);
    if (!store_normalize_tags(raw_tag, norm_tag) || !norm_tag[0] || wcschr(norm_tag, L';')) {
        MessageBoxW(s->window, L"Enter a single valid tag name (1\x2013" L"63 chars, no quotes, # or ;).",
                    L"Jotilla MD", MB_OK | MB_ICONINFORMATION);
        SetFocus(s->tag_edit);
        return;
    }
    swprintf_s(title, ARRAYSIZE(title), L"Choose the folder for #%s", norm_tag);
    hr = settings_pick_folder(s->window, s->store->has_sync_root ? s->store->sync_root : s->store->active_dir,
                              title, L"Assign Folder", picked);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
    if (FAILED(hr)) {
        MessageBoxW(s->window, L"The folder chooser could not be opened.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    if (assign_tag_to_picked_folder(s, norm_tag, picked)) {
        SetWindowTextW(s->tag_edit, L"");
    }
}

static void on_row_action(SettingsWnd *s) {
    int sel = ListView_GetNextItem(s->list, -1, LVNI_SELECTED);
    const SettingsRow *row = (sel >= 0 && (size_t)sel < s->row_count) ? &s->rows[sel] : NULL;

    if (row && row->kind == SETTINGS_ROW_LOCAL_PROMOTABLE) {
        wchar_t tag_copy[TAG_NAME_CAP];
        size_t promoted = 0;
        wcscpy_s(tag_copy, TAG_NAME_CAP, row->tag);
        if (s->actions.flush_all && !s->actions.flush_all()) {
            MessageBoxW(s->window, L"Pending notes could not be saved before moving folder.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            return;
        }
        if (!store_promote_local_routes(s->store, tag_copy, &promoted)) {
            MessageBoxW(s->window, L"Could not move tag folder to Cloud Drive.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            return;
        }
        swprintf_s(s->status_text, 512, L"Moved #%s to Cloud Drive.", tag_copy);
        if (s->actions.on_routes_changed) s->actions.on_routes_changed();
        settings_populate(s);
        return;
    }

    if (row && row->kind == SETTINGS_ROW_CLOUD_MISSING && row->dir[0]) {
        wchar_t tag_copy[TAG_NAME_CAP];
        wcscpy_s(tag_copy, TAG_NAME_CAP, row->tag);
        if (!store_ensure_dir(row->dir) || !store_reload(s->store)) {
            MessageBoxW(s->window, L"Could not create the missing folder. Check permissions.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            return;
        }
        swprintf_s(s->status_text, 512, L"Created folder for #%s.", tag_copy);
        if (s->actions.on_routes_changed) s->actions.on_routes_changed();
        settings_populate(s);
        return;
    }

    if (row && row->kind == SETTINGS_ROW_SHARED_TAG_ONLY) {
        wchar_t tag_copy[TAG_NAME_CAP], picked[STORE_PATH_CAP], title[160];
        HRESULT hr;
        wcscpy_s(tag_copy, TAG_NAME_CAP, row->tag);
        swprintf_s(title, ARRAYSIZE(title), L"Choose the folder for #%s", tag_copy);
        hr = settings_pick_folder(s->window, s->store->has_sync_root ? s->store->sync_root : s->store->active_dir,
                                  title, L"Assign Folder", picked);
        if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
        if (FAILED(hr)) {
            MessageBoxW(s->window, L"The folder chooser could not be opened.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            return;
        }
        assign_tag_to_picked_folder(s, tag_copy, picked);
        return;
    }

    if (s->promotable_count > 0) {
        size_t promoted = 0;
        if (s->actions.flush_all && !s->actions.flush_all()) {
            MessageBoxW(s->window, L"Pending notes could not be saved before moving folders.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            return;
        }
        if (!store_promote_local_routes(s->store, NULL, &promoted)) {
            MessageBoxW(s->window, L"Could not move local tag folders to Cloud Drive.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            return;
        }
        swprintf_s(s->status_text, 512, L"Moved %zu tag %s to Cloud Drive.",
                   promoted, promoted == 1 ? L"folder" : L"folders");
        if (s->actions.on_routes_changed) s->actions.on_routes_changed();
        settings_populate(s);
    }
}

static void on_remove_route(SettingsWnd *s) {
    int sel = ListView_GetNextItem(s->list, -1, LVNI_SELECTED);
    wchar_t tag_copy[TAG_NAME_CAP];
    CfgRouteOrigin origin;
    if (sel < 0 || (size_t)sel >= s->row_count || !s->rows[sel].has_route) return;
    wcscpy_s(tag_copy, TAG_NAME_CAP, s->rows[sel].tag);
    origin = s->rows[sel].origin;
    if (s->actions.flush_all && !s->actions.flush_all()) {
        MessageBoxW(s->window, L"Pending notes could not be saved before removing folder.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    if (!store_remove_tag_route(s->store, tag_copy, origin)) {
        MessageBoxW(s->window, L"Could not remove the selected tag folder.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        return;
    }
    swprintf_s(s->status_text, 512, L"Removed folder link for #%s", tag_copy);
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
            L"Cloud Drive Folder (Google Drive, OneDrive, or Dropbox \x2014 syncs notes across devices)",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_SYNC_HDR, app, NULL);
        s->sync_path = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_SYNC_PATH, app, NULL);
        s->choose_sync = CreateWindowExW(0, L"BUTTON", L"Choose Folder...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_CHOOSE_SYNC, app, NULL);
        s->open_sync = CreateWindowExW(0, L"BUTTON", L"Open",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_OPEN_SYNC, app, NULL);

        s->inbox_hdr = CreateWindowExW(0, L"STATIC", L"Default Notes Folder (Inbox) \x2014 where untagged notes are saved",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_INBOX_HDR, app, NULL);
        s->inbox_path = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_INBOX_PATH, app, NULL);
        s->choose_inbox = CreateWindowExW(0, L"BUTTON", L"Change Inbox...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_CHOOSE_INBOX, app, NULL);
        s->open_inbox = CreateWindowExW(0, L"BUTTON", L"Open",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_OPEN_INBOX, app, NULL);

        s->routes_hdr = CreateWindowExW(0, L"STATIC", L"Tag Folders",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_ROUTES_HDR, app, NULL);
        s->hint = CreateWindowExW(0, L"STATIC",
            L"Blue cloud: synced across your devices. Orange icon: local inside Cloud Drive or missing folder.",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_HINT, app, NULL);
        s->tag_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_TAG_EDIT, app, NULL);
        SendMessageW(s->tag_edit, EM_SETLIMITTEXT, TAG_NAME_CAP - 1, 0);
        SendMessageW(s->tag_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Tag (e.g. work, ideas, client-a)");
        s->assign_btn = CreateWindowExW(0, L"BUTTON", L"Assign Folder...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_ASSIGN_BTN, app, NULL);

        s->list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_LIST, app, NULL);
        ListView_SetExtendedListViewStyle(s->list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = L"Status"; col.cx = 72; ListView_InsertColumn(s->list, 0, &col);
        col.pszText = L"Tag";    col.cx = 126; ListView_InsertColumn(s->list, 1, &col);
        col.pszText = L"Folder"; col.cx = 360; ListView_InsertColumn(s->list, 2, &col);

        s->status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_STATUS, app, NULL);
        s->action_btn = CreateWindowExW(0, L"BUTTON", L"Move to Cloud",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_ACTION_BTN, app, NULL);
        s->open_route = CreateWindowExW(0, L"BUTTON", L"Open Folder",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_OPEN_ROUTE, app, NULL);
        s->remove_route = CreateWindowExW(0, L"BUTTON", L"Remove",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_SET_REMOVE_ROUTE, app, NULL);

        settings_fonts(s);
        settings_build_icons(s);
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
        settings_build_icons(s);
        SetWindowPos(window, NULL, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE);
        settings_layout(s);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *info = (MINMAXINFO *)lparam;
        info->ptMinTrackSize.x = sscale(s, 560);
        info->ptMinTrackSize.y = sscale(s, 425);
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR *hdr = (NMHDR *)lparam;
        if (hdr->hwndFrom == s->list && hdr->code == LVN_ITEMCHANGED) {
            settings_update_buttons(s);
        } else if (hdr->hwndFrom == s->list && hdr->code == NM_CUSTOMDRAW) {
            NMLVCUSTOMDRAW *cd = (NMLVCUSTOMDRAW *)lparam;
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
            if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                size_t idx = (size_t)cd->nmcd.dwItemSpec;
                if (idx < s->row_count) {
                    SettingsRowKind k = s->rows[idx].kind;
                    if (cd->iSubItem == 0) {
                        if (k == SETTINGS_ROW_CLOUD_OK) cd->clrText = RGB(0, 103, 192);
                        else if (k == SETTINGS_ROW_CLOUD_MISSING || k == SETTINGS_ROW_LOCAL_PROMOTABLE) cd->clrText = RGB(194, 92, 0);
                        else if (k == SETTINGS_ROW_SHARED_TAG_ONLY) cd->clrText = RGB(115, 105, 92);
                        else cd->clrText = SETTINGS_INK;
                    } else if (cd->iSubItem == 1) {
                        cd->clrText = (k == SETTINGS_ROW_SHARED_TAG_ONLY) ? RGB(115, 105, 92) : SETTINGS_INK;
                    } else {
                        if (k == SETTINGS_ROW_CLOUD_MISSING || k == SETTINGS_ROW_LOCAL_PROMOTABLE) cd->clrText = RGB(194, 92, 0);
                        else if (k == SETTINGS_ROW_SHARED_TAG_ONLY) cd->clrText = RGB(115, 105, 92);
                        else cd->clrText = SETTINGS_INK;
                    }
                    return CDRF_NEWFONT;
                }
            }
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
        case IDC_SET_ACTION_BTN:
            on_row_action(s);
            return 0;
        case IDC_SET_OPEN_ROUTE: {
            int sel = ListView_GetNextItem(s->list, -1, LVNI_SELECTED);
            if (sel >= 0 && (size_t)sel < s->row_count && s->rows[sel].has_route && is_existing_dir(s->rows[sel].dir)) {
                ShellExecuteW(window, L"open", s->rows[sel].dir, NULL, NULL, SW_SHOWNORMAL);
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
        free(s->rows);
        if (s->icons) ImageList_Destroy(s->icons);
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
    w = min(MulDiv(680, dpi, 96), mi.rcWork.right - mi.rcWork.left);
    h = min(MulDiv(520, dpi, 96), mi.rcWork.bottom - mi.rcWork.top);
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

/* --------------------------------------------------------------------------
 * About / MIT License Window
 * -------------------------------------------------------------------------- */

enum {
    IDC_ABOUT_GITHUB = 201,
    IDC_ABOUT_CLOSE
};

typedef struct AboutWnd {
    HWND window;
    HWND title_lbl, sub_lbl, credit_lbl, lic_hdr, lic_edit, github_btn, close_btn, icon_ctrl;
    HFONT title_font, font, small_font, mono_font;
    HBRUSH bg_brush;
    HICON icon;
    int dpi;
} AboutWnd;

static HWND about_window;

static int ascale(const AboutWnd *a, int v) { return MulDiv(v, a->dpi, 96); }

static wchar_t *load_mit_license_wide(void) {
    HMODULE mod = GetModuleHandleW(NULL);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(IDR_LICENSE), RT_RCDATA);
    const char *src = NULL;
    size_t len = 0;
    wchar_t *out = NULL;
    if (res) {
        HGLOBAL h = LoadResource(mod, res);
        DWORD sz = SizeofResource(mod, res);
        if (h && sz > 0) {
            src = (const char *)LockResource(h);
            len = (size_t)sz;
        }
    }
    if (!src || !len) {
        src = "MIT License\r\n\r\nCopyright (c) 2026 Alessio Garau\r\n\r\n"
              "Permission is hereby granted, free of charge, to any person obtaining a copy "
              "of this software and associated documentation files (the \"Software\"), to deal "
              "in the Software without restriction, including without limitation the rights "
              "to use, copy, modify, merge, publish, distribute, sublicense, and/or sell "
              "copies of the Software, and to permit persons to whom the Software is "
              "furnished to do so, subject to the following conditions:\r\n\r\n"
              "The above copyright notice and this permission notice shall be included in all "
              "copies or substantial portions of the Software.\r\n\r\n"
              "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR "
              "IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, "
              "FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.";
        len = strlen(src);
    }
    /* Convert LF -> CRLF for Win32 multiline EDIT control */
    {
        char *crlf = (char *)malloc(len * 2 + 1);
        size_t i, j = 0;
        if (!crlf) return NULL;
        for (i = 0; i < len; ++i) {
            if (src[i] == '\n' && (i == 0 || src[i - 1] != '\r')) crlf[j++] = '\r';
            crlf[j++] = src[i];
        }
        crlf[j] = '\0';
        store_utf8_to_utf16(crlf, j, &out, NULL);
        free(crlf);
    }
    return out;
}

static void about_layout(AboutWnd *a) {
    RECT rc;
    int m = ascale(a, 18), w, h;
    int icon_sz = ascale(a, 56);
    int tx = m + icon_sz + ascale(a, 14);
    GetClientRect(a->window, &rc);
    w = rc.right; h = rc.bottom;

    MoveWindow(a->icon_ctrl, m, m, icon_sz, icon_sz, TRUE);
    MoveWindow(a->title_lbl, tx, m, max(100, w - tx - m), ascale(a, 24), TRUE);
    MoveWindow(a->sub_lbl, tx, m + ascale(a, 26), max(100, w - tx - m), ascale(a, 18), TRUE);
    MoveWindow(a->credit_lbl, tx, m + ascale(a, 46), max(100, w - tx - m), ascale(a, 36), TRUE);
    MoveWindow(a->lic_hdr, m, m + ascale(a, 90), max(100, w - 2 * m), ascale(a, 16), TRUE);
    MoveWindow(a->lic_edit, m, m + ascale(a, 110), max(100, w - 2 * m), max(ascale(a, 120), h - m - ascale(a, 162)), TRUE);
    MoveWindow(a->github_btn, m, h - ascale(a, 40), ascale(a, 188), ascale(a, 28), TRUE);
    MoveWindow(a->close_btn, w - m - ascale(a, 82), h - ascale(a, 40), ascale(a, 82), ascale(a, 28), TRUE);
}

static LRESULT CALLBACK about_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    AboutWnd *a = (AboutWnd *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (message == WM_NCCREATE) {
        a = (AboutWnd *)((CREATESTRUCTW *)lparam)->lpCreateParams;
        a->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)a);
    }
    if (!a) return DefWindowProcW(window, message, wparam, lparam);
    switch (message) {
    case WM_CREATE: {
        HINSTANCE app = GetModuleHandleW(NULL);
        COLORREF cap = SETTINGS_PAPER, ink = SETTINGS_INK;
        wchar_t title_buf[80];
        wchar_t *lic_text;
        a->dpi = (int)GetDpiForWindow(window);
        if (!a->dpi) a->dpi = 96;
        a->bg_brush = CreateSolidBrush(SETTINGS_PAPER);
        DwmSetWindowAttribute(window, DWMWA_CAPTION_COLOR, &cap, sizeof(cap));
        DwmSetWindowAttribute(window, DWMWA_TEXT_COLOR, &ink, sizeof(ink));

        a->title_font = CreateFontW(-MulDiv(13, a->dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        a->font = CreateFontW(-MulDiv(9, a->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        a->small_font = CreateFontW(-MulDiv(8, a->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        a->mono_font = CreateFontW(-MulDiv(8, a->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

        a->icon = (HICON)LoadImageW(app, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, ascale(a, 48), ascale(a, 48), LR_DEFAULTCOLOR);
        a->icon_ctrl = CreateWindowExW(0, L"STATIC", NULL, WS_CHILD | WS_VISIBLE | SS_ICON | SS_CENTERIMAGE,
                                       0, 0, 1, 1, window, NULL, app, NULL);
        if (a->icon) SendMessageW(a->icon_ctrl, STM_SETICON, (WPARAM)a->icon, 0);

        swprintf_s(title_buf, ARRAYSIZE(title_buf), L"Jotilla MD  v%s", APP_VERSION_W);
        a->title_lbl = CreateWindowExW(0, L"STATIC", title_buf, WS_CHILD | WS_VISIBLE,
                                       0, 0, 1, 1, window, NULL, app, NULL);
        a->sub_lbl = CreateWindowExW(0, L"STATIC", L"Markdown sticky notes with Cloud Drive sync & tag folders",
                                     WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, NULL, app, NULL);
        a->credit_lbl = CreateWindowExW(0, L"STATIC",
                                        L"Open-source (MIT) fork of GarauGarau/Jotilla by Alessio Garau.\n"
                                        L"Built with gratitude on top of the original Jotilla architecture.",
                                        WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, window, NULL, app, NULL);
        a->lic_hdr = CreateWindowExW(0, L"STATIC", L"MIT License", WS_CHILD | WS_VISIBLE,
                                     0, 0, 1, 1, window, NULL, app, NULL);
        a->lic_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                      WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                      0, 0, 1, 1, window, NULL, app, NULL);
        a->github_btn = CreateWindowExW(0, L"BUTTON", L"Original Jotilla on GitHub",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                        0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_ABOUT_GITHUB, app, NULL);
        a->close_btn = CreateWindowExW(0, L"BUTTON", L"Close",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                       0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_ABOUT_CLOSE, app, NULL);

        SendMessageW(a->title_lbl, WM_SETFONT, (WPARAM)a->title_font, TRUE);
        SendMessageW(a->sub_lbl, WM_SETFONT, (WPARAM)a->font, TRUE);
        SendMessageW(a->credit_lbl, WM_SETFONT, (WPARAM)a->small_font, TRUE);
        SendMessageW(a->lic_hdr, WM_SETFONT, (WPARAM)a->font, TRUE);
        SendMessageW(a->lic_edit, WM_SETFONT, (WPARAM)a->mono_font, TRUE);
        SendMessageW(a->github_btn, WM_SETFONT, (WPARAM)a->font, TRUE);
        SendMessageW(a->close_btn, WM_SETFONT, (WPARAM)a->font, TRUE);

        lic_text = load_mit_license_wide();
        if (lic_text) {
            SetWindowTextW(a->lic_edit, lic_text);
            free(lic_text);
        }
        about_layout(a);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(window, &rc);
        FillRect((HDC)wparam, &rc, a->bg_brush);
        return 1;
    }
    case WM_CTLCOLORSTATIC:
        if ((HWND)lparam == a->lic_edit) {
            SetTextColor((HDC)wparam, SETTINGS_INK);
            SetBkColor((HDC)wparam, RGB(255, 255, 255));
            return (LRESULT)GetStockObject(WHITE_BRUSH);
        }
        SetTextColor((HDC)wparam, SETTINGS_INK);
        SetBkColor((HDC)wparam, SETTINGS_PAPER);
        return (LRESULT)a->bg_brush;
    case WM_SIZE:
        about_layout(a);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wparam) == IDC_ABOUT_GITHUB) {
            ShellExecuteW(window, L"open", L"https://github.com/GarauGarau/Jotilla", NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        if (LOWORD(wparam) == IDC_ABOUT_CLOSE || LOWORD(wparam) == IDCANCEL) {
            DestroyWindow(window);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_NCDESTROY:
        if (a->icon) DestroyIcon(a->icon);
        if (a->title_font) DeleteObject(a->title_font);
        if (a->font) DeleteObject(a->font);
        if (a->small_font) DeleteObject(a->small_font);
        if (a->mono_font) DeleteObject(a->mono_font);
        if (a->bg_brush) DeleteObject(a->bg_brush);
        about_window = NULL;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        free(a);
        return DefWindowProcW(window, message, wparam, lparam);
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

HWND settings_show_about(HWND owner) {
    static ATOM about_atom;
    AboutWnd *a;
    MONITORINFO mi = {sizeof(mi)};
    int dpi, w, h, x, y;
    if (about_window && IsWindow(about_window)) {
        ShowWindow(about_window, IsIconic(about_window) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(about_window);
        return about_window;
    }
    if (!about_atom) {
        WNDCLASSW cls = {0};
        cls.lpfnWndProc = about_proc;
        cls.hInstance = GetModuleHandleW(NULL);
        cls.hIcon = owner ? (HICON)GetClassLongPtrW(owner, GCLP_HICON) : NULL;
        cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
        cls.lpszClassName = ABOUT_CLASS;
        about_atom = RegisterClassW(&cls);
        if (!about_atom) return NULL;
    }
    a = (AboutWnd *)calloc(1, sizeof(*a));
    if (!a) return NULL;
    dpi = owner ? (int)GetDpiForWindow(owner) : 96;
    if (!dpi) dpi = 96;
    a->dpi = dpi;
    GetMonitorInfoW(MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST), &mi);
    w = min(MulDiv(520, dpi, 96), mi.rcWork.right - mi.rcWork.left);
    h = min(MulDiv(440, dpi, 96), mi.rcWork.bottom - mi.rcWork.top);
    x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
    y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;
    about_window = CreateWindowExW(0, ABOUT_CLASS, L"About Jotilla MD",
                                   WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
                                   x, y, w, h, owner, NULL, GetModuleHandleW(NULL), a);
    if (!about_window) return NULL;
    ShowWindow(about_window, SW_SHOWNORMAL);
    SetForegroundWindow(about_window);
    return about_window;
}

void settings_close_about(void) {
    if (about_window && IsWindow(about_window)) DestroyWindow(about_window);
}
