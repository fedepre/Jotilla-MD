/* End-to-end Windows M7b verification suite:
 * SHA-256, self-write detection, external reconciliation, ReadDirectoryChangesW watcher,
 * silent reload, discrete conflict banner UI, and bidirectional Mac <-> Windows sync simulation. */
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
    if (swprintf_s(out, PATH_CAP, L"%s\\jotilla-m7b-%s-%lu-%llu",
                   tmp, tag, GetCurrentProcessId(), GetTickCount64()) < 0) return FALSE;
    return store_ensure_dir(out);
}

static void sha256_to_hex(const unsigned char hash[32], char out_hex[65]) {
    static const char kHex[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 32; ++i) {
        out_hex[i * 2] = kHex[(hash[i] >> 4) & 0xF];
        out_hex[i * 2 + 1] = kHex[hash[i] & 0xF];
    }
    out_hex[64] = '\0';
}

/* --------------------------------------------------------------------------
 * 1. SHA-256 & Self-Write Detection
 * -------------------------------------------------------------------------- */
static void test_sha256_and_self_writes(void) {
    unsigned char hash[32];
    char hex[65];
    wchar_t root[PATH_CAP], cfg[PATH_CAP], fb[PATH_CAP], sync_dir[PATH_CAP];
    wchar_t route_a[PATH_CAP], route_retro[PATH_CAP];
    wchar_t path1[PATH_CAP], path2[PATH_CAP];
    Store s;
    StoreRecord r1, r_retro;
    StoreExternalChanges changes = {0};
    BOOL detected = FALSE;
    CfgRouteOrigin origin = CFG_ORIGIN_DEFAULT;
    unsigned moved = 0;

    store_sha256("", 0, hash);
    sha256_to_hex(hash, hex);
    CHECK(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);

    store_sha256("abc", 3, hash);
    sha256_to_hex(hash, hex);
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    CHECK(make_temp_root(root, L"self"));
    swprintf_s(cfg, PATH_CAP, L"%s\\local_config.json", root);
    swprintf_s(fb, PATH_CAP, L"%s\\notes", root);
    swprintf_s(sync_dir, PATH_CAP, L"%s\\CloudDrive", root);
    swprintf_s(route_a, PATH_CAP, L"%s\\CloudDrive\\ClientA", root);
    swprintf_s(route_retro, PATH_CAP, L"%s\\CloudDrive\\RetroDir", root);

    CHECK(store_open(&s, cfg, fb));
    s.testing = TRUE;
    CHECK(store_set_sync_root(&s, sync_dir, &detected));
    CHECK(store_assign_tag_route(&s, L"cliente-a", route_a, &origin, &moved));
    /* Self-write to routes.json must reconcile with zero changes */
    {
        const wchar_t *rp[1] = {s.routes_path};
        CHECK(store_reconcile_external(&s, rp, 1, NULL, NULL, &changes));
        CHECK(!store_external_changes_any(&changes));
        store_external_changes_free(&changes);
    }

    store_record_init_new(&s, &r1, 0, 0);
    r1.title = _wcsdup(L"Self Write Base");
    CHECK(store_save_note(&s, &r1, "Body base\n", 10));
    CHECK(store_reconcile_external(&s, NULL, 0, NULL, NULL, &changes));
    CHECK(!store_external_changes_any(&changes));
    store_external_changes_free(&changes);

    /* Identical-byte rewrite with new mtime ignored by hash check */
    CHECK(store_record_path(&s, &r1, path1));
    {
        char *raw = NULL;
        size_t raw_len = 0;
        const wchar_t *p[1] = {path1};
        CHECK(store_read_file(path1, &raw, &raw_len, 1024 * 1024));
        Sleep(25);
        CHECK(store_write_atomic(path1, raw, raw_len));
        free(raw);
        CHECK(store_reconcile_external(&s, p, 1, NULL, NULL, &changes));
        CHECK(!store_external_changes_any(&changes));
        store_external_changes_free(&changes);
        /* Local save must still succeed after identical-byte touch */
        CHECK(store_save_note(&s, &r1, "Body updated\n", 13));
    }

    /* Title-driven rename self-write ignored */
    CHECK(store_record_path(&s, &r1, path1));
    free(r1.title);
    r1.title = _wcsdup(L"Self Renamed Title");
    CHECK(store_save_note(&s, &r1, "Body updated\n", 13));
    CHECK(store_record_path(&s, &r1, path2));
    CHECK(_wcsicmp(path1, path2) != 0);
    {
        const wchar_t *paths[2] = {path1, path2};
        CHECK(store_reconcile_external(&s, paths, 2, NULL, NULL, &changes));
        CHECK(!store_external_changes_any(&changes));
        store_external_changes_free(&changes);
    }

    /* Tag-move self-write ignored */
    wcscpy_s(path1, PATH_CAP, path2);
    r1.tags = _wcsdup(L"cliente-a");
    CHECK(store_save_note(&s, &r1, "Moved body\n", 11));
    CHECK(store_record_path(&s, &r1, path2));
    CHECK(_wcsicmp(r1.dir, route_a) == 0);
    {
        const wchar_t *paths[2] = {path1, path2};
        CHECK(store_reconcile_external(&s, paths, 2, NULL, NULL, &changes));
        CHECK(!store_external_changes_any(&changes));
        store_external_changes_free(&changes);
    }

    /* Retroactive route relocation self-write ignored */
    store_record_init_new(&s, &r_retro, 0, 1);
    r_retro.title = _wcsdup(L"Retro Note");
    r_retro.tags = _wcsdup(L"retro");
    CHECK(store_save_note(&s, &r_retro, "Retro body\n", 11));
    CHECK(store_assign_tag_route(&s, L"retro", route_retro, &origin, &moved));
    CHECK(moved == 1);
    CHECK(store_reconcile_external(&s, NULL, 0, NULL, NULL, &changes));
    CHECK(!store_external_changes_any(&changes));
    store_external_changes_free(&changes);

    /* Self delete ignored */
    CHECK(store_remove_note(&s, r1.id));
    {
        const wchar_t *p[1] = {path2};
        CHECK(store_reconcile_external(&s, p, 1, NULL, NULL, &changes));
        CHECK(!store_external_changes_any(&changes));
        store_external_changes_free(&changes);
    }

    store_record_free_fields(&r1);
    store_record_free_fields(&r_retro);
    store_free(&s);
    remove_tree(root);
}

