#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <richedit.h>
#include <commdlg.h>
#include <commctrl.h>
#include <tom.h>
#include <dwmapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <wchar.h>
#include <wctype.h>

#include "resource.h"
#include "archive.h"
#include "colors.h"
#include "tags.h"
#include "palette_picker.h"
#include "calendar.h"
#include "store.h"
#include "md_richedit.h"
#include "shortcuts_hint.h"
#include "settings.h"
#include "watcher.h"

#define APP_CLASS APP_CONTROLLER
#define NOTE_CLASS APP_NOTE
#define PATH_CAP STORE_PATH_CAP
#define TEXT_LIMIT (16 * 1024 * 1024)
#define SAVE_TIMER 1
#define TRAY_CLICK_TIMER 2
#define SAVE_DEBOUNCE_MS 750
#define TRAY_MESSAGE (WM_APP + 1)
#define NEW_NOTE_MESSAGE (WM_APP + 2)
#define NOTE_DATE_MESSAGE (WM_APP + 3)
#define WATCHER_NOTIFY_MESSAGE (WM_APP + 4)
#define IDC_CONFLICT_PRIMARY 20
#define IDC_CONFLICT_SECONDARY 21
#define CONFLICT_BAR_COLOR RGB(247, 224, 178)
#define EXIT_COMMAND 1
#define NOTE_WIDTH 300
#define NOTE_HEIGHT 240
#define MIN_WIDTH 200
#define MIN_HEIGHT 100
#define MAX_SIZE 4096
#define DIRTY_TEXT 1u
#define DIRTY_RICH 2u

#define CMD_ARCHIVE 100
#define CMD_TITLE 101
#define CMD_BROWSE 102
#define CMD_TAGS 103
#define CMD_SCROLL 104
#define CMD_PIN 105
#define CMD_SETTINGS 106
#define CMD_ABOUT 107
#define CMD_SAVE_NOW 107
#define CMD_EXPORT_MD 108
#define CMD_DATE 109
#define CMD_FMT_BOLD 110
#define CMD_FMT_ITALIC 111
#define CMD_FMT_UNDERLINE 112
#define CMD_FMT_STRIKE 113
#define CMD_FMT_H1 114
#define CMD_FMT_H2 115
#define CMD_FMT_H3 116
#define CMD_FMT_BODY 117
#define CMD_FMT_CHECKLIST 118
#define CMD_OPACITY 200
#define CMD_SIZE 300
#define CMD_PALETTE 400

/* Titlebar buttons:
   1 = Fold (-), 2 = Close (x), 3 = Calendar (left), 4 = Help (?), 5 = Pin */
enum {
    BTN_NONE = 0,
    BTN_FOLD = 1,
    BTN_CLOSE = 2,
    BTN_CALENDAR = 3,
    BTN_HELP = 4,
    BTN_PIN = 5
};

typedef struct Note Note;
struct Note {
    Note *next;
    HWND window, edit;
    WNDPROC edit_proc;
    ITextDocument *document;
    HBRUSH brush;
    HFONT font, ui_font;
    HPEN pen;
    wchar_t *accepted_text;
    size_t text_capacity;

    StoreRecord record;
    int size, opacity, dpi, hover, pressed;
    int width, height, wheel_delta, scroll_delta;
    SIZE text_extent;
    unsigned dirty;
    HWND tip_ctrl, conflict_primary, conflict_secondary;
    wchar_t tip_label[96];
    ShortcutsHint *shortcuts_hint;
    DWORD selection_start, selection_end;
    BOOL collapsed, pinned, ready, tags_dirty, save_failed, validating, layout_dirty, tracking;
    BOOL edit_overflow, scrolling, external_conflict, external_deleted;
    BOOL showing_conflict_dialog, conflict_prompt_dismissed;
};

enum {
    CONFLICT_CHOICE_RELOAD = 1001,
    CONFLICT_CHOICE_OVERWRITE = 1002,
    CONFLICT_CHOICE_KEEP_OPEN = 1003
};
typedef int (*ConflictPromptHook)(Note *note, BOOL deleted);

static const SIZE NOTE_SIZES[] = {{240, 180}, {NOTE_WIDTH, NOTE_HEIGHT}, {420, 340}, {540, 440}, {300, 300}};
static const wchar_t *SIZE_NAMES[] = {L"Small", L"Medium", L"Large", L"Extra large", L"Square"};
#define SIZE_COUNT ((int)(sizeof(NOTE_SIZES) / sizeof(NOTE_SIZES[0])))
static const int OPACITIES[] = {100, 90, 80, 70, 60};

static HINSTANCE instance;
static HWND controller;
static HICON app_icon;
static Note *notes;
static Store app_store;
static Watcher *app_watcher;
static wchar_t last_note[STORE_ID_CAP], saved_last_note[STORE_ID_CAP];
static BOOL restoring_notes;
static UINT taskbar_created;
static int next_color;
static int saved_next_color;
static int current_palette;
static int favorite_palette = -1;
static BOOL shuffled_palette;
static BOOL default_scrolling;
static BYTE color_bag[COLOR_COUNT];
static int colors_left;
static DWORD color_random;
static BOOL testing;
static ConflictPromptHook conflict_prompt_hook;
static BOOL startup_restore;
static HMODULE rich_edit;
static const IID TEXT_DOCUMENT_IID = {0x8cc497c0, 0xa1df, 0x11ce, {0x80, 0x98, 0x00, 0xaa, 0x00, 0x47, 0xbe, 0x5d}};

static Note *find_note(const wchar_t *id);
static void note_command(Note *note, UINT command);
static HWND browse_notes(void);
static void show_settings(HWND owner);
static void wheel_resize(Note *note, int delta);
static void end_session(BOOL ending);
static BOOL save_all(void);
static Note *new_note(void);
static Note *open_note_at(const wchar_t *id, int color, BOOL restore, const POINT *origin);
static BOOL reload_all_notes(void);
static void notify_note_external_conflict(Note *note, BOOL deleted);
static BOOL reload_note_from_store(Note *note);
static BOOL reload_if_changed_externally_while_clean(Note *note);
static BOOL apply_conflict_choice(Note *note, int choice);
static void prompt_external_conflict_if_needed(Note *note);
static void update_watcher(void);
static BOOL save_all_non_conflicted(void);

static void remember_note(const Note *note) {
    if (note->ready && !restoring_notes) wcscpy_s(last_note, STORE_ID_CAP, note->record.id);
}

static int scaled(const Note *note, int value) { return MulDiv(value, note->dpi, 96); }
static int bar_height(const Note *note) { return scaled(note, 32); }
static int note_height(const Note *note) { return note->collapsed ? bar_height(note) : note->height; }
static COLORREF note_color(const Note *note) { return PALETTES[note->record.palette][note->record.color]; }
static COLORREF ink_color(const Note *note) { return palette_ink(note->record.palette, note->record.color); }

static void redraw_bar(Note *note) {
    RECT rect = {0, 0, note->width, bar_height(note)};
    InvalidateRect(note->window, &rect, FALSE);
}

static void mark_dirty(Note *note, unsigned changes) {
    note->dirty |= changes;
    if (note->external_conflict && note->conflict_prompt_dismissed) {
        note->conflict_prompt_dismissed = FALSE;
    }
    if (!note->external_conflict || (!note->conflict_prompt_dismissed && !note->showing_conflict_dialog)) {
        SetTimer(note->window, SAVE_TIMER, SAVE_DEBOUNCE_MS, NULL);
    }
}

static void mark_layout_dirty(Note *note) {
    note->layout_dirty = TRUE;
    if (!note->external_conflict) SetTimer(note->window, SAVE_TIMER, SAVE_DEBOUNCE_MS, NULL);
}

static void report_error(HWND owner, const wchar_t *message) {
    if (!testing) MessageBoxW(owner, message, L"Jotilla MD", MB_OK | MB_ICONERROR);
}

static const wchar_t *note_caption(const Note *note) {
    if (note->record.display_title && note->record.display_title[0]) return note->record.display_title;
    if (note->record.title && note->record.title[0]) return note->record.title;
    return NULL;
}

static BOOL note_has_content(const Note *note) {
    const wchar_t *text = note->accepted_text;
    if (note->record.title && note->record.title[0]) {
        const wchar_t *t = note->record.title;
        while (*t && iswspace(*t)) ++t;
        if (*t) return TRUE;
    }
    if (!text) return FALSE;
    while (*text && iswspace(*text)) ++text;
    return *text != 0;
}

static BOOL save_layout(Note *note, BOOL open) {
    RECT rect;
    StoreWindowState ws = {0};
    if (!GetWindowRect(note->window, &rect)) return FALSE;
    ws.has_geometry = TRUE;
    ws.x = rect.left;
    ws.y = rect.top;
    ws.w = MulDiv(note->width, 96, note->dpi);
    ws.h = MulDiv(note->height, 96, note->dpi);
    ws.has_open = TRUE;
    ws.open = open;
    ws.has_collapsed = TRUE;
    ws.collapsed = note->collapsed;
    ws.has_pinned = TRUE;
    ws.pinned = note->pinned;
    ws.has_opacity = TRUE;
    ws.opacity = note->opacity;
    ws.has_size = TRUE;
    ws.size = note->size;
    ws.has_scroll = TRUE;
    ws.scroll = note->scrolling;

    if (!store_set_window_state(&app_store, note->record.id, &ws)) return FALSE;
    if (!store_save_local_config(&app_store)) return FALSE;
    note->layout_dirty = FALSE;
    return TRUE;
}

static BOOL save_note(Note *note) {
    BOOL previous_failure = note->save_failed;
    BOOL content_changed = (note->dirty != 0) || note->tags_dirty || previous_failure;
    BOOL tags_changed = note->tags_dirty || !note->record.persisted || previous_failure;
    BOOL ok = TRUE;

    if (note->external_conflict) {
        KillTimer(note->window, SAVE_TIMER);
        return FALSE;
    }

    if (!note_has_content(note)) {
        if (note->record.persisted) {
            ok = store_remove_note(&app_store, note->record.id);
            if (!ok && app_store.last_save_conflict) {
                note->save_failed = TRUE;
                notify_note_external_conflict(note, FALSE);
                return FALSE;
            }
            if (ok) {
                note->record.persisted = FALSE;
                note->record.calendar_date = 0;
                archive_changed(note->record.id, FALSE, ARCHIVE_TAGS_CHANGED);
                redraw_bar(note);
            }
        }
        if (ok) {
            note->dirty = 0;
            note->layout_dirty = FALSE;
            note->tags_dirty = (note->record.tags != NULL);
        }
    } else {
        if (content_changed || !note->record.persisted) {
            char *md = NULL;
            size_t md_len = 0;
            if (!md_richedit_serialize(note->edit, note->document, &md, &md_len)) {
                ok = FALSE;
            } else {
                ok = store_save_note(&app_store, &note->record, md, md_len);
                free(md);
            }
            if (!ok && app_store.last_save_conflict) {
                wchar_t cur_path[PATH_CAP];
                BOOL deleted = store_record_path(&app_store, &note->record, cur_path)
                    ? (GetFileAttributesW(cur_path) == INVALID_FILE_ATTRIBUTES) : FALSE;
                note->save_failed = TRUE;
                notify_note_external_conflict(note, deleted);
                return FALSE;
            }
            if (ok) {
                note->dirty = 0;
                note->tags_dirty = FALSE;
                redraw_bar(note);
            }
        }
        if (ok && (note->layout_dirty || content_changed)) {
            ok = save_layout(note, TRUE);
        }
        if (ok && content_changed) {
            archive_changed(note->record.id, TRUE, tags_changed ? ARCHIVE_TAGS_CHANGED : 0);
        }
    }

    note->save_failed = !ok;
    if (ok) KillTimer(note->window, SAVE_TIMER);
    else SetTimer(note->window, SAVE_TIMER, 1000, NULL);
    if (previous_failure != note->save_failed) redraw_bar(note);
    return ok;
}

static BOOL set_note_date(Note *note, unsigned date) {
    if ((date && !date_valid(date)) || !note_has_content(note)) return FALSE;
    if (date == note->record.calendar_date) return TRUE;
    note->record.calendar_date = date;
    mark_dirty(note, DIRTY_TEXT);
    if (!save_note(note)) return FALSE;
    archive_date_changed(note->record.id, date);
    redraw_bar(note);
    return TRUE;
}

static void show_note_calendar(Note *note) {
    POINT anchor = {0, bar_height(note)};
    if (!note_has_content(note)) {
        report_error(note->window, L"Add a title or some text before assigning a day.");
        return;
    }
    ClientToScreen(note->window, &anchor);
    if (!calendar_picker(note->window, anchor, note->record.calendar_date, NOTE_DATE_MESSAGE)) {
        report_error(note->window, L"The calendar could not be opened.");
    }
}

static int sizing_key(WPARAM key) {
    UINT character = MapVirtualKeyW((UINT)key, MAPVK_VK_TO_CHAR) & 0xffff;
    if (key == VK_ADD || key == VK_OEM_PLUS || character == L'+') return 1;
    if (key == VK_SUBTRACT || key == VK_OEM_MINUS || character == L'-') return -1;
    return 0;
}

static void destroy_note(Note *note) {
    if (note->shortcuts_hint) shortcuts_hint_hide(note->shortcuts_hint);
    note->ready = FALSE;
    DestroyWindow(note->window);
}

static BOOL remember_text(Note *note) {
    int length = GetWindowTextLengthW(note->edit);
    if ((size_t)length + 1 > note->text_capacity) {
        size_t capacity = max((size_t)length + 1, max(note->text_capacity * 2, 128));
        wchar_t *copy = (wchar_t *)realloc(note->accepted_text, capacity * sizeof(wchar_t));
        if (!copy) return FALSE;
        note->accepted_text = copy;
        note->text_capacity = capacity;
    }
    GetWindowTextW(note->edit, note->accepted_text, length + 1);
    return TRUE;
}

static BOOL load_note_content(Note *note) {
    char *body = NULL;
    size_t body_len = 0;
    BOOL ok;
    if (!store_read_body(&app_store, &note->record, &body, &body_len)) return FALSE;
    note->validating = TRUE;
    ok = md_richedit_load(note->edit, note->document, body, body_len, ink_color(note));
    note->validating = FALSE;
    free(body);
    if (!ok) return FALSE;
    return remember_text(note);
}

static BOOL set_editor_ink(Note *note, COLORREF ink) {
    CHARFORMAT2W format = {0};
    LONG count = 0;
    BOOL ok, validating = note->validating;
    if (FAILED(note->document->lpVtbl->Undo(note->document, tomSuspend, &count))) return FALSE;
    note->validating = TRUE;
    format.cbSize = sizeof(format);
    format.dwMask = CFM_COLOR;
    format.crTextColor = ink;
    ok = SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&format) != 0;
    if (ok) ok = SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&format) != 0;
    note->document->lpVtbl->Undo(note->document, tomResume, &count);
    note->validating = validating;
    return ok;
}

static BOOL apply_note_theme(Note *note) {
    COLORREF paper = note_color(note);
    COLORREF ink = ink_color(note);
    HBRUSH brush = CreateSolidBrush(paper);
    HPEN pen = CreatePen(PS_SOLID, max(1, scaled(note, 1)),
                         palette_bar_ink(note->record.palette, note->record.color));
    if (!brush || !pen) {
        if (brush) DeleteObject(brush);
        if (pen) DeleteObject(pen);
        return FALSE;
    }
    if (!set_editor_ink(note, ink)) {
        DeleteObject(brush);
        DeleteObject(pen);
        return FALSE;
    }
    if (note->brush) DeleteObject(note->brush);
    if (note->pen) DeleteObject(note->pen);
    note->brush = brush;
    note->pen = pen;
    SendMessageW(note->edit, EM_SETBKGNDCOLOR, 0, paper);
    InvalidateRect(note->window, NULL, FALSE);
    return TRUE;
}

static BOOL recolor_note(Note *note, int palette, int color) {
    if (palette < 0 || palette >= PALETTE_COUNT || color < 0 || color >= PALETTE_SIZES[palette]) return FALSE;
    if (note->record.palette == palette && note->record.color == color) return save_note(note);
    note->record.palette = palette;
    note->record.color = color;
    if (!apply_note_theme(note)) return FALSE;
    mark_dirty(note, DIRTY_TEXT);
    return save_note(note);
}

static void use_session_palette(int palette) {
    if (!shuffled_palette || current_palette != palette) colors_left = 0;
    current_palette = palette;
    shuffled_palette = TRUE;
}

static int draw_note_color(void) {
    int i, count = colors_left;
    if (!shuffled_palette) return next_color;
    if (count < 1 || count > COLOR_COUNT) {
        if (!color_random) {
            LARGE_INTEGER seed;
            QueryPerformanceCounter(&seed);
            color_random = seed.LowPart ^ (DWORD)seed.HighPart ^ GetCurrentProcessId();
            if (!color_random) color_random = 0x9e3779b9u;
        }
        count = 1;
        color_bag[0] = 0;
        for (i = 1; i < PALETTE_SIZES[current_palette] && i < COLOR_COUNT; ++i) {
            int j;
            for (j = 0; j < count; ++j)
                if (PALETTES[current_palette][color_bag[j]] == PALETTES[current_palette][i]) break;
            if (j == count && count < COLOR_COUNT) color_bag[count++] = (BYTE)i;
        }
        for (i = count - 1; i > 0; --i) {
            int j;
            BYTE swap;
            color_random ^= color_random << 13;
            color_random ^= color_random >> 17;
            color_random ^= color_random << 5;
            j = (int)(color_random % (DWORD)(i + 1));
            _Analysis_assume_(j >= 0 && j <= i);
            swap = color_bag[i]; color_bag[i] = color_bag[j]; color_bag[j] = swap;
        }
        colors_left = count;
    }
    return color_bag[count - 1];
}

static BOOL save_favorite(void *context, int palette) {
    Note *note = (Note *)context;
    if (palette < -1 || palette >= PALETTE_COUNT || (palette >= 0 && PALETTE_POPULAR_INDEX[palette] < 0)) return FALSE;
    if (palette != favorite_palette) {
        if (!store_set_app_int(&app_store, "favorite_palette", palette) || !store_save_local_config(&app_store)) {
            report_error(note->window, L"The favorite palette could not be saved.");
            return FALSE;
        }
    }
    favorite_palette = palette;
    if (palette >= 0) {
        use_session_palette(palette);
        if (!recolor_note(note, palette, note->record.palette == palette ? note->record.color : 0)) {
            report_error(note->window, L"The favorite palette was saved, but the note color could not be saved.");
        }
    }
    return TRUE;
}

