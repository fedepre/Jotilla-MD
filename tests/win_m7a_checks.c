/* End-to-end Windows M7a verification suite (C17, Win32, RichEdit, Store, Explorer, Search). */
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "../src/jotilla.c"

static int g_checks = 0;
static int g_failures = 0;

static void check_cond(BOOL cond, const char *expr, int line) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        fprintf(stderr, "FAIL line %d: %s (err=%lu)\n", line, expr, GetLastError());
    }
}

#define CHECK(c) check_cond((c) != 0, #c, __LINE__)

static void pump(DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    MSG msg;
    do {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    } while (GetTickCount64() < end);
}

static void remove_tree(const wchar_t *dir) {
    wchar_t pattern[PATH_CAP], child[PATH_CAP];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (swprintf_s(pattern, PATH_CAP, L"%s\\*", dir) < 0) return;
    h = FindFirstFileW(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (swprintf_s(child, PATH_CAP, L"%s\\%s", dir, fd.cFileName) < 0) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(child);
            else DeleteFileW(child);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

static BOOL make_temp_root(wchar_t out[PATH_CAP], const wchar_t *tag) {
    wchar_t tmp[PATH_CAP];
    size_t len;
    if (!GetTempPathW(PATH_CAP, tmp)) return FALSE;
    len = wcslen(tmp);
    while (len > 3 && tmp[len - 1] == L'\\') tmp[--len] = L'\0';
    if (swprintf_s(out, PATH_CAP, L"%s\\jotilla-m7a-%s-%lu-%llu",
                   tmp, tag, GetCurrentProcessId(), GetTickCount64()) < 0) return FALSE;
    return store_ensure_dir(out);
}

/* --------------------------------------------------------------------------
 * 1. Store, YAML Frontmatter, Dual-Layer Config, Tag Routing & Relocation
 * -------------------------------------------------------------------------- */
static void test_store_and_routing(void) {
    wchar_t root[PATH_CAP], cfg_path[PATH_CAP], fallback_dir[PATH_CAP];
    wchar_t sync_dir[PATH_CAP], route_a[PATH_CAP], local_dir[PATH_CAP], route_retro[PATH_CAP];
    wchar_t ext_file[PATH_CAP], path_buf[PATH_CAP];
    Store s;
    StoreRecord rec;
    BOOL detected = FALSE;
    CfgRouteOrigin origin = CFG_ORIGIN_DEFAULT;
    unsigned moved = 0;

    CHECK(make_temp_root(root, L"store"));
    swprintf_s(cfg_path, PATH_CAP, L"%s\\local\\local_config.json", root);
    swprintf_s(fallback_dir, PATH_CAP, L"%s\\local\\notes", root);
    swprintf_s(sync_dir, PATH_CAP, L"%s\\CloudDrive", root);
    swprintf_s(route_a, PATH_CAP, L"%s\\CloudDrive\\Clienti\\ClienteA\\_notes", root);
    swprintf_s(route_retro, PATH_CAP, L"%s\\CloudDrive\\Progetti\\Alpha", root);
    swprintf_s(local_dir, PATH_CAP, L"%s\\OutsideLocal", root);

    CHECK(store_open(&s, cfg_path, fallback_dir));
    s.testing = TRUE;
    CHECK(!s.has_sync_root);
    CHECK(s.record_count == 0);

    /* Configure sync root -> creates Jotilla/routes.json and Jotilla/Inbox */
    CHECK(store_set_sync_root(&s, sync_dir, &detected));
    CHECK(!detected);
    CHECK(s.has_sync_root);
    CHECK(GetFileAttributesW(s.routes_path) != INVALID_FILE_ATTRIBUTES);

    /* Save a titled note with unknown YAML extra and check YYYYMMDD - Title.md naming */
    store_record_init_new(&s, &rec, 13, 4);
    rec.title = _wcsdup(L"Piano Rilascio Q4");
    rec.tags = _wcsdup(L"progetto;urgente");
    rec.calendar_date = 20261215;
    rec.yaml_extras = (MdYamlExtra *)calloc(1, sizeof(MdYamlExtra));
    rec.yaml_extras[0].key = _strdup("priority");
    rec.yaml_extras[0].raw_block = _strdup("priority: high");
    rec.yaml_extra_count = 1;

    CHECK(store_save_note(&s, &rec, "# Obiettivi\n- [ ] Build Win\n- [x] Test Core\n",
                          strlen("# Obiettivi\n- [ ] Build Win\n- [x] Test Core\n")));
    CHECK(rec.persisted);
    CHECK(wcsstr(rec.filename, L" - Piano Rilascio Q4.md") != NULL);
    CHECK(store_record_path(&s, &rec, path_buf));
    CHECK(GetFileAttributesW(path_buf) != INVALID_FILE_ATTRIBUTES);

    /* Verify YAML frontmatter preserved color 13:4, date, tags, and unknown extra */
    {
        char *raw = NULL;
        size_t raw_len = 0;
        MdDoc doc;
        CHECK(store_read_file(path_buf, &raw, &raw_len, 1024 * 1024));
        CHECK(md_doc_parse(raw, raw_len, &doc) == MD_OK);
        CHECK(doc.has_frontmatter);
        CHECK(doc.color && strcmp(doc.color, "13:4") == 0);
        CHECK(doc.date && strcmp(doc.date, "2026-12-15") == 0);
        CHECK(doc.tag_count == 2 && strcmp(doc.tags[0], "progetto") == 0 && strcmp(doc.tags[1], "urgente") == 0);
        CHECK(md_doc_get_extra(&doc, "priority") != NULL &&
              strcmp(md_doc_get_extra(&doc, "priority"), "priority: high") == 0);
        md_doc_free(&doc);
        free(raw);
    }

    /* Assign cloud route for #cliente-a (inside sync_root -> routes.json) */
    CHECK(store_assign_tag_route(&s, L"cliente-a", route_a, &origin, &moved));
    CHECK(origin == CFG_ORIGIN_SHARED);
    CHECK(moved == 0);

    /* Assign local route for #bozze (outside sync_root -> local_config.json) */
    CHECK(store_assign_tag_route(&s, L"bozze", local_dir, &origin, &moved));
    CHECK(origin == CFG_ORIGIN_LOCAL);
    CHECK(moved == 0);

    /* Retroactive relocation: assign #progetto -> Progetti/Alpha should move existing note! */
    CHECK(store_assign_tag_route(&s, L"progetto", route_retro, &origin, &moved));
    CHECK(origin == CFG_ORIGIN_SHARED);
    CHECK(moved == 1);
    {
        const StoreRecord *relocated = store_find_const(&s, rec.id);
        CHECK(relocated != NULL);
        CHECK(relocated && _wcsicmp(relocated->dir, route_retro) == 0);
        CHECK(GetFileAttributesW(path_buf) == INVALID_FILE_ATTRIBUTES); /* old Inbox copy deleted */
    }

    /* Tag priority: first mapped tag wins (#cliente-a before #bozze vs #bozze before #cliente-a) */
    {
        StoreRecord r2;
        store_record_init_new(&s, &r2, 0, 2);
        r2.tags = _wcsdup(L"bozze;cliente-a");
        CHECK(store_save_note(&s, &r2, "# Note in local\nHello", strlen("# Note in local\nHello")));
        CHECK(_wcsicmp(r2.dir, local_dir) == 0);
        CHECK(wcsstr(r2.filename, L" - Note in local.md") != NULL);

        /* Reorder tags to cliente-a;bozze -> moves to cloud route_a */
        free(r2.tags);
        r2.tags = _wcsdup(L"cliente-a;bozze");
        CHECK(store_save_note(&s, &r2, "# Note in cloud\nHello", strlen("# Note in cloud\nHello")));
        CHECK(_wcsicmp(r2.dir, route_a) == 0);
        CHECK(wcsstr(r2.filename, L" - Note in cloud.md") != NULL);
        store_record_free_fields(&r2);
    }

    /* External .md file without frontmatter inside route_a */
    swprintf_s(ext_file, PATH_CAP, L"%s\\ai-brief.md", route_a);
    {
        const char *ext_md = "# Briefing AI\nContenuto esterno senza frontmatter.\n";
        CHECK(store_write_atomic(ext_file, ext_md, strlen(ext_md)));
    }
    CHECK(store_reload(&s));
    {
        const StoreRecord *ext = store_find_const(&s, L"ai-brief");
        CHECK(ext != NULL);
        CHECK(ext && !ext->has_frontmatter);
        CHECK(ext && ext->display_title && wcscmp(ext->display_title, L"Briefing AI") == 0);
        CHECK(ext && ext->tags && tags_contains(ext->tags, L"cliente-a"));
    }

    /* Second device onboarding: new local_config pointing to same sync_dir detects routes.json */
    {
        Store s2;
        wchar_t cfg2[PATH_CAP], fb2[PATH_CAP];
        BOOL det2 = FALSE;
        swprintf_s(cfg2, PATH_CAP, L"%s\\device2\\local_config.json", root);
        swprintf_s(fb2, PATH_CAP, L"%s\\device2\\notes", root);
        CHECK(store_open(&s2, cfg2, fb2));
        s2.testing = TRUE;
        CHECK(store_set_sync_root(&s2, sync_dir, &det2));
        CHECK(det2 == TRUE);
        CHECK(s2.record_count >= 3); /* Piano Rilascio Q4, Note in cloud, ai-brief */
        store_free(&s2);
    }

    store_record_free_fields(&rec);
    store_free(&s);
    remove_tree(root);
}

/* --------------------------------------------------------------------------
 * 2. RichEdit <-> Markdown Round-Trip, Editor Commands, Pin-on-Top, Hints
 * -------------------------------------------------------------------------- */
static void test_editor_pin_and_hints(void) {
    wchar_t root[PATH_CAP], cfg_path[PATH_CAP], fallback_dir[PATH_CAP];
    Note *note;
    char *serialized = NULL;
    size_t ser_len = 0;

    CHECK(make_temp_root(root, L"editor"));
    swprintf_s(cfg_path, PATH_CAP, L"%s\\local_config.json", root);
    swprintf_s(fallback_dir, PATH_CAP, L"%s\\notes", root);

    CHECK(store_open(&app_store, cfg_path, fallback_dir));
    app_store.testing = TRUE;
    load_preferences();

    note = new_note();
    CHECK(note != NULL);
    if (!note) goto cleanup;

    /* Pin on top defaults to TRUE (WS_EX_TOPMOST) */
    CHECK(note->pinned == TRUE);
    CHECK((GetWindowLongPtrW(note->window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);

    /* Load rich Markdown into RichEdit and round-trip back via md_richedit_serialize */
    {
        const char *sample =
            "# Titolo Principale\n"
            "## Sottotitolo\n"
            "### Sezione\n"
            "- [ ] Task da fare\n"
            "- [x] Task completato\n"
            "Testo **grassetto**, *corsivo*, ~~barrato~~, <u>sottolineato</u> e caffè.\n";
        note->validating = TRUE;
        CHECK(md_richedit_load(note->edit, note->document, sample, strlen(sample), ink_color(note)));
        note->validating = FALSE;
        CHECK(remember_text(note));
        CHECK(md_richedit_serialize(note->edit, note->document, &serialized, &ser_len));
        CHECK(serialized != NULL);
        if (serialized) {
            CHECK(strstr(serialized, "# Titolo Principale") != NULL);
            CHECK(strstr(serialized, "## Sottotitolo") != NULL);
            CHECK(strstr(serialized, "### Sezione") != NULL);
            CHECK(strstr(serialized, "- [ ] Task da fare") != NULL);
            CHECK(strstr(serialized, "- [x] Task completato") != NULL);
            CHECK(strstr(serialized, "**grassetto**") != NULL);
            CHECK(strstr(serialized, "*corsivo*") != NULL);
            CHECK(strstr(serialized, "~~barrato~~") != NULL);
            CHECK(strstr(serialized, "<u>sottolineato</u>") != NULL);
            CHECK(strstr(serialized, "caff") != NULL);
            free(serialized);
            serialized = NULL;
        }
    }

    /* Shift+Enter on a checked checklist line must create a clean normal line (no checkbox, no strike) */
    {
        const char *cb = "- [x] Done item";
        GETTEXTLENGTHEX gtl = {GTL_PRECISE | GTL_NUMCHARS, 1200};
        LRESULT end_pos;
        note->validating = TRUE;
        CHECK(md_richedit_load(note->edit, note->document, cb, strlen(cb), ink_color(note)));
        note->validating = FALSE;
        CHECK(remember_text(note));
        end_pos = SendMessageW(note->edit, EM_GETTEXTLENGTHEX, (WPARAM)&gtl, 0);
        SendMessageW(note->edit, EM_SETSEL, (WPARAM)end_pos, (LPARAM)end_pos);
        CHECK(handle_enter_key(note, TRUE));
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"Plain line");
        CHECK(remember_text(note));
        CHECK(md_richedit_serialize(note->edit, note->document, &serialized, &ser_len));
        CHECK(serialized && strcmp(serialized, "- [x] Done item\nPlain line\n") == 0);
        free(serialized);
        serialized = NULL;
    }

    /* Live Markdown trigger: typing "# " converts paragraph into H1 */
    {
        note->validating = TRUE;
        SetWindowTextW(note->edit, L"# ");
        SendMessageW(note->edit, EM_SETSEL, 2, 2);
        note->validating = FALSE;
        try_markdown_input_trigger(note);
        SendMessageW(note->edit, EM_REPLACESEL, TRUE, (LPARAM)L"Live Heading");
        CHECK(remember_text(note));
        CHECK(md_richedit_serialize(note->edit, note->document, &serialized, &ser_len));
        CHECK(serialized && strcmp(serialized, "# Live Heading\n") == 0);
        free(serialized);
        serialized = NULL;
    }

    /* Toggle checklist line via command & toggle heading levels via Ctrl+2/0 */
    {
        SendMessageW(note->edit, EM_SETSEL, 0, 0);
        set_heading_level(note, 2);
        CHECK(md_richedit_serialize(note->edit, note->document, &serialized, &ser_len));
        CHECK(serialized && strcmp(serialized, "## Live Heading\n") == 0);
        free(serialized);
        serialized = NULL;

        toggle_checklist_line(note);
        CHECK(md_richedit_serialize(note->edit, note->document, &serialized, &ser_len));
        CHECK(serialized && strcmp(serialized, "- [ ] Live Heading\n") == 0);
        free(serialized);
        serialized = NULL;

        toggle_checklist_line(note);
        set_heading_level(note, 1);
        CHECK(md_richedit_serialize(note->edit, note->document, &serialized, &ser_len));
        CHECK(serialized && strcmp(serialized, "# Live Heading\n") == 0);
        free(serialized);
        serialized = NULL;
    }

    /* Toggle Pin off, save, close, reopen -> stays unpinned and keeps content! */
    toggle_pin(note);
    CHECK(note->pinned == FALSE);
    CHECK((GetWindowLongPtrW(note->window, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0);
    {
        wchar_t saved_id[STORE_ID_CAP];
        wcscpy_s(saved_id, STORE_ID_CAP, note->record.id);
        CHECK(save_note(note));
        CHECK(save_layout(note, TRUE));
        destroy_note(note);
        pump(30);
        CHECK(notes == NULL);

        note = open_note_at(saved_id, 0, TRUE, NULL);
        CHECK(note != NULL);
        if (note) {
            CHECK(note->pinned == FALSE);
            CHECK((GetWindowLongPtrW(note->window, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0);
            CHECK(md_richedit_serialize(note->edit, note->document, &serialized, &ser_len));
            CHECK(serialized && strcmp(serialized, "# Live Heading\n") == 0);
            free(serialized);
            serialized = NULL;

            /* Shortcuts hint toggle pin & hide */
            CHECK(note->shortcuts_hint != NULL);
            if (note->shortcuts_hint) {
                RECT note_rc;
                GetWindowRect(note->window, &note_rc);
                shortcuts_hint_toggle_pin(note->shortcuts_hint, help_button_screen_rect(note), note_rc);
                CHECK(shortcuts_hint_visible(note->shortcuts_hint));
                CHECK(shortcuts_hint_pinned(note->shortcuts_hint));
                shortcuts_hint_hide(note->shortcuts_hint);
                CHECK(!shortcuts_hint_visible(note->shortcuts_hint));
            }
            destroy_note(note);
        }
    }

cleanup:
    while (notes) destroy_note(notes);
    pump(30);
    store_free(&app_store);
    remove_tree(root);
}

/* --------------------------------------------------------------------------
 * 3. Unified Explorer & Multi-Folder Markdown Search
 * -------------------------------------------------------------------------- */
static void test_explorer_and_search(void) {
    wchar_t root[PATH_CAP], cfg_path[PATH_CAP], fallback_dir[PATH_CAP];
    wchar_t sync_dir[PATH_CAP], route_work[PATH_CAP];
    BOOL detected = FALSE;
    CfgRouteOrigin origin = CFG_ORIGIN_DEFAULT;
    unsigned moved = 0;
    StoreRecord r1, r2;
    HWND browser;

    CHECK(make_temp_root(root, L"explorer"));
    swprintf_s(cfg_path, PATH_CAP, L"%s\\local_config.json", root);
    swprintf_s(fallback_dir, PATH_CAP, L"%s\\notes", root);
    swprintf_s(sync_dir, PATH_CAP, L"%s\\Sync", root);
    swprintf_s(route_work, PATH_CAP, L"%s\\Sync\\WorkNotes", root);

    CHECK(store_open(&app_store, cfg_path, fallback_dir));
    app_store.testing = TRUE;
    CHECK(store_set_sync_root(&app_store, sync_dir, &detected));
    CHECK(store_assign_tag_route(&app_store, L"work", route_work, &origin, &moved));

    store_record_init_new(&app_store, &r1, 0, 0);
    r1.title = _wcsdup(L"Inbox Memo");
    CHECK(store_save_note(&app_store, &r1, "Buy **espresso** beans", strlen("Buy **espresso** beans")));

    store_record_init_new(&app_store, &r2, 0, 1);
    r2.title = _wcsdup(L"Work Plan");
    r2.tags = _wcsdup(L"work");
    CHECK(store_save_note(&app_store, &r2, "Ship M7a on Windows", strlen("Ship M7a on Windows")));

    browser = browse_notes();
    CHECK(browser != NULL);
    if (browser) {
        HWND list = GetDlgItem(browser, 2);
        HWND search_edit = GetDlgItem(browser, 3);
        HWND folder_tree = GetDlgItem(browser, 13);
        CHECK(list != NULL && search_edit != NULL && folder_tree != NULL);
        CHECK(ListView_GetItemCount(list) == 2);

        /* Search for "espresso" -> matches only Inbox Memo */
        SetWindowTextW(search_edit, L"espresso");
        pump(400);
        CHECK(ListView_GetItemCount(list) == 1);

        /* Search for YAML key "updated" -> must NOT false-match frontmatter! */
        SetWindowTextW(search_edit, L"updated");
        pump(400);
        CHECK(ListView_GetItemCount(list) == 0);

        /* Search for "#work" -> matches only Work Plan */
        SetWindowTextW(search_edit, L"#work");
        pump(400);
        CHECK(ListView_GetItemCount(list) == 1);

        /* Clear search -> back to 2 notes across both folders */
        SetWindowTextW(search_edit, L"");
        pump(200);
        CHECK(ListView_GetItemCount(list) == 2);

        /* Switch to Folders sidebar mode (ID 12) -> root + 2 folders = 3 tree items */
        SendMessageW(browser, WM_COMMAND, 12, 0);
        pump(50);
        CHECK(TreeView_GetCount(folder_tree) == 3);

        archive_close();
        pump(30);
    }

    store_record_free_fields(&r1);
    store_record_free_fields(&r2);
    store_free(&app_store);
    remove_tree(root);
}

int main(void) {
    testing = TRUE;
    instance = GetModuleHandleW(NULL);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CHECK(register_classes());
    controller = CreateWindowExW(WS_EX_TOOLWINDOW, APP_CLASS, L"JotillaTest", WS_OVERLAPPED,
                                 0, 0, 0, 0, NULL, NULL, instance, NULL);
    CHECK(controller != NULL);

    test_store_and_routing();
    test_editor_pin_and_hints();
    test_explorer_and_search();

    DestroyWindow(controller);
    printf("win_m7a_checks: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
