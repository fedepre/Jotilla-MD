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

        /* Single click must NOT open a note; double-click must open it */
        {
            NMITEMACTIVATE nm = {0};
            nm.hdr.hwndFrom = list;
            nm.hdr.idFrom = 2;
            nm.hdr.code = NM_CLICK;
            nm.iItem = 0;
            nm.ptAction.x = 40;
            nm.ptAction.y = 60;
            SendMessageW(browser, WM_NOTIFY, 2, (LPARAM)&nm);
            CHECK(notes == NULL);

            nm.hdr.code = NM_DBLCLK;
            SendMessageW(browser, WM_NOTIFY, 2, (LPARAM)&nm);
            CHECK(notes != NULL);
            while (notes) destroy_note(notes);
            pump(30);
        }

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

/* --------------------------------------------------------------------------
 * 4. Shared Tag Memory in routes.json & Smart Sync-Root Detection
 * -------------------------------------------------------------------------- */
static void test_shared_config_sync_and_smart_root(void) {
    typedef struct SyncTestPaths {
        wchar_t root[PATH_CAP], sync_dir[PATH_CAP], work_dir[PATH_CAP], empty_dir[PATH_CAP];
        wchar_t picked_jotilla[PATH_CAP], picked_inbox[PATH_CAP];
        wchar_t cfg1[PATH_CAP], fb1[PATH_CAP], cfg2[PATH_CAP], fb2[PATH_CAP], cfg3[PATH_CAP], fb3[PATH_CAP];
    } SyncTestPaths;
    SyncTestPaths *tp = (SyncTestPaths *)calloc(1, sizeof(*tp));
    Store *pc1 = (Store *)calloc(1, sizeof(Store));
    Store *pc2 = (Store *)calloc(1, sizeof(Store));
    Store *pc3 = (Store *)calloc(1, sizeof(Store));
    BOOL detected = FALSE;
    CfgRouteOrigin origin = CFG_ORIGIN_DEFAULT;
    unsigned moved = 0;
    StoreRecord rec = {0};
    char *routes_json = NULL;
    size_t routes_len = 0;
    TagCatalog cat = {0};

    CHECK(tp && pc1 && pc2 && pc3);
    if (!tp || !pc1 || !pc2 || !pc3) goto cleanup;

    CHECK(make_temp_root(tp->root, L"task2"));
    swprintf_s(tp->sync_dir, PATH_CAP, L"%s\\DriveRoot", tp->root);
    swprintf_s(tp->work_dir, PATH_CAP, L"%s\\DriveRoot\\Work", tp->root);
    swprintf_s(tp->empty_dir, PATH_CAP, L"%s\\DriveRoot\\Vuoto", tp->root);
    swprintf_s(tp->picked_jotilla, PATH_CAP, L"%s\\DriveRoot\\Jotilla-MD", tp->root);
    swprintf_s(tp->picked_inbox, PATH_CAP, L"%s\\DriveRoot\\Jotilla-MD\\Inbox", tp->root);
    swprintf_s(tp->cfg1, PATH_CAP, L"%s\\pc1_local.json", tp->root);
    swprintf_s(tp->fb1, PATH_CAP, L"%s\\pc1_fb", tp->root);
    swprintf_s(tp->cfg2, PATH_CAP, L"%s\\pc2_local.json", tp->root);
    swprintf_s(tp->fb2, PATH_CAP, L"%s\\pc2_fb", tp->root);
    swprintf_s(tp->cfg3, PATH_CAP, L"%s\\pc3_local.json", tp->root);
    swprintf_s(tp->fb3, PATH_CAP, L"%s\\pc3_fb", tp->root);

    /* PC1 sets up sync root, two shared routes (#work with note, #vuoto empty), and a note with extra tags */
    CHECK(store_open(pc1, tp->cfg1, tp->fb1));
    pc1->testing = TRUE;
    CHECK(store_set_sync_root(pc1, tp->sync_dir, &detected));
    CHECK(detected == FALSE);
    CHECK(store_assign_tag_route(pc1, L"work", tp->work_dir, &origin, &moved));
    CHECK(store_assign_tag_route(pc1, L"vuoto", tp->empty_dir, &origin, &moved));

    store_record_init_new(pc1, &rec, 0, 0);
    rec.title = _wcsdup(L"Nota Condivisa");
    rec.tags = _wcsdup(L"work;idee;urgente");
    CHECK(store_save_note(pc1, &rec, "Contenuto condiviso", 19));

    CHECK(store_read_file(pc1->routes_path, &routes_json, &routes_len, 64 * 1024));
    CHECK(routes_json != NULL);
    CHECK(routes_json && strstr(routes_json, "\"tags\"") != NULL);
    CHECK(routes_json && strstr(routes_json, "\"idee\"") != NULL);
    CHECK(routes_json && strstr(routes_json, "\"urgente\"") != NULL);
    CHECK(routes_json && strstr(routes_json, "\"vuoto\"") != NULL);
    CHECK(routes_json && strstr(routes_json, "\"work\"") != NULL);
    free(routes_json);
    routes_json = NULL;

    /* PC2 mistakenly picks <DriveRoot>/Jotilla directly -> smart detection lifts sync_root to <DriveRoot> */
    CHECK(store_open(pc2, tp->cfg2, tp->fb2));
    pc2->testing = TRUE;
    CHECK(store_set_sync_root(pc2, tp->picked_jotilla, &detected));
    CHECK(detected == TRUE);
    CHECK(_wcsicmp(pc2->sync_root, tp->sync_dir) == 0);
    CHECK(pc2->configured_route_count == 2);
    CHECK(pc2->record_count == 1);
    CHECK(store_find_const(pc2, rec.id) != NULL);

    /* PC2 builds tag catalog: inherits all known/route tags even when #vuoto has 0 notes */
    CHECK(store_build_tag_catalog(pc2, &cat));
    CHECK(cat.count == 4);
    {
        const TagCount *results[8];
        int n = tags_suggest(&cat, L"vu", L"", results, 8);
        CHECK(n == 1 && wcscmp(results[0]->name, L"vuoto") == 0 && results[0]->uses == 0);
        n = tags_suggest(&cat, L"id", L"", results, 8);
        CHECK(n == 1 && wcscmp(results[0]->name, L"idee") == 0 && results[0]->uses == 1);
    }
    tags_catalog_free(&cat);

    /* PC3 mistakenly picks <DriveRoot>/Jotilla-MD/Inbox -> smart detection lifts sync_root to <DriveRoot> */
    CHECK(store_open(pc3, tp->cfg3, tp->fb3));
    pc3->testing = TRUE;
    CHECK(store_set_sync_root(pc3, tp->picked_inbox, &detected));
    CHECK(detected == TRUE);
    CHECK(_wcsicmp(pc3->sync_root, tp->sync_dir) == 0);
    CHECK(pc3->record_count == 1);

cleanup:
    tags_catalog_free(&cat);
    store_record_free_fields(&rec);
    if (pc1) { store_free(pc1); free(pc1); }
    if (pc2) { store_free(pc2); free(pc2); }
    if (pc3) { store_free(pc3); free(pc3); }
    if (tp) { remove_tree(tp->root); free(tp); }
}