static void select_note_color(void *context, int palette, int color) {
    Note *note = (Note *)context;
    if (!recolor_note(note, palette, color)) {
        report_error(note->window, L"The note color could not be saved. Please check the notes folder.");
    } else {
        use_session_palette(palette);
    }
}

static void show_note_palette(Note *note, POINT point) {
    PalettePickerOptions options = {0};
    if (note->shortcuts_hint) shortcuts_hint_hide(note->shortcuts_hint);
    options.palette = note->record.palette;
    options.color = note->record.color;
    options.favorite = favorite_palette;
    options.text_mode = FALSE; /* Markdown fork uses unified note paper colors (Spec §3.2). */
    options.select = select_note_color;
    options.favorite_changed = save_favorite;
    options.context = note;
    if (point.x == -1 && point.y == -1) {
        point.x = note->width / 2;
        point.y = bar_height(note) + scaled(note, 50);
        ClientToScreen(note->window, &point);
    }
    if (!palette_picker_show(note->window, point, &options)) {
        report_error(note->window, L"The color picker could not be opened.");
    }
}

static void update_style(Note *note) {
    HFONT old_font = note->font;
    HFONT old_ui_font = note->ui_font;
    HPEN old_pen = note->pen;
    int previous_dpi = note->dpi;
    note->dpi = (int)GetDpiForWindow(note->window);
    if (!note->dpi) note->dpi = 96;
    note->width = MulDiv(note->width, note->dpi, previous_dpi);
    note->height = MulDiv(note->height, note->dpi, previous_dpi);
    note->font = CreateFontW(-MulDiv(11, note->dpi, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    note->ui_font = CreateFontW(-MulDiv(85, note->dpi, 720), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    if (note->conflict_primary && note->ui_font) {
        SendMessageW(note->conflict_primary, WM_SETFONT, (WPARAM)note->ui_font, TRUE);
    }
    if (note->conflict_secondary && note->ui_font) {
        SendMessageW(note->conflict_secondary, WM_SETFONT, (WPARAM)note->ui_font, TRUE);
    }
    if (!note->ready) {
        CHARFORMAT2W cf;
        md_richedit_fill_charformat(&cf, MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink_color(note));
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&cf);
    }
    SendMessageW(note->edit, EM_SETBKGNDCOLOR, 0, note_color(note));
    note->pen = CreatePen(PS_SOLID, max(1, scaled(note, 1)), palette_bar_ink(note->record.palette, note->record.color));
    if (old_font) DeleteObject(old_font);
    if (old_ui_font) DeleteObject(old_ui_font);
    if (old_pen) DeleteObject(old_pen);
}

static BOOL text_fits(Note *note) {
    RECT rect;
    note->text_extent.cx = note->text_extent.cy = LONG_MAX;
    SendMessageW(note->edit, EM_REQUESTRESIZE, 0, 0);
    GetClientRect(note->edit, &rect);
    return note->text_extent.cx <= rect.right && note->text_extent.cy <= rect.bottom;
}

static BOOL accepts_text(Note *note) {
    return note->scrolling || text_fits(note);
}

static BOOL copy_title(const wchar_t *text, size_t end, wchar_t **result) {
    size_t start = 0;
    *result = NULL;
    while (start < end && (text[start] == L' ' || text[start] == L'\t')) ++start;
    while (end > start && (text[end - 1] == L' ' || text[end - 1] == L'\t')) --end;
    if (end > start) {
        *result = (wchar_t *)calloc(end - start + 1, sizeof(wchar_t));
        if (!*result) return FALSE;
        wmemcpy(*result, text + start, end - start);
    }
    return TRUE;
}

static void update_tooltips(Note *note) {
    int bar = bar_height(note);
    RECT rc;
    TOOLINFOW tip = {sizeof(tip)};
    if (!note->tip_ctrl) return;
    GetClientRect(note->window, &rc);
    tip.hwnd = note->window;
    tip.uId = BTN_CALENDAR; SetRect(&tip.rect, 0, 0, bar, bar);
    SendMessageW(note->tip_ctrl, TTM_NEWTOOLRECTW, 0, (LPARAM)&tip);
    tip.uId = BTN_PIN; SetRect(&tip.rect, rc.right - bar * 3, 0, rc.right - bar * 2, bar);
    SendMessageW(note->tip_ctrl, TTM_NEWTOOLRECTW, 0, (LPARAM)&tip);
    tip.uId = BTN_FOLD; SetRect(&tip.rect, rc.right - bar * 2, 0, rc.right - bar, bar);
    SendMessageW(note->tip_ctrl, TTM_NEWTOOLRECTW, 0, (LPARAM)&tip);
    tip.uId = BTN_CLOSE; SetRect(&tip.rect, rc.right - bar, 0, rc.right, bar);
    SendMessageW(note->tip_ctrl, TTM_NEWTOOLRECTW, 0, (LPARAM)&tip);
}

static int conflict_bar_height(const Note *note) {
    if (!note->external_conflict || note->collapsed) return 0;
    if (note->height <= bar_height(note) + scaled(note, 28) + scaled(note, 24)) return 0;
    return scaled(note, 28);
}

static void layout(Note *note) {
    int padding = scaled(note, 10), bar = bar_height(note);
    int cbh = conflict_bar_height(note);
    if (note->conflict_primary && note->conflict_secondary) {
        if (cbh > 0) {
            int sec_w = scaled(note, 54), pri_w = scaled(note, 58);
            int gap = scaled(note, 4), rpad = scaled(note, 6);
            int bh = scaled(note, 20);
            int by = bar + (cbh - bh) / 2;
            int sec_x = max(1, note->width - 1 - rpad - sec_w);
            int pri_x = max(1, sec_x - gap - pri_w);
            MoveWindow(note->conflict_primary, pri_x, by, pri_w, bh, TRUE);
            MoveWindow(note->conflict_secondary, sec_x, by, sec_w, bh, TRUE);
            ShowWindow(note->conflict_primary, SW_SHOW);
            ShowWindow(note->conflict_secondary, SW_SHOW);
        } else {
            ShowWindow(note->conflict_primary, SW_HIDE);
            ShowWindow(note->conflict_secondary, SW_HIDE);
        }
    }
    MoveWindow(note->edit, padding, bar + cbh + scaled(note, 6), note->width - padding * 2,
               max(10, note->height - bar - cbh - scaled(note, 16)), TRUE);
    ShowWindow(note->edit, note->collapsed ? SW_HIDE : SW_SHOW);
    update_tooltips(note);
    InvalidateRect(note->window, NULL, FALSE);
}

static void toggle_note(Note *note) {
    RECT rect;
    if (note->shortcuts_hint) shortcuts_hint_hide(note->shortcuts_hint);
    GetWindowRect(note->window, &rect);
    note->collapsed = !note->collapsed;
    SetWindowPos(note->window, NULL, 0, 0, rect.right - rect.left, note_height(note),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    mark_layout_dirty(note);
    save_note(note);
    if (!note->collapsed && !testing) SetFocus(note->edit);
}

static void toggle_pin(Note *note) {
    note->pinned = !note->pinned;
    SetWindowPos(note->window, note->pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    redraw_bar(note);
    mark_layout_dirty(note);
    save_note(note);
}

static int button_at(Note *note, LPARAM position) {
    RECT rect;
    int x = GET_X_LPARAM(position), y = GET_Y_LPARAM(position), bar = bar_height(note);
    GetClientRect(note->window, &rect);
    if (y < 0 || y >= bar) return BTN_NONE;
    if (x >= 0 && x < bar) return BTN_CALENDAR;
    if (x >= rect.right - bar && x < rect.right) return BTN_CLOSE;
    if (x >= rect.right - bar * 2 && x < rect.right - bar) return BTN_FOLD;
    if (x >= rect.right - bar * 3 && x < rect.right - bar * 2) return BTN_PIN;
    if (x >= rect.right - bar * 4 && x < rect.right - bar * 3) return BTN_HELP;
    return BTN_NONE;
}

static RECT help_button_screen_rect(Note *note) {
    RECT rc, btn;
    int bar = bar_height(note);
    POINT tl, br;
    GetClientRect(note->window, &rc);
    btn.left = rc.right - bar * 4;
    btn.top = 0;
    btn.right = rc.right - bar * 3;
    btn.bottom = bar;
    tl.x = btn.left; tl.y = btn.top;
    br.x = btn.right; br.y = btn.bottom;
    ClientToScreen(note->window, &tl);
    ClientToScreen(note->window, &br);
    SetRect(&btn, tl.x, tl.y, br.x, br.y);
    return btn;
}

static void draw_pin_icon(HDC dc, int cx, int cy, int bar, COLORREF ink, BOOL pinned) {
    double s = (double)bar / 32.0;
    double angle = pinned ? 0.0 : (28.0 * 3.14159265358979 / 180.0);
    double ca = cos(angle), sa = sin(angle);
    double ox = (double)cx;
    double oy = pinned ? ((double)(cy - bar / 2) + 22.0 * s) : ((double)(cy - bar / 2) + 14.8 * s);
    double ty_off = pinned ? 0.0 : (4.8 * s);
    HPEN pen = CreatePen(PS_SOLID, max(1, (int)(1.2 * s + 0.5)), ink);
    HGDIOBJ old_pen = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(pinned ? DC_BRUSH : NULL_BRUSH));
    static const double bx[8] = {-3.2, 3.2, 2.2, 2.2, 3.8, -3.8, -2.2, -2.2};
    static const double by[8] = {-9.6, -9.6, -8.5, -5.0, -3.2, -3.2, -5.0, -8.5};
    POINT pts[8];
    int i, gx1, gx2, gy;

    /* Ground line */
    gx1 = (int)(ox - 5.5 * s + 0.5);
    gx2 = (int)(ox + 5.5 * s + 0.5);
    gy = (int)((double)(cy - bar / 2) + 22.0 * s + 0.5);
    MoveToEx(dc, gx1, gy, NULL);
    LineTo(dc, gx2, gy);

    for (i = 0; i < 8; ++i) {
        double lx = bx[i] * s;
        double ly = by[i] * s + ty_off;
        double rx = lx * ca - ly * sa;
        double ry = lx * sa + ly * ca;
        pts[i].x = (LONG)(ox + rx + 0.5);
        pts[i].y = (LONG)(oy + ry + 0.5);
    }
    if (pinned) SetDCBrushColor(dc, ink);
    Polygon(dc, pts, 8);

    /* Needle */
    {
        double lx1 = 0.0, ly1 = -3.2 * s + ty_off;
        double lx2 = 0.0, ly2 = 0.0 * s + ty_off;
        int nx1 = (int)(ox + lx1 * ca - ly1 * sa + 0.5);
        int ny1 = (int)(oy + lx1 * sa + ly1 * ca + 0.5);
        int nx2 = (int)(ox + lx2 * ca - ly2 * sa + 0.5);
        int ny2 = (int)(oy + lx2 * sa + ly2 * ca + 0.5);
        MoveToEx(dc, nx1, ny1, NULL);
        LineTo(dc, nx2, ny2);
    }

    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
}

static void paint_note(Note *note) {
    PAINTSTRUCT ps;
    RECT rect, bar_rect, button;
    HDC dc = BeginPaint(note->window, &ps);
    COLORREF color = note_color(note);
    BOOL conflict_header = note->external_conflict && note->collapsed;
    COLORREF bar_bg = conflict_header ? CONFLICT_BAR_COLOR
                      : (note->save_failed ? RGB(235, 161, 151) : palette_bar(color));
    COLORREF bar_ink = (conflict_header || note->save_failed)
                       ? RGB(0, 0, 0) : palette_bar_ink(note->record.palette, note->record.color);
    HBRUSH dc_brush = (HBRUSH)GetStockObject(DC_BRUSH);
    HGDIOBJ old_pen = SelectObject(dc, note->pen);
    int bar = bar_height(note);
    int cbh = conflict_bar_height(note);
    const wchar_t *cap = conflict_header
        ? (note->external_deleted ? L"Removed externally" : L"Changed externally")
        : note_caption(note);

    GetClientRect(note->window, &rect);
    FillRect(dc, &rect, note->brush);

    bar_rect = rect;
    bar_rect.bottom = bar;
    SetDCBrushColor(dc, bar_bg);
    FillRect(dc, &bar_rect, dc_brush);

    if (cap) {
        RECT title_rect = {bar + scaled(note, 4), 0, max(bar + scaled(note, 4), rect.right - bar * 4 - scaled(note, 6)), bar};
        HGDIOBJ old_font = SelectObject(dc, note->font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, bar_ink);
        DrawTextW(dc, cap, -1, &title_rect, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, old_font);
    }

    /* Left: Calendar button */
    SetRect(&button, 1, 1, bar, bar - 1);
    if (note->hover == BTN_CALENDAR) { SetDCBrushColor(dc, color); FillRect(dc, &button, dc_brush); }
    calendar_icon(dc, button, bar_ink, note->record.calendar_date != 0);

    /* Right 4 buttons: Help (?), Pin, Fold (-), Close (x) */
    {
        int btns[4] = {BTN_HELP, BTN_PIN, BTN_FOLD, BTN_CLOSE};
        int idx;
        for (idx = 0; idx < 4; ++idx) {
            int b = btns[idx];
            int right_slot = 4 - idx; /* 4, 3, 2, 1 */
            int left = rect.right - bar * right_slot;
            int cx = left + bar / 2, cy = bar / 2, s = scaled(note, 4);
            SetRect(&button, left, 0, left + bar, bar);
            if (note->hover == b) {
                SetDCBrushColor(dc, b == BTN_CLOSE ? RGB(235, 161, 151) : color);
                FillRect(dc, &button, dc_brush);
            }
            SelectObject(dc, (conflict_header || note->save_failed || (note->hover == b && b == BTN_CLOSE))
                             ? GetStockObject(BLACK_PEN) : note->pen);
            if (b == BTN_HELP) {
                HGDIOBJ old_font = SelectObject(dc, note->font);
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, bar_ink);
                DrawTextW(dc, L"?", 1, &button, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dc, old_font);
            } else if (b == BTN_PIN) {
                draw_pin_icon(dc, cx, cy, bar, bar_ink, note->pinned);
            } else if (b == BTN_FOLD) {
                if (note->collapsed) {
                    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
                    Rectangle(dc, cx - s - 1, cy - s, cx + s + 2, cy + s + 1);
                    SelectObject(dc, old_brush);
                } else {
                    MoveToEx(dc, cx - s - 1, cy, NULL);
                    LineTo(dc, cx + s + 2, cy);
                }
            } else if (b == BTN_CLOSE) {
                MoveToEx(dc, cx - s, cy - s, NULL); LineTo(dc, cx + s + 1, cy + s + 1);
                MoveToEx(dc, cx + s, cy - s, NULL); LineTo(dc, cx - s - 1, cy + s + 1);
            }
        }
    }

    if (cbh > 0) {
        RECT cb = {1, bar, rect.right - 1, bar + cbh};
        RECT cdiv = {1, bar + cbh - 1, rect.right - 1, bar + cbh};
        int sec_w = scaled(note, 54), pri_w = scaled(note, 58), gap = scaled(note, 4), rpad = scaled(note, 6);
        int text_r = max(scaled(note, 28), rect.right - 1 - rpad - sec_w - gap - pri_w - scaled(note, 6));
        RECT clabel = {scaled(note, 8), bar, text_r, bar + cbh - 1};
        const wchar_t *cmsg = note->external_deleted ? L"Removed externally" : L"Changed externally";
        HFONT fnt = note->ui_font ? note->ui_font : note->font;
        HGDIOBJ old_f = SelectObject(dc, fnt);
        SetDCBrushColor(dc, CONFLICT_BAR_COLOR);
        FillRect(dc, &cb, dc_brush);
        FillRect(dc, &cdiv, (HBRUSH)GetStockObject(BLACK_BRUSH));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(0, 0, 0));
        DrawTextW(dc, cmsg, -1, &clabel, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, old_f);
    }

    {
        HBRUSH black = (HBRUSH)GetStockObject(BLACK_BRUSH);
        RECT divider = {0, bar - 1, rect.right, bar};
        FrameRect(dc, &rect, black);
        FillRect(dc, &divider, black);
    }
    SelectObject(dc, old_pen);
    EndPaint(note->window, &ps);
}

/* --------------------------------------------------------------------------
 * RichEdit Markdown Helpers (Headings, Checklists, Live Triggers)
 * -------------------------------------------------------------------------- */

static void paragraph_at(HWND edit, LONG position, CHARRANGE *range) {
    FINDTEXTEXW find = {{position, 0}, L"\r", {0, 0}};
    GETTEXTLENGTHEX length = {GTL_PRECISE | GTL_NUMCHARS, 1200};
    range->cpMin = SendMessageW(edit, EM_FINDTEXTEXW, 0, (LPARAM)&find) < 0 ? 0 : find.chrgText.cpMax;
    find.chrg.cpMin = position;
    find.chrg.cpMax = -1;
    range->cpMax = SendMessageW(edit, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&find) < 0
        ? (LONG)SendMessageW(edit, EM_GETTEXTLENGTHEX, (WPARAM)&length, 0)
        : find.chrgText.cpMin;
}

static BOOL get_range_text(HWND edit, CHARRANGE range, wchar_t *buf, size_t cap) {
    TEXTRANGEW tr;
    LONG len = range.cpMax - range.cpMin;
    if (len < 0) len = 0;
    if ((size_t)len >= cap) len = (LONG)cap - 1;
    tr.chrg.cpMin = range.cpMin;
    tr.chrg.cpMax = range.cpMin + len;
    tr.lpstrText = buf;
    buf[0] = L'\0';
    SendMessageW(edit, EM_GETTEXTRANGE, 0, (LPARAM)&tr);
    buf[len] = L'\0';
    return TRUE;
}

static BOOL paragraph_checkbox_info(HWND edit, const CHARRANGE *para,
                                    size_t *out_indent, BOOL *out_checked, size_t *out_plen) {
    wchar_t head[264];
    CHARRANGE slice = {para->cpMin, min(para->cpMax, para->cpMin + 260)};
    get_range_text(edit, slice, head, ARRAYSIZE(head));
    return md_richedit_parse_checkbox_line(head, wcslen(head), out_indent, out_checked, out_plen);
}

static void begin_edit(Note *note, CHARRANGE *selection) {
    SendMessageW(note->edit, EM_EXGETSEL, 0, (LPARAM)selection);
    SendMessageW(note->edit, EM_STOPGROUPTYPING, 0, 0);
    note->document->lpVtbl->BeginEditCollection(note->document);
    note->validating = TRUE;
}

static void finish_edit(Note *note, const CHARRANGE *selection) {
    note->document->lpVtbl->EndEditCollection(note->document);
    if (!accepts_text(note) || !remember_text(note)) {
        SendMessageW(note->edit, EM_UNDO, 0, 0);
        SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)selection);
    } else {
        mark_dirty(note, DIRTY_TEXT | DIRTY_RICH);
    }
    note->validating = FALSE;
}

