#include "core/config_routes.h"
#include "core/json_lite.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                        \
    } while (0)

#define CHECK_STR_EQ(a, b)                                                       \
    do {                                                                         \
        const char *_a = (a);                                                    \
        const char *_b = (b);                                                    \
        ++g_checks;                                                              \
        if (!_a || !_b || strcmp(_a, _b) != 0) {                                 \
            ++g_failures;                                                        \
            fprintf(stderr, "FAIL %s:%d: '%s' != '%s'\n",                        \
                    __FILE__, __LINE__, _a ? _a : "(null)", _b ? _b : "(null)"); \
        }                                                                        \
    } while (0)

static void test_json_lite_roundtrip_and_edge_cases(void) {
    const char *raw =
        "\xEF\xBB\xBF"
        "{\n"
        "  \"str\": \"C:\\\\Users\\\\Mario\\\\caff\\u00e8 \\uD83D\\uDE80\",\n"
        "  \"neg\": -120,\n"
        "  \"zero\": 0,\n"
        "  \"flt\": 3.5,\n"
        "  \"flag\": true,\n"
        "  \"nothing\": null,\n"
        "  \"arr\": [1, \"two\", false, {}],\n"
        "  \"dup\": 1,\n"
        "  \"dup\": 2\n"
        "}\n";

    JsonValue *v = NULL;
    CHECK(json_parse(raw, strlen(raw), &v) == JSON_OK);
    CHECK(v && v->type == JSON_OBJECT);

    const JsonValue *s = json_object_get(v, "str");
    CHECK(s && s->type == JSON_STRING);
    CHECK_STR_EQ(s->u.string.data, "C:\\Users\\Mario\\caffè 🚀");

    const JsonValue *neg = json_object_get(v, "neg");
    CHECK(neg && neg->type == JSON_NUMBER && neg->u.number.is_int && neg->u.number.i64 == -120);

    const JsonValue *zero = json_object_get(v, "zero");
    CHECK(zero && zero->type == JSON_NUMBER && zero->u.number.is_int && zero->u.number.i64 == 0);

    const JsonValue *flt = json_object_get(v, "flt");
    CHECK(flt && flt->type == JSON_NUMBER && !flt->u.number.is_int && flt->u.number.num == 3.5);

    const JsonValue *flag = json_object_get(v, "flag");
    CHECK(flag && flag->type == JSON_BOOL && flag->u.boolean == true);

    const JsonValue *nothing = json_object_get(v, "nothing");
    CHECK(nothing && nothing->type == JSON_NULL);

    const JsonValue *dup = json_object_get(v, "dup");
    CHECK(dup && dup->type == JSON_NUMBER && dup->u.number.i64 == 2);

    /* Key order preserved: "dup" updated in place, not moved to end. */
    CHECK(v->u.object.count == 8);
    CHECK_STR_EQ(v->u.object.members[7].key, "dup");

    char *ser = NULL;
    size_t ser_len = 0;
    CHECK(json_serialize(v, true, &ser, &ser_len) == JSON_OK);
    CHECK(strstr(ser, "\"neg\": -120") != NULL);
    CHECK(strstr(ser, "{}") != NULL);

    JsonValue *v2 = NULL;
    CHECK(json_parse(ser, ser_len, &v2) == JSON_OK);
    CHECK_STR_EQ(json_object_get(v2, "str")->u.string.data, "C:\\Users\\Mario\\caffè 🚀");
    CHECK(json_object_get(v2, "neg")->u.number.i64 == -120);

    CHECK(json_object_remove(v2, "nothing") == true);
    CHECK(json_object_remove(v2, "missing") == false);
    CHECK(json_object_get(v2, "nothing") == NULL);

    free(ser);
    json_free(v2);
    json_free(v);

    /* Malformed JSON rejections */
    const char *bad_cases[] = {
        "",
        "{",
        "{\"a\": 1,}",
        "[1, 2,]",
        "{\"a\": +1}",
        "{\"a\": 01}",
        "{\"a\": NaN}",
        "{\"a\": \"unterminated}",
        "{\"a\": \"ctrl\nchar\"}",
        "{\"a\": \"\\uD800\"}",
        "{\"a\": \"\\uDC00\"}",
        "{\"a\": 1} trailing"
    };
    for (size_t i = 0; i < sizeof(bad_cases) / sizeof(bad_cases[0]); ++i) {
        JsonValue *bad = NULL;
        CHECK(json_parse(bad_cases[i], strlen(bad_cases[i]), &bad) == JSON_ERR_SYNTAX);
        CHECK(bad == NULL);
    }

    /* Excessive nesting (> 64) rejected */
    char deep[200];
    for (int i = 0; i < 70; ++i) deep[i] = '[';
    for (int i = 0; i < 70; ++i) deep[70 + i] = ']';
    deep[140] = '\0';
    JsonValue *deep_val = NULL;
    CHECK(json_parse(deep, 140, &deep_val) == JSON_ERR_SYNTAX);
}