/* --------------------------------------------------------------------------
 * 5. Custom Default Inbox & Automatic Startup Tag Backfill
 * -------------------------------------------------------------------------- */
static void test_default_inbox_and_startup_backfill(void) {
    typedef struct BackfillPaths {
        wchar_t root[PATH_CAP], drive[PATH_CAP], outside[PATH_CAP], custom_inbox[PATH_CAP];
        wchar_t cfg1[PATH_CAP], fb1[PATH_CAP], cfg2[PATH_CAP], fb2[PATH_CAP], legacy_note[PATH_CAP];
    } BackfillPaths;
    BackfillPaths *bp = (BackfillPaths *)calloc(1, sizeof(*bp));
    Store *s1 = (Store *)calloc(1, sizeof(Store));
    Store *s2 = (Store *)calloc(1, sizeof(Store));
    BOOL detected = FALSE;
    StoreRecord untagged = {0};
    char *routes_json = NULL;
    size_t routes_len = 0;

    CHECK(bp && s1 && s2);
    if (!bp || !s1 || !s2) goto cleanup;

    CHECK(make_temp_root(bp->root, L"inbox"));
    swprintf_s(bp->drive, PATH_CAP, L"%s\\GoogleDrive", bp->root);
    swprintf_s(bp->outside, PATH_CAP, L"%s\\Desktop", bp->root);
    swprintf_s(bp->custom_inbox, PATH_CAP, L"%s\\GoogleDrive\\Personal\\Second Brain\\Note\\Inbox", bp->root);
    swprintf_s(bp->cfg1, PATH_CAP, L"%s\\s1_local.json", bp->root);
    swprintf_s(bp->fb1, PATH_CAP, L"%s\\s1_fb", bp->root);
    swprintf_s(bp->cfg2, PATH_CAP, L"%s\\s2_local.json", bp->root);
    swprintf_s(bp->fb2, PATH_CAP, L"%s\\s2_fb", bp->root);

    CHECK(store_open(s1, bp->cfg1, bp->fb1));
    s1->testing = TRUE;
    CHECK(store_set_sync_root(s1, bp->drive, &detected));

    /* Folder outside sync_root must be rejected for Default Inbox */
    CHECK(!store_set_default_dir(s1, bp->outside));

    /* Custom nested Inbox inside sync_root succeeds and persists in routes.json */
    CHECK(store_set_default_dir(s1, bp->custom_inbox));
    CHECK(wcscmp(s1->default_rel, L"Personal/Second Brain/Note/Inbox") == 0);
    CHECK(_wcsicmp(s1->active_dir, bp->custom_inbox) == 0);

    store_record_init_new(s1, &untagged, 0, 0);
    untagged.title = _wcsdup(L"Custom Inbox Note");
    CHECK(store_save_note(s1, &untagged, "Inbox body", 10));
    CHECK(_wcsicmp(untagged.dir, bp->custom_inbox) == 0);

    /* Simulate legacy routes.json (no "tags") + existing .md note with [legacy-mac-tag] */
    {
        const char *legacy_routes =
            "{\n"
            "  \"default\": \"Personal/Second Brain/Note/Inbox\",\n"
            "  \"routes\": {}\n"
            "}\n";
        const char *legacy_md =
            "---\n"
            "id: 20261201-090000-abcd\n"
            "title: Legacy Mac Note\n"
            "created: 2026-12-01T09:00:00Z\n"
            "updated: 2026-12-01T09:00:00Z\n"
            "tags: [legacy-mac-tag]\n"
            "color: yellow\n"
            "---\n"
            "\n"
            "Legacy body\n";
        CHECK(store_write_atomic(s1->routes_path, legacy_routes, strlen(legacy_routes)));
        swprintf_s(bp->legacy_note, PATH_CAP, L"%s\\20261201 - Legacy Mac Note.md", bp->custom_inbox);
        CHECK(store_write_atomic(bp->legacy_note, legacy_md, strlen(legacy_md)));
    }

    /* Fresh client opens synced root -> inherits custom Inbox + auto-backfills legacy tag into routes.json */
    CHECK(store_open(s2, bp->cfg2, bp->fb2));
    s2->testing = TRUE;
    CHECK(store_set_sync_root(s2, bp->drive, &detected));
    CHECK(detected == TRUE);
    CHECK(wcscmp(s2->default_rel, L"Personal/Second Brain/Note/Inbox") == 0);
    CHECK(store_find_const(s2, untagged.id) != NULL);
    CHECK(store_find_const(s2, L"20261201-090000-abcd") != NULL);

    /* Reopen existing local_config.json (simulate app restart) after stripping "tags" again */
    {
        const char *no_tags_routes =
            "{\n"
            "  \"default\": \"Personal/Second Brain/Note/Inbox\",\n"
            "  \"routes\": {}\n"
            "}\n";
        CHECK(store_write_atomic(s2->routes_path, no_tags_routes, strlen(no_tags_routes)));
        store_free(s2);
        CHECK(store_open(s2, bp->cfg2, bp->fb2));
        CHECK(store_read_file(s2->routes_path, &routes_json, &routes_len, 64 * 1024));
        CHECK(routes_json && strstr(routes_json, "\"legacy-mac-tag\"") != NULL);
        free(routes_json);
        routes_json = NULL;
    }

cleanup:
    store_record_free_fields(&untagged);
    if (s1) { store_free(s1); free(s1); }
    if (s2) { store_free(s2); free(s2); }
    if (bp) { remove_tree(bp->root); free(bp); }
}