static void apply_body_typing_format(Note *note) {
    CHARFORMAT2W cf;
    md_richedit_fill_charformat(&cf, MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink_color(note));
    SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}

static void toggle_format(Note *note, DWORD effect) {
    CHARFORMAT2W format = {0};
    format.cbSize = sizeof(format);
    SendMessageW(note->edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&format);
    format.dwEffects = (format.dwMask & effect) && (format.dwEffects & effect) ? 0 : effect;
    format.dwMask = effect;
    SendMessageW(note->edit, EM_STOPGROUPTYPING, 0, 0);
    note->validating = TRUE;
    SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&format);
    if (!accepts_text(note)) SendMessageW(note->edit, EM_UNDO, 0, 0);
    note->validating = FALSE;
    mark_dirty(note, DIRTY_RICH);
}

static void set_heading_level(Note *note, int level) {
    CHARRANGE sel, para, previous;
    MdBlockType target = (level == 1) ? MD_BLOCK_H1 : (level == 2) ? MD_BLOCK_H2 : (level == 3) ? MD_BLOCK_H3 : MD_BLOCK_PARAGRAPH;
    CHARFORMAT2W cur_cf = {0}, new_cf;
    MdBlockType cur_type, final_type;
    size_t indent = 0, plen = 0;

    if (note->collapsed) return;
    SendMessageW(note->edit, EM_EXGETSEL, 0, (LPARAM)&sel);
    paragraph_at(note->edit, sel.cpMin, &para);

    cur_cf.cbSize = sizeof(cur_cf);
    SendMessageW(note->edit, EM_SETSEL, para.cpMin, min(para.cpMin + 1, para.cpMax));
    SendMessageW(note->edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cur_cf);
    SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&sel);

    cur_type = (cur_cf.dwMask & CFM_SIZE) ? md_richedit_block_from_twips(cur_cf.yHeight) : MD_BLOCK_PARAGRAPH;
    final_type = (target != MD_BLOCK_PARAGRAPH && cur_type == target) ? MD_BLOCK_PARAGRAPH : target;

    begin_edit(note, &previous);
    if (paragraph_checkbox_info(note->edit, &para, &indent, NULL, &plen)) {
        SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)indent, para.cpMin + (LONG)(indent + plen));
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
        para.cpMax -= (LONG)plen;
        if (sel.cpMin > para.cpMin + (LONG)indent) sel.cpMin = max(para.cpMin + (LONG)indent, sel.cpMin - (LONG)plen);
        if (sel.cpMax > para.cpMin + (LONG)indent) sel.cpMax = max(para.cpMin + (LONG)indent, sel.cpMax - (LONG)plen);
    }
    md_richedit_fill_charformat(&new_cf, final_type, MD_STYLE_NONE, ink_color(note));
    new_cf.dwMask = CFM_SIZE | CFM_BOLD | CFM_STRIKEOUT;
    new_cf.dwEffects = md_richedit_is_heading(final_type) ? CFE_BOLD : 0;
    SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&para);
    SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&new_cf);
    SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&sel);
    if (para.cpMin == para.cpMax) {
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&new_cf);
    }
    finish_edit(note, &previous);
}

static void toggle_checklist_line(Note *note) {
    CHARRANGE sel, para, previous;
    size_t indent = 0, plen = 0;
    BOOL checked = FALSE;
    CHARFORMAT2W cf;

    if (note->collapsed) return;
    SendMessageW(note->edit, EM_EXGETSEL, 0, (LPARAM)&sel);
    paragraph_at(note->edit, sel.cpMin, &para);

    begin_edit(note, &previous);
    if (paragraph_checkbox_info(note->edit, &para, &indent, &checked, &plen)) {
        SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)indent, para.cpMin + (LONG)(indent + plen));
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
        para.cpMax -= (LONG)plen;
        if (checked) {
            CHARFORMAT2W unstrike = {0};
            unstrike.cbSize = sizeof(unstrike);
            unstrike.dwMask = CFM_STRIKEOUT;
            SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&para);
            SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&unstrike);
        }
        sel.cpMin = max(para.cpMin, sel.cpMin - (LONG)plen);
        sel.cpMax = max(para.cpMin, sel.cpMax - (LONG)plen);
        SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&sel);
        apply_body_typing_format(note);
    } else {
        wchar_t head[264];
        size_t sp = 0;
        CHARRANGE slice = {para.cpMin, min(para.cpMax, para.cpMin + 260)};
        get_range_text(note->edit, slice, head, ARRAYSIZE(head));
        while (head[sp] == L' ' && sp < 255) ++sp;
        md_richedit_fill_charformat(&cf, MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink_color(note));
        /* Reset heading size on body before inserting checkbox */
        {
            CHARFORMAT2W body_sz = {0};
            body_sz.cbSize = sizeof(body_sz);
            body_sz.dwMask = CFM_SIZE | CFM_BOLD;
            body_sz.yHeight = MD_RE_SIZE_BODY;
            SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&para);
            SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&body_sz);
        }
        SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)sp, para.cpMin + (LONG)sp);
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"\x2610 ");
        SendMessageW(note->edit, EM_SETSEL, sel.cpMin + 2, sel.cpMax + 2);
        apply_body_typing_format(note);
    }
    finish_edit(note, &previous);
}

static void try_markdown_input_trigger(Note *note) {
    CHARRANGE sel, para, previous;
    wchar_t line[280];
    size_t prefix_len, indent = 0;
    MdBlockType target = MD_BLOCK_PARAGRAPH;
    size_t trigger_len = 0;

    SendMessageW(note->edit, EM_EXGETSEL, 0, (LPARAM)&sel);
    if (sel.cpMin != sel.cpMax || sel.cpMin == 0) return;
    paragraph_at(note->edit, sel.cpMin, &para);
    prefix_len = (size_t)(sel.cpMin - para.cpMin);
    if (prefix_len < 2 || prefix_len >= 270) return;
    if (paragraph_checkbox_info(note->edit, &para, NULL, NULL, NULL)) return;

    {
        CHARRANGE pslice = {para.cpMin, sel.cpMin};
        get_range_text(note->edit, pslice, line, ARRAYSIZE(line));
    }
    if (line[prefix_len - 1] != L' ') return;

    if (wcscmp(line, L"# ") == 0) { target = MD_BLOCK_H1; trigger_len = 2; }
    else if (wcscmp(line, L"## ") == 0) { target = MD_BLOCK_H2; trigger_len = 3; }
    else if (wcscmp(line, L"### ") == 0) { target = MD_BLOCK_H3; trigger_len = 4; }
    else {
        while (line[indent] == L' ' && indent < 255) ++indent;
        if (wcscmp(line + indent, L"- [ ] ") == 0) { target = MD_BLOCK_CHECKBOX_UNCHECKED; trigger_len = 6; }
        else if (wcscmp(line + indent, L"- [x] ") == 0 || wcscmp(line + indent, L"- [X] ") == 0) {
            target = MD_BLOCK_CHECKBOX_CHECKED;
            trigger_len = 6;
        }
    }
    if (target == MD_BLOCK_PARAGRAPH) return;

    begin_edit(note, &previous);
    if (md_richedit_is_heading(target)) {
        CHARFORMAT2W hcf;
        SendMessageW(note->edit, EM_SETSEL, para.cpMin, para.cpMin + (LONG)trigger_len);
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
        para.cpMax -= (LONG)trigger_len;
        md_richedit_fill_charformat(&hcf, target, MD_STYLE_NONE, ink_color(note));
        hcf.dwMask = CFM_SIZE | CFM_BOLD;
        hcf.dwEffects = CFE_BOLD;
        SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&para);
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&hcf);
        SendMessageW(note->edit, EM_SETSEL, para.cpMin, para.cpMin);
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&hcf);
    } else {
        CHARFORMAT2W pcf;
        BOOL checked = (target == MD_BLOCK_CHECKBOX_CHECKED);
        md_richedit_fill_charformat(&pcf, MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink_color(note));
        SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)indent, para.cpMin + (LONG)(indent + trigger_len));
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&pcf);
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)(checked ? L"\x2611 " : L"\x2610 "));
        para.cpMax = para.cpMax - (LONG)trigger_len + 2;
        if (checked && para.cpMax > para.cpMin + (LONG)(indent + 2)) {
            CHARFORMAT2W scf = {0};
            scf.cbSize = sizeof(scf);
            scf.dwMask = CFM_STRIKEOUT;
            scf.dwEffects = CFE_STRIKEOUT;
            SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)(indent + 2), para.cpMax);
            SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&scf);
        }
        SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)(indent + 2), para.cpMin + (LONG)(indent + 2));
        {
            CHARFORMAT2W tcf;
            md_richedit_fill_charformat(&tcf, target, MD_STYLE_NONE, ink_color(note));
            SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&tcf);
        }
    }
    finish_edit(note, &previous);
}

static BOOL promote_title(Note *note) {
    CHARRANGE sel, para, previous;
    wchar_t line[512];
    wchar_t *title = NULL;
    size_t len;

    SendMessageW(note->edit, EM_EXGETSEL, 0, (LPARAM)&sel);
    if (sel.cpMin != sel.cpMax) return FALSE;
    paragraph_at(note->edit, sel.cpMin, &para);
    if (para.cpMin != 0 || sel.cpMin != para.cpMax) return FALSE;
    get_range_text(note->edit, para, line, ARRAYSIZE(line));
    len = wcslen(line);
    if (len < 2 || line[0] != L'#' || line[1] == L' ') return FALSE;
    if (!copy_title(line + 1, len - 1, &title) || !title) return FALSE;

    begin_edit(note, &previous);
    SendMessageW(note->edit, EM_SETSEL, 0, para.cpMax + 1);
    SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
    SendMessageW(note->edit, EM_SETSEL, 0, 0);
    apply_body_typing_format(note);
    free(note->record.title);
    note->record.title = title;
    free(note->record.display_title);
    note->record.display_title = _wcsdup(title);
    finish_edit(note, &previous);
    redraw_bar(note);
    return TRUE;
}

static BOOL handle_enter_key(Note *note, BOOL shift) {
    CHARRANGE sel, para, previous;
    size_t indent = 0, plen = 0;
    BOOL checked = FALSE, is_todo;

    SendMessageW(note->edit, EM_EXGETSEL, 0, (LPARAM)&sel);
    if (sel.cpMin != sel.cpMax) return FALSE;
    paragraph_at(note->edit, sel.cpMin, &para);

    if (shift && promote_title(note)) return TRUE;

    if (shift && para.cpMax - para.cpMin == 1 && sel.cpMin == para.cpMax) {
        wchar_t ch[4] = {0};
        get_range_text(note->edit, para, ch, ARRAYSIZE(ch));
        if (ch[0] == L'*') {
            begin_edit(note, &previous);
            SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&para);
            apply_body_typing_format(note);
            SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"\x2610 ");
            apply_body_typing_format(note);
            finish_edit(note, &previous);
            return TRUE;
        }
    }

    is_todo = paragraph_checkbox_info(note->edit, &para, &indent, &checked, &plen);
    /* Shift+Enter on a checklist line inserts a clean normal paragraph with no checkbox or strikethrough. */
    if (shift && is_todo && sel.cpMin >= para.cpMin + (LONG)(indent + plen)) {
        CHARFORMAT2W clean_cf;
        md_richedit_fill_charformat(&clean_cf, MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink_color(note));
        begin_edit(note, &previous);
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&clean_cf);
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"\r\n");
        if (checked) {
            CHARRANGE next_para;
            CHARFORMAT2W unstrike = {0};
            unstrike.cbSize = sizeof(unstrike);
            unstrike.dwMask = CFM_STRIKEOUT;
            paragraph_at(note->edit, sel.cpMin + 1, &next_para);
            SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&next_para);
            SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&unstrike);
        }
        SendMessageW(note->edit, EM_SETSEL, sel.cpMin + 1, sel.cpMin + 1);
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&clean_cf);
        finish_edit(note, &previous);
        return TRUE;
    }

    if (!shift && is_todo && sel.cpMin >= para.cpMin + (LONG)(indent + plen)) {
        begin_edit(note, &previous);
        if (para.cpMax == para.cpMin + (LONG)(indent + plen)) {
            SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&para);
            SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
            apply_body_typing_format(note);
        } else {
            wchar_t nl_box[266];
            size_t k;
            CHARFORMAT2W clean_cf;
            md_richedit_fill_charformat(&clean_cf, MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink_color(note));
            nl_box[0] = L'\r'; nl_box[1] = L'\n';
            for (k = 0; k < indent && k < 255; ++k) nl_box[2 + k] = L' ';
            nl_box[2 + k] = L'\x2610';
            nl_box[3 + k] = L' ';
            nl_box[4 + k] = L'\0';
            SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&clean_cf);
            SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)nl_box);
            apply_body_typing_format(note);
        }
        finish_edit(note, &previous);
        return TRUE;
    }

    /* Enter on a Heading resets the new line back to Body text. */
    if (!shift) {
        CHARFORMAT2W cur_cf = {0};
        cur_cf.cbSize = sizeof(cur_cf);
        SendMessageW(note->edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cur_cf);
        if ((cur_cf.dwMask & CFM_SIZE) && md_richedit_is_heading(md_richedit_block_from_twips(cur_cf.yHeight))) {
            begin_edit(note, &previous);
            SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"\r\n");
            apply_body_typing_format(note);
            finish_edit(note, &previous);
            return TRUE;
        }
    }
    return FALSE;
}

static BOOL click_todo(Note *note, LPARAM position) {
    POINTL point = {GET_X_LPARAM(position), GET_Y_LPARAM(position)}, origin = {0}, end = {0};
    LONG index = (LONG)SendMessageW(note->edit, EM_CHARFROMPOS, 0, (LPARAM)&point);
    CHARRANGE para, selection;
    ITextRange *glyph = NULL;
    BOOL hit, checked = FALSE;
    size_t indent = 0, plen = 0;
    wchar_t replacement[2] = {0};

    paragraph_at(note->edit, index, &para);
    if (!paragraph_checkbox_info(note->edit, &para, &indent, &checked, &plen)) return FALSE;
    if (FAILED(note->document->lpVtbl->Range(note->document, para.cpMin + (LONG)indent,
                                             para.cpMin + (LONG)indent + 1, &glyph))) return FALSE;
    hit = glyph->lpVtbl->GetPoint(glyph, tomStart | tomClientCoord | tomAllowOffClient | TA_LEFT | TA_TOP, &origin.x, &origin.y) == S_OK &&
          glyph->lpVtbl->GetPoint(glyph, tomStart | tomClientCoord | tomAllowOffClient | TA_RIGHT | TA_BOTTOM, &end.x, &end.y) == S_OK;
    glyph->lpVtbl->Release(glyph);
    if (!hit || point.x < origin.x || point.x >= end.x || point.y < origin.y || point.y >= end.y) return FALSE;

    begin_edit(note, &selection);
    replacement[0] = checked ? L'\x2610' : L'\x2611';
    SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)indent, para.cpMin + (LONG)indent + 1);
    SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)replacement);
    if (para.cpMax > para.cpMin + (LONG)(indent + plen)) {
        CHARFORMAT2W scf = {0};
        scf.cbSize = sizeof(scf);
        scf.dwMask = CFM_STRIKEOUT;
        scf.dwEffects = checked ? 0 : CFE_STRIKEOUT;
        SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)(indent + plen), para.cpMax);
        SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&scf);
    }
    SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&selection);
    finish_edit(note, &selection);
    return TRUE;
}

static BOOL handle_backspace_key(Note *note) {
    CHARRANGE sel, para, previous;
    size_t indent = 0, plen = 0;
    BOOL checked = FALSE;

    SendMessageW(note->edit, EM_EXGETSEL, 0, (LPARAM)&sel);
    if (sel.cpMin != sel.cpMax) return FALSE;
    paragraph_at(note->edit, sel.cpMin, &para);

    if (paragraph_checkbox_info(note->edit, &para, &indent, &checked, &plen) &&
        sel.cpMin == para.cpMin + (LONG)(indent + plen)) {
        begin_edit(note, &previous);
        SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)indent, para.cpMin + (LONG)(indent + plen));
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
        para.cpMax -= (LONG)plen;
        if (checked) {
            CHARFORMAT2W unstrike = {0};
            unstrike.cbSize = sizeof(unstrike);
            unstrike.dwMask = CFM_STRIKEOUT;
            SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&para);
            SendMessageW(note->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&unstrike);
        }
        SendMessageW(note->edit, EM_SETSEL, para.cpMin + (LONG)indent, para.cpMin + (LONG)indent);
        apply_body_typing_format(note);
        finish_edit(note, &previous);
        return TRUE;
    }

    if (sel.cpMin == para.cpMin) {
        CHARFORMAT2W cf = {0};
        cf.cbSize = sizeof(cf);
        SendMessageW(note->edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        if ((cf.dwMask & CFM_SIZE) && md_richedit_is_heading(md_richedit_block_from_twips(cf.yHeight))) {
            set_heading_level(note, 0);
            return TRUE;
        }
    }
    return FALSE;
}