static void test_path_normalization_and_relpath(void) {
    CHECK(cfg_path_is_absolute("/Users/mario/Drive"));
    CHECK(cfg_path_is_absolute("C:\\Users\\Mario"));
    CHECK(cfg_path_is_absolute("c:/Users/Mario"));
    CHECK(cfg_path_is_absolute("\\\\Server\\Share\\Notes"));
    CHECK(cfg_path_is_absolute("//Server/Share/Notes"));
    CHECK(!cfg_path_is_absolute("Jotilla/Inbox"));
    CHECK(!cfg_path_is_absolute("C:relative"));
    CHECK(!cfg_path_is_absolute(""));
    CHECK(!cfg_path_is_absolute(NULL));

    char *p = NULL;
    CHECK(cfg_path_normalize("c:\\Users\\Mario\\.\\Drive\\..\\Drive2/", CFG_SEP_POSIX, &p) == CFG_OK);
    CHECK_STR_EQ(p, "C:/Users/Mario/Drive2");
    free(p);

    CHECK(cfg_path_normalize("/Users//mario/./Drive/", CFG_SEP_WINDOWS, &p) == CFG_OK);
    CHECK_STR_EQ(p, "\\Users\\mario\\Drive");
    free(p);

    CHECK(cfg_path_normalize("\\\\Server\\Share\\Sub\\..\\Notes\\", CFG_SEP_POSIX, &p) == CFG_OK);
    CHECK_STR_EQ(p, "//Server/Share/Notes");
    free(p);

    CHECK(cfg_path_normalize("C:\\..\\..\\Windows", CFG_SEP_POSIX, &p) == CFG_OK);
    CHECK_STR_EQ(p, "C:/Windows");
    free(p);

    CHECK(cfg_path_normalize("/", CFG_SEP_POSIX, &p) == CFG_OK);
    CHECK_STR_EQ(p, "/");
    free(p);

    CHECK(cfg_path_normalize("c:\\", CFG_SEP_WINDOWS, &p) == CFG_OK);
    CHECK_STR_EQ(p, "C:\\");
    free(p);

    /* Relative path normalization */
    CHECK(cfg_relpath_normalize("Clienti\\ClienteA\\_notes\\", &p) == CFG_OK);
    CHECK_STR_EQ(p, "Clienti/ClienteA/_notes");
    free(p);

    CHECK(cfg_relpath_normalize("./Jotilla/Sub/../Inbox/", &p) == CFG_OK);
    CHECK_STR_EQ(p, "Jotilla/Inbox");
    free(p);

    CHECK(cfg_relpath_normalize("a/..", &p) == CFG_OK);
    CHECK_STR_EQ(p, ".");
    free(p);

    /* Rejected relative paths */
    CHECK(cfg_relpath_normalize("../secret", &p) == CFG_ERR_INVALID_PATH);
    CHECK(cfg_relpath_normalize("a/../../secret", &p) == CFG_ERR_INVALID_PATH);
    CHECK(cfg_relpath_normalize("/Users/mario", &p) == CFG_ERR_INVALID_PATH);
    CHECK(cfg_relpath_normalize("C:\\Users\\mario", &p) == CFG_ERR_INVALID_PATH);
    CHECK(cfg_relpath_normalize("\\\\Server\\Share", &p) == CFG_ERR_INVALID_PATH);
    CHECK(cfg_relpath_normalize("C:relative", &p) == CFG_ERR_INVALID_PATH);
    CHECK(cfg_relpath_normalize("", &p) == CFG_ERR_INVALID_PATH);

    /* cfg_path_make_relative: inside, equal, prefix-boundary trap, outside */
    bool inside = false;
    char *rel = NULL;
    CHECK(cfg_path_make_relative("/Users/mario/Google Drive",
                                 "/Users/mario/Google Drive/Clienti/ClienteA/_notes/",
                                 false, &inside, &rel) == CFG_OK);
    CHECK(inside == true);
    CHECK_STR_EQ(rel, "Clienti/ClienteA/_notes");
    free(rel);

    CHECK(cfg_path_make_relative("C:\\Users\\Mario\\Google Drive",
                                 "c:\\users\\mario\\google drive\\Clienti\\ClienteA\\_notes",
                                 true, &inside, &rel) == CFG_OK);
    CHECK(inside == true);
    CHECK_STR_EQ(rel, "Clienti/ClienteA/_notes");
    free(rel);

    /* Prefix-boundary trap: /Drive vs /Drive2 must NOT match! */
    CHECK(cfg_path_make_relative("/Users/mario/Drive",
                                 "/Users/mario/Drive2/sub",
                                 false, &inside, &rel) == CFG_OK);
    CHECK(inside == false);
    CHECK(rel == NULL);

    /* Same directory -> "." */
    CHECK(cfg_path_make_relative("/Users/mario/Drive/",
                                 "/Users/mario/Drive",
                                 false, &inside, &rel) == CFG_OK);
    CHECK(inside == true);
    CHECK_STR_EQ(rel, ".");
    free(rel);

    /* Different Windows drives -> outside */
    CHECK(cfg_path_make_relative("C:\\Drive", "D:\\Drive\\Notes", true, &inside, &rel) == CFG_OK);
    CHECK(inside == false);
    CHECK(rel == NULL);

    /* Case-sensitive mismatch vs case-insensitive match */
    CHECK(cfg_path_make_relative("/Users/Mario/Drive", "/Users/mario/Drive/Notes", false, &inside, &rel) == CFG_OK);
    CHECK(inside == false);
    CHECK(cfg_path_make_relative("/Users/Mario/Drive", "/Users/mario/Drive/Notes", true, &inside, &rel) == CFG_OK);
    CHECK(inside == true);
    CHECK_STR_EQ(rel, "Notes");
    free(rel);

    /* Resolve & routes file helper */
    CHECK(cfg_path_resolve("C:\\Users\\Mario\\Google Drive", "Clienti/ClienteA/_notes", CFG_SEP_WINDOWS, &p) == CFG_OK);
    CHECK_STR_EQ(p, "C:\\Users\\Mario\\Google Drive\\Clienti\\ClienteA\\_notes");
    free(p);

    CHECK(cfg_routes_file_path("/Users/mario/Google Drive", CFG_SEP_POSIX, &p) == CFG_OK);
    CHECK_STR_EQ(p, "/Users/mario/Google Drive/Jotilla-MD/routes.json");
    free(p);

    CHECK(cfg_legacy_routes_file_path("/Users/mario/Google Drive", CFG_SEP_POSIX, &p) == CFG_OK);
    CHECK_STR_EQ(p, "/Users/mario/Google Drive/Jotilla/routes.json");
    free(p);

    CHECK(cfg_paths_equal("/Users/mario/Drive/", "/Users/mario/a/../Drive", false));
    CHECK(cfg_paths_equal("C:\\Users\\Mario\\Drive", "c:/users/mario/drive/", true));
    CHECK(!cfg_paths_equal("/Users/mario/Drive", "/Users/mario/Drive2", true));
}

