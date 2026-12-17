#ifndef JOTILLA_CONFIG_ROUTES_H
#define JOTILLA_CONFIG_ROUTES_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum CfgResult {
    CFG_OK = 0,
    CFG_ERR_NOMEM = 1,
    CFG_ERR_INVALID = 2,
    CFG_ERR_SYNTAX = 3,
    CFG_ERR_INVALID_PATH = 4,
    CFG_ERR_NO_SYNC_ROOT = 5,
    CFG_ERR_COLLISION = 6
} CfgResult;

typedef enum CfgPathSep {
    CFG_SEP_NATIVE = 0,
    CFG_SEP_POSIX = 1,
    CFG_SEP_WINDOWS = 2
} CfgPathSep;

typedef enum CfgRouteOrigin {
    CFG_ORIGIN_DEFAULT = 0,
    CFG_ORIGIN_SHARED = 1,
    CFG_ORIGIN_LOCAL = 2
} CfgRouteOrigin;

typedef struct CfgKV {
    char *key;
    char *value;
} CfgKV;

typedef struct CfgRouteEntry {
    char *tag;
    char *path;
} CfgRouteEntry;

typedef struct CfgWindowState {
    char *note_id;
    bool has_geometry;
    int x;
    int y;
    int w;
    int h;
    bool has_open;
    bool open;
    CfgKV *extras;
    size_t extra_count;
    size_t extra_cap;
} CfgWindowState;

typedef struct CfgLocalConfig {
    char *sync_root;
    CfgRouteEntry *local_routes;
    size_t local_route_count;
    size_t local_route_cap;
    CfgWindowState *window_states;
    size_t window_state_count;
    size_t window_state_cap;
    CfgKV *app_state;
    size_t app_state_count;
    size_t app_state_cap;
} CfgLocalConfig;

typedef struct CfgSharedRoutes {
    char *default_dir;
    CfgRouteEntry *routes;
    size_t route_count;
    size_t route_cap;
    char **tags;
    size_t tag_count;
    size_t tag_cap;
} CfgSharedRoutes;

typedef struct CfgResolvedRoute {
    CfgRouteOrigin origin;
    char *matched_tag;
    char *resolved_dir;
    char *relative_dir;
} CfgResolvedRoute;

typedef struct CfgFolderItem {
    CfgRouteOrigin origin;
    char *tag;
    char *resolved_dir;
    char *relative_dir;
} CfgFolderItem;

typedef struct CfgFolderList {
    CfgFolderItem *items;
    size_t count;
    size_t cap;
} CfgFolderList;

typedef bool (*CfgFileExistsFn)(const char *filename, void *ctx);

/* --------------------------------------------------------------------------
 * Tag & Path Normalization / Cross-Platform Helpers
 * -------------------------------------------------------------------------- */

/* Normalize tag: trim whitespace, strip leading '#', ASCII-lowercase.
   Rejects empty, >= 64 bytes, quotes, embedded '#', or control chars.
   Caller frees *out_tag. */
CfgResult cfg_normalize_tag(const char *raw_tag, char **out_tag);

/* True for POSIX "/...", Windows drive "C:/..." / "C:\...", or UNC "//..." / "\\...". */
bool cfg_path_is_absolute(const char *path);

/* Normalize an absolute or relative path using the requested separator.
   Converts '\' <-> '/', uppercases drive letter, resolves '.' and '..' without
   escaping root, strips trailing separator except root ('/' or 'C:/').
   Caller frees *out_path. */
CfgResult cfg_path_normalize(const char *path, CfgPathSep sep, char **out_path);

/* Normalize a relative path for routes.json with '/'.
   Rejects empty, absolute paths, drive-relative paths ("C:foo"), and '..' escapes.
   Caller frees *out_rel. */
CfgResult cfg_relpath_normalize(const char *rel_path, char **out_rel);