static void scroll_text(Note *note, int delta) {
    UINT lines = 3;
    int steps;
    note->scroll_delta += delta;
    steps = note->scroll_delta / WHEEL_DELTA;
    note->scroll_delta %= WHEEL_DELTA;
    if (!steps) return;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    if (lines == WHEEL_PAGESCROLL) {
        while (steps) {
            SendMessageW(note->edit, EM_SCROLL, steps > 0 ? SB_PAGEUP : SB_PAGEDOWN, 0);
            steps += steps > 0 ? -1 : 1;
        }
    } else if (lines) {
        LONGLONG count = -(LONGLONG)steps * lines;
        SendMessageW(note->edit, EM_LINESCROLL, 0, (LPARAM)max((LONGLONG)LONG_MIN, min((LONGLONG)LONG_MAX, count)));
    }
}

static LRESULT CALLBACK edit_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    Note *note = (Note *)GetWindowLongPtrW(GetParent(window), GWLP_USERDATA);
    if (!note) return DefWindowProcW(window, message, wparam, lparam);

    if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) { SetFocus(window); return 0; }
    if (message == WM_RBUTTONUP) {
        POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ClientToScreen(window, &point);
        show_note_palette(note, point);
        return 0;
    }
    if (message == WM_CONTEXTMENU) {
        POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        show_note_palette(note, point);
        return 0;
    }
    if (message == WM_KEYDOWN && (wparam == VK_APPS || (wparam == VK_F10 && GetKeyState(VK_SHIFT) < 0))) {
        POINT point = {-1, -1};
        show_note_palette(note, point);
        return 0;
    }
    if (message == WM_KEYDOWN && wparam == VK_ESCAPE && note->shortcuts_hint && shortcuts_hint_visible(note->shortcuts_hint)) {
        shortcuts_hint_hide(note->shortcuts_hint);
        return 0;
    }
    if (message == WM_KEYDOWN && wparam == VK_F5) {
        reload_all_notes();
        return 0;
    }
    if (note->ready && !note->validating && (message == WM_CHAR || message == WM_KEYDOWN ||
        message == WM_PASTE || message == WM_CUT || message == WM_CLEAR || message == WM_UNDO ||
        message == EM_PASTESPECIAL || message == EM_REPLACESEL || message == WM_SETTEXT)) {
        SendMessageW(window, EM_GETSEL, (WPARAM)&note->selection_start, (LPARAM)&note->selection_end);
        if (message != WM_KEYDOWN) SendMessageW(window, EM_STOPGROUPTYPING, 0, 0);
    }
    if (message == WM_MOUSEWHEEL) {
        if (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) {
            note->scroll_delta = 0;
            return SendMessageW(note->window, message, wparam, lparam);
        }
        if (note->scrolling && note->ready && !note->validating) {
            note->wheel_delta = 0;
            scroll_text(note, GET_WHEEL_DELTA_WPARAM(wparam));
            return 0;
        }
    }
    if (note->ready && !note->validating && (message == WM_UNDO || message == EM_UNDO || message == EM_REDO)) {
        CHARRANGE selection;
        UINT action = (message == EM_REDO) ? EM_REDO : EM_UNDO;
        LRESULT result;
        SendMessageW(window, EM_EXGETSEL, 0, (LPARAM)&selection);
        note->validating = TRUE;
        result = CallWindowProcW(note->edit_proc, window, action, 0, 0);
        if (result) {
            if (!accepts_text(note) || !remember_text(note)) {
                CallWindowProcW(note->edit_proc, window, action == EM_UNDO ? EM_REDO : EM_UNDO, 0, 0);
                SendMessageW(window, EM_EXSETSEL, 0, (LPARAM)&selection);
                result = FALSE;
            } else {
                set_editor_ink(note, ink_color(note));
                mark_dirty(note, DIRTY_TEXT | DIRTY_RICH);
            }
        }
        note->validating = FALSE;
        return result;
    }
    if (message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
        BOOL shift = GetKeyState(VK_SHIFT) < 0;
        if (wparam == 'B') { toggle_format(note, CFM_BOLD); return 0; }
        if (wparam == 'I') { toggle_format(note, CFM_ITALIC); return 0; }
        if (wparam == 'U') { toggle_format(note, CFM_UNDERLINE); return 0; }
        if (wparam == 'X' && shift) { toggle_format(note, CFM_STRIKEOUT); return 0; }
        if (wparam == '1' && !shift) { set_heading_level(note, 1); return 0; }
        if (wparam == '2' && !shift) { set_heading_level(note, 2); return 0; }
        if (wparam == '3' && !shift) { set_heading_level(note, 3); return 0; }
        if (wparam == '0' && !shift) { set_heading_level(note, 0); return 0; }
        if (wparam == 'L' && !shift) { toggle_checklist_line(note); return 0; }
        if (wparam == 'N' && !shift) { new_note(); return 0; }
        if (wparam == 'T' && !shift) { note_command(note, CMD_TAGS); return 0; }
        if (wparam == 'D' && !shift) { note_command(note, CMD_DATE); return 0; }
        if (wparam == 'P' && !shift) { POINT pt = {-1, -1}; show_note_palette(note, pt); return 0; }
        if (wparam == 'S' && !shift) { save_all(); return 0; }
        if (wparam == 'E' && !shift) { browse_notes(); archive_notes(); return 0; }
        if (wparam == 'R' && !shift) { reload_all_notes(); return 0; }
        if (wparam == VK_OEM_COMMA && !shift) { show_settings(note->window); return 0; }
        if (wparam == 'F' && shift) { browse_notes(); archive_search(); return 0; }
        if (sizing_key(wparam)) { note->wheel_delta = 0; wheel_resize(note, sizing_key(wparam) * WHEEL_DELTA); return 0; }
        if (wparam == 'Z' || wparam == 'Y') {
            SendMessageW(window, (wparam == 'Y' || shift) ? EM_REDO : EM_UNDO, 0, 0);
            return 0;
        }
        if (wparam == 'A') { SendMessageW(window, EM_SETSEL, 0, -1); return 0; }
    }
    if (message == WM_CHAR && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 &&
        (wparam == 2 || wparam == 4 || wparam == 5 || wparam == 9 || wparam == 12 || wparam == 14 ||
         wparam == 16 || wparam == 18 || wparam == 19 || wparam == 20 || wparam == 21 || wparam == 25 || wparam == 26 ||
         wparam == L'+' || wparam == L'-' || wparam == L'=' || wparam == L',' || wparam == 31 || wparam == 29 ||
         (wparam == 6 && GetKeyState(VK_SHIFT) < 0) ||
         (wparam == 24 && GetKeyState(VK_SHIFT) < 0))) return 0;

    if (message == WM_PASTE) { message = EM_PASTESPECIAL; wparam = CF_UNICODETEXT; lparam = 0; }
    if (note->ready && !note->validating &&
        (message == EM_PASTESPECIAL ||
         (message == WM_KEYDOWN && GetKeyState(VK_MENU) >= 0 &&
          ((wparam == 'V' && GetKeyState(VK_CONTROL) < 0) ||
           (wparam == VK_INSERT && GetKeyState(VK_SHIFT) < 0 && GetKeyState(VK_CONTROL) >= 0))) ||
         (message == WM_CHAR && wparam == 22 && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0))) {
        LRESULT result;
        note->edit_overflow = FALSE;
        result = CallWindowProcW(note->edit_proc, window, message, wparam, lparam);
        if (note->edit_overflow) {
            MessageBoxW(note->window,
                L"The pasted text does not fit in this note.\n\nEnlarge the note or paste less text. Your existing text has been kept.",
                L"Jotilla MD", MB_OK | MB_ICONINFORMATION);
        }
        return result;
    }
    if (message == WM_LBUTTONDOWN && note->ready) {
        if (note->shortcuts_hint && shortcuts_hint_visible(note->shortcuts_hint)) {
            shortcuts_hint_hide(note->shortcuts_hint);
        }
        if (click_todo(note, lparam)) return 0;
    }
    if (message == WM_KEYDOWN && wparam == VK_BACK && note->ready && handle_backspace_key(note)) return 0;
    if (message == WM_KEYDOWN && wparam == VK_RETURN && note->ready) {
        BOOL shift = GetKeyState(VK_SHIFT) < 0;
        if (handle_enter_key(note, shift)) return 0;
        SendMessageW(window, EM_REPLACESEL, TRUE, (LPARAM)L"\r\n");
        return 0;
    }
    if (message == WM_CHAR && note->ready && (wparam == L'\r' || wparam == L'\n' || wparam == L'\b')) return 0;
    if (message == WM_KILLFOCUS && note->ready && !note->external_conflict && !note->showing_conflict_dialog) {
        if (!save_note(note) && note->external_conflict) {
            prompt_external_conflict_if_needed(note);
        }
    }
    if (message == WM_KEYDOWN && note->ready && note->scrolling && wparam >= VK_PRIOR && wparam <= VK_DOWN) {
        LRESULT result = CallWindowProcW(note->edit_proc, window, message, wparam, lparam);
        SendMessageW(window, EM_SCROLLCARET, 0, 0);
        return result;
    }
    return CallWindowProcW(note->edit_proc, window, message, wparam, lparam);
}

/* --------------------------------------------------------------------------
 * Title & Tags Dialogs
 * -------------------------------------------------------------------------- */

static BOOL set_title(Note *note, const wchar_t *text) {
    wchar_t *title = NULL;
    if (!copy_title(text, wcscspn(text, L"\r\n"), &title)) return FALSE;
    if ((!title && !note->record.title) ||
        (title && note->record.title && wcscmp(title, note->record.title) == 0)) {
        free(title);
        return TRUE;
    }
    free(note->record.title);
    note->record.title = title;
    free(note->record.display_title);
    note->record.display_title = title ? _wcsdup(title) : NULL;
    mark_dirty(note, DIRTY_TEXT);
    redraw_bar(note);
    return TRUE;
}

static INT_PTR CALLBACK title_dialog(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    Note *note = (Note *)GetWindowLongPtrW(dialog, DWLP_USER);
    if (message == WM_INITDIALOG) {
        RECT owner, rect;
        MONITORINFO monitor = {sizeof(monitor)};
        int x, y;
        note = (Note *)lparam;
        SetWindowLongPtrW(dialog, DWLP_USER, lparam);
        SetDlgItemTextW(dialog, IDC_TITLE, note->record.title ? note->record.title : L"");
        SendDlgItemMessageW(dialog, IDC_TITLE, EM_SETLIMITTEXT, TEXT_LIMIT, 0);
        SendDlgItemMessageW(dialog, IDC_TITLE, EM_SETSEL, 0, -1);
        GetWindowRect(note->window, &owner);
        GetWindowRect(dialog, &rect);
        GetMonitorInfoW(MonitorFromWindow(note->window, MONITOR_DEFAULTTONEAREST), &monitor);
        x = owner.left + (note->width - (rect.right - rect.left)) / 2;
        y = owner.top + bar_height(note);
        x = max(monitor.rcWork.left, min(x, monitor.rcWork.right - (rect.right - rect.left)));
        y = max(monitor.rcWork.top, min(y, monitor.rcWork.bottom - (rect.bottom - rect.top)));
        SetWindowPos(dialog, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE);
        return TRUE;
    }
    if (message == WM_COMMAND && LOWORD(wparam) == IDOK) {
        HWND edit = GetDlgItem(dialog, IDC_TITLE);
        int length = GetWindowTextLengthW(edit);
        wchar_t *text = (wchar_t *)calloc((size_t)length + 1, sizeof(wchar_t));
        if (!text) return TRUE;
        GetWindowTextW(edit, text, length + 1);
        if (set_title(note, text)) { save_note(note); EndDialog(dialog, IDOK); }
        free(text);
        return TRUE;
    }
    if ((message == WM_COMMAND && LOWORD(wparam) == IDCANCEL) || message == WM_CLOSE) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

typedef struct TagEditor {
    Note *note;
    TagCatalog catalog;
    const TagCount *suggestions[8];
    int count;
    HBRUSH background;
} TagEditor;

static BOOL set_tags(Note *note, const wchar_t *input) {
    wchar_t normal[TAGS_CAP], *copy = NULL;
    if (!store_normalize_tags(input, normal)) return FALSE;
    if (wcscmp(note->record.tags ? note->record.tags : L"", normal) == 0) return TRUE;
    if (*normal && !(copy = _wcsdup(normal))) return FALSE;
    free(note->record.tags);
    note->record.tags = copy;
    note->tags_dirty = TRUE;
    mark_dirty(note, DIRTY_TEXT);
    return TRUE;
}

static void suggest_tags(HWND dialog, TagEditor *editor) {
    wchar_t text[TAGS_CAP], assigned[TAGS_CAP], prefix[TAGS_CAP], *start, label[96];
    HWND list = GetDlgItem(dialog, IDC_TAG_SUGGESTIONS);
    int i;
    GetDlgItemTextW(dialog, IDC_TAGS, text, TAGS_CAP);
    start = wcsrchr(text, L';');
    if (start) { *start++ = 0; } else start = text;
    if (!store_normalize_tags(start, prefix)) prefix[0] = 0;
    if (start == text || !store_normalize_tags(text, assigned)) assigned[0] = 0;
    editor->count = tags_suggest(&editor->catalog, prefix, assigned, editor->suggestions, 8);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < editor->count; ++i) {
        swprintf_s(label, 96, L"%s  (%u)", editor->suggestions[i]->name, editor->suggestions[i]->uses);
        SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)label);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, NULL, TRUE);
}

static void accept_tag(HWND dialog, TagEditor *editor) {
    HWND edit = GetDlgItem(dialog, IDC_TAGS), list = GetDlgItem(dialog, IDC_TAG_SUGGESTIONS);
    int selection = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
    wchar_t text[TAGS_CAP], insert[TAG_NAME_CAP + 3], *start;
    if (selection < 0 || selection >= editor->count) return;
    GetWindowTextW(edit, text, TAGS_CAP);
    start = wcsrchr(text, L';');
    start = start ? start + 1 : text;
    while (*start == L' ') ++start;
    swprintf_s(insert, TAG_NAME_CAP + 3, L"%s; ", editor->suggestions[selection]->name);
    SendMessageW(edit, EM_SETSEL, (WPARAM)(start - text), (LPARAM)wcslen(text));
    SendMessageW(edit, EM_REPLACESEL, TRUE, (LPARAM)insert);
    SetFocus(edit);
}

static LRESULT CALLBACK tag_input_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                       UINT_PTR subclass, DWORD_PTR data) {
    TagEditor *editor = (TagEditor *)data;
    HWND dialog = GetParent(window), list = GetDlgItem(dialog, IDC_TAG_SUGGESTIONS);
    (void)subclass;
    if (message == WM_GETDLGCODE && lparam) {
        MSG *key = (MSG *)lparam;
        if (key->wParam == VK_RETURN || key->wParam == VK_DOWN || key->wParam == VK_UP) return DLGC_WANTMESSAGE;
    }
    if (message == WM_KEYDOWN) {
        if (wparam == VK_RETURN) {
            if (SendMessageW(list, LB_GETCURSEL, 0, 0) != LB_ERR) accept_tag(dialog, editor);
            else SendMessageW(dialog, WM_COMMAND, IDOK, 0);
            return 0;
        }
        if (wparam == VK_DOWN || wparam == VK_UP) {
            int selected = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
            selected += wparam == VK_DOWN ? 1 : -1;
            if (editor->count) SendMessageW(list, LB_SETCURSEL, max(0, min(selected, editor->count - 1)), 0);
            return 0;
        }
    }
    if (message == WM_CHAR && wparam == L'\r') return 0;
    return DefSubclassProc(window, message, wparam, lparam);
}