static void test_local_config_spec_4_1_roundtrip(void) {
    const char *spec_json =
        "{\n"
        "  \"sync_root\": \"C:\\\\Users\\\\Mario\\\\Google Drive\",\n"
        "  \"local_routes\": {\n"
        "    \"bozze-locali\": \"C:\\\\Users\\\\Mario\\\\Desktop\\\\Bozze\"\n"
        "  },\n"
        "  \"window_state\": {\n"
        "    \"20261126-104500-a1b2\": { \"x\": 120, \"y\": 80, \"w\": 360, \"h\": 420, \"open\": true }\n"
        "  }\n"
        "}\n";

    CfgLocalConfig cfg;
    CHECK(cfg_local_parse(spec_json, strlen(spec_json), &cfg) == CFG_OK);
    CHECK_STR_EQ(cfg.sync_root, "C:\\Users\\Mario\\Google Drive");
    CHECK(cfg.local_route_count == 1);
    CHECK_STR_EQ(cfg_local_get_route(&cfg, "#Bozze-Locali"), "C:\\Users\\Mario\\Desktop\\Bozze");

    const CfgWindowState *ws = cfg_local_get_window_state(&cfg, "20261126-104500-a1b2");
    CHECK(ws != NULL);
    CHECK(ws->has_geometry && ws->x == 120 && ws->y == 80 && ws->w == 360 && ws->h == 420);
    CHECK(ws->has_open && ws->open == true);

    /* Add negative coordinates, window extra, and app_state */
    CHECK(cfg_local_set_window_state(&cfg, "20261127-090000-00ff", true, -50, 10, 320, 280, true, false) == CFG_OK);
    CHECK(cfg_local_set_window_extra(&cfg, "20261127-090000-00ff", "scroll", "1") == CFG_OK);
    CHECK(cfg_local_set_app_state(&cfg, "last_note", "20261126-104500-a1b2") == CFG_OK);

    char *ser = NULL;
    size_t ser_len = 0;
    CHECK(cfg_local_serialize(&cfg, &ser, &ser_len) == CFG_OK);

    CfgLocalConfig cfg2;
    CHECK(cfg_local_parse(ser, ser_len, &cfg2) == CFG_OK);
    CHECK_STR_EQ(cfg2.sync_root, "C:\\Users\\Mario\\Google Drive");
    CHECK_STR_EQ(cfg_local_get_route(&cfg2, "bozze-locali"), "C:\\Users\\Mario\\Desktop\\Bozze");
    const CfgWindowState *ws2 = cfg_local_get_window_state(&cfg2, "20261127-090000-00ff");
    CHECK(ws2 && ws2->has_geometry && ws2->x == -50 && ws2->y == 10 && ws2->w == 320 && ws2->h == 280);
    CHECK(ws2->has_open && ws2->open == false);
    CHECK(ws2->extra_count == 1);
    CHECK_STR_EQ(ws2->extras[0].key, "scroll");
    CHECK_STR_EQ(ws2->extras[0].value, "1");
    CHECK_STR_EQ(cfg_local_get_app_state(&cfg2, "last_note"), "20261126-104500-a1b2");

    CHECK(cfg_local_remove_route(&cfg2, "bozze-locali") == true);
    CHECK(cfg_local_remove_route(&cfg2, "bozze-locali") == false);
    CHECK(cfg_local_remove_window_state(&cfg2, "20261127-090000-00ff") == true);
    CHECK(cfg_local_get_window_state(&cfg2, "20261127-090000-00ff") == NULL);

    free(ser);
    cfg_local_free(&cfg2);
    cfg_local_free(&cfg);

    /* Empty {} config & invalid rejections */
    CHECK(cfg_local_parse("{}", 2, &cfg) == CFG_OK);
    CHECK(cfg.sync_root == NULL && cfg.local_route_count == 0 && cfg.window_state_count == 0);
    cfg_local_free(&cfg);

    CHECK(cfg_local_parse("{\"sync_root\": \"relative/path\"}", 30, &cfg) == CFG_ERR_INVALID_PATH);
    CHECK(cfg_local_parse("[]", 2, &cfg) == CFG_ERR_SYNTAX);
}