/* Compute path of target_path relative to sync_root (both must be absolute).
   Sets *out_is_inside and, when inside, allocates *out_rel normalized with '/'
   ("." when equal to sync_root). When outside, sets *out_is_inside = false and
   *out_rel = NULL and returns CFG_OK. Caller frees *out_rel. */
CfgResult cfg_path_make_relative(const char *sync_root,
                                 const char *target_path,
                                 bool case_insensitive,
                                 bool *out_is_inside,
                                 char **out_rel);

/* Resolve a normalized relative path under sync_root using sep. Caller frees *out_path. */
CfgResult cfg_path_resolve(const char *sync_root,
                           const char *rel_path,
                           CfgPathSep sep,
                           char **out_path);

#define CFG_DEFAULT_CLOUD_DIR "Jotilla-MD"
#define CFG_DEFAULT_INBOX_REL "Jotilla-MD/Inbox"
#define CFG_LEGACY_CLOUD_DIR  "Jotilla"

/* Convenience helper returning <sync_root>/Jotilla-MD/routes.json with sep. */
CfgResult cfg_routes_file_path(const char *sync_root, CfgPathSep sep, char **out_path);

/* Legacy helper returning <sync_root>/Jotilla/routes.json with sep for backward compatibility. */
CfgResult cfg_legacy_routes_file_path(const char *sync_root, CfgPathSep sep, char **out_path);

/* Compare two paths after normalization. */
bool cfg_paths_equal(const char *path_a, const char *path_b, bool case_insensitive);

/* --------------------------------------------------------------------------
 * local_config.json Lifecycle, Parse, Serialize & Mutators
 * -------------------------------------------------------------------------- */

void cfg_local_init(CfgLocalConfig *cfg);
void cfg_local_free(CfgLocalConfig *cfg);
CfgResult cfg_local_parse(const char *json, size_t len, CfgLocalConfig *out_cfg);
CfgResult cfg_local_serialize(const CfgLocalConfig *cfg, char **out_buf, size_t *out_len);

CfgResult cfg_local_set_sync_root(CfgLocalConfig *cfg, const char *sync_root);
CfgResult cfg_local_set_route(CfgLocalConfig *cfg, const char *tag, const char *abs_path);
bool cfg_local_remove_route(CfgLocalConfig *cfg, const char *tag);
const char *cfg_local_get_route(const CfgLocalConfig *cfg, const char *tag);

CfgResult cfg_local_set_window_state(CfgLocalConfig *cfg,
                                     const char *note_id,
                                     bool has_geometry, int x, int y, int w, int h,
                                     bool has_open, bool open);
CfgResult cfg_local_set_window_extra(CfgLocalConfig *cfg,
                                     const char *note_id,
                                     const char *key,
                                     const char *value);
const CfgWindowState *cfg_local_get_window_state(const CfgLocalConfig *cfg, const char *note_id);
bool cfg_local_remove_window_state(CfgLocalConfig *cfg, const char *note_id);

CfgResult cfg_local_set_app_state(CfgLocalConfig *cfg, const char *key, const char *value);
const char *cfg_local_get_app_state(const CfgLocalConfig *cfg, const char *key);

/* --------------------------------------------------------------------------
 * routes.json Lifecycle, Parse, Serialize & Mutators
 * -------------------------------------------------------------------------- */

void cfg_shared_init(CfgSharedRoutes *cfg);
void cfg_shared_free(CfgSharedRoutes *cfg);
CfgResult cfg_shared_copy(const CfgSharedRoutes *src, CfgSharedRoutes *dst);
CfgResult cfg_shared_parse(const char *json, size_t len, CfgSharedRoutes *out_cfg);
CfgResult cfg_shared_serialize(const CfgSharedRoutes *cfg, char **out_buf, size_t *out_len);