static void test_local_promotion_and_legacy_fallback(void) {
    typedef struct PromoPaths {
        wchar_t root[PATH_CAP], drive[PATH_CAP], sub_a[PATH_CAP], outside[PATH_CAP];
        wchar_t cfg[PATH_CAP], fb[PATH_CAP];
        wchar_t legacy_drive[PATH_CAP], legacy_dir[PATH_CAP], legacy_routes[PATH_CAP];
        wchar_t lcfg[PATH_CAP], lfb[PATH_CAP];
    } PromoPaths;
    PromoPaths *pp = (PromoPaths *)calloc(1, sizeof(*pp));
    Store *s = (Store *)calloc(1, sizeof(Store));
    Store *ls = (Store *)calloc(1, sizeof(Store));
    CfgRouteOrigin origin = CFG_ORIGIN_DEFAULT;
    unsigned moved = 0;
    BOOL detected = FALSE;
    size_t promoted = 0;

    CHECK(pp && s && ls);
    if (!pp || !s || !ls) goto cleanup;

    CHECK(make_temp_root(pp->root, L"m8promo"));
    swprintf_s(pp->drive, PATH_CAP, L"%s\\CloudDrive", pp->root);
    swprintf_s(pp->sub_a, PATH_CAP, L"%s\\CloudDrive\\Projects\\Alpha", pp->root);
    swprintf_s(pp->outside, PATH_CAP, L"%s\\LocalOnly", pp->root);
    swprintf_s(pp->cfg, PATH_CAP, L"%s\\local.json", pp->root);
    swprintf_s(pp->fb, PATH_CAP, L"%s\\fb", pp->root);
    CHECK(store_ensure_dir(pp->sub_a));
    CHECK(store_ensure_dir(pp->outside));

    CHECK(store_open(s, pp->cfg, pp->fb));
    s->testing = TRUE;
    /* Assign #alpha and #local before Cloud Drive is connected -> both start as Local */
    CHECK(store_assign_tag_route(s, L"alpha", pp->sub_a, &origin, &moved) && origin == CFG_ORIGIN_LOCAL);
    CHECK(store_assign_tag_route(s, L"localonly", pp->outside, &origin, &moved) && origin == CFG_ORIGIN_LOCAL);
    CHECK(store_count_promotable_local_routes(s) == 0);

    /* Connect Cloud Drive -> #alpha becomes promotable, #localonly stays outside */
    CHECK(store_set_sync_root(s, pp->drive, &detected) && !detected);
    CHECK(store_count_promotable_local_routes(s) == 1);
    CHECK(store_promote_local_routes(s, NULL, &promoted) && promoted == 1);
    CHECK(store_count_promotable_local_routes(s) == 0);
    CHECK(cfg_shared_get_route(&s->shared_cfg, "alpha") != NULL);
    CHECK(cfg_local_get_route(&s->local_cfg, "alpha") == NULL);
    CHECK(cfg_local_get_route(&s->local_cfg, "localonly") != NULL);

    /* Backward compatibility: existing legacy Jotilla/routes.json is detected automatically */
    swprintf_s(pp->legacy_drive, PATH_CAP, L"%s\\LegacyDrive", pp->root);
    swprintf_s(pp->legacy_dir, PATH_CAP, L"%s\\LegacyDrive\\Jotilla", pp->root);
    swprintf_s(pp->legacy_routes, PATH_CAP, L"%s\\LegacyDrive\\Jotilla\\routes.json", pp->root);
    swprintf_s(pp->lcfg, PATH_CAP, L"%s\\legacy_local.json", pp->root);
    swprintf_s(pp->lfb, PATH_CAP, L"%s\\legacy_fb", pp->root);
    CHECK(store_ensure_dir(pp->legacy_dir));
    {
        const char *old_json = "{\"default\":\"Jotilla/Inbox\",\"routes\":{\"legacy-tag\":\"OldFolder\"}}\n";
        CHECK(store_write_atomic(pp->legacy_routes, old_json, strlen(old_json)));
    }
    CHECK(store_open(ls, pp->lcfg, pp->lfb));
    ls->testing = TRUE;
    CHECK(store_set_sync_root(ls, pp->legacy_drive, &detected) && detected == TRUE);
    CHECK(cfg_shared_get_route(&ls->shared_cfg, "legacy-tag") != NULL);

cleanup:
    if (s) { store_free(s); free(s); }
    if (ls) { store_free(ls); free(ls); }
    if (pp) { remove_tree(pp->root); free(pp); }
}