/* --------------------------------------------------------------------------
 * 2. External Reconciliation, Cross-Folder Moves, Conflicts & routes.json
 * -------------------------------------------------------------------------- */
typedef struct DirtySet {
    const wchar_t *dirty_id;
} DirtySet;

static BOOL test_dirty_cb(const wchar_t *id, void *ctx) {
    const DirtySet *ds = (const DirtySet *)ctx;
    return (ds && ds->dirty_id && wcscmp(id, ds->dirty_id) == 0);
}

static void test_reconcile_and_conflicts(void) {
    wchar_t root[PATH_CAP], cfg[PATH_CAP], fb[PATH_CAP], sync_dir[PATH_CAP];
    wchar_t route_a[PATH_CAP], route_b[PATH_CAP], ext_file[PATH_CAP], moved_file[PATH_CAP], b_file[PATH_CAP];
    Store s;
    StoreExternalChanges changes = {0};
    BOOL detected = FALSE;
    CfgRouteOrigin origin = CFG_ORIGIN_DEFAULT;
    unsigned moved = 0;
    DirtySet ds = {NULL};
    StoreRecord ai_copy = {0};
    char *body = NULL;
    size_t body_len = 0;

    CHECK(make_temp_root(root, L"reconcile"));
    swprintf_s(cfg, PATH_CAP, L"%s\\local_config.json", root);
    swprintf_s(fb, PATH_CAP, L"%s\\notes", root);
    swprintf_s(sync_dir, PATH_CAP, L"%s\\Cloud", root);
    swprintf_s(route_a, PATH_CAP, L"%s\\Cloud\\ClientA", root);
    swprintf_s(route_b, PATH_CAP, L"%s\\Cloud\\ClientB", root);

    CHECK(store_open(&s, cfg, fb));
    s.testing = TRUE;
    CHECK(store_set_sync_root(&s, sync_dir, &detected));
    CHECK(store_assign_tag_route(&s, L"cliente-a", route_a, &origin, &moved));

    /* External .md creation without frontmatter */
    swprintf_s(ext_file, PATH_CAP, L"%s\\ai-notes.md", route_a);
    {
        const char *c = "# Analisi AI\nGenerata da agente\n";
        const wchar_t *p[1] = {ext_file};
        CHECK(store_write_atomic(ext_file, c, strlen(c)));
        CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
        CHECK(changes.added_count == 1);
        CHECK(wcscmp(changes.added_ids[0], L"ai-notes") == 0);
        store_external_changes_free(&changes);
    }
    {
        const StoreRecord *rec = store_find_const(&s, L"ai-notes");
        CHECK(rec != NULL);
        CHECK(rec && rec->display_title && wcscmp(rec->display_title, L"Analisi AI") == 0);
        CHECK(rec && rec->tags && wcscmp(rec->tags, L"cliente-a") == 0);
        CHECK(rec && store_record_copy(&ai_copy, rec));
    }

    /* External edit on clean note */
    {
        unsigned prev_rev = ai_copy.revision;
        const char *c = "# Analisi AI\nAggiornata v1\n";
        const wchar_t *p[1] = {ext_file};
        Sleep(25);
        CHECK(store_write_atomic(ext_file, c, strlen(c)));
        CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
        CHECK(changes.updated_count == 1 && wcscmp(changes.updated_ids[0], L"ai-notes") == 0);
        store_external_changes_free(&changes);
        CHECK(store_reload_note(&s, &ai_copy, &body, &body_len));
        CHECK(ai_copy.revision > prev_rev);
        CHECK(body && strstr(body, "Aggiornata v1") != NULL);
        free(body); body = NULL;
    }

    /* External edit on dirty note -> conflict, stale save blocked, force save wins */
    ds.dirty_id = L"ai-notes";
    {
        const char *c = "# Analisi AI\nVersione esterna v2\n";
        const wchar_t *p[1] = {ext_file};
        Sleep(25);
        CHECK(store_write_atomic(ext_file, c, strlen(c)));
        CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
        CHECK(changes.conflict_count == 1 && wcscmp(changes.conflicts[0].id, L"ai-notes") == 0 && !changes.conflicts[0].deleted);
        store_external_changes_free(&changes);
        CHECK(!store_save_note(&s, &ai_copy, "Bozza locale bloccata", 21));
        CHECK(s.last_save_conflict == TRUE);
        CHECK(store_force_save_note(&s, &ai_copy, "Bozza locale vincente", 21));
    }

    /* Reload resolution after external edit on dirty note */
    {
        const char *c = "# Analisi AI\nVersione esterna v3\n";
        const wchar_t *p[1] = {ext_file};
        Sleep(25);
        CHECK(store_write_atomic(ext_file, c, strlen(c)));
        CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
        CHECK(changes.conflict_count == 1 && !changes.conflicts[0].deleted);
        store_external_changes_free(&changes);
        CHECK(store_reload_note(&s, &ai_copy, &body, &body_len));
        CHECK(body && strstr(body, "Versione esterna v3") != NULL);
        free(body); body = NULL;
    }

    /* Save with frontmatter so YAML id is persisted, then test cross-folder external move */
    CHECK(store_save_note(&s, &ai_copy, "# Analisi AI\nCon frontmatter\n", 29));
    swprintf_s(moved_file, PATH_CAP, L"%s\\%s", s.active_dir, ai_copy.filename);
    CHECK(MoveFileW(ext_file, moved_file));
    ds.dirty_id = NULL;
    {
        const wchar_t *p[1] = {ext_file};
        CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
        CHECK(changes.updated_count == 1 && wcscmp(changes.updated_ids[0], L"ai-notes") == 0);
        store_external_changes_free(&changes);
        CHECK(store_reload_note(&s, &ai_copy, &body, &body_len));
        CHECK(_wcsicmp(ai_copy.dir, s.active_dir) == 0);
        free(body); body = NULL;
    }

    /* Cross-folder external move while dirty -> pending_reloc + force_save deletes relocated copy */
    CHECK(MoveFileW(moved_file, ext_file));
    ds.dirty_id = L"ai-notes";
    {
        const wchar_t *p[1] = {moved_file};
        CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
        CHECK(changes.conflict_count == 1 && !changes.conflicts[0].deleted);
        store_external_changes_free(&changes);
        free(ai_copy.tags);
        ai_copy.tags = NULL;
        CHECK(store_force_save_note(&s, &ai_copy, "# Analisi AI\nTenuta in Inbox\n", 29));
        CHECK(GetFileAttributesW(ext_file) == INVALID_FILE_ATTRIBUTES);
        CHECK(GetFileAttributesW(moved_file) != INVALID_FILE_ATTRIBUTES);
    }

    /* External deletion while dirty -> deleted conflict -> discard */
    CHECK(DeleteFileW(moved_file));
    {
        const wchar_t *p[1] = {moved_file};
        CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
        CHECK(changes.conflict_count == 1 && changes.conflicts[0].deleted);
        store_external_changes_free(&changes);
        CHECK(store_discard_deleted_record(&s, L"ai-notes"));
        CHECK(store_find_const(&s, L"ai-notes") == NULL);
    }

    /* External deletion while clean -> removed_ids */
    {
        StoreRecord r_clean;
        wchar_t clean_path[PATH_CAP];
        store_record_init_new(&s, &r_clean, 0, 2);
        r_clean.title = _wcsdup(L"Clean Delete");
        CHECK(store_save_note(&s, &r_clean, "Delete me", 9));
        CHECK(store_record_path(&s, &r_clean, clean_path));
        CHECK(DeleteFileW(clean_path));
        ds.dirty_id = NULL;
        {
            const wchar_t *p[1] = {clean_path};
            CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
            CHECK(changes.removed_count == 1 && wcscmp(changes.removed_ids[0], r_clean.id) == 0);
            CHECK(store_find_const(&s, r_clean.id) == NULL);
            store_external_changes_free(&changes);
        }
        store_record_free_fields(&r_clean);
    }

    /* Self-write when saving a note with a brand-new shared tag updates routes.json without external changes */
    {
        StoreRecord r_tag;
        wchar_t t_path[PATH_CAP];
        store_record_init_new(&s, &r_tag, 0, 2);
        r_tag.title = _wcsdup(L"Tagged Note");
        r_tag.tags = _wcsdup(L"nuovo-tag-sync");
        CHECK(store_save_note(&s, &r_tag, "Tag body", 8));
        CHECK(store_record_path(&s, &r_tag, t_path));
        {
            const wchar_t *paths[2] = {t_path, s.routes_path};
            CHECK(store_reconcile_external(&s, paths, 2, test_dirty_cb, &ds, &changes));
            CHECK(!store_external_changes_any(&changes));
            store_external_changes_free(&changes);
        }
        CHECK(store_remove_note(&s, r_tag.id));
        store_record_free_fields(&r_tag);
    }

    /* External routes.json update adding #cliente-b, known tag "from-mac", and new note */
    {
        const char *new_routes =
            "{\n"
            "  \"default\": \"Jotilla/Inbox\",\n"
            "  \"routes\": {\n"
            "    \"cliente-a\": \"ClientA\",\n"
            "    \"cliente-b\": \"ClientB\"\n"
            "  },\n"
            "  \"tags\": [\"from-mac\"]\n"
            "}\n";
        const char *b_md = "# Nota B\nContenuto B\n";
        const wchar_t *p[1] = {s.routes_path};
        TagCatalog cat = {0};
        const TagCount *results[4];
        CHECK(store_ensure_dir(route_b));
        swprintf_s(b_file, PATH_CAP, L"%s\\b-note.md", route_b);
        CHECK(store_write_atomic(b_file, b_md, strlen(b_md)));
        Sleep(25);
        CHECK(store_write_atomic(s.routes_path, new_routes, strlen(new_routes)));
        CHECK(store_reconcile_external(&s, p, 1, test_dirty_cb, &ds, &changes));
        CHECK(changes.routes_changed == TRUE);
        CHECK(changes.added_count == 1 && wcscmp(changes.added_ids[0], L"b-note") == 0);
        {
            const StoreRecord *br = store_find_const(&s, L"b-note");
            CHECK(br && br->tags && wcscmp(br->tags, L"cliente-b") == 0);
        }
        CHECK(store_build_tag_catalog(&s, &cat));
        CHECK(tags_suggest(&cat, L"from-", L"", results, 4) == 1 && wcscmp(results[0]->name, L"from-mac") == 0);
        tags_catalog_free(&cat);
        store_external_changes_free(&changes);
    }

    store_record_free_fields(&ai_copy);
    store_free(&s);
    remove_tree(root);
}