static void test_shared_routes_spec_4_2_roundtrip(void) {
    const char *spec_json =
        "{\n"
        "  \"default\": \"Jotilla/Inbox\",\n"
        "  \"routes\": {\n"
        "    \"cliente-a\": \"Clienti/ClienteA/_notes\",\n"
        "    \"cliente-b\": \"Clienti/ClienteB/_notes\",\n"
        "    \"personale\": \"Note/Personale\"\n"
        "  }\n"
        "}\n";

    CfgSharedRoutes shared;
    CHECK(cfg_shared_parse(spec_json, strlen(spec_json), &shared) == CFG_OK);
    CHECK_STR_EQ(shared.default_dir, "Jotilla/Inbox");
    CHECK(shared.route_count == 3);
    CHECK_STR_EQ(cfg_shared_get_route(&shared, "cliente-a"), "Clienti/ClienteA/_notes");
    CHECK_STR_EQ(cfg_shared_get_route(&shared, "#Cliente-B"), "Clienti/ClienteB/_notes");
    CHECK_STR_EQ(cfg_shared_get_route(&shared, "personale"), "Note/Personale");

    char *ser = NULL;
    size_t ser_len = 0;
    CHECK(cfg_shared_serialize(&shared, &ser, &ser_len) == CFG_OK);

    CfgSharedRoutes shared2;
    CHECK(cfg_shared_parse(ser, ser_len, &shared2) == CFG_OK);
    CHECK_STR_EQ(shared2.default_dir, "Jotilla/Inbox");
    CHECK(shared2.route_count == 3);
    CHECK_STR_EQ(cfg_shared_get_route(&shared2, "cliente-a"), "Clienti/ClienteA/_notes");

    /* Mutate & remove */
    CHECK(cfg_shared_set_route(&shared2, " #Nuovo-Tag ", "Progetti\\Nuovo\\") == CFG_OK);
    CHECK_STR_EQ(cfg_shared_get_route(&shared2, "nuovo-tag"), "Progetti/Nuovo");
    CHECK(cfg_shared_remove_route(&shared2, "cliente-b") == true);
    CHECK(cfg_shared_get_route(&shared2, "cliente-b") == NULL);

    free(ser);
    cfg_shared_free(&shared2);
    cfg_shared_free(&shared);

    /* Reject absolute paths or .. traversal inside routes.json */
    const char *abs_bad = "{\"default\": \"/Users/mario/Inbox\", \"routes\": {}}";
    CHECK(cfg_shared_parse(abs_bad, strlen(abs_bad), &shared) == CFG_ERR_INVALID_PATH);
    const char *trav_bad = "{\"default\": \"Jotilla/Inbox\", \"routes\": {\"x\": \"../outside\"}}";
    CHECK(cfg_shared_parse(trav_bad, strlen(trav_bad), &shared) == CFG_ERR_INVALID_PATH);
    const char *win_bad = "{\"default\": \"Jotilla/Inbox\", \"routes\": {\"x\": \"C:\\\\Abs\"}}";
    CHECK(cfg_shared_parse(win_bad, strlen(win_bad), &shared) == CFG_ERR_INVALID_PATH);
}