static INT_PTR CALLBACK tags_dialog(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    TagEditor *editor = (TagEditor *)GetWindowLongPtrW(dialog, DWLP_USER);
    if (message == WM_INITDIALOG) {
        RECT owner, rect;
        MONITORINFO monitor = {sizeof(monitor)};
        editor = (TagEditor *)lparam;
        SetWindowLongPtrW(dialog, DWLP_USER, lparam);
        editor->background = CreateSolidBrush(RGB(244, 238, 226));
        store_build_tag_catalog(&app_store, &editor->catalog);
        SetDlgItemTextW(dialog, IDC_TAGS, editor->note->record.tags ? editor->note->record.tags : L"");
        SendDlgItemMessageW(dialog, IDC_TAGS, EM_SETLIMITTEXT, TAGS_CAP - 1, 0);
        SendDlgItemMessageW(dialog, IDC_TAGS, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
        SetWindowSubclass(GetDlgItem(dialog, IDC_TAGS), tag_input_proc, 1, (DWORD_PTR)editor);
        SetWindowSubclass(GetDlgItem(dialog, IDC_TAG_SUGGESTIONS), tag_input_proc, 1, (DWORD_PTR)editor);
        suggest_tags(dialog, editor);
        GetWindowRect(editor->note->window, &owner);
        GetWindowRect(dialog, &rect);
        GetMonitorInfoW(MonitorFromWindow(editor->note->window, MONITOR_DEFAULTTONEAREST), &monitor);
        SetWindowPos(dialog, HWND_TOPMOST,
            max(monitor.rcWork.left, min(owner.left, monitor.rcWork.right - (rect.right - rect.left))),
            max(monitor.rcWork.top, min(owner.top + bar_height(editor->note), monitor.rcWork.bottom - (rect.bottom - rect.top))),
            0, 0, SWP_NOSIZE);
        return TRUE;
    }
    if (!editor) return FALSE;
    if (message == WM_CTLCOLORDLG || message == WM_CTLCOLORSTATIC ||
        message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX) {
        SetTextColor((HDC)wparam, RGB(58, 52, 43));
        SetBkColor((HDC)wparam, RGB(244, 238, 226));
        return (INT_PTR)editor->background;
    }
    if (message == WM_COMMAND) {
        if (LOWORD(wparam) == IDC_TAGS && HIWORD(wparam) == EN_CHANGE) suggest_tags(dialog, editor);
        if (LOWORD(wparam) == IDC_TAG_SUGGESTIONS && HIWORD(wparam) == LBN_DBLCLK) accept_tag(dialog, editor);
        if (LOWORD(wparam) == IDOK) {
            wchar_t text[TAGS_CAP];
            GetDlgItemTextW(dialog, IDC_TAGS, text, TAGS_CAP);
            if (!set_tags(editor->note, text)) {
                report_error(dialog, L"Use up to 24 tags of 63 characters, separated by ;. Quotes, # and line breaks are not allowed in a name.");
            } else {
                if (editor->note->external_conflict && editor->note->conflict_prompt_dismissed) {
                    editor->note->conflict_prompt_dismissed = FALSE;
                }
                if (!save_note(editor->note)) {
                    if (editor->note->external_conflict) {
                        EndDialog(dialog, IDOK);
                        prompt_external_conflict_if_needed(editor->note);
                    } else {
                        report_error(dialog, L"Tags could not be saved. Check that the notes folder is writable.");
                    }
                } else {
                    EndDialog(dialog, IDOK);
                }
            }
            return TRUE;
        }
        if (LOWORD(wparam) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    }
    if (message == WM_CLOSE) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (message == WM_DESTROY) {
        tags_catalog_free(&editor->catalog);
        if (editor->background) DeleteObject(editor->background);
    }
    return FALSE;
}

/* --------------------------------------------------------------------------
 * Geometry, Opacity, Scrolling & Commands
 * -------------------------------------------------------------------------- */

static BOOL apply_opacity(Note *note) {
    LONG_PTR style = GetWindowLongPtrW(note->window, GWL_EXSTYLE);
    if (note->opacity < 100) {
        if (!(style & WS_EX_LAYERED)) SetWindowLongPtrW(note->window, GWL_EXSTYLE, style | WS_EX_LAYERED);
        return SetLayeredWindowAttributes(note->window, 0, (BYTE)MulDiv(255, note->opacity, 100), LWA_ALPHA);
    }
    if (style & WS_EX_LAYERED) {
        SetWindowLongPtrW(note->window, GWL_EXSTYLE, style & ~WS_EX_LAYERED);
        RedrawWindow(note->window, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
    return TRUE;
}

static BOOL fit_dimensions(Note *note, int width, int height) {
    int previous_width = note->width, previous_height = note->height;
    if (width < scaled(note, MIN_WIDTH) || height < scaled(note, MIN_HEIGHT) ||
        width > scaled(note, MAX_SIZE) || height > scaled(note, MAX_SIZE)) return FALSE;
    if (width == previous_width && height == previous_height) return TRUE;
    note->width = width;
    note->height = height;
    layout(note);
    if (note->ready && !accepts_text(note)) {
        note->width = previous_width;
        note->height = previous_height;
        layout(note);
        return FALSE;
    }
    note->size = -1;
    return TRUE;
}

static BOOL resize_note(Note *note, int size) {
    int width = scaled(note, NOTE_SIZES[size].cx), height = scaled(note, NOTE_SIZES[size].cy);
    if (!fit_dimensions(note, width, height)) {
        report_error(note->window, L"The text does not fit this size. Choose a larger size or shorten the note first.");
        return FALSE;
    }
    note->size = size;
    SetWindowPos(note->window, NULL, 0, 0, note->width, note_height(note),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    mark_layout_dirty(note);
    save_note(note);
    return TRUE;
}

static void wheel_resize(Note *note, int delta) {
    int steps, width, height;
    if (!note->ready || note->validating) return;
    note->wheel_delta += delta;
    steps = note->wheel_delta / WHEEL_DELTA;
    note->wheel_delta %= WHEEL_DELTA;
    while (steps) {
        width = MulDiv(note->width, steps > 0 ? 110 : 100, steps > 0 ? 100 : 110);
        height = MulDiv(note->height, width, note->width);
        if (!fit_dimensions(note, width, height)) break;
        SetWindowPos(note->window, NULL, 0, 0, note->width, note_height(note),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        steps += steps > 0 ? -1 : 1;
    }
    mark_layout_dirty(note);
}

static void apply_scrolling(Note *note, BOOL enabled) {
    BOOL validating = note->validating;
    POINT origin = {0};
    note->validating = TRUE;
    note->scrolling = enabled;
    note->scroll_delta = 0;
    SendMessageW(note->edit, EM_SETOPTIONS, enabled ? ECOOP_OR : ECOOP_AND,
                 enabled ? ECO_AUTOVSCROLL : ~(LPARAM)ECO_AUTOVSCROLL);
    SendMessageW(note->edit, EM_SHOWSCROLLBAR, SB_VERT, FALSE);
    if (!enabled) SendMessageW(note->edit, EM_SETSCROLLPOS, 0, (LPARAM)&origin);
    note->validating = validating;
}

static BOOL set_note_scrolling(Note *note, BOOL enabled) {
    POINT previous_scroll = {0};
    if (note->scrolling == enabled) return TRUE;
    if (!save_note(note)) {
        report_error(note->window, L"The note could not be saved. Its scrolling setting has not changed.");
        return FALSE;
    }
    SendMessageW(note->edit, EM_GETSCROLLPOS, 0, (LPARAM)&previous_scroll);
    apply_scrolling(note, enabled);
    if (!enabled && !text_fits(note)) {
        apply_scrolling(note, TRUE);
        SendMessageW(note->edit, EM_SETSCROLLPOS, 0, (LPARAM)&previous_scroll);
        report_error(note->window, L"The text does not fit without scrolling. Enlarge the note or shorten the text first. Your text has been kept.");
        return FALSE;
    }
    mark_layout_dirty(note);
    if (!save_note(note)) {
        apply_scrolling(note, !enabled);
        SendMessageW(note->edit, EM_SETSCROLLPOS, 0, (LPARAM)&previous_scroll);
        report_error(note->window, L"The scrolling setting could not be saved. The previous setting has been restored.");
        return FALSE;
    }
    return TRUE;
}

enum { SCROLL_THIS_NOTE = 1001, SCROLL_NEW_NOTES };

static void choose_scrolling(Note *note) {
    const TASKDIALOG_BUTTON buttons[] = {
        {SCROLL_THIS_NOTE, L"Only this note"},
        {SCROLL_NEW_NOTES, L"This note and new notes\nRemember as the default after restart. Other existing notes keep their setting."}
    };
    TASKDIALOGCONFIG dialog = {0};
    HWND owner = note->window;
    HRESULT result;
    BOOL enabled = !note->scrolling;
    int choice = IDCANCEL;
    dialog.cbSize = sizeof(dialog);
    dialog.hwndParent = note->window;
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.pszWindowTitle = L"Jotilla MD";
    dialog.pszMainInstruction = enabled ? L"Enable scrollable text?" : L"Turn off scrollable text?";
    dialog.pszContent = enabled ? L"Text wraps to the note width and scrolls vertically."
                                : L"Text will need to fit inside the note. No text will be removed.";
    dialog.cButtons = ARRAYSIZE(buttons);
    dialog.pButtons = buttons;
    dialog.nDefaultButton = SCROLL_THIS_NOTE;
    result = TaskDialogIndirect(&dialog, &choice, NULL, NULL);
    if (!IsWindow(owner) || (Note *)GetWindowLongPtrW(owner, GWLP_USERDATA) != note) return;
    if (FAILED(result)) { report_error(note->window, L"The scrolling options could not be opened."); return; }
    if ((choice != SCROLL_THIS_NOTE && choice != SCROLL_NEW_NOTES) || !set_note_scrolling(note, enabled)) return;
    if (choice == SCROLL_NEW_NOTES) {
        if (store_set_app_int(&app_store, "scroll", enabled ? 1 : 0) && store_save_local_config(&app_store)) {
            default_scrolling = enabled;
        } else {
            report_error(note->window, L"This note was updated, but the default for new notes could not be saved.");
        }
    }
}

static void export_markdown_copy(Note *note) {
    OPENFILENAMEW ofn = {sizeof(ofn)};
    wchar_t file[PATH_CAP] = L"Note copy.md";
    char *body = NULL, *md = NULL;
    size_t body_len = 0, md_len = 0;

    if (note_caption(note)) {
        swprintf_s(file, PATH_CAP, L"%s.md", note_caption(note));
    }
    ofn.hwndOwner = note->window;
    ofn.lpstrFilter = L"Markdown files (*.md)\0*.md\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = PATH_CAP;
    ofn.lpstrDefExt = L"md";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;

    if (!md_richedit_serialize(note->edit, note->document, &body, &body_len) ||
        !store_serialize_markdown(&note->record, body, body_len, &md, &md_len) ||
        !store_write_atomic(file, md, md_len)) {
        report_error(note->window, L"Could not export Markdown copy.");
    }
    free(body);
    free(md);
}

static void note_command(Note *note, UINT command) {
    if (command == CMD_BROWSE) {
        browse_notes();
    } else if (command == CMD_SETTINGS) {
        show_settings(note->window);
    } else if (command == CMD_ARCHIVE) {
        const wchar_t *dir = note->record.dir[0] ? note->record.dir : app_store.active_dir;
        if ((INT_PTR)ShellExecuteW(note->window, L"open", dir, NULL, NULL, SW_SHOWNORMAL) <= 32) {
            report_error(note->window, L"The notes folder could not be opened.");
        }
    } else if (command == CMD_TITLE) {
        DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_TITLE), note->window, title_dialog, (LPARAM)note);
    } else if (command == CMD_TAGS) {
        TagEditor editor = {0};
        reload_if_changed_externally_while_clean(note);
        editor.note = note;
        DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_TAGS), note->window, tags_dialog, (LPARAM)&editor);
    } else if (command == CMD_DATE) {
        show_note_calendar(note);
    } else if (command == CMD_SAVE_NOW) {
        if (note->external_conflict) {
            note->conflict_prompt_dismissed = FALSE;
            prompt_external_conflict_if_needed(note);
        } else if (!save_note(note)) {
            if (note->external_conflict) prompt_external_conflict_if_needed(note);
            else report_error(note->window, L"The note could not be saved.");
        }
    } else if (command == CMD_EXPORT_MD) {
        export_markdown_copy(note);
    } else if (command == CMD_PIN) {
        toggle_pin(note);
    } else if (command == CMD_SCROLL) {
        choose_scrolling(note);
    } else if (command == CMD_FMT_BOLD) {
        toggle_format(note, CFM_BOLD);
    } else if (command == CMD_FMT_ITALIC) {
        toggle_format(note, CFM_ITALIC);
    } else if (command == CMD_FMT_UNDERLINE) {
        toggle_format(note, CFM_UNDERLINE);
    } else if (command == CMD_FMT_STRIKE) {
        toggle_format(note, CFM_STRIKEOUT);
    } else if (command == CMD_FMT_H1) {
        set_heading_level(note, 1);
    } else if (command == CMD_FMT_H2) {
        set_heading_level(note, 2);
    } else if (command == CMD_FMT_H3) {
        set_heading_level(note, 3);
    } else if (command == CMD_FMT_BODY) {
        set_heading_level(note, 0);
    } else if (command == CMD_FMT_CHECKLIST) {
        toggle_checklist_line(note);
    } else if (command >= CMD_OPACITY && command < CMD_OPACITY + 5) {
        int previous = note->opacity;
        note->opacity = OPACITIES[command - CMD_OPACITY];
        if (!apply_opacity(note)) { note->opacity = previous; apply_opacity(note); }
        mark_layout_dirty(note);
        save_note(note);
    } else if (command >= CMD_SIZE && command < CMD_SIZE + SIZE_COUNT) {
        resize_note(note, (int)command - CMD_SIZE);
    } else if (command >= CMD_PALETTE && command < CMD_PALETTE + DEFAULT_PALETTE_COUNT) {
        int palette = (int)command - CMD_PALETTE;
        if (store_set_app_int(&app_store, "palette", palette) &&
            store_set_app_int(&app_store, "next_color", 0) &&
            store_save_local_config(&app_store)) {
            current_palette = palette;
            next_color = saved_next_color = 0;
            shuffled_palette = FALSE;
            colors_left = 0;
        } else {
            report_error(note->window, L"The palette preference could not be saved.");
        }
    }
}

static HMENU build_note_menu(const Note *note) {
    HMENU menu = CreatePopupMenu(), opacity = CreatePopupMenu(), size = CreatePopupMenu();
    HMENU palette = CreatePopupMenu(), fmt = CreatePopupMenu();
    wchar_t label[64];
    int i;
    if (!menu || !opacity || !size || !palette || !fmt) {
        if (menu) DestroyMenu(menu);
        if (opacity) DestroyMenu(opacity);
        if (size) DestroyMenu(size);
        if (palette) DestroyMenu(palette);
        if (fmt) DestroyMenu(fmt);
        return NULL;
    }
    AppendMenuW(menu, MF_STRING, CMD_ARCHIVE, L"Open notes folder");
    AppendMenuW(menu, MF_STRING, CMD_BROWSE, L"Note explorer\tCtrl+E");
    AppendMenuW(menu, MF_STRING, CMD_SETTINGS, L"Sync & Folders...\tCtrl+,");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, CMD_TITLE, L"Edit title");
    AppendMenuW(menu, MF_STRING, CMD_TAGS, L"Tags\tCtrl+T");
    AppendMenuW(menu, MF_STRING, CMD_DATE, L"Assign day\tCtrl+D");
    AppendMenuW(menu, MF_STRING, CMD_SAVE_NOW, L"Save now\tCtrl+S");
    AppendMenuW(menu, MF_STRING, CMD_EXPORT_MD, L"Export Markdown copy...");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);

    AppendMenuW(fmt, MF_STRING, CMD_FMT_BOLD, L"Bold\tCtrl+B");
    AppendMenuW(fmt, MF_STRING, CMD_FMT_ITALIC, L"Italic\tCtrl+I");
    AppendMenuW(fmt, MF_STRING, CMD_FMT_UNDERLINE, L"Underline\tCtrl+U");
    AppendMenuW(fmt, MF_STRING, CMD_FMT_STRIKE, L"Strikethrough\tCtrl+Shift+X");
    AppendMenuW(fmt, MF_SEPARATOR, 0, NULL);
    AppendMenuW(fmt, MF_STRING, CMD_FMT_H1, L"Heading 1\tCtrl+1");
    AppendMenuW(fmt, MF_STRING, CMD_FMT_H2, L"Heading 2\tCtrl+2");
    AppendMenuW(fmt, MF_STRING, CMD_FMT_H3, L"Heading 3\tCtrl+3");
    AppendMenuW(fmt, MF_STRING, CMD_FMT_BODY, L"Body text\tCtrl+0");
    AppendMenuW(fmt, MF_SEPARATOR, 0, NULL);
    AppendMenuW(fmt, MF_STRING, CMD_FMT_CHECKLIST, L"Checklist\tCtrl+L");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)fmt, L"Formatting");

    for (i = 0; i < 5; ++i) {
        swprintf_s(label, 64, i ? L"%d%% opacity" : L"%d%% (opaque)", OPACITIES[i]);
        AppendMenuW(opacity, MF_STRING | (note->opacity == OPACITIES[i] ? MF_CHECKED : 0), CMD_OPACITY + i, label);
    }
    for (i = 0; i < SIZE_COUNT; ++i) {
        AppendMenuW(size, MF_STRING | (note->size == i ? MF_CHECKED : 0), CMD_SIZE + i, SIZE_NAMES[i]);
    }
    for (i = 0; i < DEFAULT_PALETTE_COUNT; ++i) {
        AppendMenuW(palette, MF_STRING | (current_palette == i ? MF_CHECKED : 0), CMD_PALETTE + i, PALETTE_NAMES[i]);
    }
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)opacity, L"Opacity");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)size, L"Note size");
    AppendMenuW(menu, MF_STRING | (note->pinned ? MF_CHECKED : 0), CMD_PIN, L"Pin on top");
    AppendMenuW(menu, MF_STRING | (note->scrolling ? MF_CHECKED : 0), CMD_SCROLL, L"Scrollable text");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)palette, L"New note palette");
    return menu;
}

static void show_note_menu(Note *note, POINT point) {
    HMENU menu = build_note_menu(note);
    HWND owner = note->window;
    UINT command;
    if (note->shortcuts_hint) shortcuts_hint_hide(note->shortcuts_hint);
    if (!menu) return;
    SetForegroundWindow(owner);
    command = (UINT)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, owner, NULL);
    DestroyMenu(menu);
    if (command && IsWindow(owner) && (Note *)GetWindowLongPtrW(owner, GWLP_USERDATA) == note) {
        note_command(note, command);
    }
    PostMessageW(owner, WM_NULL, 0, 0);
}

static void notify_note_external_conflict(Note *note, BOOL deleted) {
    KillTimer(note->window, SAVE_TIMER);
    note->external_conflict = TRUE;
    note->external_deleted = deleted;
    if (note->conflict_primary && note->conflict_secondary) {
        SetWindowTextW(note->conflict_primary, deleted ? L"Keep" : L"Reload");
        SetWindowTextW(note->conflict_secondary, deleted ? L"Close" : L"Keep");
    }
    layout(note);
    InvalidateRect(note->window, NULL, TRUE);
}

static BOOL reload_note_from_store(Note *note) {
    char *body = NULL;
    size_t body_len = 0;
    CHARRANGE sel = {0, 0};
    POINT scroll_pos = {0, 0};
    GETTEXTLENGTHEX gtl = {GTL_PRECISE | GTL_NUMCHARS, 1200};
    LONG total_len;
    BOOL ok;

    if (!store_reload_note(&app_store, &note->record, &body, &body_len)) return FALSE;

    SendMessageW(note->edit, EM_EXGETSEL, 0, (LPARAM)&sel);
    SendMessageW(note->edit, EM_GETSCROLLPOS, 0, (LPARAM)&scroll_pos);

    note->ready = FALSE;
    KillTimer(note->window, SAVE_TIMER);
    note->validating = TRUE;
    ok = md_richedit_load(note->edit, note->document, body, body_len, ink_color(note));
    note->validating = FALSE;
    free(body);
    if (!ok) {
        note->ready = TRUE;
        return FALSE;
    }
    SendMessageW(note->edit, EM_EMPTYUNDOBUFFER, 0, 0);
    remember_text(note);
    apply_note_theme(note);

    if (!accepts_text(note) && !note->scrolling) {
        apply_scrolling(note, TRUE);
    }

    total_len = (LONG)SendMessageW(note->edit, EM_GETTEXTLENGTHEX, (WPARAM)&gtl, 0);
    sel.cpMin = min(sel.cpMin, total_len);
    sel.cpMax = sel.cpMin;
    SendMessageW(note->edit, EM_EXSETSEL, 0, (LPARAM)&sel);
    if (note->scrolling) {
        SendMessageW(note->edit, EM_SETSCROLLPOS, 0, (LPARAM)&scroll_pos);
    }

    note->dirty = 0;
    note->tags_dirty = FALSE;
    note->layout_dirty = FALSE;
    note->save_failed = FALSE;
    note->external_conflict = FALSE;
    note->external_deleted = FALSE;
    note->conflict_prompt_dismissed = FALSE;
    note->ready = TRUE;

    layout(note);
    InvalidateRect(note->window, NULL, TRUE);
    return TRUE;
}