/* --------------------------------------------------------------------------
 * 3. Native ReadDirectoryChangesW Watcher
 * -------------------------------------------------------------------------- */
static volatile LONG g_watch_hits = 0;

static LRESULT CALLBACK watch_test_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_APP + 50) {
        InterlockedIncrement(&g_watch_hits);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void test_native_watcher(void) {
    wchar_t root[PATH_CAP], dir_a[PATH_CAP], dir_b[PATH_CAP], dir_future[PATH_CAP], cfg_dir[PATH_CAP];
    wchar_t tmp_file[PATH_CAP], txt_file[PATH_CAP], md_file[PATH_CAP], routes_file[PATH_CAP], fut_file[PATH_CAP];
    WNDCLASSW cls = {0};
    HWND hwnd;
    Watcher *w;
    const wchar_t *dirs[4];
    ULONGLONG deadline;
    WatcherBatch *batch;

    CHECK(make_temp_root(root, L"watcher"));
    swprintf_s(dir_a, PATH_CAP, L"%s\\Inbox", root);
    swprintf_s(dir_b, PATH_CAP, L"%s\\ClientA", root);
    swprintf_s(cfg_dir, PATH_CAP, L"%s\\Jotilla", root);
    swprintf_s(dir_future, PATH_CAP, L"%s\\Future\\Sub", root);
    CHECK(store_ensure_dir(dir_a));
    CHECK(store_ensure_dir(dir_b));
    CHECK(store_ensure_dir(cfg_dir));

    cls.lpfnWndProc = watch_test_proc;
    cls.hInstance = instance;
    cls.lpszClassName = L"Jotilla.WatchTest";
    RegisterClassW(&cls);
    hwnd = CreateWindowExW(0, L"Jotilla.WatchTest", L"", WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, instance, NULL);
    CHECK(hwnd != NULL);

    g_watch_hits = 0;
    w = watcher_create(hwnd, WM_APP + 50);
    CHECK(w != NULL);
    watcher_set_debounce_ms(w, 60);
    dirs[0] = dir_a;
    dirs[1] = dir_b;
    dirs[2] = cfg_dir;
    dirs[3] = dir_future;
    CHECK(watcher_watch_directories(w, dirs, 4));
    CHECK(watcher_is_running(w));
    pump(120);

    /* Ignored: dotfiles and non-.md files */
    swprintf_s(tmp_file, PATH_CAP, L"%s\\.jotilla-tmp-123.md", dir_a);
    swprintf_s(txt_file, PATH_CAP, L"%s\\ignore.txt", dir_a);
    CHECK(store_write_atomic(tmp_file, "tmp", 3));
    CHECK(store_write_atomic(txt_file, "txt", 3));
    pump(220);
    CHECK(g_watch_hits == 0);

    /* Relevant: .md file */
    swprintf_s(md_file, PATH_CAP, L"%s\\live.md", dir_b);
    CHECK(store_write_atomic(md_file, "# Live\n", 7));
    deadline = GetTickCount64() + 3000u;
    while (g_watch_hits == 0 && GetTickCount64() < deadline) pump(20);
    CHECK(g_watch_hits > 0);
    batch = watcher_take_batch(w);
    CHECK(batch != NULL && (batch->full_rescan || batch->path_count > 0));
    watcher_batch_free(batch);

    /* Relevant: routes.json */
    g_watch_hits = 0;
    swprintf_s(routes_file, PATH_CAP, L"%s\\routes.json", cfg_dir);
    CHECK(store_write_atomic(routes_file, "{\"default\":\"Jotilla/Inbox\",\"routes\":{}}\n", 40));
    deadline = GetTickCount64() + 3000u;
    while (g_watch_hits == 0 && GetTickCount64() < deadline) pump(20);
    CHECK(g_watch_hits > 0);
    watcher_batch_free(watcher_take_batch(w));

    /* Relevant: future folder created after watch started (via nearest existing ancestor) */
    g_watch_hits = 0;
    CHECK(store_ensure_dir(dir_future));
    swprintf_s(fut_file, PATH_CAP, L"%s\\from-ancestor.md", dir_future);
    CHECK(store_write_atomic(fut_file, "# Future\n", 9));
    deadline = GetTickCount64() + 3000u;
    while (g_watch_hits == 0 && GetTickCount64() < deadline) pump(20);
    CHECK(g_watch_hits > 0);
    watcher_batch_free(watcher_take_batch(w));

    watcher_destroy(w);
    DestroyWindow(hwnd);
    UnregisterClassW(L"Jotilla.WatchTest", instance);
    remove_tree(root);
}

/* --------------------------------------------------------------------------
 * 4. Full Win32 UI Integration: Silent Reload, Conflict Banner & Explorer
 * -------------------------------------------------------------------------- */
static void test_ui_watcher_and_conflict_banner(void) {
    wchar_t root[PATH_CAP], cfg[PATH_CAP], fb[PATH_CAP], note_path[PATH_CAP];
    Note *note;
    HWND browser;
    ULONGLONG deadline;
    char *ser = NULL;
    size_t ser_len = 0;
    unsigned rev_before;

    CHECK(make_temp_root(root, L"ui"));
    swprintf_s(cfg, PATH_CAP, L"%s\\local_config.json", root);
    swprintf_s(fb, PATH_CAP, L"%s\\notes", root);

    CHECK(store_open(&app_store, cfg, fb));
    app_store.testing = TRUE;
    load_preferences();
    app_watcher = watcher_create(controller, WATCHER_NOTIFY_MESSAGE);
    CHECK(app_watcher != NULL);
    watcher_set_debounce_ms(app_watcher, 60);
    update_watcher();

    note = new_note();
    CHECK(note != NULL);
    if (!note) goto cleanup;

    note->validating = TRUE;
    CHECK(md_richedit_load(note->edit, note->document, "# Iniziale\nCorpo base", 21, ink_color(note)));
    note->validating = FALSE;
    CHECK(remember_text(note));
    mark_dirty(note, DIRTY_TEXT);
    CHECK(save_note(note));
    CHECK(store_record_path(&app_store, &note->record, note_path));

    browser = browse_notes();
    CHECK(browser != NULL);
    pump(120);

    /* Clean external edit -> silent reload updates editor, color, and Explorer without banner */
    rev_before = note->record.revision;
    {
        char ext_buf[1024];
        sprintf_s(ext_buf, sizeof(ext_buf),
                  "---\nid: %ls\ntitle: Titolo Esterno\ncreated: 2026-12-11T10:00:00Z\nupdated: 2026-12-11T10:05:00Z\ncolor: purple\n---\n\nAggiornato silenziosamente\n",
                  note->record.id);
        Sleep(25);
        CHECK(store_write_atomic(note_path, ext_buf, strlen(ext_buf)));
    }
    deadline = GetTickCount64() + 3000u;
    while (note->record.revision == rev_before && GetTickCount64() < deadline) pump(20);
    CHECK(note->record.revision > rev_before);
    CHECK(!note->external_conflict);
    CHECK(note->record.palette == 0 && note->record.color == 4);
    CHECK(md_richedit_serialize(note->edit, note->document, &ser, &ser_len));
    CHECK(ser && strstr(ser, "Aggiornato silenziosamente") != NULL);
    free(ser); ser = NULL;

    /* Dirty local edit + external edit -> conflict banner appears ("Reload" / "Keep") */
    SetWindowTextW(note->edit, L"Modifica locale dirty");
    CHECK(remember_text(note));
    mark_dirty(note, DIRTY_TEXT);
    KillTimer(note->window, SAVE_TIMER); /* simulate unsaved dirty state before debounce fires */
    {
        char ext_buf[1024];
        sprintf_s(ext_buf, sizeof(ext_buf),
                  "---\nid: %ls\ntitle: Conflitto\ncreated: 2026-12-11T10:00:00Z\nupdated: 2026-12-11T10:06:00Z\ncolor: yellow\n---\n\nVersione esterna conflitto\n",
                  note->record.id);
        Sleep(25);
        CHECK(store_write_atomic(note_path, ext_buf, strlen(ext_buf)));
    }
    deadline = GetTickCount64() + 3000u;
    while (!note->external_conflict && GetTickCount64() < deadline) pump(20);
    CHECK(note->external_conflict && !note->external_deleted);
    CHECK((GetWindowLongPtrW(note->conflict_primary, GWL_STYLE) & WS_VISIBLE) != 0 &&
          (GetWindowLongPtrW(note->conflict_secondary, GWL_STYLE) & WS_VISIBLE) != 0);
    CHECK(!save_note(note));

    /* Folding hides banner buttons, expanding restores them */
    toggle_note(note);
    CHECK(note->collapsed);
    CHECK((GetWindowLongPtrW(note->conflict_primary, GWL_STYLE) & WS_VISIBLE) == 0 &&
          (GetWindowLongPtrW(note->conflict_secondary, GWL_STYLE) & WS_VISIBLE) == 0);
    toggle_note(note);
    CHECK(!note->collapsed);
    CHECK((GetWindowLongPtrW(note->conflict_primary, GWL_STYLE) & WS_VISIBLE) != 0 &&
          (GetWindowLongPtrW(note->conflict_secondary, GWL_STYLE) & WS_VISIBLE) != 0);

    /* Resolve via Keep (secondary button) -> local wins and banner hides */
    SendMessageW(note->window, WM_COMMAND, MAKEWPARAM(IDC_CONFLICT_SECONDARY, BN_CLICKED), (LPARAM)note->conflict_secondary);
    CHECK(!note->external_conflict);
    CHECK((GetWindowLongPtrW(note->conflict_primary, GWL_STYLE) & WS_VISIBLE) == 0);
    CHECK(store_record_path(&app_store, &note->record, note_path));
    {
        char *disk = NULL;
        size_t dlen = 0;
        CHECK(store_read_file(note_path, &disk, &dlen, 1024 * 1024));
        CHECK(disk && strstr(disk, "Modifica locale dirty") != NULL);
        free(disk);
    }

    /* Dirty local edit + external edit -> resolve via Reload (primary button) */
    SetWindowTextW(note->edit, L"Altra bozza locale");
    CHECK(remember_text(note));
    mark_dirty(note, DIRTY_TEXT);
    KillTimer(note->window, SAVE_TIMER);
    {
        char ext_buf[1024];
        sprintf_s(ext_buf, sizeof(ext_buf),
                  "---\nid: %ls\ntitle: Ricaricata\ncreated: 2026-12-11T10:00:00Z\nupdated: 2026-12-11T10:07:00Z\ncolor: green\n---\n\nContenuto ricaricato\n",
                  note->record.id);
        Sleep(25);
        CHECK(store_write_atomic(note_path, ext_buf, strlen(ext_buf)));
    }
    deadline = GetTickCount64() + 3000u;
    while (!note->external_conflict && GetTickCount64() < deadline) pump(20);
    CHECK(note->external_conflict);
    SendMessageW(note->window, WM_COMMAND, MAKEWPARAM(IDC_CONFLICT_PRIMARY, BN_CLICKED), (LPARAM)note->conflict_primary);
    CHECK(!note->external_conflict);
    CHECK(note->record.palette == 0 && note->record.color == 2);
    CHECK(md_richedit_serialize(note->edit, note->document, &ser, &ser_len));
    CHECK(ser && strstr(ser, "Contenuto ricaricato") != NULL);
    free(ser); ser = NULL;

    /* Dirty local edit + external delete -> "Removed externally" -> Keep resurrection, then Close */
    SetWindowTextW(note->edit, L"Salva da eliminazione");
    CHECK(remember_text(note));
    mark_dirty(note, DIRTY_TEXT);
    KillTimer(note->window, SAVE_TIMER);
    CHECK(DeleteFileW(note_path));
    deadline = GetTickCount64() + 3000u;
    while (!note->external_conflict && GetTickCount64() < deadline) pump(20);
    CHECK(note->external_conflict && note->external_deleted);
    {
        wchar_t b1[32] = {0}, b2[32] = {0};
        GetWindowTextW(note->conflict_primary, b1, 32);
        GetWindowTextW(note->conflict_secondary, b2, 32);
        CHECK(wcscmp(b1, L"Keep") == 0 && wcscmp(b2, L"Close") == 0);
    }
    /* Keep resurrects file */
    SendMessageW(note->window, WM_COMMAND, MAKEWPARAM(IDC_CONFLICT_PRIMARY, BN_CLICKED), (LPARAM)note->conflict_primary);
    CHECK(!note->external_conflict);
    CHECK(store_record_path(&app_store, &note->record, note_path));
    CHECK(GetFileAttributesW(note_path) != INVALID_FILE_ATTRIBUTES);

    /* Delete again while dirty -> Close discards note and destroys window */
    SetWindowTextW(note->edit, L"Chiudi dopo delete");
    CHECK(remember_text(note));
    mark_dirty(note, DIRTY_TEXT);
    KillTimer(note->window, SAVE_TIMER);
    CHECK(DeleteFileW(note_path));
    deadline = GetTickCount64() + 3000u;
    while (!note->external_conflict && GetTickCount64() < deadline) pump(20);
    CHECK(note->external_conflict && note->external_deleted);
    SendMessageW(note->window, WM_COMMAND, MAKEWPARAM(IDC_CONFLICT_SECONDARY, BN_CLICKED), (LPARAM)note->conflict_secondary);
    pump(40);
    CHECK(notes == NULL);

cleanup:
    archive_close();
    while (notes) destroy_note(notes);
    pump(30);
    if (app_watcher) {
        watcher_destroy(app_watcher);
        app_watcher = NULL;
    }
    store_free(&app_store);
    remove_tree(root);
}

/* --------------------------------------------------------------------------
 * 5. Bidirectional Mac <-> Windows Sync Simulation via routes.json
 * -------------------------------------------------------------------------- */
static void test_cross_platform_sync_simulation(void) {
    wchar_t root[PATH_CAP], win_cfg[PATH_CAP], win_fb[PATH_CAP], cloud[PATH_CAP];
    wchar_t mac_dir[PATH_CAP], ai_dir[PATH_CAP], win_dir[PATH_CAP], jot_dir[PATH_CAP];
    wchar_t routes_path[PATH_CAP], mac_note[PATH_CAP], ai_note[PATH_CAP];
    BOOL detected = FALSE;
    ULONGLONG deadline;
    Note *n_mac;
    CfgRouteOrigin origin = CFG_ORIGIN_DEFAULT;
    unsigned moved = 0;

    CHECK(make_temp_root(root, L"sync"));
    swprintf_s(win_cfg, PATH_CAP, L"%s\\win_appdata\\local_config.json", root);
    swprintf_s(win_fb, PATH_CAP, L"%s\\win_local\\notes", root);
    swprintf_s(cloud, PATH_CAP, L"%s\\CloudDrive", root);
    swprintf_s(jot_dir, PATH_CAP, L"%s\\Jotilla", cloud);
    swprintf_s(mac_dir, PATH_CAP, L"%s\\MacFolder\\Sub", cloud);
    swprintf_s(ai_dir, PATH_CAP, L"%s\\Agents\\Notes", cloud);
    swprintf_s(win_dir, PATH_CAP, L"%s\\WinFolder\\Notes", cloud);
    CHECK(store_ensure_dir(jot_dir));
    CHECK(store_ensure_dir(mac_dir));
    CHECK(store_ensure_dir(ai_dir));
    CHECK(store_ensure_dir(win_dir));

    /* Pre-populate CloudDrive as if synced from macOS */
    swprintf_s(routes_path, PATH_CAP, L"%s\\routes.json", jot_dir);
    {
        const char *mac_routes =
            "{\n"
            "  \"default\": \"Jotilla/Inbox\",\n"
            "  \"routes\": {\n"
            "    \"mac-tag\": \"MacFolder/Sub\"\n"
            "  }\n"
            "}\n";
        CHECK(store_write_atomic(routes_path, mac_routes, strlen(mac_routes)));
    }
    swprintf_s(mac_note, PATH_CAP, L"%s\\20261210 - Nota da Mac.md", mac_dir);
    {
        const char *mac_md =
            "---\n"
            "id: 20261210-120000-ab12\n"
            "title: Nota da Mac\n"
            "created: 2026-12-10T12:00:00Z\n"
            "updated: 2026-12-10T12:05:00Z\n"
            "tags: [mac-tag]\n"
            "color: \"13:4\"\n"
            "priority: high\n"
            "---\n\n"
            "# Titolo Mac\n"
            "- [x] Sync da macOS\n";
        CHECK(store_write_atomic(mac_note, mac_md, strlen(mac_md)));
    }

    /* Windows onboarding detects existing routes.json */
    CHECK(store_open(&app_store, win_cfg, win_fb));
    app_store.testing = TRUE;
    CHECK(store_set_sync_root(&app_store, cloud, &detected));
    CHECK(detected == TRUE);
    load_preferences();
    app_watcher = watcher_create(controller, WATCHER_NOTIFY_MESSAGE);
    CHECK(app_watcher != NULL);
    watcher_set_debounce_ms(app_watcher, 60);
    update_watcher();
    pump(100);

    /* Open Mac note on Windows, verify 13:4 color and YAML extra preserved on save */
    n_mac = open_note_at(L"20261210-120000-ab12", 0, TRUE, NULL);
    CHECK(n_mac != NULL);
    if (n_mac) {
        CHECK(n_mac->record.palette == 13 && n_mac->record.color == 4);
        CHECK(n_mac->record.yaml_extra_count == 1);
        SetWindowTextW(n_mac->edit, L"# Titolo Mac\nAggiornato su Windows");
        CHECK(remember_text(n_mac));
        mark_dirty(n_mac, DIRTY_TEXT);
        CHECK(save_note(n_mac));
        {
            char *raw = NULL;
            size_t rlen = 0;
            CHECK(store_read_file(mac_note, &raw, &rlen, 1024 * 1024));
            CHECK(raw && strstr(raw, "priority: high") != NULL);
            CHECK(raw && strstr(raw, "13:4") != NULL);
            free(raw);
        }
    }

    /* Mac creates a new route + note while Windows is running -> Windows watcher picks it up live */
    swprintf_s(ai_note, PATH_CAP, L"%s\\mac-added.md", ai_dir);
    {
        const char *ai_md = "# Nuova da Mac\nCreata dopo onboarding.\n";
        const char *mac_routes_v2 =
            "{\n"
            "  \"default\": \"Jotilla/Inbox\",\n"
            "  \"routes\": {\n"
            "    \"mac-tag\": \"MacFolder/Sub\",\n"
            "    \"ai-agent\": \"Agents/Notes\"\n"
            "  }\n"
            "}\n";
        CHECK(store_write_atomic(ai_note, ai_md, strlen(ai_md)));
        Sleep(25);
        CHECK(store_write_atomic(routes_path, mac_routes_v2, strlen(mac_routes_v2)));
    }
    deadline = GetTickCount64() + 3000u;
    while (!store_find_const(&app_store, L"mac-added") && GetTickCount64() < deadline) pump(20);
    {
        const StoreRecord *added = store_find_const(&app_store, L"mac-added");
        CHECK(added != NULL);
        CHECK(added && added->tags && wcscmp(added->tags, L"ai-agent") == 0);
    }

    /* Windows assigns #win-tag -> WinFolder/Notes -> routes.json retains strictly POSIX '/' */
    CHECK(store_assign_tag_route(&app_store, L"win-tag", win_dir, &origin, &moved));
    CHECK(origin == CFG_ORIGIN_SHARED);
    {
        char *rbuf = NULL;
        size_t rlen = 0;
        CHECK(store_read_file(routes_path, &rbuf, &rlen, 1024 * 1024));
        CHECK(rbuf != NULL);
        if (rbuf) {
            CHECK(strstr(rbuf, "\"WinFolder/Notes\"") != NULL);
            CHECK(strstr(rbuf, "\"MacFolder/Sub\"") != NULL);
            CHECK(strstr(rbuf, "\"Agents/Notes\"") != NULL);
            CHECK(strchr(rbuf, '\\') == NULL); /* Zero Windows backslashes in shared routes.json */
            free(rbuf);
        }
    }

    while (notes) destroy_note(notes);
    pump(30);
    if (app_watcher) {
        watcher_destroy(app_watcher);
        app_watcher = NULL;
    }
    store_free(&app_store);
    remove_tree(root);
}

int main(void) {
    testing = TRUE;
    instance = GetModuleHandleW(NULL);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CHECK(register_classes());
    controller = CreateWindowExW(WS_EX_TOOLWINDOW, APP_CLASS, L"JotillaM7bTest", WS_OVERLAPPED,
                                 0, 0, 0, 0, NULL, NULL, instance, NULL);
    CHECK(controller != NULL);

    test_sha256_and_self_writes();
    test_reconcile_and_conflicts();
    test_native_watcher();
    test_ui_watcher_and_conflict_banner();
    test_cross_platform_sync_simulation();

    DestroyWindow(controller);
    printf("win_m7b_checks: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
