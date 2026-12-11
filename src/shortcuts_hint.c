#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <windowsx.h>
#include <stdlib.h>
#include "shortcuts_hint.h"

#define HINT_CLASS L"Jotilla.ShortcutsHint"
#define HINT_SHOW_TIMER 1
#define HINT_HIDE_TIMER 2
#define HINT_WIDTH 460
#define HINT_HEIGHT 296
#define HINT_HEADER_H 28
#define HINT_ROW_H 20

typedef struct ShortcutItem {
    const wchar_t *keys;
    const wchar_t *label;
} ShortcutItem;

static const ShortcutItem LEFT_ITEMS[] = {
    { L"Ctrl+B",         L"Bold" },
    { L"Ctrl+I",         L"Italic" },
    { L"Ctrl+U",         L"Underline" },
    { L"Ctrl+Shift+X",   L"Strikethrough" },
    { L"Ctrl+1\x2013" L"3", L"Heading 1\x2013" L"3" },
    { L"Ctrl+0",         L"Body text" },
    { L"Ctrl+L",         L"Checklist" },
    { L"# / ## / ###",   L"Live heading" },
    { L"- [ ]",          L"Live checklist" },
    { L"Shift+Enter *",  L"Start checklist" },
    { L"Shift+Enter #",  L"Set note title" },
};

static const ShortcutItem RIGHT_ITEMS[] = {
    { L"Ctrl+N",         L"New note" },
    { L"Ctrl+Alt++",     L"Global new note" },
    { L"Ctrl+T",         L"Tags" },
    { L"Ctrl+D",         L"Assign day" },
    { L"Ctrl+P",         L"Color palette" },
    { L"Ctrl+ / Ctrl-",  L"Resize note" },
    { L"Ctrl+S",         L"Save all notes" },
    { L"Ctrl+E",         L"Note explorer" },
    { L"Ctrl+Shift+F",   L"Search notes" },
    { L"F5 / Ctrl+R",    L"Reload notes" },
    { L"Ctrl+,",         L"Sync & Folders" },
};

struct ShortcutsHint {
    HWND owner;
    HWND window;
    HFONT header_font;
    HFONT section_font;
    HFONT key_font;
    HFONT label_font;
    int dpi;
    RECT anchor_rect;
    RECT note_rect;
    BOOL visible;
    BOOL pinned;
    BOOL btn_hovered;
    BOOL panel_hovered;
    BOOL tracking;
};

static int hscale(const ShortcutsHint *h, int v) { return MulDiv(v, h->dpi, 96); }