static void test_folder_classification_and_assignment(void) {
    CfgLocalConfig local;
    CfgSharedRoutes shared;
    cfg_local_init(&local);
    cfg_shared_init(&shared);

    CHECK(cfg_local_set_sync_root(&local, "/Users/mario/Google Drive") == CFG_OK);

    /* 1. Assign a tag to a folder inside sync_root -> shared relative route */
    CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
    char *stored = NULL;
    CHECK(cfg_assign_tag_folder(&local, &shared, "#Cliente-A",
                                "/Users/mario/Google Drive/Clienti/ClienteA/_notes",
                                false, &origin, &stored) == CFG_OK);
    CHECK(origin == CFG_ORIGIN_SHARED);
    CHECK_STR_EQ(stored, "Clienti/ClienteA/_notes");
    CHECK_STR_EQ(cfg_shared_get_route(&shared, "cliente-a"), "Clienti/ClienteA/_notes");
    CHECK(cfg_local_get_route(&local, "cliente-a") == NULL);
    free(stored);

    /* 2. Assign a tag to a folder outside sync_root -> local_routes (preserves shared route) */
    CHECK(cfg_assign_tag_folder(&local, &shared, "cliente-a",
                                "/Users/mario/Desktop/ClienteA_Locale",
                                false, &origin, &stored) == CFG_OK);
    CHECK(origin == CFG_ORIGIN_LOCAL);
    CHECK(cfg_local_get_route(&local, "cliente-a") != NULL);
    /* Shared route remains intact for other devices */
    CHECK_STR_EQ(cfg_shared_get_route(&shared, "cliente-a"), "Clienti/ClienteA/_notes");
    free(stored);

    /* 3. Re-assigning inside sync_root removes the local override so cloud route wins */
    CHECK(cfg_assign_tag_folder(&local, &shared, "cliente-a",
                                "/Users/mario/Google Drive/Clienti/ClienteA_V2",
                                false, &origin, &stored) == CFG_OK);
    CHECK(origin == CFG_ORIGIN_SHARED);
    CHECK_STR_EQ(stored, "Clienti/ClienteA_V2");
    CHECK_STR_EQ(cfg_shared_get_route(&shared, "cliente-a"), "Clienti/ClienteA_V2");
    CHECK(cfg_local_get_route(&local, "cliente-a") == NULL);
    free(stored);

    /* 4. Unset sync_root -> any absolute folder goes to local_routes */
    CHECK(cfg_local_set_sync_root(&local, NULL) == CFG_OK);
    CHECK(cfg_assign_tag_folder(&local, &shared, "offline",
                                "/Users/mario/Notes/Offline",
                                false, &origin, &stored) == CFG_OK);
    CHECK(origin == CFG_ORIGIN_LOCAL);
    CHECK(cfg_local_get_route(&local, "offline") != NULL);
    free(stored);

    cfg_shared_free(&shared);
    cfg_local_free(&local);
}