static BOOL reload_if_changed_externally_while_clean(Note *note) {
    if (!note || !note->ready || note->dirty || note->tags_dirty || note->external_conflict || !note->record.persisted) {
        return FALSE;
    }
    if (!store_record_changed_on_disk(&app_store, &note->record)) return FALSE;
    if (!reload_note_from_store(note)) return FALSE;
    archive_changed(note->record.id, TRUE, ARCHIVE_TAGS_CHANGED);
    return TRUE;
}

static BOOL resolve_conflict_reload(Note *note) {
    if (!reload_note_from_store(note)) {
        report_error(note->window, L"The note could not be reloaded from disk.");
        return FALSE;
    }
    archive_changed(note->record.id, TRUE, ARCHIVE_TAGS_CHANGED);
    return TRUE;
}

static BOOL resolve_conflict_keep(Note *note) {
    char *md = NULL;
    size_t md_len = 0;
    BOOL ok;
    KillTimer(note->window, SAVE_TIMER);
    if (!md_richedit_serialize(note->edit, note->document, &md, &md_len)) {
        note->save_failed = TRUE;
        redraw_bar(note);
        report_error(note->window, L"Could not serialize note text.");
        return FALSE;
    }
    ok = store_force_save_note(&app_store, &note->record, md, md_len);
    free(md);
    note->save_failed = !ok;
    if (!ok) {
        redraw_bar(note);
        report_error(note->window, L"Could not save note to disk.");
        return FALSE;
    }
    note->dirty = 0;
    note->tags_dirty = FALSE;
    note->external_conflict = FALSE;
    note->external_deleted = FALSE;
    note->conflict_prompt_dismissed = FALSE;
    save_layout(note, TRUE);
    layout(note);
    InvalidateRect(note->window, NULL, TRUE);
    archive_changed(note->record.id, note->record.persisted, ARCHIVE_TAGS_CHANGED);
    return TRUE;
}

static void resolve_conflict_close(Note *note) {
    KillTimer(note->window, SAVE_TIMER);
    note->dirty = 0;
    note->tags_dirty = FALSE;
    note->layout_dirty = FALSE;
    note->save_failed = FALSE;
    note->external_conflict = FALSE;
    note->external_deleted = FALSE;
    note->conflict_prompt_dismissed = FALSE;
    store_discard_deleted_record(&app_store, note->record.id);
    archive_changed(note->record.id, FALSE, ARCHIVE_TAGS_CHANGED);
    destroy_note(note);
}

static BOOL apply_conflict_choice(Note *note, int choice) {
    if (!note) return FALSE;
    if (choice == CONFLICT_CHOICE_RELOAD) {
        if (note->external_deleted) {
            resolve_conflict_close(note);
            return TRUE;
        }
        return resolve_conflict_reload(note);
    }
    if (choice == CONFLICT_CHOICE_OVERWRITE) {
        return resolve_conflict_keep(note);
    }
    KillTimer(note->window, SAVE_TIMER);
    note->conflict_prompt_dismissed = TRUE;
    return TRUE;
}

static void prompt_external_conflict_if_needed(Note *note) {
    HWND owner;
    int choice = CONFLICT_CHOICE_KEEP_OPEN;
    if (!note || !note->external_conflict || note->showing_conflict_dialog || note->conflict_prompt_dismissed) {
        return;
    }
    owner = note->window;
    note->showing_conflict_dialog = TRUE;
    if (conflict_prompt_hook) {
        choice = conflict_prompt_hook(note, note->external_deleted);
    } else if (!testing) {
        TASKDIALOGCONFIG dialog = {0};
        const TASKDIALOG_BUTTON modified_buttons[] = {
            {CONFLICT_CHOICE_RELOAD, L"Reload from Disk\nDiscard unsaved edits in memory and load the updated .md file."},
            {CONFLICT_CHOICE_OVERWRITE, L"Overwrite Disk\nSave your in-memory edits over the file on disk."},
            {CONFLICT_CHOICE_KEEP_OPEN, L"Keep Open\nClose this alert without retrying autosave."}
        };
        const TASKDIALOG_BUTTON deleted_buttons[] = {
            {CONFLICT_CHOICE_OVERWRITE, L"Overwrite Disk\nRecreate the .md file on disk with your in-memory edits."},
            {CONFLICT_CHOICE_RELOAD, L"Close Note\nDiscard your in-memory edits and close this note."},
            {CONFLICT_CHOICE_KEEP_OPEN, L"Keep Open\nClose this alert without retrying autosave."}
        };
        int selected = IDCANCEL;
        HRESULT hr;
        dialog.cbSize = sizeof(dialog);
        dialog.hwndParent = owner;
        dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        dialog.pszWindowTitle = L"Jotilla MD";
        dialog.pszMainIcon = TD_WARNING_ICON;
        if (note->external_deleted) {
            dialog.pszMainInstruction = L"This note was removed outside Jotilla MD";
            dialog.pszContent = L"Choose how to resolve the conflict.";
            dialog.pButtons = deleted_buttons;
            dialog.cButtons = ARRAYSIZE(deleted_buttons);
            dialog.nDefaultButton = CONFLICT_CHOICE_OVERWRITE;
        } else {
            dialog.pszMainInstruction = L"This note changed outside Jotilla MD";
            dialog.pszContent = L"Choose how to resolve the conflict.";
            dialog.pButtons = modified_buttons;
            dialog.cButtons = ARRAYSIZE(modified_buttons);
            dialog.nDefaultButton = CONFLICT_CHOICE_RELOAD;
        }
        hr = TaskDialogIndirect(&dialog, &selected, NULL, NULL);
        if (SUCCEEDED(hr) && (selected == CONFLICT_CHOICE_RELOAD || selected == CONFLICT_CHOICE_OVERWRITE)) {
            choice = selected;
        } else {
            choice = CONFLICT_CHOICE_KEEP_OPEN;
        }
    }
    if (!IsWindow(owner) || (Note *)GetWindowLongPtrW(owner, GWLP_USERDATA) != note) return;
    note->showing_conflict_dialog = FALSE;
    apply_conflict_choice(note, choice);
}

static LRESULT CALLBACK note_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    Note *note = (Note *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (message == WM_NCCREATE) {
        note = (Note *)((CREATESTRUCTW *)lparam)->lpCreateParams;
        note->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)note);
    }
    if (!note) return DefWindowProcW(window, message, wparam, lparam);
    switch (message) {
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE && note->shortcuts_hint && shortcuts_hint_visible(note->shortcuts_hint)) {
            shortcuts_hint_hide(note->shortcuts_hint);
            return 0;
        }
        if (wparam == VK_F5) { reload_all_notes(); return 0; }
        if (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
            if (wparam == 'E') { browse_notes(); archive_notes(); return 0; }
            if (wparam == 'N') { new_note(); return 0; }
            if (wparam == 'S') { save_all(); return 0; }
            if (wparam == 'T') { note_command(note, CMD_TAGS); return 0; }
            if (wparam == 'D') { note_command(note, CMD_DATE); return 0; }
            if (wparam == 'R') { reload_all_notes(); return 0; }
            if (wparam == VK_OEM_COMMA) { show_settings(window); return 0; }
            if (wparam == 'F' && GetKeyState(VK_SHIFT) < 0) { browse_notes(); archive_search(); return 0; }
            if (sizing_key(wparam)) { note->wheel_delta = 0; wheel_resize(note, sizing_key(wparam) * WHEEL_DELTA); return 0; }
            if (wparam == 'Z' || wparam == 'Y') {
                SendMessageW(note->edit, (wparam == 'Y' || GetKeyState(VK_SHIFT) < 0) ? EM_REDO : EM_UNDO, 0, 0);
                return 0;
            }
        }
        break;
    case WM_NCCALCSIZE: return 0;
    case WM_NCPAINT: return 0;
    case WM_NCACTIVATE: return TRUE;
    case WM_CREATE: {
        enum DWMNCRENDERINGPOLICY policy = DWMNCRP_DISABLED;
        IUnknown *editor = NULL;
        DwmSetWindowAttribute(window, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
        note->brush = CreateSolidBrush(note_color(note));
        note->edit = CreateWindowExW(0, MSFTEDIT_CLASS, L"",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_WANTRETURN | ES_NOHIDESEL |
            (note->scrolling ? ES_AUTOVSCROLL : 0),
            0, 0, 1, 1, window, (HMENU)(INT_PTR)10, instance, NULL);
        if (!note->edit || !note->brush) return -1;
        SendMessageW(note->edit, EM_GETOLEINTERFACE, 0, (LPARAM)&editor);
        if (!editor) return -1;
        editor->lpVtbl->QueryInterface(editor, &TEXT_DOCUMENT_IID, (void **)&note->document);
        editor->lpVtbl->Release(editor);
        if (!note->document) return -1;
        note->edit_proc = (WNDPROC)SetWindowLongPtrW(note->edit, GWLP_WNDPROC, (LONG_PTR)edit_proc);
        SendMessageW(note->edit, EM_SETLIMITTEXT, TEXT_LIMIT, 0);
        SendMessageW(note->edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
        SendMessageW(note->edit, EM_SETEVENTMASK, 0, ENM_CHANGE | ENM_REQUESTRESIZE | ENM_SELCHANGE);
        SendMessageW(note->edit, EM_SETUNDOLIMIT, 100, 0);

        note->tip_ctrl = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP,
                                         0, 0, 0, 0, window, NULL, instance, NULL);
        if (note->tip_ctrl) {
            UINT ids[4] = {BTN_CALENDAR, BTN_PIN, BTN_FOLD, BTN_CLOSE};
            int i;
            for (i = 0; i < 4; ++i) {
                TOOLINFOW tip = {sizeof(tip)};
                tip.uFlags = TTF_SUBCLASS;
                tip.hwnd = window;
                tip.uId = ids[i];
                tip.lpszText = LPSTR_TEXTCALLBACKW;
                SendMessageW(note->tip_ctrl, TTM_ADDTOOLW, 0, (LPARAM)&tip);
            }
        }
        note->shortcuts_hint = shortcuts_hint_create(window);
        note->conflict_primary = CreateWindowExW(0, L"BUTTON", L"Reload",
            WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_CONFLICT_PRIMARY, instance, NULL);
        note->conflict_secondary = CreateWindowExW(0, L"BUTTON", L"Keep",
            WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)IDC_CONFLICT_SECONDARY, instance, NULL);
        update_style(note);
        return 0;
    }
    case WM_NCHITTEST: {
        POINT p = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        RECT rect;
        int bar = bar_height(note);
        ScreenToClient(window, &p);
        GetClientRect(window, &rect);
        if (!note->collapsed) {
            int edge = scaled(note, 6);
            BOOL left = p.x < edge, right = p.x >= rect.right - edge;
            BOOL top = p.y < edge, bottom = p.y >= rect.bottom - edge;
            if (top && left) return HTTOPLEFT;
            if (top && right) return HTTOPRIGHT;
            if (bottom && left) return HTBOTTOMLEFT;
            if (bottom && right) return HTBOTTOMRIGHT;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
            if (top) return HTTOP;
            if (bottom) return HTBOTTOM;
        }
        if (p.y < bar && (p.x < bar || p.x >= rect.right - bar * 4)) return HTCLIENT;
        return p.y < bar ? HTCAPTION : HTCLIENT;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *info = (MINMAXINFO *)lparam;
        info->ptMinTrackSize.x = scaled(note, MIN_WIDTH);
        info->ptMinTrackSize.y = note->collapsed ? bar_height(note) : scaled(note, MIN_HEIGHT);
        info->ptMaxTrackSize.x = scaled(note, MAX_SIZE);
        info->ptMaxTrackSize.y = note->collapsed ? bar_height(note) : scaled(note, MAX_SIZE);
        return 0;
    }
    case WM_WINDOWPOSCHANGING: {
        WINDOWPOS *position = (WINDOWPOS *)lparam;
        if (!(position->flags & SWP_NOSIZE)) {
            if (!fit_dimensions(note, position->cx, note->collapsed ? note->height : position->cy)) {
                position->cx = note->width;
                position->cy = note_height(note);
                position->flags |= SWP_NOMOVE;
            }
            if (note->collapsed) position->cy = bar_height(note);
        }
        return 0;
    }
    case WM_SIZING: {
        RECT *rect = (RECT *)lparam;
        if (note->shortcuts_hint) shortcuts_hint_hide(note->shortcuts_hint);
        if (!fit_dimensions(note, rect->right - rect->left, rect->bottom - rect->top)) {
            GetWindowRect(window, rect);
        }
        return TRUE;
    }
    case WM_ENTERSIZEMOVE:
        if (note->shortcuts_hint) shortcuts_hint_hide(note->shortcuts_hint);
        return 0;
    case WM_MOUSEWHEEL:
        if (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) {
            wheel_resize(note, GET_WHEEL_DELTA_WPARAM(wparam));
            return 0;
        }
        return 0;
    case WM_SIZE:
        if (note->edit) layout(note);
        return 0;
    case WM_EXITSIZEMOVE:
        if (note->ready) { mark_layout_dirty(note); save_note(note); }
        return 0;
    case WM_DPICHANGED: {
        RECT *rect = (RECT *)lparam;
        if (note->shortcuts_hint) shortcuts_hint_hide(note->shortcuts_hint);
        update_style(note);
        SetWindowPos(window, NULL, rect->left, rect->top, note->width, note_height(note),
                     SWP_NOZORDER | SWP_NOACTIVATE);
        layout(note);
        if (note->ready) { mark_layout_dirty(note); save_note(note); }
        return 0;
    }
    case WM_COMMAND:
        if (lparam && (LOWORD(wparam) == IDC_CONFLICT_PRIMARY || LOWORD(wparam) == IDC_CONFLICT_SECONDARY) &&
            HIWORD(wparam) == BN_CLICKED) {
            if (LOWORD(wparam) == IDC_CONFLICT_PRIMARY) {
                if (note->external_deleted) resolve_conflict_keep(note);
                else resolve_conflict_reload(note);
            } else {
                if (note->external_deleted) resolve_conflict_close(note);
                else resolve_conflict_keep(note);
            }
            return 0;
        }
        if (!lparam) { note_command(note, LOWORD(wparam)); return 0; }
        if (HIWORD(wparam) == EN_CHANGE && note->ready && !note->validating) {
            BOOL fits = accepts_text(note);
            if (!fits || !remember_text(note)) {
                note->edit_overflow = !fits;
                note->validating = TRUE;
                if (!SendMessageW(note->edit, EM_UNDO, 0, 0)) {
                    SetWindowTextW(note->edit, note->accepted_text);
                }
                SendMessageW(note->edit, EM_SETSEL, note->selection_start, note->selection_end);
                note->validating = FALSE;
                return 0;
            }
            try_markdown_input_trigger(note);
            mark_dirty(note, DIRTY_TEXT | DIRTY_RICH);
        }
        return 0;
    case WM_NOTIFY:
        if (((NMHDR *)lparam)->code == TTN_GETDISPINFOW) {
            NMTTDISPINFOW *di = (NMTTDISPINFOW *)lparam;
            UINT_PTR uid = di->hdr.idFrom;
            if (uid == BTN_CALENDAR) {
                if (note->record.calendar_date) {
                    swprintf_s(note->tip_label, ARRAYSIZE(note->tip_label), L"Calendar: %04u-%02u-%02u",
                               note->record.calendar_date / 10000,
                               note->record.calendar_date / 100 % 100,
                               note->record.calendar_date % 100);
                } else {
                    wcscpy_s(note->tip_label, ARRAYSIZE(note->tip_label), L"Assign a calendar day");
                }
            } else if (uid == BTN_PIN) {
                wcscpy_s(note->tip_label, ARRAYSIZE(note->tip_label),
                         note->pinned ? L"Pinned on top \x2014 click to unpin" : L"Unpinned \x2014 click to keep on top");
            } else if (uid == BTN_FOLD) {
                wcscpy_s(note->tip_label, ARRAYSIZE(note->tip_label), note->collapsed ? L"Expand note" : L"Fold note");
            } else if (uid == BTN_CLOSE) {
                wcscpy_s(note->tip_label, ARRAYSIZE(note->tip_label), L"Close and keep in archive");
            }
            di->lpszText = note->tip_label;
            return 0;
        }
        if (((NMHDR *)lparam)->hwndFrom == note->edit) {
            if (((NMHDR *)lparam)->code == EN_REQUESTRESIZE) {
                const RECT *rect = &((REQRESIZE *)lparam)->rc;
                note->text_extent.cx = rect->right - rect->left;
                note->text_extent.cy = rect->bottom - rect->top;
            }
        }
        return 0;
    case WM_TIMER:
        if (wparam == SAVE_TIMER) {
            if (note->external_conflict) {
                KillTimer(window, SAVE_TIMER);
                prompt_external_conflict_if_needed(note);
            } else if (!save_note(note) && note->external_conflict) {
                prompt_external_conflict_if_needed(note);
            }
        }
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wparam, ink_color(note));
        SetBkColor((HDC)wparam, note_color(note));
        return (LRESULT)note->brush;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint_note(note); return 0;
    case WM_MOUSEMOVE: {
        int hover = button_at(note, lparam);
        if (!note->tracking) {
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, window, 0};
            note->tracking = TrackMouseEvent(&track);
        }
        if (hover != note->hover) {
            int prev = note->hover;
            note->hover = hover;
            redraw_bar(note);
            if (note->shortcuts_hint && (hover == BTN_HELP || prev == BTN_HELP)) {
                RECT note_rc;
                GetWindowRect(window, &note_rc);
                shortcuts_hint_hover(note->shortcuts_hint, hover == BTN_HELP, help_button_screen_rect(note), note_rc);
            }
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        note->tracking = FALSE;
        if (note->hover) {
            int prev = note->hover;
            note->hover = BTN_NONE;
            redraw_bar(note);
            if (prev == BTN_HELP && note->shortcuts_hint) {
                RECT note_rc;
                GetWindowRect(window, &note_rc);
                shortcuts_hint_hover(note->shortcuts_hint, FALSE, help_button_screen_rect(note), note_rc);
            }
        }
        return 0;
    case WM_LBUTTONDOWN:
        note->pressed = button_at(note, lparam);
        if (note->pressed) SetCapture(window);
        if (note->pressed != BTN_HELP && note->shortcuts_hint && shortcuts_hint_visible(note->shortcuts_hint)) {
            shortcuts_hint_hide(note->shortcuts_hint);
        }
        return 0;
    case WM_LBUTTONUP: {
        int pressed = note->pressed;
        note->pressed = BTN_NONE;
        if (GetCapture() == window) ReleaseCapture();
        if (pressed && pressed == button_at(note, lparam)) {
            if (pressed == BTN_FOLD) toggle_note(note);
            else if (pressed == BTN_CALENDAR) show_note_calendar(note);
            else if (pressed == BTN_PIN) toggle_pin(note);
            else if (pressed == BTN_HELP && note->shortcuts_hint) {
                RECT note_rc;
                GetWindowRect(window, &note_rc);
                shortcuts_hint_toggle_pin(note->shortcuts_hint, help_button_screen_rect(note), note_rc);
            } else if (pressed == BTN_CLOSE) SendMessageW(window, WM_CLOSE, 0, 0);
        }
        return 0;
    }
    case WM_CAPTURECHANGED: note->pressed = BTN_NONE; return 0;
    case NOTE_DATE_MESSAGE:
        if (!set_note_date(note, (unsigned)wparam)) {
            report_error(window, L"The calendar date could not be saved. Check the notes folder.");
        }
        return 0;
    case WM_NCRBUTTONUP:
        if (wparam == HTCAPTION) {
            POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            show_note_menu(note, point);
            return 0;
        }
        break;
    case WM_CONTEXTMENU: {
        POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)}, client = point;
        if (point.x == -1 && point.y == -1) {
            point.x = scaled(note, 10);
            point.y = bar_height(note);
            ClientToScreen(window, &point);
            show_note_menu(note, point);
            return 0;
        }
        ScreenToClient(window, &client);
        if (client.y >= 0 && client.y < bar_height(note)) show_note_menu(note, point);
        else if (!note->collapsed) show_note_palette(note, point);
        return 0;
    }
    case WM_NCLBUTTONDBLCLK:
        if (wparam == HTCAPTION) { note_command(note, CMD_TITLE); return 0; }
        break;
    case WM_ACTIVATE:
        if (LOWORD(wparam) != WA_INACTIVE) {
            remember_note(note);
            reload_if_changed_externally_while_clean(note);
        } else if (note->shortcuts_hint) shortcuts_hint_hide(note->shortcuts_hint);
        break;
    case WM_SETFOCUS:
        if (!note->collapsed) SetFocus(note->edit);
        return 0;
    case WM_CLOSE:
        if (note->external_conflict || note->save_failed) {
            BOOL was_deleted = note->external_deleted;
            KillTimer(window, SAVE_TIMER);
            note->dirty = 0;
            note->tags_dirty = FALSE;
            note->layout_dirty = FALSE;
            note->save_failed = FALSE;
            note->external_conflict = FALSE;
            note->external_deleted = FALSE;
            note->conflict_prompt_dismissed = FALSE;
            if (was_deleted) {
                store_discard_deleted_record(&app_store, note->record.id);
                archive_changed(note->record.id, FALSE, ARCHIVE_TAGS_CHANGED);
            } else if (note->record.persisted) {
                save_layout(note, FALSE);
            }
            destroy_note(note);
            return 0;
        }
        if (!save_note(note)) {
            if (note->external_conflict) {
                prompt_external_conflict_if_needed(note);
                if (IsWindow(window) && (Note *)GetWindowLongPtrW(window, GWLP_USERDATA) == note &&
                    !note->external_conflict && !note->dirty && !note->tags_dirty) {
                    if (note->record.persisted) save_layout(note, FALSE);
                    destroy_note(note);
                }
                return 0;
            }
            report_error(window, L"This note could not be saved. Check that the notes folder is writable.\nThe note will stay open.");
            return 0;
        }
        if (note->record.persisted && !save_layout(note, FALSE)) {
            report_error(window, L"This note could not be saved. Check that the notes folder is writable.\nThe note will stay open.");
            return 0;
        }
        destroy_note(note);
        return 0;
    case WM_QUERYENDSESSION: return save_note(note);
    case WM_ENDSESSION:
        end_session(wparam != 0);
        return 0;
    case WM_NCDESTROY: {
        Note **link = &notes;
        while (*link && *link != note) link = &(*link)->next;
        if (*link) *link = note->next;
        shortcuts_hint_destroy(note->shortcuts_hint);
        if (note->brush) DeleteObject(note->brush);
        if (note->font) DeleteObject(note->font);
        if (note->ui_font) DeleteObject(note->ui_font);
        if (note->pen) DeleteObject(note->pen);
        if (note->document) note->document->lpVtbl->Release(note->document);
        free(note->accepted_text);
        store_record_free_fields(&note->record);
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        free(note);
        break;
    }
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

