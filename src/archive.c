/* Native, virtual unified Note Explorer across default, cloud routes, and local routes. */
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <wchar.h>
#include <wctype.h>

#include "archive.h"
#include "colors.h"
#include "tags.h"
#include "search.h"
#include "calendar.h"
#include "core/md_doc.h"
#include "core/md_format.h"

#define ARCHIVE_CLASS L"Jotilla.Archive"
#define DELETE_NOTES 1
#define ARCHIVE_REFRESH (WM_APP + 1)
#define ARCHIVE_SEARCH_DONE (WM_APP + 2)
#define SEARCH_TIMER 1

#define DATE_TREE 1
#define NOTES_LIST 2
#define SEARCH_EDIT 3
#define CLEAR_BUTTON 4
#define TAG_TREE 6
#define TAG_BUTTON 7
#define DATE_BUTTON 8
#define SETTINGS_BUTTON 9
#define CALENDAR_BUTTON 10
#define CALENDAR_VIEW 11
#define FOLDER_BUTTON 12
#define FOLDER_TREE 13

#define ARCHIVE_PAPER     RGB(244, 238, 226)
#define ARCHIVE_SIDEBAR   RGB(235, 226, 209)
#define ARCHIVE_INK       RGB(58, 52, 43)
#define ARCHIVE_SELECTION RGB(211, 194, 162)

enum { SIDEBAR_DATES = 0, SIDEBAR_TAGS = 1, SIDEBAR_FOLDERS = 2 };

static const wchar_t *MONTH_NAMES[] = {
    L"January", L"February", L"March", L"April", L"May", L"June",
    L"July", L"August", L"September", L"October", L"November", L"December"
};

typedef struct ArchiveEntry {
    wchar_t id[STORE_ID_CAP];
    wchar_t path[STORE_PATH_CAP];
    wchar_t folder_key[STORE_PATH_CAP];
    CfgRouteOrigin route_origin;
    wchar_t *title;
    wchar_t *preview;
    wchar_t *tags;
    unsigned date;
    unsigned scheduled;
    UINT state;
    COLORREF paper, ink, bar_ink;
    BOOL loaded;
} ArchiveEntry;

typedef struct ArchiveFolderNode {
    wchar_t folder_key[STORE_PATH_CAP];
    wchar_t display_name[STORE_PATH_CAP];
    wchar_t full_path[STORE_PATH_CAP];
    CfgRouteOrigin origin;
    unsigned count;
} ArchiveFolderNode;

typedef struct Archive {
    HWND window;
    HWND tree, tag_tree, folder_tree;
    HWND date_button, tag_button, folder_button;
    HWND list, search, clear, settings_button;
    HWND calendar, calendar_button;
    HFONT font, bold, small_font;
    HBRUSH background, sidebar;
    HIMAGELIST tiles;

    Store *store;
    ArchiveActions actions;

    ArchiveEntry *entries;
    int count;

    int *candidates;
    int candidate_count;
    int visible;

    int sidebar_mode;
    unsigned date_filter;
    wchar_t tag_filter[TAG_NAME_CAP];
    wchar_t folder_filter[STORE_PATH_CAP];

    TagCatalog catalog;
    unsigned untagged_count;
    ArchiveFolderNode *folder_nodes;
    int folder_node_count;

    SearchWorker *worker;
    SearchResult *results;
    int dpi;

    int *day_entries, day_capacity, day_offsets[367];
    POINT note_scroll;
    BOOL calendar_view;
    BOOL rebuilding, refresh_pending, searching;
} Archive;

static HWND archive_window;

static void schedule_search(Archive *archive);
static BOOL refresh_archive(Archive *archive, BOOL save_first, BOOL reload_disk);
static void open_archive_item(Archive *archive, int row);
static void set_sidebar_mode(Archive *archive, int mode);
static void calendar_update(Archive *archive);
static void calendar_mode(Archive *archive, BOOL enabled);
static void load_preview(ArchiveEntry *entry);
static LRESULT CALLBACK archive_input_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                           UINT_PTR subclass, DWORD_PTR data);

static int row_entry_index(const Archive *archive, int row) {
    if (archive->results) return archive->results->hits[row].index;
    return archive->candidates ? archive->candidates[row] : row;
}

static int archive_scaled(const Archive *archive, int value) {
    return MulDiv(value, archive->dpi, 96);
}

static void free_entries(ArchiveEntry *entries, int count) {
    int i;
    for (i = 0; i < count; ++i) {
        free(entries[i].title); entries[i].title = NULL;
        free(entries[i].preview); entries[i].preview = NULL;
        free(entries[i].tags); entries[i].tags = NULL;
    }
    free(entries);
}

static void remember_selection(Archive *archive) {
    int i;
    if (archive->calendar_view) return;
    for (i = 0; i < archive->count; ++i) archive->entries[i].state = 0;
    for (i = ListView_GetNextItem(archive->list, -1, LVNI_SELECTED); i >= 0;
         i = ListView_GetNextItem(archive->list, i, LVNI_SELECTED)) {
        int idx = row_entry_index(archive, i);
        if (idx >= 0 && idx < archive->count) archive->entries[idx].state = LVIS_SELECTED;
    }
    i = ListView_GetNextItem(archive->list, -1, LVNI_FOCUSED);
    if (i >= 0) {
        int idx = row_entry_index(archive, i);
        if (idx >= 0 && idx < archive->count) archive->entries[idx].state |= LVIS_FOCUSED;
    }
}

static void discard_results(Archive *archive) {
    search_result_free(archive->results);
    archive->results = NULL;
}

static ArchiveEntry *find_entry(Archive *archive, const wchar_t *id) {
    int i;
    for (i = 0; i < archive->count; ++i) {
        if (wcscmp(archive->entries[i].id, id) == 0) return &archive->entries[i];
    }
    return NULL;
}

static void calendar_update(Archive *archive) {
    unsigned counts[366] = {0};
    int positions[366], i, year;
    if (!archive->calendar_view || !archive->calendar) return;
    calendar_list_close(archive->window);
    memset(archive->day_offsets, 0, sizeof(archive->day_offsets));
    if (archive->day_capacity < archive->count) {
        int *entries = (int *)realloc(archive->day_entries, (size_t)max(1, archive->count) * sizeof(int));
        if (!entries) { calendar_counts(archive->calendar, counts); return; }
        archive->day_entries = entries;
        archive->day_capacity = max(1, archive->count);
    }
    year = calendar_year(archive->calendar);
    for (i = 0; i < archive->visible; ++i) {
        unsigned date = archive->entries[row_entry_index(archive, i)].scheduled;
        if ((int)(date / 10000) == year) ++counts[date_ordinal(date)];
    }
    archive->day_offsets[0] = 0;
    for (i = 0; i < 366; ++i) {
        positions[i] = archive->day_offsets[i];
        archive->day_offsets[i + 1] = positions[i] + (int)counts[i];
    }
    for (i = 0; i < archive->visible; ++i) {
        int index = row_entry_index(archive, i);
        unsigned date = archive->entries[index].scheduled;
        if ((int)(date / 10000) == year) {
            int ord = date_ordinal(date);
            int pos = positions[ord];
            if (pos >= 0 && pos < archive->day_capacity) {
                archive->day_entries[pos] = index;
                positions[ord] = pos + 1;
            }
        }
    }
    calendar_counts(archive->calendar, counts);
}

