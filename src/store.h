#ifndef JOTILLA_STORE_H
#define JOTILLA_STORE_H

#include <windows.h>
#include <stdbool.h>
#include <stddef.h>
#include "core/md_doc.h"
#include "core/config_routes.h"
#include "tags.h"

#define STORE_PATH_CAP 1024
#define STORE_ID_CAP 80
#define STORE_NAME_CAP 260

typedef struct StoreFolder {
    CfgRouteOrigin origin;
    wchar_t tag[TAG_NAME_CAP];
    wchar_t dir[STORE_PATH_CAP];
    wchar_t rel_path[STORE_PATH_CAP];
    wchar_t display_name[STORE_PATH_CAP];
    wchar_t folder_key[STORE_PATH_CAP];
    BOOL shadowed;
} StoreFolder;

typedef struct StoreRecord {
    wchar_t id[STORE_ID_CAP];
    wchar_t filename[STORE_NAME_CAP];
    wchar_t dir[STORE_PATH_CAP];
    wchar_t folder_key[STORE_PATH_CAP];
    CfgRouteOrigin route_origin;
    wchar_t route_tag[TAG_NAME_CAP];
    wchar_t *title;
    wchar_t *display_title;
    wchar_t *tags; /* ordered, lowercase, deduplicated, ';' separated */
    char created_iso[32];
    char updated_iso[32];
    unsigned created_day;
    unsigned calendar_date;
    int palette;
    int color;
    BOOL persisted;
    BOOL has_frontmatter;
    MdYamlExtra *yaml_extras;
    size_t yaml_extra_count;
    unsigned revision;
} StoreRecord;

typedef struct StoreFileVersion {
    BOOL exists;
    DWORD size_high;
    DWORD size_low;
    FILETIME mtime;
    FILETIME ctime;
} StoreFileVersion;

typedef struct StoreTrackEntry {
    wchar_t id[STORE_ID_CAP];
    StoreFileVersion version;
    unsigned char hash[32];
    BOOL has_hash;
    BOOL has_pending_reloc;
    wchar_t reloc_dir[STORE_PATH_CAP];
    wchar_t reloc_filename[STORE_NAME_CAP];
    wchar_t reloc_folder_key[STORE_PATH_CAP];
    CfgRouteOrigin reloc_origin;
    wchar_t reloc_tag[TAG_NAME_CAP];
} StoreTrackEntry;

typedef struct StoreSelfDelete {
    wchar_t path_key[STORE_PATH_CAP];
    ULONGLONG tick_ms;
} StoreSelfDelete;

typedef struct StoreConflictItem {
    wchar_t id[STORE_ID_CAP];
    BOOL deleted;
} StoreConflictItem;

typedef struct StoreExternalChanges {
    BOOL routes_changed;
    wchar_t (*added_ids)[STORE_ID_CAP];
    size_t added_count;
    wchar_t (*updated_ids)[STORE_ID_CAP];
    size_t updated_count;
    wchar_t (*removed_ids)[STORE_ID_CAP];
    size_t removed_count;
    StoreConflictItem *conflicts;
    size_t conflict_count;
} StoreExternalChanges;

typedef BOOL (*StoreDirtyCallback)(const wchar_t *id, void *ctx);

typedef struct Store {
    wchar_t local_config_path[STORE_PATH_CAP];
    wchar_t fallback_dir[STORE_PATH_CAP];
    wchar_t active_dir[STORE_PATH_CAP];
    wchar_t sync_root[STORE_PATH_CAP];
    wchar_t routes_path[STORE_PATH_CAP];
    wchar_t default_rel[STORE_PATH_CAP];
    BOOL has_sync_root;

    CfgLocalConfig local_cfg;
    CfgSharedRoutes shared_cfg;

    StoreFolder *folders;
    size_t folder_count;
    StoreFolder *configured_routes;
    size_t configured_route_count;

    StoreRecord *records;
    size_t record_count;
    size_t record_cap;

    StoreTrackEntry *tracked;
    size_t tracked_count;
    size_t tracked_cap;
    StoreSelfDelete *self_deletes;
    size_t self_delete_count;
    size_t self_delete_cap;
    StoreFileVersion routes_version;
    unsigned char routes_hash[32];
    BOOL has_routes_hash;
    BOOL last_save_conflict;

    BOOL testing;
} Store;

typedef struct StoreWindowState {
    BOOL has_geometry;
    int x, y, w, h;
    BOOL has_open;
    BOOL open;
    BOOL has_collapsed;
    BOOL collapsed;
    BOOL has_pinned;
    BOOL pinned;
    BOOL has_opacity;
    int opacity;
    BOOL has_size;
    int size;
    BOOL has_scroll;
    BOOL scroll;
} StoreWindowState;

/* UTF-8 / UTF-16 helpers (caller frees allocated output with free()). */
_Success_(return != FALSE)
BOOL store_utf16_to_utf8(_In_opt_z_ const wchar_t *src,
                         _Outptr_result_nullonfailure_ char **out_utf8,
                         _Out_opt_ size_t *out_len);