/* --------------------------------------------------------------------------
 * Open / Create / Restore / Reload Notes
 * -------------------------------------------------------------------------- */

static Note *open_note_at(const wchar_t *id, int color, BOOL restore, const POINT *origin) {
    Note *note = (Note *)calloc(1, sizeof(Note));
    StoreWindowState ws = {0};
    BOOL has_ws = FALSE;
    RECT rect;
    MONITORINFO monitor = {sizeof(monitor)};
    int x, y, width, height;
    HWND window;

    if (!note) return NULL;
    if (restore) {
        const StoreRecord *rec = store_find_const(&app_store, id);
        if (!rec || !store_record_copy(&note->record, rec)) { free(note); return NULL; }
        has_ws = store_get_window_state(&app_store, id, &ws);
    } else {
        store_record_init_new(&app_store, &note->record, current_palette, color);
        if (id && *id) wcscpy_s(note->record.id, STORE_ID_CAP, id);
    }

    note->dpi = (int)GetDpiForSystem();
    if (!note->dpi) note->dpi = 96;
    if (note->record.palette < 0 || note->record.palette >= PALETTE_COUNT) note->record.palette = 0;
    if (note->record.color < 0 || note->record.color >= PALETTE_SIZES[note->record.palette]) note->record.color = 0;

    note->scrolling = (restore && has_ws && ws.has_scroll) ? ws.scroll : (restore ? FALSE : default_scrolling);
    note->pinned = (restore && has_ws && ws.has_pinned) ? ws.pinned : TRUE;
    note->size = (restore && has_ws && ws.has_size) ? ws.size : 1;
    if (note->size < -1 || note->size >= SIZE_COUNT) note->size = 1;

    width = (restore && has_ws && ws.has_geometry) ? ws.w : NOTE_SIZES[note->size >= 0 ? note->size : 1].cx;
    height = (restore && has_ws && ws.has_geometry) ? ws.h : NOTE_SIZES[note->size >= 0 ? note->size : 1].cy;
    note->width = scaled(note, max(MIN_WIDTH, min(width, MAX_SIZE)));
    note->height = scaled(note, max(MIN_HEIGHT, min(height, MAX_SIZE)));
    if (note->size >= 0 && (width != NOTE_SIZES[note->size].cx || height != NOTE_SIZES[note->size].cy)) note->size = -1;

    note->opacity = (restore && has_ws && ws.has_opacity) ? ws.opacity : 100;
    if (note->opacity < 60 || note->opacity > 100) note->opacity = 100;
    note->collapsed = (restore && has_ws && ws.has_collapsed) ? ws.collapsed : FALSE;

    width = note->width;
    height = note_height(note);
    x = origin ? origin->x : (restore && has_ws && ws.has_geometry) ? ws.x : 100 + next_color % 7 * 28;
    y = origin ? origin->y : (restore && has_ws && ws.has_geometry) ? ws.y : 100 + next_color % 7 * 28;
    x = max(-100000, min(x, 100000));
    y = max(-100000, min(y, 100000));

    if (!origin) {
        SetRect(&rect, x, y, x + width, y + (restore ? bar_height(note) : height));
        if (!GetMonitorInfoW(MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), &monitor)) {
            store_record_free_fields(&note->record);
            free(note);
            return NULL;
        }
        x = max(monitor.rcWork.left, min(x, monitor.rcWork.right - 1));
        y = max(monitor.rcWork.top, min(y, monitor.rcWork.bottom - 1));
    }

    note->next = notes;
    notes = note;
    window = CreateWindowExW(WS_EX_TOOLWINDOW | (note->pinned ? WS_EX_TOPMOST : 0),
                             NOTE_CLASS, L"Jotilla MD",
                             WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN,
                             x, y, width, note->collapsed ? bar_height(note) : height,
                             NULL, NULL, instance, note);
    if (!window) {
        if (notes == note) {
            notes = note->next;
            store_record_free_fields(&note->record);
            free(note);
        }
        return NULL;
    }

    if (restore) {
        if (!load_note_content(note)) { destroy_note(note); return NULL; }
        note->record.persisted = TRUE;
        /* Color may have been updated while reading frontmatter */
        apply_note_theme(note);
        note->dirty = 0;
    } else {
        note->accepted_text = (wchar_t *)calloc(1, sizeof(wchar_t));
        note->text_capacity = 1;
    }

    if (!origin) {
        x = max(monitor.rcWork.left, min(x, monitor.rcWork.right - note->width));
        y = max(monitor.rcWork.top, min(y, monitor.rcWork.bottom - (restore ? bar_height(note) : note_height(note))));
    }
    SetWindowPos(window, note->pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                 x, y, note->width, note_height(note), SWP_NOACTIVATE);
    layout(note);
    if (!accepts_text(note) || !remember_text(note)) {
        /* If a loaded note overflows fixed height, allow scrolling so content is never rejected! */
        if (restore && !note->scrolling) {
            apply_scrolling(note, TRUE);
            remember_text(note);
        } else {
            destroy_note(note);
            return NULL;
        }
    }
    note->ready = TRUE;
    if (!apply_opacity(note)) { destroy_note(note); return NULL; }
    if (note_has_content(note) && !save_layout(note, TRUE)) { destroy_note(note); return NULL; }
    remember_note(note);
    if (!testing) {
        ShowWindow(window, startup_restore ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
        if (!startup_restore) {
            SetForegroundWindow(window);
            if (!note->collapsed) SetFocus(note->edit);
        }
    }
    return note;
}

static Note *new_note_at(const POINT *origin) {
    int color = draw_note_color();
    Note *note = open_note_at(NULL, color, FALSE, origin);
    if (note) {
        if (shuffled_palette) --colors_left;
        next_color = (next_color + 1) % COLOR_COUNT;
    }
    return note;
}

static Note *new_note(void) { return new_note_at(NULL); }

static BOOL restore_notes(void) {
    size_t i;
    BOOL ok = TRUE;
    restoring_notes = TRUE;
    for (i = 0; i < app_store.record_count; ++i) {
        const StoreRecord *rec = &app_store.records[i];
        StoreWindowState ws = {0};
        BOOL should_open = FALSE;
        if (store_get_window_state(&app_store, rec->id, &ws) && ws.has_open) {
            should_open = ws.open;
        }
        if (should_open && !open_note_at(rec->id, 0, TRUE, NULL)) ok = FALSE;
    }
    restoring_notes = FALSE;
    if (!last_note[0] && notes) remember_note(notes);
    return ok;
}

static void rebind_open_notes_from_store(void) {
    Note *n;
    for (n = notes; n; n = n->next) {
        const StoreRecord *rec = store_find_const(&app_store, n->record.id);
        if (!rec) continue;
        wcscpy_s(n->record.dir, STORE_PATH_CAP, rec->dir);
        wcscpy_s(n->record.filename, STORE_NAME_CAP, rec->filename);
        wcscpy_s(n->record.folder_key, STORE_PATH_CAP, rec->folder_key);
        n->record.route_origin = rec->route_origin;
        wcscpy_s(n->record.route_tag, TAG_NAME_CAP, rec->route_tag);
        redraw_bar(n);
    }
}

static BOOL reload_all_notes(void) {
    Note *n;
    if (!save_all()) return FALSE;
    if (!store_reload(&app_store)) return FALSE;
    for (n = notes; n; n = n->next) {
        const StoreRecord *rec = store_find_const(&app_store, n->record.id);
        if (!rec || n->dirty) continue;
        wcscpy_s(n->record.dir, STORE_PATH_CAP, rec->dir);
        wcscpy_s(n->record.filename, STORE_NAME_CAP, rec->filename);
        wcscpy_s(n->record.folder_key, STORE_PATH_CAP, rec->folder_key);
        n->record.route_origin = rec->route_origin;
        wcscpy_s(n->record.route_tag, TAG_NAME_CAP, rec->route_tag);
        load_note_content(n);
        apply_note_theme(n);
        n->dirty = 0;
        n->external_conflict = FALSE;
        n->external_deleted = FALSE;
        layout(n);
        redraw_bar(n);
    }
    update_watcher();
    archive_refresh_all();
    settings_refresh();
    return TRUE;
}

static void on_routes_changed_cb(void) {
    rebind_open_notes_from_store();
    update_watcher();
    archive_refresh_all();
}

static void on_sync_root_changed_cb(BOOL detected_routes) {
    (void)detected_routes;
    archive_close();
    while (notes) destroy_note(notes);
    update_watcher();
    restore_notes();
    browse_notes();
}

static void show_settings(HWND owner) {
    static const SettingsActions actions = {save_all, on_sync_root_changed_cb, on_routes_changed_cb};
    settings_show(owner ? owner : controller, &app_store, &actions);
}

static void tray(BOOL add) {
    NOTIFYICONDATAW data = {0};
    data.cbSize = sizeof(data);
    data.hWnd = controller;
    data.uID = 1;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = TRAY_MESSAGE;
    data.hIcon = app_icon ? app_icon : LoadIconW(NULL, IDI_APPLICATION);
    wcscpy_s(data.szTip, 128, L"Jotilla MD - last note; double-click for explorer; Ctrl+Alt++ for new note");
    Shell_NotifyIconW(add ? NIM_ADD : NIM_DELETE, &data);
}

static BOOL save_all_non_conflicted(void) {
    Note *note;
    BOOL ok = TRUE;
    for (note = notes; note; note = note->next) {
        if (note->external_conflict || note->save_failed) continue;
        if (!save_note(note)) ok = FALSE;
    }
    return ok;
}

static BOOL save_all(void) {
    Note *note;
    BOOL ok = TRUE, cfg_dirty = FALSE;
    for (note = notes; note; note = note->next) {
        if (note->external_conflict || note->save_failed) continue;
        if (!save_note(note) && !note->external_conflict) ok = FALSE;
    }
    if (wcscmp(last_note, saved_last_note) != 0) {
        char *u8 = NULL;
        if (store_utf16_to_utf8(last_note, &u8, NULL)) {
            if (store_set_app_state(&app_store, "last_note", u8)) {
                wcscpy_s(saved_last_note, STORE_ID_CAP, last_note);
                cfg_dirty = TRUE;
            } else ok = FALSE;
            free(u8);
        }
    }
    if (next_color != saved_next_color) {
        if (store_set_app_int(&app_store, "next_color", next_color)) {
            saved_next_color = next_color;
            cfg_dirty = TRUE;
        } else ok = FALSE;
    }
    if (cfg_dirty && !store_save_local_config(&app_store)) ok = FALSE;
    return ok;
}

static void end_session(BOOL ending) {
    static BOOL saved;
    if (!ending) { saved = FALSE; return; }
    if (!saved) saved = save_all();
}

static Note *find_note(const wchar_t *id) {
    Note *note;
    for (note = notes; note; note = note->next) {
        if (wcscmp(note->record.id, id) == 0) return note;
    }
    return NULL;
}

static BOOL open_archived_note(const wchar_t *id) {
    Note *note = find_note(id);
    if (!note) note = open_note_at(id, 0, TRUE, NULL);
    if (!note) return FALSE;
    remember_note(note);
    if (note->collapsed) toggle_note(note);
    ShowWindow(note->window, SW_SHOWNORMAL);
    SetForegroundWindow(note->window);
    SetFocus(note->edit);
    return TRUE;
}

static BOOL delete_archived_note(const wchar_t *id) {
    Note *note = find_note(id);
    if (note && !note->external_conflict && !note->save_failed) {
        if (!save_note(note) && !note->external_conflict) return FALSE;
    }
    if (note) {
        KillTimer(note->window, SAVE_TIMER);
        note->dirty = 0;
        note->tags_dirty = FALSE;
        note->layout_dirty = FALSE;
        note->save_failed = FALSE;
        note->external_conflict = FALSE;
        note->external_deleted = FALSE;
        note->conflict_prompt_dismissed = FALSE;
    }
    if (!store_remove_note(&app_store, id)) return FALSE;
    if (note) destroy_note(note);
    archive_changed(id, FALSE, ARCHIVE_TAGS_CHANGED);
    return TRUE;
}

static void create_new_note_cb(void) {
    if (!new_note()) report_error(NULL, L"A new note could not be created. Check the notes folder.");
}

static HWND browse_notes(void) {
    static const ArchiveActions actions = {
        save_all_non_conflicted, reload_all_notes, open_archived_note, delete_archived_note, show_settings, create_new_note_cb
    };
    HWND browser = archive_show(controller, &app_store, &actions);
    if (!browser) report_error(controller, L"The notes archive could not be opened.");
    return browser;
}

static BOOL is_record_dirty_cb(const wchar_t *id, void *ctx) {
    Note *n;
    (void)ctx;
    n = find_note(id);
    return n ? (n->dirty != 0 || n->tags_dirty || n->external_conflict) : FALSE;
}

static void update_watcher(void) {
    const wchar_t **dirs;
    size_t cap, count = 0, i;
    wchar_t routes_dir[PATH_CAP] = L"";
    if (!app_watcher) return;
    cap = app_store.folder_count + 1;
    dirs = (const wchar_t **)calloc(cap, sizeof(const wchar_t *));
    if (!dirs) return;
    for (i = 0; i < app_store.folder_count; ++i) {
        if (app_store.folders[i].dir[0]) dirs[count++] = app_store.folders[i].dir;
    }
    if (app_store.has_sync_root && app_store.routes_path[0]) {
        const wchar_t *slash = wcsrchr(app_store.routes_path, L'\\');
        if (slash && slash > app_store.routes_path) {
            size_t plen = (size_t)(slash - app_store.routes_path);
            if (plen < PATH_CAP) {
                wmemcpy(routes_dir, app_store.routes_path, plen);
                routes_dir[plen] = L'\0';
                dirs[count++] = routes_dir;
            }
        }
    }
    watcher_watch_directories(app_watcher, dirs, count);
    free((void *)dirs);
}