static void test_tag_routing_priority_and_folders(void) {
    CfgLocalConfig local;
    CfgSharedRoutes shared;
    cfg_local_init(&local);
    cfg_shared_init(&shared);

    CHECK(cfg_local_set_sync_root(&local, "/Users/mario/Google Drive") == CFG_OK);
    CHECK(cfg_shared_set_default(&shared, "Jotilla/Inbox") == CFG_OK);
    CHECK(cfg_shared_set_route(&shared, "cliente-a", "Clienti/ClienteA/_notes") == CFG_OK);
    CHECK(cfg_shared_set_route(&shared, "cliente-b", "Clienti/ClienteB/_notes") == CFG_OK);
    CHECK(cfg_shared_set_route(&shared, "personale", "Note/Personale") == CFG_OK);
    /* Local override for cliente-b + local-only tag bozze-locali */
    CHECK(cfg_local_set_route(&local, "cliente-b", "/Users/mario/Desktop/ClienteB_Local") == CFG_OK);
    CHECK(cfg_local_set_route(&local, "bozze-locali", "/Users/mario/Desktop/Bozze") == CFG_OK);

    /* 1. No tags or unmapped tags -> default */
    CfgResolvedRoute res;
    CHECK(cfg_route_resolve(&local, &shared, NULL, 0, CFG_SEP_POSIX, &res) == CFG_OK);
    CHECK(res.origin == CFG_ORIGIN_DEFAULT);
    CHECK(res.matched_tag == NULL);
    CHECK_STR_EQ(res.resolved_dir, "/Users/mario/Google Drive/Jotilla/Inbox");
    CHECK_STR_EQ(res.relative_dir, "Jotilla/Inbox");
    cfg_resolved_route_free(&res);

    const char *unmapped[] = {"urgente", "todo"};
    CHECK(cfg_route_resolve(&local, &shared, unmapped, 2, CFG_SEP_POSIX, &res) == CFG_OK);
    CHECK(res.origin == CFG_ORIGIN_DEFAULT);
    cfg_resolved_route_free(&res);

    /* 2. Multiple mapped tags: first mapped tag wins ([urgente, personale, cliente-a] -> personale) */
    const char *multi1[] = {"urgente", "#Personale", "cliente-a"};
    CHECK(cfg_route_resolve(&local, &shared, multi1, 3, CFG_SEP_POSIX, &res) == CFG_OK);
    CHECK(res.origin == CFG_ORIGIN_SHARED);
    CHECK_STR_EQ(res.matched_tag, "personale");
    CHECK_STR_EQ(res.resolved_dir, "/Users/mario/Google Drive/Note/Personale");
    CHECK_STR_EQ(res.relative_dir, "Note/Personale");
    cfg_resolved_route_free(&res);

    /* 3. Priority: local_routes > routes.json for the same tag (cliente-b) */
    const char *local_over[] = {"cliente-b", "cliente-a"};
    CHECK(cfg_route_resolve(&local, &shared, local_over, 2, CFG_SEP_POSIX, &res) == CFG_OK);
    CHECK(res.origin == CFG_ORIGIN_LOCAL);
    CHECK_STR_EQ(res.matched_tag, "cliente-b");
    CHECK_STR_EQ(res.resolved_dir, "/Users/mario/Desktop/ClienteB_Local");
    CHECK(res.relative_dir == NULL);
    cfg_resolved_route_free(&res);

    /* 4. First mapped tag wins even if second tag is local ([cliente-a, bozze-locali] -> cliente-a) */
    const char *multi2[] = {"cliente-a", "bozze-locali"};
    CHECK(cfg_route_resolve(&local, &shared, multi2, 2, CFG_SEP_POSIX, &res) == CFG_OK);
    CHECK(res.origin == CFG_ORIGIN_SHARED);
    CHECK_STR_EQ(res.matched_tag, "cliente-a");
    CHECK_STR_EQ(res.resolved_dir, "/Users/mario/Google Drive/Clienti/ClienteA/_notes");
    cfg_resolved_route_free(&res);

    /* 5. Windows separator formatting during resolution */
    CHECK(cfg_local_set_sync_root(&local, "C:\\Users\\Mario\\Google Drive") == CFG_OK);
    CHECK(cfg_route_resolve(&local, &shared, multi1, 3, CFG_SEP_WINDOWS, &res) == CFG_OK);
    CHECK_STR_EQ(res.resolved_dir, "C:\\Users\\Mario\\Google Drive\\Note\\Personale");
    cfg_resolved_route_free(&res);

    /* 6. Unified folder collection & deduplication */
    CHECK(cfg_local_set_sync_root(&local, "/Users/mario/Google Drive") == CFG_OK);
    /* Duplicate path in local_routes pointing to same folder as cliente-a should be deduplicated */
    CHECK(cfg_local_set_route(&local, "alias-a", "/Users/mario/Google Drive/Clienti/ClienteA/_notes") == CFG_OK);
    CfgFolderList folders;
    CHECK(cfg_collect_folders(&local, &shared, CFG_SEP_POSIX, false, &folders) == CFG_OK);
    /* Expected unique folders: Inbox, ClienteA, ClienteB (shared), Personale, ClienteB_Local, Bozze = 6 */
    CHECK(folders.count == 6);
    CHECK(folders.items[0].origin == CFG_ORIGIN_DEFAULT);
    CHECK(folders.items[0].tag == NULL);
    CHECK_STR_EQ(folders.items[0].resolved_dir, "/Users/mario/Google Drive/Jotilla/Inbox");
    cfg_folder_list_free(&folders);

    /* 7. Reverse lookup (external .md tag inference): local > shared > NULL for default */
    CHECK_STR_EQ(cfg_infer_tag_for_folder(&local, &shared, "/Users/mario/Desktop/Bozze/", false), "bozze-locali");
    CHECK_STR_EQ(cfg_infer_tag_for_folder(&local, &shared, "/Users/mario/Google Drive/Note/Personale", false), "personale");
    CHECK(cfg_infer_tag_for_folder(&local, &shared, "/Users/mario/Google Drive/Jotilla/Inbox", false) == NULL);

    /* 8. Missing sync_root error for shared/default resolution, while local route still resolves */
    CHECK(cfg_local_set_sync_root(&local, NULL) == CFG_OK);
    const char *shared_only[] = {"cliente-a"};
    CHECK(cfg_route_resolve(&local, &shared, shared_only, 1, CFG_SEP_POSIX, &res) == CFG_ERR_NO_SYNC_ROOT);
    CHECK(cfg_route_resolve(&local, &shared, NULL, 0, CFG_SEP_POSIX, &res) == CFG_ERR_NO_SYNC_ROOT);
    const char *local_only[] = {"bozze-locali"};
    CHECK(cfg_route_resolve(&local, &shared, local_only, 1, CFG_SEP_POSIX, &res) == CFG_OK);
    CHECK(res.origin == CFG_ORIGIN_LOCAL);
    cfg_resolved_route_free(&res);

    cfg_shared_free(&shared);
    cfg_local_free(&local);
}