static void calendar_open_day(Archive *archive, unsigned date) {
    int day = date_ordinal(date), first, count, i;
    CalendarItem *items;
    RECT rect;
    POINT anchor;
    if (day < 0 || date / 10000 != (unsigned)calendar_year(archive->calendar)) return;
    first = archive->day_offsets[day];
    count = archive->day_offsets[day + 1] - first;
    if (!count) return;
    if (count == 1) {
        if (!archive->actions.open(archive->entries[archive->day_entries[first]].id)) {
            MessageBoxW(archive->window, L"This note could not be opened.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        }
        return;
    }
    items = (CalendarItem *)calloc((size_t)count, sizeof(*items));
    if (!items) return;
    for (i = 0; i < count; ++i) {
        ArchiveEntry *entry = &archive->entries[archive->day_entries[first + i]];
        const wchar_t *title;
        if (!entry->loaded) load_preview(entry);
        title = (entry->title && *entry->title) ? entry->title : (entry->preview ? entry->preview : L"Untitled");
        while (iswspace(*title)) ++title;
        if (!*title) title = L"Untitled";
        wcscpy_s(items[i].id, 80, entry->id);
        wcsncpy_s(items[i].title, 256, title, min(wcscspn(title, L"\r\n"), 255));
        items[i].paper = palette_bar(entry->paper);
        items[i].ink = entry->bar_ink;
    }
    calendar_day_rect(archive->calendar, date, &rect);
    anchor.x = rect.left;
    anchor.y = rect.bottom;
    ClientToScreen(archive->calendar, &anchor);
    if (!calendar_list(archive->window, anchor, date, items, count, archive->actions.open)) {
        MessageBoxW(archive->window, L"The day's notes could not be displayed.", L"Jotilla MD", MB_OK | MB_ICONERROR);
    }
}

static BOOL build_entries_from_store(Archive *archive, ArchiveEntry **out_entries, int *out_count) {
    Store *store = archive->store;
    ArchiveEntry *entries = NULL;
    size_t i;
    *out_entries = NULL;
    *out_count = 0;
    if (!store || !store->record_count) return TRUE;
    entries = (ArchiveEntry *)calloc(store->record_count, sizeof(*entries));
    if (!entries) return FALSE;
    for (i = 0; i < store->record_count; ++i) {
        const StoreRecord *rec = &store->records[i];
        ArchiveEntry *e = &entries[i];
        int pal = (rec->palette >= 0 && rec->palette < PALETTE_COUNT) ? rec->palette : 0;
        int col = (rec->color >= 0 && rec->color < PALETTE_SIZES[pal]) ? rec->color : 0;
        wcscpy_s(e->id, STORE_ID_CAP, rec->id);
        store_record_path(store, rec, e->path);
        wcscpy_s(e->folder_key, STORE_PATH_CAP, rec->folder_key);
        e->route_origin = rec->route_origin;
        if (rec->display_title && rec->display_title[0]) e->title = _wcsdup(rec->display_title);
        else if (rec->title && rec->title[0]) e->title = _wcsdup(rec->title);
        if (rec->tags && rec->tags[0]) e->tags = _wcsdup(rec->tags);
        e->date = rec->created_day;
        e->scheduled = rec->calendar_date;
        e->paper = PALETTES[pal][col];
        e->ink = palette_ink(pal, col);
        e->bar_ink = palette_bar_ink(pal, col);
    }
    *out_entries = entries;
    *out_count = (int)store->record_count;
    return TRUE;
}

static BOOL matches_date_filter(unsigned entry_date, unsigned filter) {
    unsigned last = filter;
    if (!filter) return TRUE;
    if (!(filter % 10000)) last += 1231;
    else if (!(filter % 100)) last += 31;
    return entry_date >= filter && entry_date <= last;
}

static void apply_sidebar_filter(Archive *archive) {
    int i, count = 0;
    if (archive->worker) search_cancel(archive->worker);
    discard_results(archive);
    free(archive->candidates);
    archive->candidates = NULL;
    archive->candidate_count = 0;

    if (archive->count > 0) {
        archive->candidates = (int *)malloc((size_t)archive->count * sizeof(int));
        if (archive->candidates) {
            for (i = 0; i < archive->count; ++i) {
                const ArchiveEntry *e = &archive->entries[i];
                if (!archive->calendar_view) {
                    if (archive->sidebar_mode == SIDEBAR_DATES) {
                        if (!matches_date_filter(e->date, archive->date_filter)) continue;
                    } else if (archive->sidebar_mode == SIDEBAR_TAGS && archive->tag_filter[0]) {
                        if (wcscmp(archive->tag_filter, L"-#") == 0) {
                            if (e->tags && e->tags[0]) continue;
                        } else if (!e->tags || !tags_contains(e->tags, archive->tag_filter)) {
                            continue;
                        }
                    } else if (archive->sidebar_mode == SIDEBAR_FOLDERS && archive->folder_filter[0]) {
                        if (wcscmp(e->folder_key, archive->folder_filter) != 0) continue;
                    }
                }
                archive->candidates[count++] = i;
            }
        }
    }
    archive->candidate_count = count;
    archive->visible = count;
    ListView_SetItemState(archive->list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCountEx(archive->list, archive->visible, LVSICF_NOSCROLL);
    ListView_Arrange(archive->list, LVA_DEFAULT);
    InvalidateRect(archive->list, NULL, TRUE);
    schedule_search(archive);
}

static HTREEITEM tree_add(HWND tree, HTREEITEM parent, HTREEITEM after, const wchar_t *label, LPARAM param) {
    TVINSERTSTRUCTW ins = {0};
    ins.hParent = parent;
    ins.hInsertAfter = after;
    ins.item.mask = TVIF_TEXT | TVIF_PARAM;
    ins.item.pszText = (wchar_t *)label;
    ins.item.lParam = param;
    return TreeView_InsertItem(tree, &ins);
}

static LPARAM tree_param(HWND tree, HTREEITEM node) {
    TVITEMW item = {0};
    item.mask = TVIF_PARAM;
    item.hItem = node;
    TreeView_GetItem(tree, &item);
    return item.lParam;
}

static void sync_dates(Archive *archive, HTREEITEM parent, int first, int end,
                       unsigned unit, HTREEITEM *selected) {
    HTREEITEM node = TreeView_GetChild(archive->tree, parent), previous = TVI_FIRST;
    while (first < end) {
        unsigned date = archive->entries[first].date / unit * unit;
        int next = first + 1;
        wchar_t label[32];
        while (next < end && archive->entries[next].date / unit * unit == date) ++next;
        while (node && (unsigned)tree_param(archive->tree, node) > date) {
            HTREEITEM removed = node;
            node = TreeView_GetNextSibling(archive->tree, node);
            TreeView_DeleteItem(archive->tree, removed);
        }
        if (!node || (unsigned)tree_param(archive->tree, node) != date) {
            unsigned month = date / 100 % 100;
            swprintf_s(label, 32, unit == 10000 ? L"%04u" : L"%02u", unit == 10000 ? date / unit : date % 100);
            node = tree_add(archive->tree, parent, previous,
                            unit == 100 && month >= 1 && month <= 12 ? MONTH_NAMES[month - 1] : label, (LPARAM)date);
        }
        if (archive->date_filter && archive->date_filter >= date && archive->date_filter - date < unit) *selected = node;
        if (unit > 1) sync_dates(archive, node, first, next, unit / 100, selected);
        previous = node;
        node = TreeView_GetNextSibling(archive->tree, node);
        first = next;
    }
    while (node) {
        HTREEITEM removed = node;
        node = TreeView_GetNextSibling(archive->tree, node);
        TreeView_DeleteItem(archive->tree, removed);
    }
}

static void rebuild_tags_tree(Archive *archive) {
    wchar_t label[128];
    HTREEITEM root, selected, node;
    size_t i;
    int j;
    unsigned untagged = 0;

    tags_catalog_free(&archive->catalog);
    store_build_tag_catalog(archive->store, &archive->catalog);
    for (j = 0; j < archive->count; ++j) {
        if (!archive->entries[j].tags || !archive->entries[j].tags[0]) ++untagged;
    }
    archive->untagged_count = untagged;

    SendMessageW(archive->tag_tree, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(archive->tag_tree);
    swprintf_s(label, 128, L"All notes (%d)", archive->count);
    root = selected = tree_add(archive->tag_tree, TVI_ROOT, TVI_LAST, label, 0);

    swprintf_s(label, 128, L"Untagged (%u)", untagged);
    node = tree_add(archive->tag_tree, root, TVI_LAST, label, -1);
    if (wcscmp(archive->tag_filter, L"-#") == 0) selected = node;

    for (i = 0; i < archive->catalog.count; ++i) {
        swprintf_s(label, 128, L"#%s (%u)", archive->catalog.items[i].name, archive->catalog.items[i].uses);
        node = tree_add(archive->tag_tree, root, TVI_LAST, label, (LPARAM)(i + 1));
        if (wcscmp(archive->tag_filter, archive->catalog.items[i].name) == 0) selected = node;
    }
    if (selected == root) archive->tag_filter[0] = L'\0';
    TreeView_Expand(archive->tag_tree, root, TVE_EXPAND);
    TreeView_SelectItem(archive->tag_tree, selected);
    SendMessageW(archive->tag_tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(archive->tag_tree, NULL, TRUE);
}

static void rebuild_folders_tree(Archive *archive) {
    wchar_t label[STORE_PATH_CAP + 32];
    HTREEITEM root, selected, node;
    size_t i;
    int j;

    free(archive->folder_nodes);
    archive->folder_nodes = NULL;
    archive->folder_node_count = 0;

    if (archive->store && archive->store->folder_count > 0) {
        archive->folder_nodes = (ArchiveFolderNode *)calloc(archive->store->folder_count, sizeof(ArchiveFolderNode));
        if (archive->folder_nodes) {
            archive->folder_node_count = (int)archive->store->folder_count;
            for (i = 0; i < archive->store->folder_count; ++i) {
                const StoreFolder *sf = &archive->store->folders[i];
                ArchiveFolderNode *fn = &archive->folder_nodes[i];
                wcscpy_s(fn->folder_key, STORE_PATH_CAP, sf->folder_key);
                wcscpy_s(fn->display_name, STORE_PATH_CAP, sf->display_name);
                wcscpy_s(fn->full_path, STORE_PATH_CAP, sf->dir);
                fn->origin = sf->origin;
                for (j = 0; j < archive->count; ++j) {
                    if (wcscmp(archive->entries[j].folder_key, fn->folder_key) == 0) ++fn->count;
                }
            }
        }
    }

    SendMessageW(archive->folder_tree, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(archive->folder_tree);
    swprintf_s(label, ARRAYSIZE(label), L"All folders (%d)", archive->count);
    root = selected = tree_add(archive->folder_tree, TVI_ROOT, TVI_LAST, label, 0);
    for (j = 0; j < archive->folder_node_count; ++j) {
        const ArchiveFolderNode *fn = &archive->folder_nodes[j];
        const wchar_t *badge = (fn->origin == CFG_ORIGIN_SHARED) ? L"[Cloud] " :
                               (fn->origin == CFG_ORIGIN_LOCAL) ? L"[Local] " : L"";
        swprintf_s(label, ARRAYSIZE(label), L"%s%s (%u)", badge, fn->display_name, fn->count);
        node = tree_add(archive->folder_tree, root, TVI_LAST, label, (LPARAM)(j + 1));
        if (archive->folder_filter[0] && wcscmp(archive->folder_filter, fn->folder_key) == 0) selected = node;
    }
    if (selected == root) archive->folder_filter[0] = L'\0';
    TreeView_Expand(archive->folder_tree, root, TVE_EXPAND);
    TreeView_SelectItem(archive->folder_tree, selected);
    SendMessageW(archive->folder_tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(archive->folder_tree, NULL, TRUE);
}

static BOOL refresh_archive(Archive *archive, BOOL save_first, BOOL reload_disk) {
    ArchiveEntry *entries = NULL;
    int count = 0, i;
    HTREEITEM root = TreeView_GetRoot(archive->tree), selected;
    TVITEMW item = {0};
    wchar_t label[64];
    BOOL initial = (root == NULL);

    archive->refresh_pending = FALSE;
    archive->rebuilding = TRUE;
    if (save_first && archive->actions.save && !archive->actions.save()) {
        archive->rebuilding = FALSE;
        return FALSE;
    }
    if (reload_disk && archive->actions.reload_store && !archive->actions.reload_store()) {
        archive->rebuilding = FALSE;
        return FALSE;
    }
    if (!build_entries_from_store(archive, &entries, &count)) {
        archive->rebuilding = FALSE;
        return FALSE;
    }

    if (!archive->searching) remember_selection(archive);
    if (archive->worker) search_cancel(archive->worker);
    discard_results(archive);

    /* Preserve selection flags across refreshes */
    for (i = 0; i < count; ++i) {
        ArchiveEntry *prev = find_entry(archive, entries[i].id);
        if (prev) entries[i].state = prev->state;
    }

    SendMessageW(archive->tree, WM_SETREDRAW, FALSE, 0);
    free_entries(archive->entries, archive->count);
    archive->entries = entries;
    archive->count = count;

    swprintf_s(label, 64, L"All notes (%d)", count);
    if (!root) root = tree_add(archive->tree, TVI_ROOT, TVI_LAST, label, 0);
    else {
        item.mask = TVIF_TEXT; item.hItem = root; item.pszText = label;
        TreeView_SetItem(archive->tree, &item);
    }
    selected = root;
    sync_dates(archive, root, 0, count, 10000, &selected);
    if (initial) {
        HTREEITEM latest = TreeView_GetChild(archive->tree, root);
        TreeView_Expand(archive->tree, root, TVE_EXPAND);
        if (latest) {
            TreeView_Expand(archive->tree, latest, TVE_EXPAND);
            TreeView_Expand(archive->tree, TreeView_GetChild(archive->tree, latest), TVE_EXPAND);
        }
    }
    TreeView_SelectItem(archive->tree, selected);
    SendMessageW(archive->tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(archive->tree, NULL, TRUE);

    rebuild_tags_tree(archive);
    rebuild_folders_tree(archive);

    apply_sidebar_filter(archive);
    for (i = 0; i < archive->visible; ++i) {
        int idx = row_entry_index(archive, i);
        if (idx >= 0 && idx < archive->count && archive->entries[idx].state) {
            ListView_SetItemState(archive->list, i, archive->entries[idx].state, LVIS_SELECTED | LVIS_FOCUSED);
        }
    }
    archive->rebuilding = FALSE;
    return TRUE;
}

static void set_sidebar_mode(Archive *archive, int mode) {
    if (archive->sidebar_mode == mode) return;
    archive->sidebar_mode = mode;
    ShowWindow(archive->tree, (!archive->calendar_view && mode == SIDEBAR_DATES) ? SW_SHOW : SW_HIDE);
    ShowWindow(archive->tag_tree, (!archive->calendar_view && mode == SIDEBAR_TAGS) ? SW_SHOW : SW_HIDE);
    ShowWindow(archive->folder_tree, (!archive->calendar_view && mode == SIDEBAR_FOLDERS) ? SW_SHOW : SW_HIDE);
    InvalidateRect(archive->date_button, NULL, TRUE);
    InvalidateRect(archive->tag_button, NULL, TRUE);
    InvalidateRect(archive->folder_button, NULL, TRUE);
    apply_sidebar_filter(archive);
}

static void load_preview(ArchiveEntry *entry) {
    char *raw = NULL;
    size_t raw_len = 0;
    MdDoc doc;
    MdBlockList blocks;
    wchar_t *out = NULL;
    size_t out_cap = 0, out_len = 0, bi, si;

    entry->loaded = TRUE;
    free(entry->preview);
    entry->preview = NULL;

    if (!store_read_file(entry->path, &raw, &raw_len, 256 * 1024)) return;
    if (md_doc_parse(raw, raw_len, &doc) != MD_OK) { free(raw); return; }
    free(raw);

    if (md_format_parse(md_doc_body(&doc), doc.body_len, &blocks) == MD_OK) {
        out_cap = 512;
        out = (wchar_t *)calloc(out_cap, sizeof(wchar_t));
        for (bi = 0; out && bi < blocks.count && out_len < 420; ++bi) {
            const MdBlock *blk = &blocks.items[bi];
            wchar_t prefix[8] = L"";
            if (bi > 0) {
                if (out_len + 2 >= out_cap) break;
                out[out_len++] = L'\n';
            }
            if (blk->type == MD_BLOCK_CHECKBOX_UNCHECKED) wcscpy_s(prefix, 8, L"\x2610 ");
            else if (blk->type == MD_BLOCK_CHECKBOX_CHECKED) wcscpy_s(prefix, 8, L"\x2611 ");
            if (prefix[0]) {
                size_t pl = wcslen(prefix);
                if (out_len + pl + 1 < out_cap) {
                    wmemcpy(out + out_len, prefix, pl);
                    out_len += pl;
                }
            }
            for (si = 0; si < blk->span_count && out_len < 420; ++si) {
                wchar_t *w = NULL;
                size_t wl = 0;
                if (!blk->spans[si].len) continue;
                if (store_utf8_to_utf16(blk->spans[si].text, blk->spans[si].len, &w, &wl)) {
                    size_t take = min(wl, out_cap - 1 - out_len);
                    wmemcpy(out + out_len, w, take);
                    out_len += take;
                    free(w);
                }
            }
        }
        if (out) out[out_len] = L'\0';
        md_blocks_free(&blocks);
    }
    md_doc_free(&doc);
    entry->preview = out;
}

static void draw_excerpt(HDC dc, const wchar_t *text, RECT rect, int highlight, int length) {
    TEXTMETRICW metrics;
    COLORREF ink = GetTextColor(dc);
    int offset = 0, total = (int)wcslen(text), y = rect.top;
    GetTextMetricsW(dc, &metrics);
    while (offset < total && y + metrics.tmHeight <= rect.bottom) {
        int line = (int)wcscspn(text + offset, L"\r\n"), fit = 0, end, x = rect.left, part;
        SIZE size;
        GetTextExtentExPointW(dc, text + offset, line, rect.right - rect.left, &fit, NULL, &size);
        if (line && !fit) fit = 1;
        if (fit < line) {
            int space = fit;
            while (space > 0 && text[offset + space] != L' ') --space;
            if (space) fit = space;
        }
        if (fit && text[offset + fit - 1] >= 0xd800 && text[offset + fit - 1] <= 0xdbff) --fit;
        if (line && !fit) fit = min(2, line);
        end = offset + fit;
        part = offset;
        while (part < end) {
            BOOL marked = length > 0 && part >= highlight && part < highlight + length;
            int stop = marked ? min(end, highlight + length) : (length > 0 && part < highlight ? min(end, highlight) : end);
            SetBkColor(dc, RGB(228, 196, 109));
            SetBkMode(dc, marked ? OPAQUE : TRANSPARENT);
            SetTextColor(dc, marked ? RGB(0, 0, 0) : ink);
            ExtTextOutW(dc, x, y, ETO_CLIPPED, &rect, text + part, (UINT)(stop - part), NULL);
            SetBkMode(dc, TRANSPARENT);
            GetTextExtentPoint32W(dc, text + part, stop - part, &size);
            x += size.cx;
            part = stop;
        }
        offset = end;
        if (fit == line) {
            if (text[offset] == L'\r') ++offset;
            if (text[offset] == L'\n') ++offset;
        } else if (text[offset] == L' ') ++offset;
        y += metrics.tmHeight;
    }
    SetTextColor(dc, ink);
}

static LRESULT draw_preview(Archive *archive, NMLVCUSTOMDRAW *draw) {
    int row = (int)draw->nmcd.dwItemSpec;
    ArchiveEntry *entry;
    RECT card, bar, title, body, footer;
    HDC dc = draw->nmcd.hdc;
    HGDIOBJ previous;
    HBRUSH brush = (HBRUSH)GetStockObject(DC_BRUSH);
    const SearchHit *hit = NULL;

    if (row < 0 || row >= archive->visible) return CDRF_SKIPDEFAULT;
    entry = &archive->entries[row_entry_index(archive, row)];
    if (archive->results && row < archive->results->count) hit = &archive->results->hits[row];
    if (!entry->loaded) load_preview(entry);

    ListView_GetItemRect(archive->list, row, &card, LVIR_ICON);
    InflateRect(&card, -archive_scaled(archive, 4), -archive_scaled(archive, 4));
    SetDCBrushColor(dc, entry->paper);
    FillRect(dc, &card, brush);

    bar = card;
    bar.bottom = bar.top + archive_scaled(archive, 28);
    SetDCBrushColor(dc, palette_bar(entry->paper));
    FillRect(dc, &bar, brush);

    SetDCBrushColor(dc, RGB(GetRValue(entry->paper) * 85 / 100,
                            GetGValue(entry->paper) * 85 / 100,
                            GetBValue(entry->paper) * 85 / 100));
    FrameRect(dc, &card, brush);

    if (ListView_GetItemState(archive->list, row, LVIS_SELECTED)) {
        RECT border = card;
        SetDCBrushColor(dc, entry->ink);
        FrameRect(dc, &border, brush);
        InflateRect(&border, -1, -1);
        FrameRect(dc, &border, brush);
    }

    title = bar;
    InflateRect(&title, -archive_scaled(archive, 10), 0);
    if (entry->route_origin != CFG_ORIGIN_DEFAULT) {
        title.right -= archive_scaled(archive, 44);
    }
    body = card;
    InflateRect(&body, -archive_scaled(archive, 10), -archive_scaled(archive, 8));
    body.top = bar.bottom + archive_scaled(archive, 6);
    footer = body;
    footer.top = footer.bottom - archive_scaled(archive, 20);
    if (entry->tags && entry->tags[0]) body.bottom = footer.top - archive_scaled(archive, 6);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, entry->bar_ink);
    previous = SelectObject(dc, archive->bold);
    if (entry->title && entry->title[0]) {
        DrawTextW(dc, entry->title, -1, &title, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    if (entry->route_origin != CFG_ORIGIN_DEFAULT) {
        RECT badge = bar;
        badge.left = bar.right - archive_scaled(archive, 48);
        badge.right -= archive_scaled(archive, 6);
        SelectObject(dc, archive->small_font);
        DrawTextW(dc, entry->route_origin == CFG_ORIGIN_SHARED ? L"Cloud" : L"Local", -1,
                  &badge, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
    }

    SelectObject(dc, archive->font);
    SetTextColor(dc, entry->ink);
    if (hit && hit->excerpt) {
        draw_excerpt(dc, hit->excerpt, body, hit->highlight, hit->highlight_length);
    } else {
        const wchar_t *text = entry->preview ? entry->preview : L"";
        DrawTextW(dc, text, -1, &body, DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    if (entry->tags && entry->tags[0]) {
        wchar_t label[TAGS_CAP + TAGS_MAX * 2], name[TAG_NAME_CAP];
        RECT marker = footer;
        const wchar_t *cursor = entry->tags;
        marker.right = marker.left + archive_scaled(archive, 2);
        marker.top += archive_scaled(archive, 3);
        marker.bottom -= archive_scaled(archive, 3);
        SetDCBrushColor(dc, entry->ink);
        FillRect(dc, &marker, brush);
        footer.left += archive_scaled(archive, 9);
        label[0] = L'\0';
        while (tags_next(&cursor, name)) {
            if (*label) wcscat_s(label, ARRAYSIZE(label), L"  ");
            wcscat_s(label, ARRAYSIZE(label), L"#");
            wcscat_s(label, ARRAYSIZE(label), name);
        }
        DrawTextW(dc, label, -1, &footer, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    SelectObject(dc, previous);
    return CDRF_SKIPDEFAULT;
}

static RECT search_bounds(const Archive *archive, const RECT *client) {
    int gap = archive_scaled(archive, 8);
    int sidebar_w = archive_scaled(archive, 206);
    int right_buttons = archive_scaled(archive, 166);
    RECT field = {
        archive->calendar_view ? gap : sidebar_w + gap * 2,
        gap,
        client->right - gap * 3 - right_buttons,
        gap + archive_scaled(archive, 34)
    };
    return field;
}

static void archive_layout(Archive *archive) {
    RECT rect, field;
    int gap = archive_scaled(archive, 8), tree_width = archive_scaled(archive, 206);
    int inset = archive_scaled(archive, 4), btn_w = (tree_width - inset * 4) / 3;
    int nav_top, height, settings_w = archive_scaled(archive, 130);

    GetClientRect(archive->window, &rect);
    field = search_bounds(archive, &rect);
    nav_top = field.bottom + gap;
    height = field.bottom - field.top;

    SetWindowPos(archive->date_button, NULL, gap + inset, gap + archive_scaled(archive, 3), btn_w, archive_scaled(archive, 28), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(archive->tag_button, NULL, gap + inset * 2 + btn_w, gap + archive_scaled(archive, 3), btn_w, archive_scaled(archive, 28), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(archive->folder_button, NULL, gap + inset * 3 + btn_w * 2, gap + archive_scaled(archive, 3), tree_width - inset * 4 - btn_w * 2, archive_scaled(archive, 28), SWP_NOZORDER | SWP_NOACTIVATE);

    SetWindowPos(archive->tree, NULL, gap, nav_top, tree_width, max(1, rect.bottom - nav_top - gap), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(archive->tag_tree, NULL, gap, nav_top, tree_width, max(1, rect.bottom - nav_top - gap), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(archive->folder_tree, NULL, gap, nav_top, tree_width, max(1, rect.bottom - nav_top - gap), SWP_NOZORDER | SWP_NOACTIVATE);

    SetWindowPos(archive->search, NULL, field.left + archive_scaled(archive, 30), gap + archive_scaled(archive, 8),
                 max(1, field.right - field.left - archive_scaled(archive, 68)), archive_scaled(archive, 22), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(archive->clear, NULL, field.right - height + 2, gap + 2, height - 4, height - 4, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(archive->settings_button, NULL, field.right + gap, gap, settings_w, height, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(archive->calendar_button, NULL, field.right + gap * 2 + settings_w, gap, height, height, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(archive->list, NULL, field.left, nav_top, max(1, rect.right - field.left - gap), max(1, rect.bottom - nav_top - gap), SWP_NOZORDER | SWP_NOACTIVATE);
    if (archive->calendar) {
        SetWindowPos(archive->calendar, NULL, gap, nav_top, max(1, rect.right - gap * 2), max(1, rect.bottom - nav_top - gap), SWP_NOZORDER | SWP_NOACTIVATE);
    }

    rect.bottom = nav_top;
    RedrawWindow(archive->window, &rect, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    ListView_Arrange(archive->list, LVA_DEFAULT);
}

static void calendar_mode(Archive *archive, BOOL enabled) {
    if (archive->calendar_view == enabled) return;
    if (enabled && !archive->calendar) {
        archive->calendar = calendar_create(archive->window, CALENDAR_VIEW);
        if (!archive->calendar) {
            MessageBoxW(archive->window, L"The calendar could not be opened.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            return;
        }
        SetWindowSubclass(archive->calendar, archive_input_proc, 1, (DWORD_PTR)archive);
    }
    calendar_list_close(archive->window);
    if (enabled) {
        remember_selection(archive);
        ListView_GetOrigin(archive->list, &archive->note_scroll);
    }
    archive->calendar_view = enabled;
    ShowWindow(archive->list, enabled ? SW_HIDE : SW_SHOW);
    ShowWindow(archive->tree, (!enabled && archive->sidebar_mode == SIDEBAR_DATES) ? SW_SHOW : SW_HIDE);
    ShowWindow(archive->tag_tree, (!enabled && archive->sidebar_mode == SIDEBAR_TAGS) ? SW_SHOW : SW_HIDE);
    ShowWindow(archive->folder_tree, (!enabled && archive->sidebar_mode == SIDEBAR_FOLDERS) ? SW_SHOW : SW_HIDE);
    ShowWindow(archive->date_button, enabled ? SW_HIDE : SW_SHOW);
    ShowWindow(archive->tag_button, enabled ? SW_HIDE : SW_SHOW);
    ShowWindow(archive->folder_button, enabled ? SW_HIDE : SW_SHOW);
    if (archive->calendar) ShowWindow(archive->calendar, enabled ? SW_SHOW : SW_HIDE);
    apply_sidebar_filter(archive);
    archive_layout(archive);
    if (!enabled) {
        int i;
        for (i = 0; i < archive->visible; ++i) {
            UINT state = archive->entries[row_entry_index(archive, i)].state;
            if (state) ListView_SetItemState(archive->list, i, state, LVIS_SELECTED | LVIS_FOCUSED);
        }
        ListView_Scroll(archive->list, archive->note_scroll.x, archive->note_scroll.y);
    }
    SetWindowTextW(archive->calendar_button, enabled ? L"Show notes" : L"Show calendar");
    InvalidateRect(archive->window, NULL, TRUE);
    SetFocus(enabled ? archive->calendar : archive->list);
}

static void archive_fonts(Archive *archive) {
    HFONT old_font = archive->font, old_bold = archive->bold, old_small = archive->small_font;
    archive->dpi = (int)GetDpiForWindow(archive->window);
    if (!archive->dpi) archive->dpi = 96;
    archive->font = CreateFontW(-MulDiv(10, archive->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                FIXED_PITCH | FF_MODERN, L"Consolas");
    archive->bold = CreateFontW(-MulDiv(11, archive->dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                FIXED_PITCH | FF_MODERN, L"Consolas");
    archive->small_font = CreateFontW(-MulDiv(8, archive->dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    SendMessageW(archive->tree, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->tag_tree, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->folder_tree, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->date_button, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->tag_button, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->folder_button, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->list, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->search, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->clear, WM_SETFONT, (WPARAM)archive->font, TRUE);
    SendMessageW(archive->settings_button, WM_SETFONT, (WPARAM)archive->font, TRUE);

    if (!archive->tiles) {
        archive->tiles = ImageList_Create(archive_scaled(archive, 224), archive_scaled(archive, 174), ILC_COLOR32, 1, 1);
    } else {
        ImageList_SetIconSize(archive->tiles, archive_scaled(archive, 224), archive_scaled(archive, 174));
    }
    ImageList_SetImageCount(archive->tiles, 1);
    ListView_SetImageList(archive->list, archive->tiles, LVSIL_NORMAL);
    ListView_SetIconSpacing(archive->list, archive_scaled(archive, 240), archive_scaled(archive, 198));
    if (old_font) DeleteObject(old_font);
    if (old_bold) DeleteObject(old_bold);
    if (old_small) DeleteObject(old_small);
}

static void open_archive_item(Archive *archive, int row) {
    if (row >= 0 && row < archive->visible) {
        int idx = row_entry_index(archive, row);
        if (!archive->actions.open(archive->entries[idx].id)) {
            MessageBoxW(archive->window, L"This note could not be opened.", L"Jotilla MD", MB_OK | MB_ICONERROR);
        }
    }
}

static void delete_archive_selection(Archive *archive) {
    int row = -1, count = (int)ListView_GetSelectedCount(archive->list), failures = 0;
    wchar_t message[128];
    if (!count) return;
    swprintf_s(message, 128, L"Delete %d selected note%s from the archive?", count, count == 1 ? L"" : L"s");
    if (MessageBoxW(archive->window, message, L"Jotilla MD", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
    while ((row = ListView_GetNextItem(archive->list, row, LVNI_SELECTED)) >= 0) {
        int idx = row_entry_index(archive, row);
        if (!archive->actions.remove(archive->entries[idx].id)) ++failures;
    }
    if (!refresh_archive(archive, FALSE, FALSE) || failures) {
        MessageBoxW(archive->window, L"Some notes could not be deleted. Check that their files are writable.",
                    L"Jotilla MD", MB_OK | MB_ICONERROR);
    }
}

static void archive_context_menu(Archive *archive, POINT point) {
    HMENU menu;
    UINT command;
    if (!ListView_GetSelectedCount(archive->list)) return;
    menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, DELETE_NOTES, L"Delete from archive");
    command = (UINT)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, archive->window, NULL);
    DestroyMenu(menu);
    if (command == DELETE_NOTES) delete_archive_selection(archive);
}

static void search_status(Archive *archive) {
    wchar_t label[192];
    if (archive->searching) wcscpy_s(label, 192, L"Notes archive - Searching");
    else if (archive->results && archive->results->error)
        swprintf_s(label, 192, L"Notes archive - %s", archive->results->error);
    else if (archive->results && archive->results->unreadable)
        swprintf_s(label, 192, L"Notes archive - %d unreadable; F5 to retry", archive->results->unreadable);
    else wcscpy_s(label, 192, archive->calendar_view
        ? (GetWindowTextLengthW(archive->search) ? L"Calendar - Filtered notes" : L"Calendar")
        : L"Notes archive");
    SetWindowTextW(archive->window, label);
}

static void schedule_search(Archive *archive) {
    wchar_t query[SEARCH_CAP], *text = query;
    KillTimer(archive->window, SEARCH_TIMER);
    if (archive->worker) search_cancel(archive->worker);
    discard_results(archive);
    GetWindowTextW(archive->search, query, SEARCH_CAP);
    while (iswspace(*text)) ++text;
    archive->searching = (*text != 0);
    archive->visible = archive->searching ? 0 : archive->candidate_count;
    ListView_SetItemCountEx(archive->list, archive->visible, LVSICF_NOSCROLL);
    InvalidateRect(archive->list, NULL, TRUE);
    if (archive->searching) SetTimer(archive->window, SEARCH_TIMER, 150, NULL);
    search_status(archive);
    calendar_update(archive);
}

static void start_search(Archive *archive) {
    SearchItem *items = NULL;
    wchar_t query[SEARCH_CAP];
    int i;
    BOOL ok = FALSE;
    KillTimer(archive->window, SEARCH_TIMER);
    GetWindowTextW(archive->search, query, SEARCH_CAP);
    if (!archive->worker) archive->worker = search_create(archive->window, ARCHIVE_SEARCH_DONE);
    if (archive->candidate_count > 0) {
        items = (SearchItem *)calloc((size_t)archive->candidate_count, sizeof(*items));
    }
    if (archive->worker && (!archive->candidate_count || items)) {
        for (i = 0; i < archive->candidate_count; ++i) {
            int idx = archive->candidates[i];
            items[i].index = idx;
            wcscpy_s(items[i].path, ARRAYSIZE(items[i].path), archive->entries[idx].path);
            if (archive->entries[idx].tags) {
                wcscpy_s(items[i].tags, TAGS_CAP, archive->entries[idx].tags);
            }
        }
        ok = search_submit_filtered(archive->worker, query, L"", items, archive->candidate_count);
    }
    free(items);
    if (!ok) {
        archive->searching = FALSE;
        SetWindowTextW(archive->window, L"Notes archive - Search could not start. Press F5 to retry.");
    }
}

static void finish_search(Archive *archive) {
    SearchResult *result = search_take(archive->worker);
    int i;
    if (!result) return;
    discard_results(archive);
    archive->results = result;
    archive->searching = FALSE;
    archive->visible = archive->results->count;
    ListView_SetItemCountEx(archive->list, archive->visible, LVSICF_NOSCROLL);
    ListView_SetItemState(archive->list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    for (i = 0; i < archive->visible; ++i) {
        UINT state = archive->entries[row_entry_index(archive, i)].state;
        if (state) ListView_SetItemState(archive->list, i, state, LVIS_SELECTED | LVIS_FOCUSED);
    }
    ListView_Arrange(archive->list, LVA_DEFAULT);
    InvalidateRect(archive->list, NULL, TRUE);
    search_status(archive);
    calendar_update(archive);
}

static LRESULT CALLBACK archive_input_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                           UINT_PTR subclass, DWORD_PTR data) {
    Archive *archive = (Archive *)data;
    (void)subclass;
    if (message == WM_KEYDOWN) {
        if (wparam == 'N' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 && GetKeyState(VK_SHIFT) >= 0) {
            if (archive->actions.create_note) archive->actions.create_note();
            return 0;
        }
        if (wparam == VK_OEM_COMMA && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 && GetKeyState(VK_SHIFT) >= 0) {
            if (archive->actions.settings) archive->actions.settings(archive->window);
            return 0;
        }
        if (wparam == 'F' && GetKeyState(VK_CONTROL) < 0) {
            SetFocus(archive->search);
            SendMessageW(archive->search, EM_SETSEL, 0, -1);
            return 0;
        }
        if (wparam == VK_ESCAPE) {
            if (GetWindowTextLengthW(archive->search)) SetWindowTextW(archive->search, L"");
            SetFocus(archive->calendar_view ? archive->calendar : archive->list);
            return 0;
        }
        if (wparam == VK_F5) {
            if (!refresh_archive(archive, TRUE, TRUE)) {
                SetWindowTextW(archive->window, L"Notes archive - Refresh failed. Press F5 to retry.");
            }
            return 0;
        }
        if (window == archive->search && (wparam == VK_RETURN || wparam == VK_DOWN)) {
            if (archive->calendar_view) { SetFocus(archive->calendar); return 0; }
            if (archive->visible) {
                if (wparam == VK_RETURN) open_archive_item(archive, 0);
                else {
                    SetFocus(archive->list);
                    ListView_SetItemState(archive->list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                }
            }
            return 0;
        }
    }
    if (message == WM_CHAR && (wparam == L'\r' || wparam == 27 ||
        (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 &&
         (wparam == 6 || wparam == 14 || wparam == L',')))) return 0;
    return DefSubclassProc(window, message, wparam, lparam);
}

static BOOL click_tag(Archive *archive, const NMITEMACTIVATE *click) {
    ArchiveEntry *entry;
    RECT card;
    HDC dc;
    HGDIOBJ font;
    const wchar_t *cursor;
    wchar_t name[TAG_NAME_CAP], label[TAG_NAME_CAP + 5];
    int left;
    if (click->iItem < 0 || click->iItem >= archive->visible) return FALSE;
    entry = &archive->entries[row_entry_index(archive, click->iItem)];
    if (!entry->tags || !entry->tags[0]) return FALSE;
    ListView_GetItemRect(archive->list, click->iItem, &card, LVIR_ICON);
    if (click->ptAction.y < card.bottom - archive_scaled(archive, 32) ||
        click->ptAction.y >= card.bottom - archive_scaled(archive, 10) ||
        click->ptAction.x >= card.right - archive_scaled(archive, 14)) return FALSE;
    left = card.left + archive_scaled(archive, 23);
    dc = GetDC(archive->list);
    font = SelectObject(dc, archive->font);
    cursor = entry->tags;
    while (tags_next(&cursor, name)) {
        SIZE size;
        swprintf_s(label, ARRAYSIZE(label), L"#%s  ", name);
        GetTextExtentPoint32W(dc, label, (int)wcslen(label), &size);
        if (click->ptAction.x >= left && click->ptAction.x < left + size.cx) {
            HTREEITEM node;
            SelectObject(dc, font);
            ReleaseDC(archive->list, dc);
            set_sidebar_mode(archive, SIDEBAR_TAGS);
            for (node = TreeView_GetChild(archive->tag_tree, TreeView_GetRoot(archive->tag_tree)); node;
                 node = TreeView_GetNextSibling(archive->tag_tree, node)) {
                LPARAM p = tree_param(archive->tag_tree, node);
                if (p > 0 && (size_t)p <= archive->catalog.count &&
                    wcscmp(archive->catalog.items[p - 1].name, name) == 0) {
                    TreeView_SelectItem(archive->tag_tree, node);
                    break;
                }
            }
            return TRUE;
        }
        left += size.cx;
    }
    SelectObject(dc, font);
    ReleaseDC(archive->list, dc);
    return FALSE;
}

static LRESULT CALLBACK archive_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    Archive *archive = (Archive *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (message == WM_NCCREATE) {
        archive = (Archive *)((CREATESTRUCTW *)lparam)->lpCreateParams;
        archive->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)archive);
    }
    if (!archive) return DefWindowProcW(window, message, wparam, lparam);
    switch (message) {
    case WM_CREATE: {
        HINSTANCE app = GetModuleHandleW(NULL);
        COLORREF caption = ARCHIVE_PAPER, ink = ARCHIVE_INK;
        HWND controls[10];
        HWND trees[3];
        int i;

        archive->background = CreateSolidBrush(ARCHIVE_PAPER);
        archive->sidebar = CreateSolidBrush(ARCHIVE_SIDEBAR);
        if (!archive->background || !archive->sidebar) return -1;
        DwmSetWindowAttribute(window, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
        DwmSetWindowAttribute(window, DWMWA_TEXT_COLOR, &ink, sizeof(ink));

        archive->tree = CreateWindowExW(0, WC_TREEVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
            TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)DATE_TREE, app, NULL);
        archive->tag_tree = CreateWindowExW(0, WC_TREEVIEWW, L"", WS_CHILD | WS_TABSTOP | TVS_HASBUTTONS |
            TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_NOHSCROLL,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)TAG_TREE, app, NULL);
        archive->folder_tree = CreateWindowExW(0, WC_TREEVIEWW, L"", WS_CHILD | WS_TABSTOP | TVS_HASBUTTONS |
            TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_INFOTIP,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)FOLDER_TREE, app, NULL);
        archive->list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
            LVS_ICON | LVS_OWNERDATA | LVS_AUTOARRANGE | LVS_NOLABELWRAP | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)NOTES_LIST, app, NULL);
        archive->search = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)SEARCH_EDIT, app, NULL);
        archive->clear = CreateWindowExW(0, L"BUTTON", L"Clear search", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)CLEAR_BUTTON, app, NULL);
        archive->date_button = CreateWindowExW(0, L"BUTTON", L"Dates", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)DATE_BUTTON, app, NULL);
        archive->tag_button = CreateWindowExW(0, L"BUTTON", L"Tags", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)TAG_BUTTON, app, NULL);
        archive->folder_button = CreateWindowExW(0, L"BUTTON", L"Folders", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)FOLDER_BUTTON, app, NULL);
        archive->settings_button = CreateWindowExW(0, L"BUTTON", L"Sync & Folders", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)SETTINGS_BUTTON, app, NULL);
        archive->calendar_button = CreateWindowExW(0, L"BUTTON", L"Show calendar", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)CALENDAR_BUTTON, app, NULL);

        if (!archive->tree || !archive->tag_tree || !archive->folder_tree || !archive->list ||
            !archive->search || !archive->clear || !archive->date_button || !archive->tag_button ||
            !archive->folder_button || !archive->settings_button || !archive->calendar_button) return -1;

        SendMessageW(archive->search, EM_SETLIMITTEXT, SEARCH_CAP - 1, 0);
        SendMessageW(archive->search, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search notes, #tags, \"phrases\", -#");

        controls[0] = archive->search; controls[1] = archive->clear; controls[2] = archive->tree;
        controls[3] = archive->tag_tree; controls[4] = archive->folder_tree; controls[5] = archive->list;
        controls[6] = archive->date_button; controls[7] = archive->tag_button;
        controls[8] = archive->folder_button; controls[9] = archive->settings_button;
        for (i = 0; i < 10; ++i) SetWindowSubclass(controls[i], archive_input_proc, 1, (DWORD_PTR)archive);
        SetWindowSubclass(archive->calendar_button, archive_input_proc, 1, (DWORD_PTR)archive);

        trees[0] = archive->tree; trees[1] = archive->tag_tree; trees[2] = archive->folder_tree;
        for (i = 0; i < 3; ++i) {
            SetWindowTheme(trees[i], L"", L"");
            TreeView_SetBkColor(trees[i], ARCHIVE_SIDEBAR);
            TreeView_SetTextColor(trees[i], ARCHIVE_INK);
            TreeView_SetLineColor(trees[i], RGB(190, 177, 151));
        }

        ListView_SetBkColor(archive->list, ARCHIVE_PAPER);
        ListView_SetTextBkColor(archive->list, ARCHIVE_PAPER);
        ListView_SetTextColor(archive->list, ARCHIVE_INK);
        ListView_SetExtendedListViewStyle(archive->list, LVS_EX_DOUBLEBUFFER);
        archive_fonts(archive);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT rect;
        GetClientRect(window, &rect);
        FillRect((HDC)wparam, &rect, archive->background);
        rect.left = rect.top = archive_scaled(archive, 8);
        rect.right = rect.left + archive_scaled(archive, 206);
        rect.bottom -= rect.top;
        if (!archive->calendar_view) FillRect((HDC)wparam, &rect, archive->sidebar);
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint;
        RECT rect, field;
        HDC dc = BeginPaint(window, &paint);
        int gap = archive_scaled(archive, 8), left;
        HGDIOBJ pen = SelectObject(dc, GetStockObject(DC_PEN));
        HGDIOBJ brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        GetClientRect(window, &rect);
        field = search_bounds(archive, &rect);
        left = field.left;
        SetDCPenColor(dc, RGB(190, 177, 151));
        Rectangle(dc, field.left, field.top, field.right, field.bottom);
        SetDCPenColor(dc, ARCHIVE_INK);
        Ellipse(dc, left + archive_scaled(archive, 9), gap + archive_scaled(archive, 10),
                left + archive_scaled(archive, 19), gap + archive_scaled(archive, 20));
        MoveToEx(dc, left + archive_scaled(archive, 18), gap + archive_scaled(archive, 19), NULL);
        LineTo(dc, left + archive_scaled(archive, 23), gap + archive_scaled(archive, 24));
        SelectObject(dc, brush);
        SelectObject(dc, pen);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *draw = (DRAWITEMSTRUCT *)lparam;
        RECT rect = draw->rcItem;
        BOOL is_mode = (draw->CtlID == DATE_BUTTON || draw->CtlID == TAG_BUTTON || draw->CtlID == FOLDER_BUTTON);
        BOOL is_cal = (draw->CtlID == CALENDAR_BUTTON);
        BOOL is_top = (draw->CtlID == SETTINGS_BUTTON || is_cal);
        BOOL active = is_cal ? archive->calendar_view :
                      (draw->CtlID == DATE_BUTTON && archive->sidebar_mode == SIDEBAR_DATES) ||
                      (draw->CtlID == TAG_BUTTON && archive->sidebar_mode == SIDEBAR_TAGS) ||
                      (draw->CtlID == FOLDER_BUTTON && archive->sidebar_mode == SIDEBAR_FOLDERS);
        HGDIOBJ font = SelectObject(draw->hDC, active ? archive->bold : archive->font);
        const wchar_t *text = draw->CtlID == SETTINGS_BUTTON ? L"Sync & Folders" :
                              draw->CtlID == DATE_BUTTON ? L"Dates" :
                              draw->CtlID == TAG_BUTTON ? L"Tags" :
                              draw->CtlID == FOLDER_BUTTON ? L"Folders" : L"\x00D7";
        HBRUSH brush = (HBRUSH)GetStockObject(DC_BRUSH);
        SetDCBrushColor(draw->hDC, active || (draw->itemState & ODS_SELECTED) ? ARCHIVE_SELECTION :
                        (is_mode || is_top) ? ARCHIVE_SIDEBAR : ARCHIVE_PAPER);
        FillRect(draw->hDC, &rect, brush);
        if (is_mode || is_top) {
            SetDCBrushColor(draw->hDC, RGB(190, 177, 151));
            FrameRect(draw->hDC, &rect, brush);
        }
        SetTextColor(draw->hDC, ARCHIVE_INK);
        SetBkMode(draw->hDC, TRANSPARENT);
        if (is_cal) calendar_icon(draw->hDC, rect, ARCHIVE_INK, archive->calendar_view);
        else DrawTextW(draw->hDC, text, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (draw->itemState & ODS_FOCUS) { InflateRect(&rect, -3, -3); DrawFocusRect(draw->hDC, &rect); }
        SelectObject(draw->hDC, font);
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wparam, ARCHIVE_INK);
        SetBkColor((HDC)wparam, ARCHIVE_PAPER);
        return (LRESULT)archive->background;
    case WM_COMMAND:
        if (LOWORD(wparam) == CALENDAR_BUTTON) { calendar_mode(archive, !archive->calendar_view); return 0; }
        if (LOWORD(wparam) == SETTINGS_BUTTON && archive->actions.settings) {
            archive->actions.settings(window);
            return 0;
        }
        if (LOWORD(wparam) == DATE_BUTTON) { set_sidebar_mode(archive, SIDEBAR_DATES); return 0; }
        if (LOWORD(wparam) == TAG_BUTTON) { set_sidebar_mode(archive, SIDEBAR_TAGS); return 0; }
        if (LOWORD(wparam) == FOLDER_BUTTON) { set_sidebar_mode(archive, SIDEBAR_FOLDERS); return 0; }
        if (LOWORD(wparam) == SEARCH_EDIT && HIWORD(wparam) == EN_CHANGE) {
            if (!archive->searching) remember_selection(archive);
            schedule_search(archive);
            return 0;
        }
        if (LOWORD(wparam) == CLEAR_BUTTON) { SetWindowTextW(archive->search, L""); SetFocus(archive->search); return 0; }
        break;
    case WM_KEYDOWN:
        if (wparam == VK_F5) {
            if (!refresh_archive(archive, TRUE, TRUE)) SetWindowTextW(window, L"Refresh failed. Press F5 to retry.");
            return 0;
        }
        if (wparam == 'N' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 && GetKeyState(VK_SHIFT) >= 0) {
            if (archive->actions.create_note) archive->actions.create_note();
            return 0;
        }
        if (wparam == 'F' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
            SetFocus(archive->search);
            SendMessageW(archive->search, EM_SETSEL, 0, -1);
            return 0;
        }
        break;
    case WM_TIMER:
        if (wparam == SEARCH_TIMER) start_search(archive);
        return 0;
    case ARCHIVE_SEARCH_DONE:
        if (archive->worker) finish_search(archive);
        return 0;
    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED) ShowWindow(window, SW_HIDE);
        else archive_layout(archive);
        return 0;
    case ARCHIVE_REFRESH:
        if (archive->refresh_pending) refresh_archive(archive, FALSE, FALSE);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *info = (MINMAXINFO *)lparam;
        info->ptMinTrackSize.x = archive_scaled(archive, 620);
        info->ptMinTrackSize.y = archive_scaled(archive, 380);
        return 0;
    }
    case WM_DPICHANGED: {
        RECT *rect = (RECT *)lparam;
        archive_fonts(archive);
        SetWindowPos(window, NULL, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR *header = (NMHDR *)lparam;
        if (header->hwndFrom == archive->calendar) {
            if (header->code == CALENDAR_YEAR) calendar_update(archive);
            if (header->code == CALENDAR_DAY) calendar_open_day(archive, ((CalendarEvent *)lparam)->date);
            if (header->code == CALENDAR_LEAVE) SetFocus(((CalendarEvent *)lparam)->date ? archive->calendar_button : archive->search);
            return 0;
        }
        if (header->hwndFrom == archive->folder_tree && header->code == TVN_GETINFOTIPW) {
            NMTVGETINFOTIPW *tip = (NMTVGETINFOTIPW *)lparam;
            LPARAM p = tip->lParam;
            if (p > 0 && p <= archive->folder_node_count && tip->pszText && tip->cchTextMax > 0) {
                wcsncpy_s(tip->pszText, (size_t)tip->cchTextMax, archive->folder_nodes[p - 1].full_path,
                          (size_t)tip->cchTextMax - 1);
            }
            return 0;
        }
        if (header->hwndFrom == archive->tree || header->hwndFrom == archive->tag_tree || header->hwndFrom == archive->folder_tree) {
            if (header->code == TVN_SELCHANGEDW && !archive->rebuilding) {
                LPARAM value = ((NMTREEVIEWW *)header)->itemNew.lParam;
                if (header->hwndFrom == archive->tree) {
                    archive->date_filter = (unsigned)value;
                } else if (header->hwndFrom == archive->tag_tree) {
                    if (value == -1) wcscpy_s(archive->tag_filter, TAG_NAME_CAP, L"-#");
                    else if (value > 0 && (size_t)value <= archive->catalog.count)
                        wcscpy_s(archive->tag_filter, TAG_NAME_CAP, archive->catalog.items[value - 1].name);
                    else archive->tag_filter[0] = L'\0';
                } else if (header->hwndFrom == archive->folder_tree) {
                    if (value > 0 && value <= archive->folder_node_count)
                        wcscpy_s(archive->folder_filter, STORE_PATH_CAP, archive->folder_nodes[value - 1].folder_key);
                    else archive->folder_filter[0] = L'\0';
                }
                apply_sidebar_filter(archive);
            }
            if (header->code == NM_CUSTOMDRAW) {
                NMTVCUSTOMDRAW *draw = (NMTVCUSTOMDRAW *)header;
                if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    draw->clrText = ARCHIVE_INK;
                    draw->clrTextBk = ((HTREEITEM)draw->nmcd.dwItemSpec == TreeView_GetSelection(header->hwndFrom))
                        ? ARCHIVE_SELECTION : ARCHIVE_SIDEBAR;
                    draw->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
                    return CDRF_NEWFONT;
                }
            }
            return 0;
        }
        if (header->hwndFrom != archive->list) return 0;
        switch (header->code) {
        case NM_CUSTOMDRAW: {
            NMLVCUSTOMDRAW *draw = (NMLVCUSTOMDRAW *)header;
            if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return draw_preview(archive, draw);
            break;
        }
        case LVN_GETDISPINFOW: {
            NMLVDISPINFOW *info = (NMLVDISPINFOW *)header;
            if (info->item.mask & LVIF_IMAGE) info->item.iImage = 0;
            if ((info->item.mask & LVIF_TEXT) && info->item.iItem >= 0 && info->item.iItem < archive->visible) {
                ArchiveEntry *entry = &archive->entries[row_entry_index(archive, info->item.iItem)];
                const wchar_t *text;
                if (!entry->loaded) load_preview(entry);
                text = (entry->title && entry->title[0]) ? entry->title : (entry->preview ? entry->preview : L"Note");
                if (info->item.cchTextMax > 0) {
                    wcsncpy_s(info->item.pszText, (size_t)info->item.cchTextMax, text,
                              min(wcscspn(text, L"\r\n"), (size_t)info->item.cchTextMax - 1));
                }
            }
            return 0;
        }
        case LVN_GETEMPTYMARKUP:
            wcscpy_s(((NMLVEMPTYMARKUP *)header)->szMarkup, L_MAX_URL_LENGTH,
                     archive->searching ? L"Searching" :
                     archive->results && archive->results->error ? archive->results->error :
                     L"No matching notes");
            return TRUE;
        case NM_CLICK:
            if (GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0) {
                click_tag(archive, (NMITEMACTIVATE *)header);
            }
            return 0;
        case NM_DBLCLK: {
            const NMITEMACTIVATE *click = (const NMITEMACTIVATE *)header;
            if (click->iItem >= 0 && click->iItem < archive->visible &&
                !click_tag(archive, click)) {
                open_archive_item(archive, click->iItem);
            }
            return 0;
        }
        case NM_RCLICK: {
            POINT point;
            GetCursorPos(&point);
            archive_context_menu(archive, point);
            return 0;
        }
        case LVN_KEYDOWN: {
            WORD key = ((NMLVKEYDOWN *)header)->wVKey;
            if (key == VK_RETURN) open_archive_item(archive, ListView_GetNextItem(archive->list, -1, LVNI_FOCUSED));
            if (key == VK_DELETE) delete_archive_selection(archive);
            if (key == VK_F5 && !refresh_archive(archive, TRUE, TRUE))
                MessageBoxW(window, L"The archive could not be refreshed.", L"Jotilla MD", MB_OK | MB_ICONERROR);
            if (key == 'N' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 && GetKeyState(VK_SHIFT) >= 0) {
                if (archive->actions.create_note) archive->actions.create_note();
            }
            if (key == 'A' && GetKeyState(VK_CONTROL) < 0)
                ListView_SetItemState(archive->list, -1, LVIS_SELECTED, LVIS_SELECTED);
            return 0;
        }
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_NCDESTROY:
        calendar_list_close(window);
        free(archive->day_entries);
        free(archive->candidates);
        free(archive->folder_nodes);
        search_destroy(archive->worker);
        search_result_free(archive->results);
        if (archive->tiles) ImageList_Destroy(archive->tiles);
        if (archive->font) DeleteObject(archive->font);
        if (archive->bold) DeleteObject(archive->bold);
        if (archive->small_font) DeleteObject(archive->small_font);
        if (archive->background) DeleteObject(archive->background);
        if (archive->sidebar) DeleteObject(archive->sidebar);
        tags_catalog_free(&archive->catalog);
        free_entries(archive->entries, archive->count);
        archive_window = NULL;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        free(archive);
        return DefWindowProcW(window, message, wparam, lparam);
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

HWND archive_show(HWND owner, Store *store, const ArchiveActions *actions) {
    static ATOM window_class;
    Archive *archive;
    MONITORINFO monitor = {sizeof(monitor)};
    int dpi, width, height, x, y;
    if (archive_window && IsWindow(archive_window)) {
        archive = (Archive *)GetWindowLongPtrW(archive_window, GWLP_USERDATA);
        if (archive && !refresh_archive(archive, TRUE, FALSE)) return NULL;
        ShowWindow(archive_window, IsIconic(archive_window) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(archive_window);
        return archive_window;
    }
    if (!window_class) {
        WNDCLASSW cls = {0};
        INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES};
        if (!InitCommonControlsEx(&controls)) return NULL;
        cls.lpfnWndProc = archive_proc;
        cls.hInstance = GetModuleHandleW(NULL);
        cls.hIcon = owner ? (HICON)GetClassLongPtrW(owner, GCLP_HICON) : NULL;
        cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
        cls.lpszClassName = ARCHIVE_CLASS;
        window_class = RegisterClassW(&cls);
        if (!window_class) return NULL;
    }
    archive = (Archive *)calloc(1, sizeof(*archive));
    if (!archive) return NULL;
    archive->store = store;
    archive->actions = *actions;
    dpi = owner ? (int)GetDpiForWindow(owner) : 96;
    if (!dpi) dpi = 96;
    archive->dpi = dpi;
    GetMonitorInfoW(MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST), &monitor);
    width = min(MulDiv(860, dpi, 96), monitor.rcWork.right - monitor.rcWork.left);
    height = min(MulDiv(620, dpi, 96), monitor.rcWork.bottom - monitor.rcWork.top);
    x = monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2;
    y = monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2;

    archive_window = CreateWindowExW(0, ARCHIVE_CLASS, L"Notes archive",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, width, height, owner, NULL, GetModuleHandleW(NULL), archive);
    if (!archive_window) return NULL;
    if (!refresh_archive(archive, TRUE, FALSE)) { archive_close(); return NULL; }
    ShowWindow(archive_window, SW_SHOWNORMAL);
    SetForegroundWindow(archive_window);
    SetFocus(archive->list);
    return archive_window;
}

void archive_changed(const wchar_t *id, BOOL present, unsigned changes) {
    Archive *archive;
    (void)id; (void)present; (void)changes;
    if (!archive_window || !IsWindow(archive_window)) return;
    archive = (Archive *)GetWindowLongPtrW(archive_window, GWLP_USERDATA);
    if (!archive) return;
    calendar_list_close(archive_window);
    if (!archive->rebuilding && !archive->refresh_pending) {
        archive->refresh_pending = PostMessageW(archive_window, ARCHIVE_REFRESH, 0, 0);
    }
}

void archive_date_changed(const wchar_t *id, unsigned date) {
    Archive *archive;
    ArchiveEntry *entry;
    if (!archive_window || !IsWindow(archive_window)) return;
    archive = (Archive *)GetWindowLongPtrW(archive_window, GWLP_USERDATA);
    if (!archive) return;
    entry = find_entry(archive, id);
    if (!entry) {
        archive_changed(id, TRUE, 0);
        return;
    }
    entry->scheduled = date;
    if (!archive->rebuilding) calendar_update(archive);
}

void archive_refresh_all(void) {
    if (!archive_window || !IsWindow(archive_window)) return;
    Archive *archive = (Archive *)GetWindowLongPtrW(archive_window, GWLP_USERDATA);
    if (archive && !archive->rebuilding) refresh_archive(archive, FALSE, FALSE);
}

void archive_close(void) {
    if (archive_window && IsWindow(archive_window)) DestroyWindow(archive_window);
}

void archive_search(void) {
    Archive *archive;
    if (!archive_window || !IsWindow(archive_window)) return;
    archive = (Archive *)GetWindowLongPtrW(archive_window, GWLP_USERDATA);
    if (!archive) return;
    calendar_mode(archive, FALSE);
    set_sidebar_mode(archive, SIDEBAR_DATES);
    archive->date_filter = 0;
    TreeView_SelectItem(archive->tree, TreeView_GetRoot(archive->tree));
    SetFocus(archive->search);
    SendMessageW(archive->search, EM_SETSEL, 0, -1);
}

void archive_notes(void) {
    if (archive_window && IsWindow(archive_window)) {
        calendar_mode((Archive *)GetWindowLongPtrW(archive_window, GWLP_USERDATA), FALSE);
    }
}