static void handle_external_file_changes(void) {
    WatcherBatch *batch;
    StoreExternalChanges changes = {0};
    BOOL ok;
    size_t i;
    if (!app_watcher) return;
    batch = watcher_take_batch(app_watcher);
    if (!batch) return;

    ok = store_reconcile_external(&app_store,
                                  batch->full_rescan ? NULL : (const wchar_t *const *)batch->paths,
                                  batch->full_rescan ? 0 : batch->path_count,
                                  is_record_dirty_cb, NULL, &changes);
    watcher_batch_free(batch);
    if (!ok || !store_external_changes_any(&changes)) {
        store_external_changes_free(&changes);
        return;
    }

    if (changes.routes_changed) {
        rebind_open_notes_from_store();
        update_watcher();
        settings_refresh();
    }

    for (i = 0; i < changes.updated_count; ++i) {
        Note *n = find_note(changes.updated_ids[i]);
        if (n && !n->dirty && !n->tags_dirty && !n->external_conflict) {
            reload_note_from_store(n);
        }
    }

    for (i = 0; i < changes.removed_count; ++i) {
        Note *n = find_note(changes.removed_ids[i]);
        if (n && !n->dirty && !n->tags_dirty) {
            destroy_note(n);
        }
    }

    for (i = 0; i < changes.conflict_count; ++i) {
        Note *n = find_note(changes.conflicts[i].id);
        if (n) {
            notify_note_external_conflict(n, changes.conflicts[i].deleted);
        }
    }

    store_external_changes_free(&changes);
    archive_refresh_all();
}

static void recall_note(void) {
    if (last_note[0]) {
        if (find_note(last_note) || store_find_const(&app_store, last_note)) {
            if (!open_archived_note(last_note)) {
                report_error(controller, L"The last note could not be opened.");
            }
            return;
        }
    }
    browse_notes();
}

static void load_preferences(void) {
    const char *ln = store_get_app_state(&app_store, "last_note");
    last_note[0] = L'\0';
    if (ln && *ln) {
        wchar_t *w = NULL;
        if (store_utf8_to_utf16(ln, strlen(ln), &w, NULL)) {
            wcsncpy_s(last_note, STORE_ID_CAP, w, STORE_ID_CAP - 1);
            free(w);
        }
    }
    wcscpy_s(saved_last_note, STORE_ID_CAP, last_note);
    default_scrolling = store_get_app_int(&app_store, "scroll", 0) != 0;
    next_color = store_get_app_int(&app_store, "next_color", 0);
    if (next_color < 0 || next_color >= COLOR_COUNT) next_color = 0;
    saved_next_color = next_color;
    current_palette = store_get_app_int(&app_store, "palette", 0);
    if (current_palette < 0 || current_palette >= DEFAULT_PALETTE_COUNT) current_palette = 0;
    favorite_palette = store_get_app_int(&app_store, "favorite_palette", -1);
    if (favorite_palette < -1 || favorite_palette >= PALETTE_COUNT) favorite_palette = -1;
    shuffled_palette = (favorite_palette >= 0);
    colors_left = 0;
    if (shuffled_palette) current_palette = favorite_palette;
}

static LRESULT CALLBACK controller_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    static enum { TRAY_IDLE, TRAY_PENDING, TRAY_DOUBLE } tray_click;
    if (taskbar_created && message == taskbar_created) { tray(TRUE); return 0; }
    switch (message) {
    case WM_HOTKEY: {
        POINT point;
        if (!GetCursorPos(&point) || !new_note_at(&point)) {
            report_error(NULL, L"A new note could not be created at the pointer. Check the notes folder.");
        }
        return 0;
    }
    case NEW_NOTE_MESSAGE:
        if (!new_note()) report_error(NULL, L"A new note could not be created. Check the notes folder.");
        return 0;
    case TRAY_MESSAGE:
        if (lparam == WM_LBUTTONDOWN && tray_click == TRAY_DOUBLE) tray_click = TRAY_IDLE;
        if (lparam == WM_LBUTTONUP) {
            if (tray_click == TRAY_DOUBLE) tray_click = TRAY_IDLE;
            else {
                tray_click = TRAY_PENDING;
                if (!SetTimer(window, TRAY_CLICK_TIMER, GetDoubleClickTime(), NULL)) {
                    tray_click = TRAY_IDLE;
                    recall_note();
                }
            }
        }
        if (lparam == WM_LBUTTONDBLCLK) {
            KillTimer(window, TRAY_CLICK_TIMER);
            tray_click = TRAY_DOUBLE;
            browse_notes();
        }
        if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU) {
            POINT point;
            HMENU menu = CreatePopupMenu();
            UINT command;
            KillTimer(window, TRAY_CLICK_TIMER);
            tray_click = TRAY_IDLE;
            if (!menu) return 0;
            GetCursorPos(&point);
            AppendMenuW(menu, MF_STRING, CMD_BROWSE, L"Note explorer");
            AppendMenuW(menu, MF_STRING, NEW_NOTE_MESSAGE, L"New note");
            AppendMenuW(menu, MF_STRING, CMD_SETTINGS, L"Sync & Folders...");
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING, CMD_ABOUT, L"About Jotilla MD...");
            AppendMenuW(menu, MF_STRING, EXIT_COMMAND, L"Exit");
            SetForegroundWindow(window);
            command = (UINT)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, window, NULL);
            if (command == CMD_BROWSE) browse_notes();
            else if (command == NEW_NOTE_MESSAGE) PostMessageW(window, NEW_NOTE_MESSAGE, 0, 0);
            else if (command == CMD_SETTINGS) show_settings(window);
            else if (command == CMD_ABOUT) settings_show_about(window);
            else if (command == EXIT_COMMAND) PostMessageW(window, WM_CLOSE, 0, 0);
            PostMessageW(window, WM_NULL, 0, 0);
            DestroyMenu(menu);
        }
        return 0;
    case WM_TIMER:
        if (wparam == TRAY_CLICK_TIMER && tray_click == TRAY_PENDING) {
            KillTimer(window, TRAY_CLICK_TIMER);
            tray_click = TRAY_IDLE;
            recall_note();
        }
        return 0;
    case WATCHER_NOTIFY_MESSAGE:
        handle_external_file_changes();
        return 0;
    case WM_CLOSE:
        if (!save_all()) {
            report_error(NULL, L"Some notes could not be saved. Jotilla MD will stay open.");
            return 0;
        }
        if (app_watcher) {
            watcher_destroy(app_watcher);
            app_watcher = NULL;
        }
        settings_close_about();
        settings_close();
        archive_close();
        while (notes) destroy_note(notes);
        DestroyWindow(window);
        return 0;
    case WM_QUERYENDSESSION: return save_all();
    case WM_ENDSESSION:
        end_session(wparam != 0);
        return 0;
    case WM_DESTROY:
        if (app_watcher) {
            watcher_destroy(app_watcher);
            app_watcher = NULL;
        }
        KillTimer(window, TRAY_CLICK_TIMER);
        tray_click = TRAY_IDLE;
        tray(FALSE);
        UnregisterHotKey(window, 1);
        UnregisterHotKey(window, 2);
        UnregisterHotKey(window, 3);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

static BOOL register_classes(void) {
    WNDCLASSW cls = {0};
    rich_edit = LoadLibraryExW(L"Msftedit.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!rich_edit) return FALSE;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
    cls.hIcon = app_icon;
    cls.lpszClassName = NOTE_CLASS;
    cls.style = CS_DBLCLKS | CS_DROPSHADOW;
    cls.lpfnWndProc = note_proc;
    if (!RegisterClassW(&cls)) return FALSE;
    cls.style = 0;
    cls.lpszClassName = APP_CLASS;
    cls.lpfnWndProc = controller_proc;
    return RegisterClassW(&cls) != 0;
}

static BOOL resolve_app_paths(wchar_t local_cfg[PATH_CAP], wchar_t fallback_notes[PATH_CAP]) {
    wchar_t exe[PATH_CAP], *slash;
    DWORD length = GetModuleFileNameW(NULL, exe, PATH_CAP);
    if (!length || length >= PATH_CAP - 32) return FALSE;
    slash = wcsrchr(exe, L'\\');
    if (!slash) return FALSE;
    wcscpy_s(slash + 1, PATH_CAP - (size_t)(slash + 1 - exe), L"portable.flag");
    if (GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES) {
        *slash = L'\0';
        return swprintf_s(local_cfg, PATH_CAP, L"%s\\local_config.json", exe) >= 0 &&
               swprintf_s(fallback_notes, PATH_CAP, L"%s\\notes", exe) >= 0;
    } else {
        wchar_t appdata[PATH_CAP], local[PATH_CAP], md_cfg[PATH_CAP], old_cfg[PATH_CAP];
        if (FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, SHGFP_TYPE_CURRENT, appdata))) return FALSE;
        if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, local))) return FALSE;
        if (swprintf_s(md_cfg, PATH_CAP, L"%s\\Jotilla-MD\\local_config.json", appdata) < 0 ||
            swprintf_s(old_cfg, PATH_CAP, L"%s\\Jotilla\\local_config.json", appdata) < 0) return FALSE;
        if (GetFileAttributesW(md_cfg) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW(old_cfg) != INVALID_FILE_ATTRIBUTES) {
            wcscpy_s(local_cfg, PATH_CAP, old_cfg);
            return swprintf_s(fallback_notes, PATH_CAP, L"%s\\Jotilla\\notes", local) >= 0;
        }
        wcscpy_s(local_cfg, PATH_CAP, md_cfg);
        return swprintf_s(fallback_notes, PATH_CAP, L"%s\\Jotilla-MD\\notes", local) >= 0;
    }
}

enum { ONBOARD_CHOOSE_SYNC = 1001, ONBOARD_LOCAL_DEFAULT };

static void maybe_run_first_launch_onboarding(void) {
    const TASKDIALOG_BUTTON buttons[] = {
        {ONBOARD_CHOOSE_SYNC, L"Choose Cloud Folder...\nSync Markdown notes and tag folders across your PC and Mac"},
        {ONBOARD_LOCAL_DEFAULT, L"Use Local Folder\nKeep notes only on this PC for now (you can connect Cloud Drive anytime in Sync & Folders)"}
    };
    TASKDIALOGCONFIG dialog = {0};
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_WIN95_CLASSES};
    int choice = IDCANCEL;
    HRESULT result;

    InitCommonControlsEx(&icc);
    dialog.cbSize = sizeof(dialog);
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.pszWindowTitle = L"Jotilla MD";
    dialog.pszMainInstruction = L"Welcome to Jotilla MD";
    dialog.pszContent = L"Choose your Google Drive, OneDrive, or Dropbox folder to sync Markdown notes and tag folders across your devices.\n\n"
                        L"If you already use Jotilla MD on another PC or Mac, selecting your Cloud Drive folder loads your existing notes and tag folders automatically.";
    dialog.cButtons = ARRAYSIZE(buttons);
    dialog.pButtons = buttons;
    dialog.nDefaultButton = ONBOARD_CHOOSE_SYNC;

    result = TaskDialogIndirect(&dialog, &choice, NULL, NULL);
    if (SUCCEEDED(result) && choice == ONBOARD_CHOOSE_SYNC) {
        wchar_t picked[PATH_CAP];
        HRESULT pick_hr = settings_pick_folder(
            NULL, NULL,
            L"Select your Cloud Drive folder (Google Drive, OneDrive, or Dropbox)",
            L"Use Cloud Folder", picked);
        if (SUCCEEDED(pick_hr)) {
            BOOL detected = FALSE;
            if (!store_set_sync_root(&app_store, picked, &detected)) {
                report_error(NULL, L"The selected Cloud Drive folder could not be configured. Check folder permissions.");
            }
            return;
        }
    }
    store_save_local_config(&app_store);
}

static void create_welcome_note_if_needed(void) {
    const char *created;
    const char *body =
        "# Welcome to Jotilla MD\n"
        "\n"
        "Your sticky notes are plain **Markdown (.md)** files you own forever.\n"
        "\n"
        "## Quick Start (3 steps)\n"
        "- [ ] **1. Sync across devices:** Right-click the tray icon and open *Sync & Folders* to pick your **Cloud Drive Folder** (Google Drive, OneDrive, or Dropbox).\n"
        "- [ ] **2. Default Inbox:** New notes are saved automatically in your **Default Notes Folder (Jotilla-MD/Inbox)**.\n"
        "- [ ] **3. Tag Folders:** Link a #tag to any folder in *Sync & Folders*. **Cloud** folders sync everywhere; **Local** folders stay on this PC.\n"
        "\n"
        "## Try formatting right here\n"
        "Use **bold**, *italic*, ~~strikethrough~~, or click the **?** button in the top bar anytime to see all keyboard shortcuts.\n";
    StoreRecord rec;
    StoreWindowState ws;
    size_t i;
    created = store_get_app_state(&app_store, "welcome_created");
    if (created && strcmp(created, "1") == 0) return;
    for (i = 0; i < app_store.record_count; ++i) {
        const StoreRecord *existing = &app_store.records[i];
        const wchar_t *t = existing->title ? existing->title : existing->display_title;
        if (t && _wcsicmp(t, L"Welcome to Jotilla MD") == 0) {
            memset(&ws, 0, sizeof(ws));
            store_get_window_state(&app_store, existing->id, &ws);
            ws.has_open = TRUE; ws.open = TRUE;
            ws.has_scroll = TRUE; ws.scroll = TRUE;
            if (!ws.has_geometry) {
                ws.has_geometry = TRUE; ws.x = 120; ws.y = 100; ws.w = 360; ws.h = 420;
            }
            store_set_window_state(&app_store, existing->id, &ws);
            store_set_app_state(&app_store, "welcome_created", "1");
            store_save_local_config(&app_store);
            return;
        }
    }
    memset(&rec, 0, sizeof(rec));
    if (!store_record_init_new(&app_store, &rec, current_palette, 0)) return;
    rec.title = _wcsdup(L"Welcome to Jotilla MD");
    if (store_save_note(&app_store, &rec, body, strlen(body))) {
        memset(&ws, 0, sizeof(ws));
        ws.has_open = TRUE; ws.open = TRUE;
        ws.has_scroll = TRUE; ws.scroll = TRUE;
        ws.has_geometry = TRUE; ws.x = 120; ws.y = 100; ws.w = 360; ws.h = 420;
        store_set_window_state(&app_store, rec.id, &ws);
        store_set_app_state(&app_store, "welcome_created", "1");
        store_save_local_config(&app_store);
    }
    store_record_free_fields(&rec);
}

int WINAPI wWinMain(_In_ HINSTANCE app, _In_opt_ HINSTANCE previous, _In_ PWSTR command, _In_ int show) {
    HANDLE mutex;
    wchar_t local_cfg[PATH_CAP], fallback_notes[PATH_CAP];
    MSG message;
    int result;
    BOOL hotkey, startup = !_wcsicmp(command, L"--startup");
    BOOL had_local_config = FALSE;
    SHORT plus;
    UINT key, modifiers;
    (void)previous; (void)show;
    instance = app;

    mutex = CreateMutexW(NULL, FALSE, L"Local\\PicoSlip.SingleInstance");
    if (!mutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(APP_CLASS, NULL);
        if (existing && !startup) PostMessageW(existing, NEW_NOTE_MESSAGE, 0, 0);
        CloseHandle(mutex);
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (!resolve_app_paths(local_cfg, fallback_notes)) {
        report_error(NULL, L"Your notes archive or sync root is unavailable. Reconnect its drive or check local_config.json.");
        CloseHandle(mutex);
        return 1;
    }
    had_local_config = (GetFileAttributesW(local_cfg) != INVALID_FILE_ATTRIBUTES);
    if (!store_open(&app_store, local_cfg, fallback_notes)) {
        report_error(NULL, L"Your notes archive or sync root is unavailable. Reconnect its drive or check local_config.json.");
        CloseHandle(mutex);
        return 1;
    }
    load_preferences();
    if (!had_local_config && !startup && !app_store.has_sync_root) {
        maybe_run_first_launch_onboarding();
        load_preferences();
    }
    app_icon = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
    if (!register_classes()) { store_free(&app_store); CloseHandle(mutex); return 1; }
    controller = CreateWindowExW(WS_EX_TOOLWINDOW, APP_CLASS, L"Jotilla MD", WS_OVERLAPPED,
                                 0, 0, 0, 0, NULL, NULL, instance, NULL);
    if (!controller) { store_free(&app_store); CloseHandle(mutex); return 1; }

    plus = VkKeyScanW(L'+');
    key = plus == -1 ? VK_OEM_PLUS : (UINT)(plus & 0xff);
    modifiers = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    hotkey = RegisterHotKey(controller, 1, modifiers, key);
    if (RegisterHotKey(controller, 2, modifiers, VK_ADD)) hotkey = TRUE;
    if (RegisterHotKey(controller, 3, modifiers | MOD_SHIFT, key)) hotkey = TRUE;
    if (!hotkey) {
        report_error(NULL, L"Ctrl+Alt++ is already in use by another application.");
        DestroyWindow(controller);
        store_free(&app_store);
        CloseHandle(mutex);
        return 1;
    }
    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    tray(TRUE);
    app_watcher = watcher_create(controller, WATCHER_NOTIFY_MESSAGE);
    update_watcher();
    if (!startup && (!had_local_config || app_store.record_count == 0)) {
        create_welcome_note_if_needed();
    }
    startup_restore = startup;
    if (!restore_notes()) {
        report_error(NULL, L"Some notes could not be opened. Their original Markdown files are still in the archive.");
    }
    startup_restore = FALSE;
    if (!startup) {
        browse_notes();
        if (!notes && !new_note()) {
            report_error(NULL, L"The first note could not be created.");
        }
    }
    while ((result = GetMessageW(&message, NULL, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (app_watcher) {
        watcher_destroy(app_watcher);
        app_watcher = NULL;
    }
    if (app_icon) DestroyIcon(app_icon);
    store_free(&app_store);
    CloseHandle(mutex);
    return result < 0 ? 1 : 0;
}