typedef struct MockDir {
    const char **existing;
    size_t count;
} MockDir;

static bool mock_exists(const char *filename, void *ctx) {
    const MockDir *dir = (const MockDir *)ctx;
    for (size_t i = 0; i < dir->count; ++i) {
        if (strcmp(dir->existing[i], filename) == 0) {
            return true;
        }
    }
    return false;
}

static bool always_exists(const char *filename, void *ctx) {
    (void)filename;
    (void)ctx;
    return true;
}

static void test_filename_sanitization_and_collisions(void) {
    char *out = NULL;

    CHECK(cfg_sanitize_filename("Piano rilascio Q4.MD", "id1", &out) == CFG_OK);
    CHECK_STR_EQ(out, "Piano rilascio Q4.md");
    free(out);

    CHECK(cfg_sanitize_filename("../../evil/path:name*?.md", "id1", &out) == CFG_OK);
    CHECK_STR_EQ(out, "path-name--.md");
    free(out);

    CHECK(cfg_sanitize_filename("CON.md", "id1", &out) == CFG_OK);
    CHECK_STR_EQ(out, "_CON.md");
    free(out);

    CHECK(cfg_sanitize_filename("nul", "id1", &out) == CFG_OK);
    CHECK_STR_EQ(out, "_nul.md");
    free(out);

    CHECK(cfg_sanitize_filename("   ...  ", "20261127-100000-abcd", &out) == CFG_OK);
    CHECK_STR_EQ(out, "20261127-100000-abcd.md");
    free(out);

    CHECK(cfg_sanitize_filename("", NULL, &out) == CFG_OK);
    CHECK_STR_EQ(out, "note.md");
    free(out);

    /* Collision tests */
    const char *existing[] = {
        "Piano Q4.md",
        "Piano Q4-20261127-100000-a1b2.md",
        "Piano Q4-20261127-100000-a1b2-2.md",
        "20261127-100000-a1b2.md",
        "Solo.md"
    };
    MockDir dir = { existing, sizeof(existing) / sizeof(existing[0]) };

    /* 1. No collision */
    CHECK(cfg_resolve_filename_collision("Nuova Nota.md", "20261127-100000-a1b2", mock_exists, &dir, &out) == CFG_OK);
    CHECK_STR_EQ(out, "Nuova Nota.md");
    free(out);

    /* 2. Collision with id appended when free */
    CHECK(cfg_resolve_filename_collision("Solo.md", "20261127-100000-ffff", mock_exists, &dir, &out) == CFG_OK);
    CHECK_STR_EQ(out, "Solo-20261127-100000-ffff.md");
    free(out);

    /* 3. Secondary collision after <stem>-<id>.md also exists */
    CHECK(cfg_resolve_filename_collision("Piano Q4.md", "20261127-100000-a1b2", mock_exists, &dir, &out) == CFG_OK);
    CHECK_STR_EQ(out, "Piano Q4-20261127-100000-a1b2-3.md");
    free(out);

    /* 4. Filename already equals note_id -> use -2, not id-id */
    CHECK(cfg_resolve_filename_collision("20261127-100000-a1b2.md", "20261127-100000-a1b2", mock_exists, &dir, &out) == CFG_OK);
    CHECK_STR_EQ(out, "20261127-100000-a1b2-2.md");
    free(out);

    /* 5. Collision without note_id -> -2 */
    CHECK(cfg_resolve_filename_collision("Solo.md", NULL, mock_exists, &dir, &out) == CFG_OK);
    CHECK_STR_EQ(out, "Solo-2.md");
    free(out);

    /* Exhaustive collision error */
    CHECK(cfg_resolve_filename_collision("Solo.md", "id1", always_exists, NULL, &out) == CFG_ERR_COLLISION);
    CHECK(out == NULL);
}