static void hint_update_fonts(ShortcutsHint *h) {
    HFONT old_h = h->header_font, old_s = h->section_font, old_k = h->key_font, old_l = h->label_font;
    h->dpi = h->owner ? (int)GetDpiForWindow(h->owner) : 96;
    if (!h->dpi) h->dpi = 96;
    h->header_font = CreateFontW(-MulDiv(10, h->dpi, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    h->section_font = CreateFontW(-MulDiv(8, h->dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    h->key_font = CreateFontW(-MulDiv(8, h->dpi, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    h->label_font = CreateFontW(-MulDiv(9, h->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    if (old_h) DeleteObject(old_h);
    if (old_s) DeleteObject(old_s);
    if (old_k) DeleteObject(old_k);
    if (old_l) DeleteObject(old_l);
}

static void draw_column(const ShortcutsHint *h, HDC dc, const ShortcutItem *items, int count,
                        const wchar_t *title, int x, int y, int width) {
    RECT rc;
    int key_w = hscale(h, 102), gap = hscale(h, 6), row_y = y + hscale(h, 21), i;
    HBRUSH brush = (HBRUSH)GetStockObject(DC_BRUSH);
    HPEN pill_pen = CreatePen(PS_SOLID, 1, RGB(205, 198, 180));
    HGDIOBJ old_pen = SelectObject(dc, pill_pen);
    HGDIOBJ old_brush = SelectObject(dc, brush);

    SelectObject(dc, h->section_font);
    SetTextColor(dc, RGB(96, 88, 76));
    SetRect(&rc, x, y, x + width, y + hscale(h, 15));
    DrawTextW(dc, title, -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

    SetDCBrushColor(dc, RGB(218, 211, 194));
    SetRect(&rc, x, y + hscale(h, 17), x + width, y + hscale(h, 18));
    FillRect(dc, &rc, brush);

    for (i = 0; i < count; ++i) {
        RECT pill, lbl;
        SetRect(&pill, x, row_y + hscale(h, 1), x + key_w, row_y + hscale(h, 17));
        SetDCBrushColor(dc, RGB(238, 232, 215));
        RoundRect(dc, pill.left, pill.top, pill.right, pill.bottom, hscale(h, 5), hscale(h, 5));

        SelectObject(dc, h->key_font);
        SetTextColor(dc, RGB(32, 28, 24));
        DrawTextW(dc, items[i].keys, -1, &pill, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        SetRect(&lbl, x + key_w + gap, row_y, x + width, row_y + hscale(h, 18));
        SelectObject(dc, h->label_font);
        SetTextColor(dc, RGB(46, 41, 35));
        DrawTextW(dc, items[i].label, -1, &lbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        row_y += hscale(h, HINT_ROW_H);
    }

    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pill_pen);
}

static void hint_paint(ShortcutsHint *h) {
    PAINTSTRUCT ps;
    RECT rc, hdr, div, status;
    HDC dc = BeginPaint(h->window, &ps);
    HBRUSH brush = (HBRUSH)GetStockObject(DC_BRUSH);
    HGDIOBJ old_font = SelectObject(dc, h->header_font);
    int hdr_h = hscale(h, HINT_HEADER_H), mid_x, col_w, m = hscale(h, 12);

    GetClientRect(h->window, &rc);
    SetDCBrushColor(dc, RGB(252, 249, 240));
    FillRect(dc, &rc, brush);

    hdr = rc; hdr.bottom = hdr_h;
    SetDCBrushColor(dc, RGB(242, 236, 219));
    FillRect(dc, &hdr, brush);

    SetDCBrushColor(dc, RGB(0, 0, 0));
    SetRect(&div, 0, hdr_h - 1, rc.right, hdr_h);
    FillRect(dc, &div, brush);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(20, 20, 20));
    SetRect(&hdr, m, 0, rc.right / 2 + hscale(h, 20), hdr_h);
    DrawTextW(dc, L"Keyboard shortcuts", -1, &hdr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(dc, h->section_font);
    SetTextColor(dc, RGB(110, 102, 88));
    SetRect(&status, rc.right / 2, 0, rc.right - m, hdr_h);
    DrawTextW(dc, h->pinned ? L"Pinned \x2014 click ? or Esc" : L"Click ? to pin", -1, &status,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    mid_x = rc.right / 2;
    SetDCBrushColor(dc, RGB(222, 215, 198));
    SetRect(&div, mid_x, hdr_h + hscale(h, 10), mid_x + 1, rc.bottom - hscale(h, 10));
    FillRect(dc, &div, brush);

    col_w = mid_x - m - hscale(h, 8);
    draw_column(h, dc, LEFT_ITEMS, ARRAYSIZE(LEFT_ITEMS), L"Formatting & Markdown",
                m, hdr_h + hscale(h, 10), col_w);
    draw_column(h, dc, RIGHT_ITEMS, ARRAYSIZE(RIGHT_ITEMS), L"Note & App",
                mid_x + hscale(h, 9), hdr_h + hscale(h, 10), rc.right - (mid_x + hscale(h, 9)) - m);

    FrameRect(dc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
    SelectObject(dc, old_font);
    EndPaint(h->window, &ps);
}

static void hint_show_internal(ShortcutsHint *h, RECT anchor, RECT note_rc, BOOL pinned) {
    MONITORINFO mi = {sizeof(mi)};
    int w, hgt, x, y, gap;
    KillTimer(h->window, HINT_SHOW_TIMER);
    KillTimer(h->window, HINT_HIDE_TIMER);
    h->anchor_rect = anchor;
    h->note_rect = note_rc;
    h->pinned = pinned;
    hint_update_fonts(h);

    w = hscale(h, HINT_WIDTH);
    hgt = hscale(h, HINT_HEIGHT);
    gap = hscale(h, 4);

    GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &mi);
    x = note_rc.right - w;
    /* Position above the note by default, flipping below when near the top screen edge. */
    y = anchor.top - hgt - gap;
    if (y < mi.rcWork.top) {
        y = anchor.bottom + gap;
    }
    if (x + w > mi.rcWork.right) x = mi.rcWork.right - w;
    if (x < mi.rcWork.left) x = mi.rcWork.left;
    if (y + hgt > mi.rcWork.bottom) y = mi.rcWork.bottom - hgt;
    if (y < mi.rcWork.top) y = mi.rcWork.top;

    SetWindowPos(h->window, HWND_TOPMOST, x, y, w, hgt, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    h->visible = TRUE;
    InvalidateRect(h->window, NULL, FALSE);
}

static LRESULT CALLBACK hint_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    ShortcutsHint *h = (ShortcutsHint *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (message == WM_NCCREATE) {
        h = (ShortcutsHint *)((CREATESTRUCTW *)lparam)->lpCreateParams;
        h->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)h);
    }
    if (!h) return DefWindowProcW(window, message, wparam, lparam);
    switch (message) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        hint_paint(h);
        return 0;
    case WM_MOUSEMOVE:
        if (!h->tracking) {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, window, 0};
            h->tracking = TrackMouseEvent(&tme);
        }
        h->panel_hovered = TRUE;
        KillTimer(window, HINT_HIDE_TIMER);
        return 0;
    case WM_MOUSELEAVE:
        h->tracking = FALSE;
        h->panel_hovered = FALSE;
        if (h->visible && !h->pinned && !h->btn_hovered) {
            SetTimer(window, HINT_HIDE_TIMER, 180, NULL);
        }
        return 0;
    case WM_TIMER:
        if (wparam == HINT_SHOW_TIMER) {
            KillTimer(window, HINT_SHOW_TIMER);
            if (h->btn_hovered && !h->visible) {
                hint_show_internal(h, h->anchor_rect, h->note_rect, FALSE);
            }
        } else if (wparam == HINT_HIDE_TIMER) {
            KillTimer(window, HINT_HIDE_TIMER);
            if (!h->pinned && !h->btn_hovered && !h->panel_hovered) {
                shortcuts_hint_hide(h);
            }
        }
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

ShortcutsHint *shortcuts_hint_create(HWND owner) {
    static ATOM cls_atom;
    ShortcutsHint *h;
    HINSTANCE app = GetModuleHandleW(NULL);
    if (!cls_atom) {
        WNDCLASSW cls = {0};
        cls.lpfnWndProc = hint_proc;
        cls.hInstance = app;
        cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
        cls.style = CS_DROPSHADOW;
        cls.lpszClassName = HINT_CLASS;
        cls_atom = RegisterClassW(&cls);
        if (!cls_atom) return NULL;
    }
    h = (ShortcutsHint *)calloc(1, sizeof(*h));
    if (!h) return NULL;
    h->owner = owner;
    hint_update_fonts(h);
    h->window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                HINT_CLASS, L"Keyboard shortcuts", WS_POPUP,
                                0, 0, 1, 1, owner, NULL, app, h);
    if (!h->window) {
        shortcuts_hint_destroy(h);
        return NULL;
    }
    return h;
}

void shortcuts_hint_destroy(ShortcutsHint *h) {
    if (!h) return;
    if (h->window && IsWindow(h->window)) {
        SetWindowLongPtrW(h->window, GWLP_USERDATA, 0);
        DestroyWindow(h->window);
    }
    if (h->header_font) DeleteObject(h->header_font);
    if (h->section_font) DeleteObject(h->section_font);
    if (h->key_font) DeleteObject(h->key_font);
    if (h->label_font) DeleteObject(h->label_font);
    free(h);
}

void shortcuts_hint_hover(ShortcutsHint *h, BOOL hovered, RECT anchor_screen, RECT note_screen) {
    if (!h || !h->window) return;
    h->anchor_rect = anchor_screen;
    h->note_rect = note_screen;
    h->btn_hovered = hovered;
    if (hovered) {
        KillTimer(h->window, HINT_HIDE_TIMER);
        if (h->visible) {
            hint_show_internal(h, anchor_screen, note_screen, h->pinned);
        } else {
            SetTimer(h->window, HINT_SHOW_TIMER, 120, NULL);
        }
    } else {
        KillTimer(h->window, HINT_SHOW_TIMER);
        if (h->visible && !h->pinned && !h->panel_hovered) {
            SetTimer(h->window, HINT_HIDE_TIMER, 180, NULL);
        }
    }
}

void shortcuts_hint_toggle_pin(ShortcutsHint *h, RECT anchor_screen, RECT note_screen) {
    if (!h || !h->window) return;
    KillTimer(h->window, HINT_SHOW_TIMER);
    KillTimer(h->window, HINT_HIDE_TIMER);
    if (h->visible && h->pinned) {
        shortcuts_hint_hide(h);
    } else {
        hint_show_internal(h, anchor_screen, note_screen, TRUE);
    }
}

void shortcuts_hint_hide(ShortcutsHint *h) {
    if (!h || !h->window) return;
    KillTimer(h->window, HINT_SHOW_TIMER);
    KillTimer(h->window, HINT_HIDE_TIMER);
    ShowWindow(h->window, SW_HIDE);
    h->visible = FALSE;
    h->pinned = FALSE;
    h->panel_hovered = FALSE;
}

BOOL shortcuts_hint_visible(const ShortcutsHint *h) { return h ? h->visible : FALSE; }
BOOL shortcuts_hint_pinned(const ShortcutsHint *h) { return h ? h->pinned : FALSE; }