_Success_(return != FALSE)
BOOL store_utf8_to_utf16(_In_reads_opt_(len) const char *src, size_t len,
                         _Outptr_result_nullonfailure_ wchar_t **out_wide,
                         _Out_opt_ size_t *out_len);
BOOL store_read_file(const wchar_t *path, char **out_buf, size_t *out_len, size_t max_bytes);
BOOL store_write_atomic(const wchar_t *path, const void *data, size_t len);
BOOL store_ensure_dir(const wchar_t *dir);

/* Color mapping (identical to macOS: pastel names for palette 0, "P:C" otherwise). */
void store_color_name(int palette, int color, char out[32]);
BOOL store_parse_color(const char *name, int *out_palette, int *out_color);
void store_format_utc_now(char out_iso[32], unsigned *out_ymd);
void store_generate_id(wchar_t out_id[STORE_ID_CAP], char out_iso[32], unsigned *out_ymd);

/* Ordered tag normalization (preserves user order for tag routing priority). */
BOOL store_normalize_tags(const wchar_t *input, wchar_t output[TAGS_CAP]);

/* Lifecycle */
void store_init_empty(Store *store);
void store_free(Store *store);
BOOL store_open(Store *store, const wchar_t *local_config_path, const wchar_t *fallback_dir);
BOOL store_reload(Store *store);

/* Record lookup and path helpers */
StoreRecord *store_find(Store *store, const wchar_t *id);
const StoreRecord *store_find_const(const Store *store, const wchar_t *id);
BOOL store_record_path(const Store *store, const StoreRecord *rec, wchar_t out_path[STORE_PATH_CAP]);
BOOL store_record_init_new(const Store *store, StoreRecord *rec, int palette, int color);
void store_record_free_fields(StoreRecord *rec);
BOOL store_record_copy(StoreRecord *dst, const StoreRecord *src);

/* Read / Save / Serialize / Delete */
void store_sha256(const void *data, size_t len, unsigned char out_hash[32]);
BOOL store_read_body(Store *store, StoreRecord *rec, char **out_body_utf8, size_t *out_len);
BOOL store_reload_note(Store *store, StoreRecord *rec, char **out_body_utf8, size_t *out_len);
BOOL store_record_changed_on_disk(Store *store, const StoreRecord *rec);
BOOL store_serialize_markdown(const StoreRecord *rec, const char *body_utf8, size_t body_len,
                              char **out_buf, size_t *out_len);
BOOL store_save_note(Store *store, StoreRecord *rec, const char *body_utf8, size_t body_len);
BOOL store_force_save_note(Store *store, StoreRecord *rec, const char *body_utf8, size_t body_len);
BOOL store_remove_note(Store *store, const wchar_t *id);
BOOL store_discard_deleted_record(Store *store, const wchar_t *id);

/* External change reconciliation */
void store_external_changes_free(StoreExternalChanges *changes);
BOOL store_external_changes_any(const StoreExternalChanges *changes);
BOOL store_reconcile_external(Store *store,
                              const wchar_t *const *changed_paths, size_t changed_count,
                              StoreDirtyCallback is_dirty, void *dirty_ctx,
                              StoreExternalChanges *out_changes);

/* Local config window & app state */
BOOL store_get_window_state(const Store *store, const wchar_t *id, StoreWindowState *out);
BOOL store_set_window_state(Store *store, const wchar_t *id, const StoreWindowState *ws);
BOOL store_remove_window_state(Store *store, const wchar_t *id);
const char *store_get_app_state(const Store *store, const char *key);
int store_get_app_int(const Store *store, const char *key, int fallback);
BOOL store_set_app_state(Store *store, const char *key, const char *value);
BOOL store_set_app_int(Store *store, const char *key, int value);
BOOL store_save_local_config(Store *store);

/* Sync root & tag routing */
BOOL store_set_sync_root(Store *store, const wchar_t *sync_root_dir, BOOL *out_detected_routes);
BOOL store_set_default_dir(Store *store, const wchar_t *folder_path);
BOOL store_classify_folder(const Store *store, const wchar_t *folder_path,
                           CfgRouteOrigin *out_origin, wchar_t stored_path[STORE_PATH_CAP]);
BOOL store_assign_tag_route(Store *store, const wchar_t *tag, const wchar_t *folder_path,
                            CfgRouteOrigin *out_origin, unsigned *out_moved_count);
BOOL store_remove_tag_route(Store *store, const wchar_t *tag, CfgRouteOrigin origin);
size_t store_count_promotable_local_routes(const Store *store);
BOOL store_promote_local_routes(Store *store, const wchar_t *only_tag, size_t *out_promoted);
BOOL store_build_tag_catalog(const Store *store, TagCatalog *catalog);

#endif /* JOTILLA_STORE_H */