static void test_welcome_note_with_populated_cloud(void) {
    wchar_t root[PATH_CAP], drive[PATH_CAP], inbox[PATH_CAP];
    wchar_t cfg1[PATH_CAP], fb1[PATH_CAP], cfg2[PATH_CAP], fb2[PATH_CAP];
    StoreRecord cloud_rec;
    StoreWindowState ws;
    BOOL detected = FALSE;
    size_t i;
    int welcome_count = 0;

    CHECK(make_temp_root(root, L"welcome"));
    swprintf_s(drive, PATH_CAP, L"%s\\CloudDrive", root);
    swprintf_s(inbox, PATH_CAP, L"%s\\CloudDrive\\Jotilla-MD\\Inbox", root);
    swprintf_s(cfg1, PATH_CAP, L"%s\\pc1_local.json", root);
    swprintf_s(fb1, PATH_CAP, L"%s\\pc1_fb", root);
    swprintf_s(cfg2, PATH_CAP, L"%s\\pc2_local.json", root);
    swprintf_s(fb2, PATH_CAP, L"%s\\pc2_fb", root);

    /* Simulate populated Cloud Drive from another device */
    store_free(&app_store);
    CHECK(store_open(&app_store, cfg1, fb1));
    app_store.testing = TRUE;
    CHECK(store_set_sync_root(&app_store, drive, &detected) && !detected);
    memset(&cloud_rec, 0, sizeof(cloud_rec));
    CHECK(store_record_init_new(&app_store, &cloud_rec, 0, 0));
    cloud_rec.title = _wcsdup(L"Synced Cloud Note");
    CHECK(store_save_note(&app_store, &cloud_rec, "Already synced note", 19));
    store_record_free_fields(&cloud_rec);
    store_free(&app_store);

    /* Fresh PC connects populated Cloud Drive -> Welcome note is still created and opened */
    CHECK(store_open(&app_store, cfg2, fb2));
    app_store.testing = TRUE;
    CHECK(store_set_sync_root(&app_store, drive, &detected) && detected == TRUE);
    CHECK(app_store.record_count == 1);
    create_welcome_note_if_needed();
    CHECK(app_store.record_count == 2);
    for (i = 0; i < app_store.record_count; ++i) {
        if (app_store.records[i].title && wcscmp(app_store.records[i].title, L"Welcome to Jotilla MD") == 0) {
            ++welcome_count;
            memset(&ws, 0, sizeof(ws));
            CHECK(store_get_window_state(&app_store, app_store.records[i].id, &ws) && ws.has_open && ws.open);
        }
    }
    CHECK(welcome_count == 1);
    /* Idempotent once welcome_created=1 */
    create_welcome_note_if_needed();
    CHECK(app_store.record_count == 2);

    /* Third PC connects Cloud Drive that already has Welcome note -> opens existing without duplicating */
    store_free(&app_store);
    DeleteFileW(cfg2);
    CHECK(store_open(&app_store, cfg2, fb2));
    app_store.testing = TRUE;
    CHECK(store_set_sync_root(&app_store, drive, &detected) && detected == TRUE);
    CHECK(app_store.record_count == 2);
    create_welcome_note_if_needed();
    CHECK(app_store.record_count == 2);
    welcome_count = 0;
    for (i = 0; i < app_store.record_count; ++i) {
        if (app_store.records[i].title && wcscmp(app_store.records[i].title, L"Welcome to Jotilla MD") == 0) {
            ++welcome_count;
            memset(&ws, 0, sizeof(ws));
            CHECK(store_get_window_state(&app_store, app_store.records[i].id, &ws) && ws.has_open && ws.open);
        }
    }
    CHECK(welcome_count == 1);

    store_free(&app_store);
    remove_tree(root);
}