CfgResult cfg_shared_set_default(CfgSharedRoutes *cfg, const char *rel_path);
CfgResult cfg_shared_set_route(CfgSharedRoutes *cfg, const char *tag, const char *rel_path);
bool cfg_shared_remove_route(CfgSharedRoutes *cfg, const char *tag);
const char *cfg_shared_get_route(const CfgSharedRoutes *cfg, const char *tag);
CfgResult cfg_shared_add_tag(CfgSharedRoutes *cfg, const char *raw_tag, bool *out_added);
bool cfg_shared_remove_tag(CfgSharedRoutes *cfg, const char *raw_tag);
bool cfg_shared_has_tag(const CfgSharedRoutes *cfg, const char *raw_tag);

/* --------------------------------------------------------------------------
 * Onboarding Classification, Tag Routing & Unified Folder Collection
 * -------------------------------------------------------------------------- */

/* Classify an absolute folder_path against sync_root:
   - Inside sync_root -> CFG_ORIGIN_SHARED + relative path ('/')
   - Outside (or sync_root unset) -> CFG_ORIGIN_LOCAL + normalized absolute path.
   Caller frees *out_stored_path. */
CfgResult cfg_classify_folder(const char *sync_root,
                              const char *folder_path,
                              bool case_insensitive,
                              CfgRouteOrigin *out_origin,
                              char **out_stored_path);

/* Assign tag -> folder_path into shared->routes (when inside local->sync_root,
   removing any shadowing local_routes entry) or into local->local_routes (when
   outside, preserving shared->routes for other devices).
   out_origin and out_stored_path are optional (may be NULL). */
CfgResult cfg_assign_tag_folder(CfgLocalConfig *local,
                                CfgSharedRoutes *shared,
                                const char *tag,
                                const char *folder_path,
                                bool case_insensitive,
                                CfgRouteOrigin *out_origin,
                                char **out_stored_path);

void cfg_resolved_route_free(CfgResolvedRoute *r);

/* Resolve destination folder for a note's ordered tag list:
   1. local_routes > routes.json per tag
   2. First mapped tag in tags[0..tag_count-1] wins
   3. Fallback to default ("Jotilla-MD/Inbox" when shared->default_dir is unset). */
CfgResult cfg_route_resolve(const CfgLocalConfig *local,
                            const CfgSharedRoutes *shared,
                            const char *const *tags,
                            size_t tag_count,
                            CfgPathSep sep,
                            CfgResolvedRoute *out);

void cfg_folder_list_init(CfgFolderList *list);
void cfg_folder_list_free(CfgFolderList *list);

/* Collect deduplicated folders from default + shared->routes + local->local_routes. */
CfgResult cfg_collect_folders(const CfgLocalConfig *local,
                              const CfgSharedRoutes *shared,
                              CfgPathSep sep,
                              bool case_insensitive,
                              CfgFolderList *out_list);

/* Reverse lookup: infer tag from folder_path (local_routes > routes.json).
   Returns NULL if not matched (e.g. default folder or unmapped). */
const char *cfg_infer_tag_for_folder(const CfgLocalConfig *local,
                                     const CfgSharedRoutes *shared,
                                     const char *folder_path,
                                     bool case_insensitive);

/* --------------------------------------------------------------------------
 * Filename Sanitization & Collision Resolution
 * -------------------------------------------------------------------------- */

/* Sanitize a desired filename into a safe cross-platform ".md" filename.
   Caller frees *out_filename. */
CfgResult cfg_sanitize_filename(const char *raw_name,
                                const char *fallback_id,
                                char **out_filename);

/* Resolve collisions in a destination folder via exists_fn callback.
   Caller frees *out_filename. */
CfgResult cfg_resolve_filename_collision(const char *desired_filename,
                                         const char *note_id,
                                         CfgFileExistsFn exists_fn,
                                         void *exists_ctx,
                                         char **out_filename);

#ifdef __cplusplus
}
#endif

#endif /* JOTILLA_CONFIG_ROUTES_H */