static void test_shared_tags_memory_and_copy(void) {
    CfgSharedRoutes cfg;
    CfgSharedRoutes copy;
    bool added = false;
    char *ser = NULL;
    size_t ser_len = 0;

    cfg_shared_init(&cfg);
    CHECK(cfg_shared_set_default(&cfg, "Jotilla/Inbox") == CFG_OK);

    /* Without tags, serialization must omit "tags" for backwards compatibility */
    CHECK(cfg_shared_serialize(&cfg, &ser, &ser_len) == CFG_OK);
    CHECK(strstr(ser, "\"tags\"") == NULL);
    free(ser);
    ser = NULL;

    /* Normalization, sorting, deduplication */
    CHECK(cfg_shared_add_tag(&cfg, " #Work ", &added) == CFG_OK && added == true);
    CHECK(cfg_shared_add_tag(&cfg, "work", &added) == CFG_OK && added == false);
    CHECK(cfg_shared_add_tag(&cfg, "alpha", &added) == CFG_OK && added == true);
    CHECK(cfg_shared_add_tag(&cfg, "Urgente", &added) == CFG_OK && added == true);
    CHECK(cfg.tag_count == 3);
    CHECK_STR_EQ(cfg.tags[0], "alpha");
    CHECK_STR_EQ(cfg.tags[1], "urgente");
    CHECK_STR_EQ(cfg.tags[2], "work");
    CHECK(cfg_shared_has_tag(&cfg, "#ALPHA"));
    CHECK(!cfg_shared_has_tag(&cfg, "missing"));

    CHECK(cfg_shared_serialize(&cfg, &ser, &ser_len) == CFG_OK);
    CHECK(strstr(ser, "\"tags\"") != NULL);

    CfgSharedRoutes parsed;
    CHECK(cfg_shared_parse(ser, ser_len, &parsed) == CFG_OK);
    CHECK(parsed.tag_count == 3);
    CHECK_STR_EQ(parsed.tags[0], "alpha");
    CHECK_STR_EQ(parsed.tags[1], "urgente");
    CHECK_STR_EQ(parsed.tags[2], "work");
    free(ser);
    ser = NULL;

    CHECK(cfg_shared_copy(&parsed, &copy) == CFG_OK);
    CHECK(copy.tag_count == 3);
    CHECK_STR_EQ(copy.default_dir, "Jotilla/Inbox");
    CHECK(cfg_shared_remove_tag(&copy, "urgente") == true);
    CHECK(copy.tag_count == 2);
    CHECK(!cfg_shared_has_tag(&copy, "urgente"));
    CHECK(parsed.tag_count == 3);

    /* Reject malformed "tags" JSON */
    CfgSharedRoutes bad;
    const char *bad_type = "{\"default\":\"Jotilla/Inbox\",\"routes\":{},\"tags\":\"oops\"}";
    CHECK(cfg_shared_parse(bad_type, strlen(bad_type), &bad) == CFG_ERR_SYNTAX);
    const char *bad_el = "{\"default\":\"Jotilla/Inbox\",\"routes\":{},\"tags\":[123]}";
    CHECK(cfg_shared_parse(bad_el, strlen(bad_el), &bad) == CFG_ERR_SYNTAX);

    /* cfg_assign_tag_folder also records shared route tags in shared->tags */
    CfgLocalConfig local;
    cfg_local_init(&local);
    CHECK(cfg_local_set_sync_root(&local, "/Users/mario/Drive") == CFG_OK);
    CHECK(cfg_assign_tag_folder(&local, &parsed, "cliente-x", "/Users/mario/Drive/Clienti/X", false, NULL, NULL) == CFG_OK);
    CHECK(cfg_shared_has_tag(&parsed, "cliente-x"));

    cfg_local_free(&local);
    cfg_shared_free(&copy);
    cfg_shared_free(&parsed);
    cfg_shared_free(&cfg);
}

int main(void) {
    test_json_lite_roundtrip_and_edge_cases();
    test_path_normalization_and_relpath();
    test_local_config_spec_4_1_roundtrip();
    test_shared_routes_spec_4_2_roundtrip();
    test_folder_classification_and_assignment();
    test_tag_routing_priority_and_folders();
    test_filename_sanitization_and_collisions();
    test_shared_tags_memory_and_copy();

    printf("config_routes tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