static int g_conflict_prompts = 0;
static int g_conflict_next_choice = CONFLICT_CHOICE_KEEP_OPEN;

static int test_conflict_hook(Note *note, BOOL deleted) {
    (void)note;
    (void)deleted;
    ++g_conflict_prompts;
    return g_conflict_next_choice;
}

static void test_external_conflict_no_loop_and_clean_reload(void) {
    wchar_t root[PATH_CAP], cfg[PATH_CAP], fb[PATH_CAP], md_path[PATH_CAP];
    Note *note = NULL;
    char *disk_buf = NULL;
    size_t disk_len = 0;
    char ext_buf[512];
    char id_u8[STORE_ID_CAP] = "";

    CHECK(make_temp_root(root, L"conflict"));
    swprintf_s(cfg, PATH_CAP, L"%s\\local_config.json", root);
    swprintf_s(fb, PATH_CAP, L"%s\\notes", root);

    store_free(&app_store);
    CHECK(store_open(&app_store, cfg, fb));
    app_store.testing = TRUE;

    note = new_note();
    CHECK(note != NULL);
    if (!note) goto cleanup;
    CHECK(set_title(note, L"Project"));
    SetWindowTextW(note->edit, L"Initial body");
    mark_dirty(note, DIRTY_TEXT);
    CHECK(save_note(note) && note->record.persisted);
    CHECK(store_record_path(&app_store, &note->record, md_path));
    WideCharToMultiByte(CP_UTF8, 0, note->record.id, -1, id_u8, STORE_ID_CAP, NULL, NULL);

    /* 1. Clean note (!dirty): external edit reloads silently and subsequent #tag edit saves cleanly */
    CHECK(!note->dirty && !note->tags_dirty && !note->external_conflict);
    snprintf(ext_buf, sizeof(ext_buf), "---\nid: %s\ntitle: Project\n---\nEdited externally\n", id_u8);
    CHECK(store_write_atomic(md_path, ext_buf, strlen(ext_buf)));
    CHECK(store_record_changed_on_disk(&app_store, &note->record));
    CHECK(reload_if_changed_externally_while_clean(note));
    CHECK(!note->external_conflict && !note->dirty && !note->save_failed);
    CHECK(set_tags(note, L"work"));
    CHECK(save_note(note) && !note->external_conflict);

    /* 2. Conflict -> Keep Open -> no loop on focus loss -> WM_CLOSE (x) always unblocked */
    g_conflict_prompts = 0;
    g_conflict_next_choice = CONFLICT_CHOICE_KEEP_OPEN;
    conflict_prompt_hook = test_conflict_hook;

    CHECK(store_record_path(&app_store, &note->record, md_path));
    snprintf(ext_buf, sizeof(ext_buf), "---\nid: %s\ntitle: Project\n---\nExternal conflict 1\n", id_u8);
    CHECK(store_write_atomic(md_path, ext_buf, strlen(ext_buf)));
    SetWindowTextW(note->edit, L"Local unsaved 1");
    mark_dirty(note, DIRTY_TEXT);
    CHECK(!save_note(note) && app_store.last_save_conflict && note->external_conflict && note->save_failed);
    prompt_external_conflict_if_needed(note);
    CHECK(g_conflict_prompts == 1 && note->conflict_prompt_dismissed && note->external_conflict);
    /* Focus loss & repeated prompt calls must not loop */
    SendMessageW(note->edit, WM_KILLFOCUS, 0, 0);
    prompt_external_conflict_if_needed(note);
    CHECK(g_conflict_prompts == 1);
    /* WM_CLOSE (x) must close cleanly without re-opening prompt */
    {
        wchar_t saved_id[STORE_ID_CAP];
        wcscpy_s(saved_id, STORE_ID_CAP, note->record.id);
        SendMessageW(note->window, WM_CLOSE, 0, 0);
        CHECK(find_note(saved_id) == NULL);
        CHECK(g_conflict_prompts == 1);

        /* 3. Conflict -> Reload from Disk restores disk text and clears conflict */
        note = open_note_at(saved_id, 0, TRUE, NULL);
        CHECK(note != NULL && !note->external_conflict);
        if (!note) goto cleanup;
        CHECK(store_record_path(&app_store, &note->record, md_path));
        snprintf(ext_buf, sizeof(ext_buf), "---\nid: %s\ntitle: Project\n---\nFresh from disk\n", id_u8);
        CHECK(store_write_atomic(md_path, ext_buf, strlen(ext_buf)));
        SetWindowTextW(note->edit, L"Stale local 2");
        mark_dirty(note, DIRTY_TEXT);
        CHECK(!save_note(note) && note->external_conflict);
        g_conflict_next_choice = CONFLICT_CHOICE_RELOAD;
        prompt_external_conflict_if_needed(note);
        CHECK(g_conflict_prompts == 2 && !note->external_conflict && !note->save_failed && !note->dirty);
        SetWindowTextW(note->edit, L"Followup after reload");
        mark_dirty(note, DIRTY_TEXT);
        CHECK(save_note(note) && !note->external_conflict);

        /* 4. Conflict -> Overwrite Disk writes local edits and clears conflict */
        CHECK(store_record_path(&app_store, &note->record, md_path));
        snprintf(ext_buf, sizeof(ext_buf), "---\nid: %s\ntitle: Project\n---\nWill be overwritten\n", id_u8);
        CHECK(store_write_atomic(md_path, ext_buf, strlen(ext_buf)));
        SetWindowTextW(note->edit, L"Keep local overwrite");
        mark_dirty(note, DIRTY_TEXT);
        CHECK(!save_note(note) && note->external_conflict);
        g_conflict_next_choice = CONFLICT_CHOICE_OVERWRITE;
        prompt_external_conflict_if_needed(note);
        CHECK(g_conflict_prompts == 3 && !note->external_conflict && !note->save_failed && !note->dirty);
        CHECK(store_read_file(md_path, &disk_buf, &disk_len, 64 * 1024));
        CHECK(disk_buf != NULL && strstr(disk_buf, "Keep local overwrite") != NULL);
        free(disk_buf);
        disk_buf = NULL;

        /* 5. Conflict -> Trash / delete_archived_note is always unblocked */
        snprintf(ext_buf, sizeof(ext_buf), "---\nid: %s\ntitle: Project\n---\nExternal before trash\n", id_u8);
        CHECK(store_write_atomic(md_path, ext_buf, strlen(ext_buf)));
        SetWindowTextW(note->edit, L"Dirty before trash");
        mark_dirty(note, DIRTY_TEXT);
        CHECK(!save_note(note) && note->external_conflict);
        CHECK(save_all_non_conflicted());
        CHECK(delete_archived_note(saved_id));
        CHECK(find_note(saved_id) == NULL && app_store.record_count == 0);
    }

cleanup:
    free(disk_buf);
    conflict_prompt_hook = NULL;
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
    test_shared_config_sync_and_smart_root();
    test_default_inbox_and_startup_backfill();
    test_local_promotion_and_legacy_fallback();
    test_welcome_note_with_populated_cloud();
    test_external_conflict_no_loop_and_clean_reload();

    DestroyWindow(controller);
    printf("win_m7a_checks: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
