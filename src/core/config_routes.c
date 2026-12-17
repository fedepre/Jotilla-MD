#include "config_routes.h"
#include "json_lite.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Internal string & buffer helpers (pure C17)
 * -------------------------------------------------------------------------- */

static bool is_hws(unsigned char c) {
    return c == ' ' || c == '\t';
}

static bool is_ws(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool is_ctrl(unsigned char c) {
    return c < 0x20 || c == 0x7F;
}

static bool is_ascii_alpha(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static unsigned char ascii_lower(unsigned char c) {
    if (c >= 'A' && c <= 'Z') {
        return (unsigned char)(c + ('a' - 'A'));
    }
    return c;
}

static unsigned char ascii_upper(unsigned char c) {
    if (c >= 'a' && c <= 'z') {
        return (unsigned char)(c - ('a' - 'A'));
    }
    return c;
}

static bool str_eq(const char *a, const char *b, bool case_insensitive) {
    if (!a || !b) {
        return false;
    }
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (case_insensitive) {
            ca = ascii_lower(ca);
            cb = ascii_lower(cb);
        }
        if (ca != cb) {
            return false;
        }
    }
    return *a == '\0' && *b == '\0';
}

static bool str_prefix_eq(const char *str, const char *prefix, size_t prefix_len, bool case_insensitive) {
    for (size_t i = 0; i < prefix_len; ++i) {
        unsigned char cs = (unsigned char)str[i];
        unsigned char cp = (unsigned char)prefix[i];
        if (cs == '\0') {
            return false;
        }
        if (case_insensitive) {
            cs = ascii_lower(cs);
            cp = ascii_lower(cp);
        }
        if (cs != cp) {
            return false;
        }
    }
    return true;
}

static char *c_strdup_n(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) {
        return NULL;
    }
    if (n > 0) {
        memcpy(p, s, n);
    }
    p[n] = '\0';
    return p;
}

static char *c_strdup(const char *s) {
    if (!s) {
        return NULL;
    }
    return c_strdup_n(s, strlen(s));
}

static char resolve_sep_char(CfgPathSep sep) {
    switch (sep) {
    case CFG_SEP_POSIX:
        return '/';
    case CFG_SEP_WINDOWS:
        return '\\';
    case CFG_SEP_NATIVE:
    default:
#ifdef _WIN32
        return '\\';
#else
        return '/';
#endif
    }
}

static bool has_ctrl_chars(const char *s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (is_ctrl(*p)) {
            return true;
        }
    }
    return false;
}

/* --------------------------------------------------------------------------
 * Tag Normalization
 * -------------------------------------------------------------------------- */

CfgResult cfg_normalize_tag(const char *raw_tag, char **out_tag) {
    if (!raw_tag || !out_tag) {
        return CFG_ERR_INVALID;
    }
    *out_tag = NULL;

    size_t len = strlen(raw_tag);
    size_t start = 0;
    while (start < len && is_ws((unsigned char)raw_tag[start])) {
        start++;
    }
    if (start < len && raw_tag[start] == '#') {
        start++;
        while (start < len && is_ws((unsigned char)raw_tag[start])) {
            start++;
        }
    }
    size_t end = len;
    while (end > start && is_ws((unsigned char)raw_tag[end - 1])) {
        end--;
    }

    size_t norm_len = end - start;
    if (norm_len == 0 || norm_len >= 64) {
        return CFG_ERR_INVALID;
    }

    char *out = (char *)malloc(norm_len + 1);
    if (!out) {
        return CFG_ERR_NOMEM;
    }
    for (size_t i = 0; i < norm_len; ++i) {
        unsigned char c = (unsigned char)raw_tag[start + i];
        if (is_ctrl(c) || c == '"' || c == '#') {
            free(out);
            return CFG_ERR_INVALID;
        }
        out[i] = (char)ascii_lower(c);
    }
    out[norm_len] = '\0';
    *out_tag = out;
    return CFG_OK;
}

/* --------------------------------------------------------------------------
 * Path Classification, Normalization & Resolution
 * -------------------------------------------------------------------------- */

static bool is_slash(char c) {
    return c == '/' || c == '\\';
}

bool cfg_path_is_absolute(const char *path) {
    if (!path || !path[0]) {
        return false;
    }
    if (is_slash(path[0])) {
        return true;
    }
    if (is_ascii_alpha((unsigned char)path[0]) && path[1] == ':' && is_slash(path[2])) {
        return true;
    }
    return false;
}

typedef enum PathRootKind {
    ROOT_NONE = 0,
    ROOT_POSIX,
    ROOT_DRIVE,
    ROOT_UNC
} PathRootKind;

typedef struct PathSeg {
    const char *ptr;
    size_t len;
} PathSeg;

static CfgResult normalize_path_internal(const char *path,
                                         char sep_ch,
                                         bool require_relative,
                                         char **out_path,
                                         PathRootKind *out_root_kind) {
    if (!path || !out_path) {
        return CFG_ERR_INVALID;
    }
    *out_path = NULL;
    if (!path[0] || has_ctrl_chars(path)) {
        return CFG_ERR_INVALID_PATH;
    }

    /* Trim leading/trailing horizontal whitespace only? No, paths may legitimately have spaces,
       except leading/trailing whitespace isn't stripped blindly. */
    size_t len = strlen(path);
    size_t pos = 0;
    PathRootKind root_kind = ROOT_NONE;
    char root_prefix[512];
    size_t root_len = 0;

    if (is_ascii_alpha((unsigned char)path[0]) && path[1] == ':') {
        if (!is_slash(path[2])) {
            /* Drive-relative path like "C:foo" is ambiguous/rejected. */
            return CFG_ERR_INVALID_PATH;
        }
        if (require_relative) {
            return CFG_ERR_INVALID_PATH;
        }
        root_kind = ROOT_DRIVE;
        root_prefix[0] = (char)ascii_upper((unsigned char)path[0]);
        root_prefix[1] = ':';
        root_prefix[2] = sep_ch;
        root_prefix[3] = '\0';
        root_len = 3;
        pos = 3;
        while (pos < len && is_slash(path[pos])) {
            pos++;
        }
    } else if (len >= 3 &&
               ((path[0] == '/' && path[1] == '/') || (path[0] == '\\' && path[1] == '\\')) &&
               !is_slash(path[2])) {
        if (require_relative) {
            return CFG_ERR_INVALID_PATH;
        }
        root_kind = ROOT_UNC;
        pos = 2;
        size_t srv_start = pos;
        while (pos < len && !is_slash(path[pos])) {
            pos++;
        }
        size_t srv_len = pos - srv_start;
        if (srv_len == 0) {
            return CFG_ERR_INVALID_PATH;
        }
        while (pos < len && is_slash(path[pos])) {
            pos++;
        }
        size_t share_start = pos;
        while (pos < len && !is_slash(path[pos])) {
            pos++;
        }
        size_t share_len = pos - share_start;
        if (share_len == 0) {
            return CFG_ERR_INVALID_PATH;
        }
        if (2 + srv_len + 1 + share_len + 1 > sizeof(root_prefix)) {
            return CFG_ERR_INVALID_PATH;
        }
        root_prefix[root_len++] = sep_ch;
        root_prefix[root_len++] = sep_ch;
        memcpy(root_prefix + root_len, path + srv_start, srv_len);
        root_len += srv_len;
        root_prefix[root_len++] = sep_ch;
        memcpy(root_prefix + root_len, path + share_start, share_len);
        root_len += share_len;
        root_prefix[root_len] = '\0';
        while (pos < len && is_slash(path[pos])) {
            pos++;
        }
    } else if (is_slash(path[0])) {
        if (require_relative) {
            return CFG_ERR_INVALID_PATH;
        }
        root_kind = ROOT_POSIX;
        root_prefix[0] = sep_ch;
        root_prefix[1] = '\0';
        root_len = 1;
        while (pos < len && is_slash(path[pos])) {
            pos++;
        }
    }

    size_t seg_cap = 16;
    size_t seg_count = 0;
    PathSeg *segs = (PathSeg *)malloc(seg_cap * sizeof(PathSeg));
    if (!segs) {
        return CFG_ERR_NOMEM;
    }

    while (pos < len) {
        while (pos < len && is_slash(path[pos])) {
            pos++;
        }
        if (pos >= len) {
            break;
        }
        size_t seg_start = pos;
        while (pos < len && !is_slash(path[pos])) {
            pos++;
        }
        size_t seg_len = pos - seg_start;
        if (seg_len == 1 && path[seg_start] == '.') {
            continue;
        }
        if (seg_len == 2 && path[seg_start] == '.' && path[seg_start + 1] == '.') {
            if (seg_count > 0 &&
                !(segs[seg_count - 1].len == 2 &&
                  segs[seg_count - 1].ptr[0] == '.' &&
                  segs[seg_count - 1].ptr[1] == '.')) {
                seg_count--;
                continue;
            }
            if (root_kind != ROOT_NONE) {
                /* Cannot escape above filesystem root. */
                if (require_relative) {
                    free(segs);
                    return CFG_ERR_INVALID_PATH;
                }
                continue;
            }
            if (require_relative) {
                /* Relative path for routes.json must never escape above root. */
                free(segs);
                return CFG_ERR_INVALID_PATH;
            }
        }
        if (seg_count == seg_cap) {
            size_t new_cap = seg_cap * 2;
            PathSeg *grown = (PathSeg *)realloc(segs, new_cap * sizeof(PathSeg));
            if (!grown) {
                free(segs);
                return CFG_ERR_NOMEM;
            }
            segs = grown;
            seg_cap = new_cap;
        }
        segs[seg_count].ptr = path + seg_start;
        segs[seg_count].len = seg_len;
        seg_count++;
    }

    /* Compute output length. */
    size_t out_len = root_len;
    if (seg_count == 0) {
        if (root_kind == ROOT_NONE) {
            out_len = 1; /* "." */
        }
    } else {
        for (size_t i = 0; i < seg_count; ++i) {
            if (i > 0 || root_kind == ROOT_UNC) {
                out_len += 1;
            }
            out_len += segs[i].len;
        }
    }

    char *out = (char *)malloc(out_len + 1);
    if (!out) {
        free(segs);
        return CFG_ERR_NOMEM;
    }

    size_t w = 0;
    if (root_len > 0) {
        memcpy(out + w, root_prefix, root_len);
        w += root_len;
    }
    if (seg_count == 0) {
        if (root_kind == ROOT_NONE) {
            out[w++] = '.';
        }
    } else {
        for (size_t i = 0; i < seg_count; ++i) {
            if (i > 0 || root_kind == ROOT_UNC) {
                out[w++] = sep_ch;
            }
            memcpy(out + w, segs[i].ptr, segs[i].len);
            w += segs[i].len;
        }
    }
    out[w] = '\0';

    free(segs);
    *out_path = out;
    if (out_root_kind) {
        *out_root_kind = root_kind;
    }
    return CFG_OK;
}

CfgResult cfg_path_normalize(const char *path, CfgPathSep sep, char **out_path) {
    return normalize_path_internal(path, resolve_sep_char(sep), false, out_path, NULL);
}

CfgResult cfg_relpath_normalize(const char *rel_path, char **out_rel) {
    return normalize_path_internal(rel_path, '/', true, out_rel, NULL);
}

CfgResult cfg_path_make_relative(const char *sync_root,
                                 const char *target_path,
                                 bool case_insensitive,
                                 bool *out_is_inside,
                                 char **out_rel) {
    if (!sync_root || !target_path || !out_is_inside || !out_rel) {
        return CFG_ERR_INVALID;
    }
    *out_is_inside = false;
    *out_rel = NULL;

    if (!cfg_path_is_absolute(sync_root) || !cfg_path_is_absolute(target_path)) {
        return CFG_ERR_INVALID_PATH;
    }

    char *norm_root = NULL;
    char *norm_target = NULL;
    PathRootKind root_kind = ROOT_NONE;
    PathRootKind target_kind = ROOT_NONE;
    CfgResult r = normalize_path_internal(sync_root, '/', false, &norm_root, &root_kind);
    if (r != CFG_OK) {
        return r;
    }
    r = normalize_path_internal(target_path, '/', false, &norm_target, &target_kind);
    if (r != CFG_OK) {
        free(norm_root);
        return r;
    }

    if (root_kind != target_kind) {
        free(norm_root);
        free(norm_target);
        return CFG_OK;
    }

    size_t root_len = strlen(norm_root);
    size_t target_len = strlen(norm_target);

    if (str_eq(norm_root, norm_target, case_insensitive)) {
        free(norm_root);
        free(norm_target);
        char *dot = c_strdup(".");
        if (!dot) {
            return CFG_ERR_NOMEM;
        }
        *out_is_inside = true;
        *out_rel = dot;
        return CFG_OK;
    }

    /* Check if norm_root ends with '/' (true for "/" and "C:/"). */
    bool root_ends_slash = (root_len > 0 && norm_root[root_len - 1] == '/');
    if (target_len > root_len && str_prefix_eq(norm_target, norm_root, root_len, case_insensitive)) {
        if (root_ends_slash || norm_target[root_len] == '/') {
            size_t offset = root_ends_slash ? root_len : root_len + 1;
            char *rel = c_strdup(norm_target + offset);
            free(norm_root);
            free(norm_target);
            if (!rel) {
                return CFG_ERR_NOMEM;
            }
            *out_is_inside = true;
            *out_rel = rel;
            return CFG_OK;
        }
    }

    free(norm_root);
    free(norm_target);
    return CFG_OK;
}

CfgResult cfg_path_resolve(const char *sync_root,
                           const char *rel_path,
                           CfgPathSep sep,
                           char **out_path) {
    if (!sync_root || !sync_root[0] || !rel_path || !out_path) {
        return CFG_ERR_INVALID;
    }
    *out_path = NULL;
    if (!cfg_path_is_absolute(sync_root)) {
        return CFG_ERR_INVALID_PATH;
    }

    char *norm_rel = NULL;
    CfgResult r = cfg_relpath_normalize(rel_path, &norm_rel);
    if (r != CFG_OK) {
        return r;
    }

    char *norm_root = NULL;
    r = cfg_path_normalize(sync_root, CFG_SEP_POSIX, &norm_root);
    if (r != CFG_OK) {
        free(norm_rel);
        return r;
    }

    if (strcmp(norm_rel, ".") == 0) {
        free(norm_rel);
        r = cfg_path_normalize(norm_root, sep, out_path);
        free(norm_root);
        return r;
    }

    size_t root_len = strlen(norm_root);
    size_t rel_len = strlen(norm_rel);
    bool needs_slash = (root_len > 0 && norm_root[root_len - 1] != '/');
    char *joined = (char *)malloc(root_len + (needs_slash ? 1 : 0) + rel_len + 1);
    if (!joined) {
        free(norm_root);
        free(norm_rel);
        return CFG_ERR_NOMEM;
    }
    memcpy(joined, norm_root, root_len);
    size_t w = root_len;
    if (needs_slash) {
        joined[w++] = '/';
    }
    memcpy(joined + w, norm_rel, rel_len);
    joined[w + rel_len] = '\0';

    free(norm_root);
    free(norm_rel);

    r = cfg_path_normalize(joined, sep, out_path);
    free(joined);
    return r;
}

CfgResult cfg_routes_file_path(const char *sync_root, CfgPathSep sep, char **out_path) {
    return cfg_path_resolve(sync_root, CFG_DEFAULT_CLOUD_DIR "/routes.json", sep, out_path);
}

CfgResult cfg_legacy_routes_file_path(const char *sync_root, CfgPathSep sep, char **out_path) {
    return cfg_path_resolve(sync_root, CFG_LEGACY_CLOUD_DIR "/routes.json", sep, out_path);
}

bool cfg_paths_equal(const char *path_a, const char *path_b, bool case_insensitive) {
    if (!path_a || !path_b) {
        return false;
    }
    char *na = NULL;
    char *nb = NULL;
    if (cfg_path_normalize(path_a, CFG_SEP_POSIX, &na) != CFG_OK ||
        cfg_path_normalize(path_b, CFG_SEP_POSIX, &nb) != CFG_OK) {
        free(na);
        free(nb);
        return false;
    }
    bool eq = str_eq(na, nb, case_insensitive);
    free(na);
    free(nb);
    return eq;
}

/* --------------------------------------------------------------------------
 * Shared KV / Route Table Helpers
 * -------------------------------------------------------------------------- */

static CfgResult set_kv(CfgKV **items, size_t *count, size_t *cap, const char *key, const char *value) {
    if (!key || !key[0]) {
        return CFG_ERR_INVALID;
    }
    for (size_t i = 0; i < *count; ++i) {
        if (strcmp((*items)[i].key, key) == 0) {
            if (!value) {
                free((*items)[i].key);
                free((*items)[i].value);
                for (size_t j = i + 1; j < *count; ++j) {
                    (*items)[j - 1] = (*items)[j];
                }
                (*count)--;
                return CFG_OK;
            }
            char *vcopy = c_strdup(value);
            if (!vcopy) {
                return CFG_ERR_NOMEM;
            }
            free((*items)[i].value);
            (*items)[i].value = vcopy;
            return CFG_OK;
        }
    }
    if (!value) {
        return CFG_OK;
    }
    if (*count == *cap) {
        size_t new_cap = *cap ? *cap * 2 : 8;
        CfgKV *grown = (CfgKV *)realloc(*items, new_cap * sizeof(CfgKV));
        if (!grown) {
            return CFG_ERR_NOMEM;
        }
        *items = grown;
        *cap = new_cap;
    }
    char *kcopy = c_strdup(key);
    char *vcopy = c_strdup(value);
    if (!kcopy || !vcopy) {
        free(kcopy);
        free(vcopy);
        return CFG_ERR_NOMEM;
    }
    (*items)[*count].key = kcopy;
    (*items)[*count].value = vcopy;
    (*count)++;
    return CFG_OK;
}

static const char *get_kv(const CfgKV *items, size_t count, const char *key) {
    if (!key) {
        return NULL;
    }
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(items[i].key, key) == 0) {
            return items[i].value;
        }
    }
    return NULL;
}

static void free_kv_list(CfgKV *items, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        free(items[i].key);
        items[i].key = NULL;
        free(items[i].value);
        items[i].value = NULL;
    }
    free(items);
}

static CfgResult upsert_route_entry(CfgRouteEntry **entries,
                                    size_t *count,
                                    size_t *cap,
                                    const char *norm_tag,
                                    const char *norm_path) {
    for (size_t i = 0; i < *count; ++i) {
        if (strcmp((*entries)[i].tag, norm_tag) == 0) {
            char *pcopy = c_strdup(norm_path);
            if (!pcopy) {
                return CFG_ERR_NOMEM;
            }
            free((*entries)[i].path);
            (*entries)[i].path = pcopy;
            return CFG_OK;
        }
    }
    if (*count == *cap) {
        size_t new_cap = *cap ? *cap * 2 : 8;
        CfgRouteEntry *grown = (CfgRouteEntry *)realloc(*entries, new_cap * sizeof(CfgRouteEntry));
        if (!grown) {
            return CFG_ERR_NOMEM;
        }
        *entries = grown;
        *cap = new_cap;
    }
    char *tcopy = c_strdup(norm_tag);
    char *pcopy = c_strdup(norm_path);
    if (!tcopy || !pcopy) {
        free(tcopy);
        free(pcopy);
        return CFG_ERR_NOMEM;
    }
    (*entries)[*count].tag = tcopy;
    (*entries)[*count].path = pcopy;
    (*count)++;
    return CFG_OK;
}

static bool remove_route_entry(CfgRouteEntry *entries, size_t *count, const char *raw_tag) {
    char *norm = NULL;
    if (cfg_normalize_tag(raw_tag, &norm) != CFG_OK) {
        return false;
    }
    for (size_t i = 0; i < *count; ++i) {
        if (strcmp(entries[i].tag, norm) == 0) {
            free(entries[i].tag);
            free(entries[i].path);
            for (size_t j = i + 1; j < *count; ++j) {
                entries[j - 1] = entries[j];
            }
            (*count)--;
            free(norm);
            return true;
        }
    }
    free(norm);
    return false;
}

static const char *find_route_entry(const CfgRouteEntry *entries, size_t count, const char *raw_tag) {
    char *norm = NULL;
    if (cfg_normalize_tag(raw_tag, &norm) != CFG_OK) {
        return NULL;
    }
    const char *found = NULL;
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(entries[i].tag, norm) == 0) {
            found = entries[i].path;
            break;
        }
    }
    free(norm);
    return found;
}

static void free_route_entries(CfgRouteEntry *entries, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        free(entries[i].tag);
        entries[i].tag = NULL;
        free(entries[i].path);
        entries[i].path = NULL;
    }
    free(entries);
}

/* --------------------------------------------------------------------------
 * local_config.json Lifecycle, Parse, Serialize & Mutators
 * -------------------------------------------------------------------------- */

void cfg_local_init(CfgLocalConfig *cfg) {
    if (!cfg) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
}

void cfg_local_free(CfgLocalConfig *cfg) {
    if (!cfg) {
        return;
    }
    free(cfg->sync_root);
    free_route_entries(cfg->local_routes, cfg->local_route_count);
    for (size_t i = 0; i < cfg->window_state_count; ++i) {
        free(cfg->window_states[i].note_id);
        cfg->window_states[i].note_id = NULL;
        free_kv_list(cfg->window_states[i].extras, cfg->window_states[i].extra_count);
        cfg->window_states[i].extras = NULL;
    }
    free(cfg->window_states);
    free_kv_list(cfg->app_state, cfg->app_state_count);
    memset(cfg, 0, sizeof(*cfg));
}

CfgResult cfg_local_set_sync_root(CfgLocalConfig *cfg, const char *sync_root) {
    if (!cfg) {
        return CFG_ERR_INVALID;
    }
    if (!sync_root || !sync_root[0]) {
        free(cfg->sync_root);
        cfg->sync_root = NULL;
        return CFG_OK;
    }
    if (!cfg_path_is_absolute(sync_root)) {
        return CFG_ERR_INVALID_PATH;
    }
    char *norm = NULL;
    CfgResult r = cfg_path_normalize(sync_root, CFG_SEP_NATIVE, &norm);
    if (r != CFG_OK) {
        return r;
    }
    free(cfg->sync_root);
    cfg->sync_root = norm;
    return CFG_OK;
}

CfgResult cfg_local_set_route(CfgLocalConfig *cfg, const char *tag, const char *abs_path) {
    if (!cfg || !tag || !abs_path) {
        return CFG_ERR_INVALID;
    }
    if (!cfg_path_is_absolute(abs_path)) {
        return CFG_ERR_INVALID_PATH;
    }
    char *norm_tag = NULL;
    CfgResult r = cfg_normalize_tag(tag, &norm_tag);
    if (r != CFG_OK) {
        return r;
    }
    char *norm_path = NULL;
    r = cfg_path_normalize(abs_path, CFG_SEP_NATIVE, &norm_path);
    if (r != CFG_OK) {
        free(norm_tag);
        return r;
    }
    r = upsert_route_entry(&cfg->local_routes, &cfg->local_route_count, &cfg->local_route_cap,
                           norm_tag, norm_path);
    free(norm_tag);
    free(norm_path);
    return r;
}

bool cfg_local_remove_route(CfgLocalConfig *cfg, const char *tag) {
    if (!cfg || !tag) {
        return false;
    }
    return remove_route_entry(cfg->local_routes, &cfg->local_route_count, tag);
}

const char *cfg_local_get_route(const CfgLocalConfig *cfg, const char *tag) {
    if (!cfg || !tag) {
        return NULL;
    }
    return find_route_entry(cfg->local_routes, cfg->local_route_count, tag);
}

static CfgWindowState *find_or_create_window_state(CfgLocalConfig *cfg,
                                                   const char *note_id,
                                                   bool create,
                                                   CfgResult *out_err) {
    if (!cfg || !note_id || !note_id[0]) {
        if (out_err) *out_err = CFG_ERR_INVALID;
        return NULL;
    }
    for (size_t i = 0; i < cfg->window_state_count; ++i) {
        if (strcmp(cfg->window_states[i].note_id, note_id) == 0) {
            if (out_err) *out_err = CFG_OK;
            return &cfg->window_states[i];
        }
    }
    if (!create) {
        if (out_err) *out_err = CFG_OK;
        return NULL;
    }
    if (cfg->window_state_count == cfg->window_state_cap) {
        size_t new_cap = cfg->window_state_cap ? cfg->window_state_cap * 2 : 8;
        CfgWindowState *grown = (CfgWindowState *)realloc(cfg->window_states, new_cap * sizeof(CfgWindowState));
        if (!grown) {
            if (out_err) *out_err = CFG_ERR_NOMEM;
            return NULL;
        }
        cfg->window_states = grown;
        cfg->window_state_cap = new_cap;
    }
    char *id_copy = c_strdup(note_id);
    if (!id_copy) {
        if (out_err) *out_err = CFG_ERR_NOMEM;
        return NULL;
    }
    CfgWindowState *ws = &cfg->window_states[cfg->window_state_count++];
    memset(ws, 0, sizeof(*ws));
    ws->note_id = id_copy;
    if (out_err) *out_err = CFG_OK;
    return ws;
}

CfgResult cfg_local_set_window_state(CfgLocalConfig *cfg,
                                     const char *note_id,
                                     bool has_geometry, int x, int y, int w, int h,
                                     bool has_open, bool open) {
    CfgResult err = CFG_OK;
    CfgWindowState *ws = find_or_create_window_state(cfg, note_id, true, &err);
    if (!ws) {
        return err;
    }
    ws->has_geometry = has_geometry;
    if (has_geometry) {
        ws->x = x;
        ws->y = y;
        ws->w = w;
        ws->h = h;
    }
    ws->has_open = has_open;
    if (has_open) {
        ws->open = open;
    }
    return CFG_OK;
}

CfgResult cfg_local_set_window_extra(CfgLocalConfig *cfg,
                                     const char *note_id,
                                     const char *key,
                                     const char *value) {
    if (!key || !key[0] ||
        strcmp(key, "x") == 0 || strcmp(key, "y") == 0 ||
        strcmp(key, "w") == 0 || strcmp(key, "h") == 0 ||
        strcmp(key, "open") == 0) {
        return CFG_ERR_INVALID;
    }
    CfgResult err = CFG_OK;
    CfgWindowState *ws = find_or_create_window_state(cfg, note_id, value != NULL, &err);
    if (!ws) {
        return err;
    }
    return set_kv(&ws->extras, &ws->extra_count, &ws->extra_cap, key, value);
}

const CfgWindowState *cfg_local_get_window_state(const CfgLocalConfig *cfg, const char *note_id) {
    if (!cfg || !note_id) {
        return NULL;
    }
    for (size_t i = 0; i < cfg->window_state_count; ++i) {
        if (strcmp(cfg->window_states[i].note_id, note_id) == 0) {
            return &cfg->window_states[i];
        }
    }
    return NULL;
}

bool cfg_local_remove_window_state(CfgLocalConfig *cfg, const char *note_id) {
    if (!cfg || !note_id) {
        return false;
    }
    for (size_t i = 0; i < cfg->window_state_count; ++i) {
        if (strcmp(cfg->window_states[i].note_id, note_id) == 0) {
            free(cfg->window_states[i].note_id);
            free_kv_list(cfg->window_states[i].extras, cfg->window_states[i].extra_count);
            for (size_t j = i + 1; j < cfg->window_state_count; ++j) {
                cfg->window_states[j - 1] = cfg->window_states[j];
            }
            cfg->window_state_count--;
            return true;
        }
    }
    return false;
}

CfgResult cfg_local_set_app_state(CfgLocalConfig *cfg, const char *key, const char *value) {
    if (!cfg) {
        return CFG_ERR_INVALID;
    }
    return set_kv(&cfg->app_state, &cfg->app_state_count, &cfg->app_state_cap, key, value);
}

const char *cfg_local_get_app_state(const CfgLocalConfig *cfg, const char *key) {
    if (!cfg) {
        return NULL;
    }
    return get_kv(cfg->app_state, cfg->app_state_count, key);
}

static bool json_to_int(const JsonValue *v, int *out) {
    if (!v || v->type != JSON_NUMBER) {
        return false;
    }
    int64_t val = v->u.number.is_int ? v->u.number.i64 : (int64_t)v->u.number.num;
    if (val < INT_MIN || val > INT_MAX) {
        return false;
    }
    *out = (int)val;
    return true;
}

static CfgResult json_map_result(JsonResult r) {
    switch (r) {
    case JSON_OK: return CFG_OK;
    case JSON_ERR_NOMEM: return CFG_ERR_NOMEM;
    case JSON_ERR_SYNTAX: return CFG_ERR_SYNTAX;
    case JSON_ERR_INVALID:
    default:
        return CFG_ERR_INVALID;
    }
}

/* Preserve raw sync_root / local_routes strings verbatim if already valid absolute paths
   so Windows paths edited/inspected on macOS (or vice versa) keep their original separators
   unless mutated on this machine. Validate with cfg_path_is_absolute. */
static CfgResult parse_local_routes_obj(const JsonValue *routes_obj, CfgLocalConfig *cfg) {
    if (routes_obj->type != JSON_OBJECT) {
        return CFG_ERR_SYNTAX;
    }
    for (size_t i = 0; i < routes_obj->u.object.count; ++i) {
        const JsonMember *m = &routes_obj->u.object.members[i];
        if (m->value->type != JSON_STRING) {
            return CFG_ERR_SYNTAX;
        }
        if (!cfg_path_is_absolute(m->value->u.string.data) || has_ctrl_chars(m->value->u.string.data)) {
            return CFG_ERR_INVALID_PATH;
        }
        char *norm_tag = NULL;
        CfgResult r = cfg_normalize_tag(m->key, &norm_tag);
        if (r != CFG_OK) {
            return r;
        }
        r = upsert_route_entry(&cfg->local_routes, &cfg->local_route_count, &cfg->local_route_cap,
                               norm_tag, m->value->u.string.data);
        free(norm_tag);
        if (r != CFG_OK) {
            return r;
        }
    }
    return CFG_OK;
}

static CfgResult parse_window_state_obj(const JsonValue *ws_obj, CfgLocalConfig *cfg) {
    if (ws_obj->type != JSON_OBJECT) {
        return CFG_ERR_SYNTAX;
    }
    for (size_t i = 0; i < ws_obj->u.object.count; ++i) {
        const JsonMember *m = &ws_obj->u.object.members[i];
        if (!m->key[0] || m->value->type != JSON_OBJECT) {
            return CFG_ERR_SYNTAX;
        }
        const JsonValue *entry = m->value;
        const JsonValue *vx = json_object_get(entry, "x");
        const JsonValue *vy = json_object_get(entry, "y");
        const JsonValue *vw = json_object_get(entry, "w");
        const JsonValue *vh = json_object_get(entry, "h");
        const JsonValue *vopen = json_object_get(entry, "open");

        int x = 0, y = 0, w = 0, h = 0;
        bool has_geom = false;
        if (vx || vy || vw || vh) {
            if (!json_to_int(vx, &x) || !json_to_int(vy, &y) ||
                !json_to_int(vw, &w) || !json_to_int(vh, &h)) {
                return CFG_ERR_SYNTAX;
            }
            has_geom = true;
        }

        bool has_open = false;
        bool open = false;
        if (vopen) {
            if (vopen->type != JSON_BOOL) {
                return CFG_ERR_SYNTAX;
            }
            has_open = true;
            open = vopen->u.boolean;
        }

        CfgResult r = cfg_local_set_window_state(cfg, m->key, has_geom, x, y, w, h, has_open, open);
        if (r != CFG_OK) {
            return r;
        }

        for (size_t j = 0; j < entry->u.object.count; ++j) {
            const JsonMember *em = &entry->u.object.members[j];
            if (strcmp(em->key, "x") == 0 || strcmp(em->key, "y") == 0 ||
                strcmp(em->key, "w") == 0 || strcmp(em->key, "h") == 0 ||
                strcmp(em->key, "open") == 0) {
                continue;
            }
            if (em->value->type == JSON_STRING) {
                r = cfg_local_set_window_extra(cfg, m->key, em->key, em->value->u.string.data);
                if (r != CFG_OK) {
                    return r;
                }
            } else if (em->value->type == JSON_BOOL) {
                r = cfg_local_set_window_extra(cfg, m->key, em->key,
                                               em->value->u.boolean ? "true" : "false");
                if (r != CFG_OK) {
                    return r;
                }
            }
        }
    }
    return CFG_OK;
}

CfgResult cfg_local_parse(const char *json, size_t len, CfgLocalConfig *out_cfg) {
    if (!json || !out_cfg) {
        return CFG_ERR_INVALID;
    }
    cfg_local_init(out_cfg);

    JsonValue *root = NULL;
    JsonResult jr = json_parse(json, len, &root);
    if (jr != JSON_OK) {
        return json_map_result(jr);
    }
    if (root->type != JSON_OBJECT) {
        json_free(root);
        return CFG_ERR_SYNTAX;
    }

    CfgResult res = CFG_OK;
    const JsonValue *sync_root = json_object_get(root, "sync_root");
    if (sync_root && sync_root->type != JSON_NULL) {
        if (sync_root->type != JSON_STRING) {
            res = CFG_ERR_SYNTAX;
            goto cleanup;
        }
        if (sync_root->u.string.len > 0) {
            if (!cfg_path_is_absolute(sync_root->u.string.data) ||
                has_ctrl_chars(sync_root->u.string.data)) {
                res = CFG_ERR_INVALID_PATH;
                goto cleanup;
            }
            out_cfg->sync_root = c_strdup(sync_root->u.string.data);
            if (!out_cfg->sync_root) {
                res = CFG_ERR_NOMEM;
                goto cleanup;
            }
        }
    }

    const JsonValue *local_routes = json_object_get(root, "local_routes");
    if (local_routes && local_routes->type != JSON_NULL) {
        res = parse_local_routes_obj(local_routes, out_cfg);
        if (res != CFG_OK) {
            goto cleanup;
        }
    }

    const JsonValue *window_state = json_object_get(root, "window_state");
    if (window_state && window_state->type != JSON_NULL) {
        res = parse_window_state_obj(window_state, out_cfg);
        if (res != CFG_OK) {
            goto cleanup;
        }
    }

    const JsonValue *app_state = json_object_get(root, "app_state");
    if (app_state && app_state->type != JSON_NULL) {
        if (app_state->type != JSON_OBJECT) {
            res = CFG_ERR_SYNTAX;
            goto cleanup;
        }
        for (size_t i = 0; i < app_state->u.object.count; ++i) {
            const JsonMember *m = &app_state->u.object.members[i];
            if (m->value->type == JSON_STRING) {
                res = cfg_local_set_app_state(out_cfg, m->key, m->value->u.string.data);
                if (res != CFG_OK) {
                    goto cleanup;
                }
            }
        }
    }

cleanup:
    json_free(root);
    if (res != CFG_OK) {
        cfg_local_free(out_cfg);
    }
    return res;
}

static CfgResult obj_set_new(JsonValue *obj, const char *key, JsonValue *val) {
    if (!val) {
        return CFG_ERR_NOMEM;
    }
    JsonResult jr = json_object_set(obj, key, val);
    if (jr != JSON_OK) {
        json_free(val);
        return json_map_result(jr);
    }
    return CFG_OK;
}

CfgResult cfg_local_serialize(const CfgLocalConfig *cfg, char **out_buf, size_t *out_len) {
    if (!cfg || !out_buf) {
        return CFG_ERR_INVALID;
    }
    *out_buf = NULL;
    if (out_len) {
        *out_len = 0;
    }

    JsonValue *root = json_new_object();
    if (!root) {
        return CFG_ERR_NOMEM;
    }

    CfgResult res = obj_set_new(root, "sync_root",
                                cfg->sync_root ? json_new_string(cfg->sync_root) : json_new_null());
    if (res != CFG_OK) goto fail;

    JsonValue *routes_obj = json_new_object();
    res = obj_set_new(root, "local_routes", routes_obj);
    if (res != CFG_OK) goto fail;
    for (size_t i = 0; i < cfg->local_route_count; ++i) {
        res = obj_set_new(routes_obj, cfg->local_routes[i].tag,
                          json_new_string(cfg->local_routes[i].path));
        if (res != CFG_OK) goto fail;
    }

    JsonValue *ws_obj = json_new_object();
    res = obj_set_new(root, "window_state", ws_obj);
    if (res != CFG_OK) goto fail;
    for (size_t i = 0; i < cfg->window_state_count; ++i) {
        const CfgWindowState *ws = &cfg->window_states[i];
        JsonValue *entry = json_new_object();
        res = obj_set_new(ws_obj, ws->note_id, entry);
        if (res != CFG_OK) goto fail;
        if (ws->has_geometry) {
            if ((res = obj_set_new(entry, "x", json_new_int(ws->x))) != CFG_OK ||
                (res = obj_set_new(entry, "y", json_new_int(ws->y))) != CFG_OK ||
                (res = obj_set_new(entry, "w", json_new_int(ws->w))) != CFG_OK ||
                (res = obj_set_new(entry, "h", json_new_int(ws->h))) != CFG_OK) {
                goto fail;
            }
        }
        if (ws->has_open) {
            res = obj_set_new(entry, "open", json_new_bool(ws->open));
            if (res != CFG_OK) goto fail;
        }
        for (size_t j = 0; j < ws->extra_count; ++j) {
            res = obj_set_new(entry, ws->extras[j].key, json_new_string(ws->extras[j].value));
            if (res != CFG_OK) goto fail;
        }
    }

    if (cfg->app_state_count > 0) {
        JsonValue *app_obj = json_new_object();
        res = obj_set_new(root, "app_state", app_obj);
        if (res != CFG_OK) goto fail;
        for (size_t i = 0; i < cfg->app_state_count; ++i) {
            res = obj_set_new(app_obj, cfg->app_state[i].key,
                              json_new_string(cfg->app_state[i].value));
            if (res != CFG_OK) goto fail;
        }
    }

    JsonResult jr = json_serialize(root, true, out_buf, out_len);
    json_free(root);
    return json_map_result(jr);

fail:
    json_free(root);
    return res;
}

/* --------------------------------------------------------------------------
 * routes.json Lifecycle, Parse, Serialize & Mutators
 * -------------------------------------------------------------------------- */

void cfg_shared_init(CfgSharedRoutes *cfg) {
    if (!cfg) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
}

void cfg_shared_free(CfgSharedRoutes *cfg) {
    if (!cfg) {
        return;
    }
    free(cfg->default_dir);
    free_route_entries(cfg->routes, cfg->route_count);
    for (size_t i = 0; i < cfg->tag_count; ++i) {
        free(cfg->tags[i]);
        cfg->tags[i] = NULL;
    }
    free(cfg->tags);
    memset(cfg, 0, sizeof(*cfg));
}

CfgResult cfg_shared_copy(const CfgSharedRoutes *src, CfgSharedRoutes *dst) {
    if (!dst) {
        return CFG_ERR_INVALID;
    }
    cfg_shared_init(dst);
    if (!src) {
        return CFG_OK;
    }
    if (src->default_dir && src->default_dir[0]) {
        CfgResult r = cfg_shared_set_default(dst, src->default_dir);
        if (r != CFG_OK) {
            cfg_shared_free(dst);
            return r;
        }
    }
    for (size_t i = 0; i < src->route_count; ++i) {
        CfgResult r = cfg_shared_set_route(dst, src->routes[i].tag, src->routes[i].path);
        if (r != CFG_OK) {
            cfg_shared_free(dst);
            return r;
        }
    }
    for (size_t i = 0; i < src->tag_count; ++i) {
        CfgResult r = cfg_shared_add_tag(dst, src->tags[i], NULL);
        if (r != CFG_OK) {
            cfg_shared_free(dst);
            return r;
        }
    }
    return CFG_OK;
}

CfgResult cfg_shared_set_default(CfgSharedRoutes *cfg, const char *rel_path) {
    if (!cfg) {
        return CFG_ERR_INVALID;
    }
    if (!rel_path || !rel_path[0]) {
        free(cfg->default_dir);
        cfg->default_dir = NULL;
        return CFG_OK;
    }
    char *norm = NULL;
    CfgResult r = cfg_relpath_normalize(rel_path, &norm);
    if (r != CFG_OK) {
        return r;
    }
    free(cfg->default_dir);
    cfg->default_dir = norm;
    return CFG_OK;
}

CfgResult cfg_shared_set_route(CfgSharedRoutes *cfg, const char *tag, const char *rel_path) {
    if (!cfg || !tag || !rel_path) {
        return CFG_ERR_INVALID;
    }
    char *norm_tag = NULL;
    CfgResult r = cfg_normalize_tag(tag, &norm_tag);
    if (r != CFG_OK) {
        return r;
    }
    char *norm_rel = NULL;
    r = cfg_relpath_normalize(rel_path, &norm_rel);
    if (r != CFG_OK) {
        free(norm_tag);
        return r;
    }
    r = upsert_route_entry(&cfg->routes, &cfg->route_count, &cfg->route_cap, norm_tag, norm_rel);
    free(norm_tag);
    free(norm_rel);
    return r;
}

bool cfg_shared_remove_route(CfgSharedRoutes *cfg, const char *tag) {
    if (!cfg || !tag) {
        return false;
    }
    return remove_route_entry(cfg->routes, &cfg->route_count, tag);
}

const char *cfg_shared_get_route(const CfgSharedRoutes *cfg, const char *tag) {
    if (!cfg || !tag) {
        return NULL;
    }
    return find_route_entry(cfg->routes, cfg->route_count, tag);
}

static int tag_ptr_compare(const void *a, const void *b) {
    const char *const *sa = (const char *const *)a;
    const char *const *sb = (const char *const *)b;
    return strcmp(*sa, *sb);
}

CfgResult cfg_shared_add_tag(CfgSharedRoutes *cfg, const char *raw_tag, bool *out_added) {
    if (out_added) {
        *out_added = false;
    }
    if (!cfg || !raw_tag) {
        return CFG_ERR_INVALID;
    }
    char *norm = NULL;
    CfgResult r = cfg_normalize_tag(raw_tag, &norm);
    if (r != CFG_OK) {
        return r;
    }
    for (size_t i = 0; i < cfg->tag_count; ++i) {
        if (strcmp(cfg->tags[i], norm) == 0) {
            free(norm);
            return CFG_OK;
        }
    }
    if (cfg->tag_count == cfg->tag_cap) {
        size_t new_cap = cfg->tag_cap ? cfg->tag_cap * 2 : 8;
        char **grown = (char **)realloc(cfg->tags, new_cap * sizeof(char *));
        if (!grown) {
            free(norm);
            return CFG_ERR_NOMEM;
        }
        cfg->tags = grown;
        cfg->tag_cap = new_cap;
    }
    cfg->tags[cfg->tag_count++] = norm;
    if (cfg->tag_count > 1) {
        qsort(cfg->tags, cfg->tag_count, sizeof(char *), tag_ptr_compare);
    }
    if (out_added) {
        *out_added = true;
    }
    return CFG_OK;
}

bool cfg_shared_remove_tag(CfgSharedRoutes *cfg, const char *raw_tag) {
    if (!cfg || !raw_tag) {
        return false;
    }
    char *norm = NULL;
    if (cfg_normalize_tag(raw_tag, &norm) != CFG_OK) {
        return false;
    }
    for (size_t i = 0; i < cfg->tag_count; ++i) {
        if (strcmp(cfg->tags[i], norm) == 0) {
            char *victim = cfg->tags[i];
            if (i + 1 < cfg->tag_count) {
                memmove(&cfg->tags[i], &cfg->tags[i + 1], (cfg->tag_count - i - 1) * sizeof(char *));
            }
            cfg->tag_count--;
            cfg->tags[cfg->tag_count] = NULL;
            free(victim);
            free(norm);
            return true;
        }
    }
    free(norm);
    return false;
}

bool cfg_shared_has_tag(const CfgSharedRoutes *cfg, const char *raw_tag) {
    if (!cfg || !raw_tag) {
        return false;
    }
    char *norm = NULL;
    if (cfg_normalize_tag(raw_tag, &norm) != CFG_OK) {
        return false;
    }
    bool found = false;
    for (size_t i = 0; i < cfg->tag_count; ++i) {
        if (strcmp(cfg->tags[i], norm) == 0) {
            found = true;
            break;
        }
    }
    free(norm);
    return found;
}

CfgResult cfg_shared_parse(const char *json, size_t len, CfgSharedRoutes *out_cfg) {
    if (!json || !out_cfg) {
        return CFG_ERR_INVALID;
    }
    cfg_shared_init(out_cfg);

    JsonValue *root = NULL;
    JsonResult jr = json_parse(json, len, &root);
    if (jr != JSON_OK) {
        return json_map_result(jr);
    }
    if (root->type != JSON_OBJECT) {
        json_free(root);
        return CFG_ERR_SYNTAX;
    }

    CfgResult res = CFG_OK;
    const JsonValue *def_val = json_object_get(root, "default");
    if (def_val && def_val->type != JSON_NULL) {
        if (def_val->type != JSON_STRING) {
            res = CFG_ERR_SYNTAX;
            goto cleanup;
        }
        if (def_val->u.string.len > 0) {
            res = cfg_shared_set_default(out_cfg, def_val->u.string.data);
            if (res != CFG_OK) {
                goto cleanup;
            }
        }
    }

    const JsonValue *routes_val = json_object_get(root, "routes");
    if (routes_val && routes_val->type != JSON_NULL) {
        if (routes_val->type != JSON_OBJECT) {
            res = CFG_ERR_SYNTAX;
            goto cleanup;
        }
        for (size_t i = 0; i < routes_val->u.object.count; ++i) {
            const JsonMember *m = &routes_val->u.object.members[i];
            if (m->value->type != JSON_STRING) {
                res = CFG_ERR_SYNTAX;
                goto cleanup;
            }
            res = cfg_shared_set_route(out_cfg, m->key, m->value->u.string.data);
            if (res != CFG_OK) {
                goto cleanup;
            }
        }
    }

    const JsonValue *tags_val = json_object_get(root, "tags");
    if (tags_val && tags_val->type != JSON_NULL) {
        if (tags_val->type != JSON_ARRAY) {
            res = CFG_ERR_SYNTAX;
            goto cleanup;
        }
        for (size_t i = 0; i < tags_val->u.array.count; ++i) {
            const JsonValue *el = tags_val->u.array.items[i];
            if (!el || el->type != JSON_STRING) {
                res = CFG_ERR_SYNTAX;
                goto cleanup;
            }
            res = cfg_shared_add_tag(out_cfg, el->u.string.data, NULL);
            if (res != CFG_OK) {
                goto cleanup;
            }
        }
    }

cleanup:
    json_free(root);
    if (res != CFG_OK) {
        cfg_shared_free(out_cfg);
    }
    return res;
}

CfgResult cfg_shared_serialize(const CfgSharedRoutes *cfg, char **out_buf, size_t *out_len) {
    if (!cfg || !out_buf) {
        return CFG_ERR_INVALID;
    }
    *out_buf = NULL;
    if (out_len) {
        *out_len = 0;
    }

    JsonValue *root = json_new_object();
    if (!root) {
        return CFG_ERR_NOMEM;
    }

    const char *def_dir = (cfg->default_dir && cfg->default_dir[0]) ? cfg->default_dir : CFG_DEFAULT_INBOX_REL;
    CfgResult res = obj_set_new(root, "default", json_new_string(def_dir));
    if (res != CFG_OK) goto fail;

    JsonValue *routes_obj = json_new_object();
    res = obj_set_new(root, "routes", routes_obj);
    if (res != CFG_OK) goto fail;

    for (size_t i = 0; i < cfg->route_count; ++i) {
        res = obj_set_new(routes_obj, cfg->routes[i].tag, json_new_string(cfg->routes[i].path));
        if (res != CFG_OK) goto fail;
    }

    if (cfg->tag_count > 0) {
        JsonValue *tags_arr = json_new_array();
        res = obj_set_new(root, "tags", tags_arr);
        if (res != CFG_OK) goto fail;
        for (size_t i = 0; i < cfg->tag_count; ++i) {
            JsonValue *sval = json_new_string(cfg->tags[i]);
            if (!sval) {
                res = CFG_ERR_NOMEM;
                goto fail;
            }
            JsonResult ajr = json_array_push(tags_arr, sval);
            if (ajr != JSON_OK) {
                json_free(sval);
                res = json_map_result(ajr);
                goto fail;
            }
        }
    }

    JsonResult jr = json_serialize(root, true, out_buf, out_len);
    json_free(root);
    return json_map_result(jr);

fail:
    json_free(root);
    return res;
}

/* --------------------------------------------------------------------------
 * Onboarding Classification, Tag Routing & Unified Folder Collection
 * -------------------------------------------------------------------------- */

CfgResult cfg_classify_folder(const char *sync_root,
                              const char *folder_path,
                              bool case_insensitive,
                              CfgRouteOrigin *out_origin,
                              char **out_stored_path) {
    if (!folder_path || !out_origin || !out_stored_path) {
        return CFG_ERR_INVALID;
    }
    *out_origin = CFG_ORIGIN_LOCAL;
    *out_stored_path = NULL;

    if (!cfg_path_is_absolute(folder_path)) {
        return CFG_ERR_INVALID_PATH;
    }

    if (sync_root && sync_root[0]) {
        if (!cfg_path_is_absolute(sync_root)) {
            return CFG_ERR_INVALID_PATH;
        }
        bool inside = false;
        char *rel = NULL;
        CfgResult r = cfg_path_make_relative(sync_root, folder_path, case_insensitive, &inside, &rel);
        if (r != CFG_OK) {
            return r;
        }
        if (inside) {
            *out_origin = CFG_ORIGIN_SHARED;
            *out_stored_path = rel;
            return CFG_OK;
        }
    }

    char *norm = NULL;
    CfgResult r = cfg_path_normalize(folder_path, CFG_SEP_NATIVE, &norm);
    if (r != CFG_OK) {
        return r;
    }
    *out_origin = CFG_ORIGIN_LOCAL;
    *out_stored_path = norm;
    return CFG_OK;
}

CfgResult cfg_assign_tag_folder(CfgLocalConfig *local,
                                CfgSharedRoutes *shared,
                                const char *tag,
                                const char *folder_path,
                                bool case_insensitive,
                                CfgRouteOrigin *out_origin,
                                char **out_stored_path) {
    if (!local || !shared || !tag || !folder_path) {
        return CFG_ERR_INVALID;
    }
    if (out_stored_path) {
        *out_stored_path = NULL;
    }

    char *norm_tag = NULL;
    CfgResult r = cfg_normalize_tag(tag, &norm_tag);
    if (r != CFG_OK) {
        return r;
    }

    CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
    char *stored = NULL;
    r = cfg_classify_folder(local->sync_root, folder_path, case_insensitive, &origin, &stored);
    if (r != CFG_OK) {
        free(norm_tag);
        return r;
    }

    if (origin == CFG_ORIGIN_SHARED) {
        r = cfg_shared_set_route(shared, norm_tag, stored);
        if (r == CFG_OK) {
            r = cfg_shared_add_tag(shared, norm_tag, NULL);
        }
        if (r == CFG_OK) {
            cfg_local_remove_route(local, norm_tag);
        }
    } else {
        r = cfg_local_set_route(local, norm_tag, stored);
    }

    free(norm_tag);
    if (r != CFG_OK) {
        free(stored);
        return r;
    }

    if (out_origin) {
        *out_origin = origin;
    }
    if (out_stored_path) {
        *out_stored_path = stored;
    } else {
        free(stored);
    }
    return CFG_OK;
}

void cfg_resolved_route_free(CfgResolvedRoute *r) {
    if (!r) {
        return;
    }
    free(r->matched_tag);
    free(r->resolved_dir);
    free(r->relative_dir);
    memset(r, 0, sizeof(*r));
}

CfgResult cfg_route_resolve(const CfgLocalConfig *local,
                            const CfgSharedRoutes *shared,
                            const char *const *tags,
                            size_t tag_count,
                            CfgPathSep sep,
                            CfgResolvedRoute *out) {
    if (!out || (!tags && tag_count > 0)) {
        return CFG_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));

    for (size_t i = 0; i < tag_count; ++i) {
        if (!tags[i]) {
            continue;
        }
        char *norm_tag = NULL;
        if (cfg_normalize_tag(tags[i], &norm_tag) != CFG_OK) {
            continue;
        }

        const char *local_path = local ? cfg_local_get_route(local, norm_tag) : NULL;
        if (local_path) {
            char *resolved = NULL;
            CfgResult r = cfg_path_normalize(local_path, sep, &resolved);
            if (r != CFG_OK) {
                free(norm_tag);
                return r;
            }
            out->origin = CFG_ORIGIN_LOCAL;
            out->matched_tag = norm_tag;
            out->resolved_dir = resolved;
            out->relative_dir = NULL;
            return CFG_OK;
        }

        const char *rel_path = shared ? cfg_shared_get_route(shared, norm_tag) : NULL;
        if (rel_path) {
            if (!local || !local->sync_root || !local->sync_root[0]) {
                free(norm_tag);
                return CFG_ERR_NO_SYNC_ROOT;
            }
            char *resolved = NULL;
            CfgResult r = cfg_path_resolve(local->sync_root, rel_path, sep, &resolved);
            if (r != CFG_OK) {
                free(norm_tag);
                return r;
            }
            char *rel_copy = c_strdup(rel_path);
            if (!rel_copy) {
                free(norm_tag);
                free(resolved);
                return CFG_ERR_NOMEM;
            }
            out->origin = CFG_ORIGIN_SHARED;
            out->matched_tag = norm_tag;
            out->resolved_dir = resolved;
            out->relative_dir = rel_copy;
            return CFG_OK;
        }

        free(norm_tag);
    }

    if (!local || !local->sync_root || !local->sync_root[0]) {
        return CFG_ERR_NO_SYNC_ROOT;
    }

    const char *def_rel = (shared && shared->default_dir && shared->default_dir[0])
                              ? shared->default_dir
                              : CFG_DEFAULT_INBOX_REL;
    char *resolved = NULL;
    CfgResult r = cfg_path_resolve(local->sync_root, def_rel, sep, &resolved);
    if (r != CFG_OK) {
        return r;
    }
    char *rel_copy = c_strdup(def_rel);
    if (!rel_copy) {
        free(resolved);
        return CFG_ERR_NOMEM;
    }
    out->origin = CFG_ORIGIN_DEFAULT;
    out->matched_tag = NULL;
    out->resolved_dir = resolved;
    out->relative_dir = rel_copy;
    return CFG_OK;
}

void cfg_folder_list_init(CfgFolderList *list) {
    if (!list) {
        return;
    }
    memset(list, 0, sizeof(*list));
}

void cfg_folder_list_free(CfgFolderList *list) {
    if (!list) {
        return;
    }
    for (size_t i = 0; i < list->count; ++i) {
        free(list->items[i].tag);
        list->items[i].tag = NULL;
        free(list->items[i].resolved_dir);
        list->items[i].resolved_dir = NULL;
        free(list->items[i].relative_dir);
        list->items[i].relative_dir = NULL;
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static CfgResult append_folder_unique(CfgFolderList *list,
                                      CfgRouteOrigin origin,
                                      const char *tag,
                                      const char *resolved_dir,
                                      const char *relative_dir,
                                      bool case_insensitive) {
    for (size_t i = 0; i < list->count; ++i) {
        if (cfg_paths_equal(list->items[i].resolved_dir, resolved_dir, case_insensitive)) {
            return CFG_OK;
        }
    }
    if (list->count == list->cap) {
        size_t new_cap = list->cap ? list->cap * 2 : 8;
        CfgFolderItem *grown = (CfgFolderItem *)realloc(list->items, new_cap * sizeof(CfgFolderItem));
        if (!grown) {
            return CFG_ERR_NOMEM;
        }
        list->items = grown;
        list->cap = new_cap;
    }
    char *tag_copy = tag ? c_strdup(tag) : NULL;
    char *res_copy = c_strdup(resolved_dir);
    char *rel_copy = relative_dir ? c_strdup(relative_dir) : NULL;
    if ((tag && !tag_copy) || !res_copy || (relative_dir && !rel_copy)) {
        free(tag_copy);
        free(res_copy);
        free(rel_copy);
        return CFG_ERR_NOMEM;
    }
    list->items[list->count].origin = origin;
    list->items[list->count].tag = tag_copy;
    list->items[list->count].resolved_dir = res_copy;
    list->items[list->count].relative_dir = rel_copy;
    list->count++;
    return CFG_OK;
}

CfgResult cfg_collect_folders(const CfgLocalConfig *local,
                              const CfgSharedRoutes *shared,
                              CfgPathSep sep,
                              bool case_insensitive,
                              CfgFolderList *out_list) {
    if (!out_list) {
        return CFG_ERR_INVALID;
    }
    cfg_folder_list_init(out_list);

    bool has_sync = (local && local->sync_root && local->sync_root[0]);
    if (has_sync) {
        const char *def_rel = (shared && shared->default_dir && shared->default_dir[0])
                                  ? shared->default_dir
                                  : CFG_DEFAULT_INBOX_REL;
        char *resolved = NULL;
        CfgResult r = cfg_path_resolve(local->sync_root, def_rel, sep, &resolved);
        if (r != CFG_OK) {
            cfg_folder_list_free(out_list);
            return r;
        }
        r = append_folder_unique(out_list, CFG_ORIGIN_DEFAULT, NULL, resolved, def_rel, case_insensitive);
        free(resolved);
        if (r != CFG_OK) {
            cfg_folder_list_free(out_list);
            return r;
        }

        if (shared) {
            for (size_t i = 0; i < shared->route_count; ++i) {
                resolved = NULL;
                r = cfg_path_resolve(local->sync_root, shared->routes[i].path, sep, &resolved);
                if (r != CFG_OK) {
                    cfg_folder_list_free(out_list);
                    return r;
                }
                r = append_folder_unique(out_list, CFG_ORIGIN_SHARED,
                                         shared->routes[i].tag, resolved,
                                         shared->routes[i].path, case_insensitive);
                free(resolved);
                if (r != CFG_OK) {
                    cfg_folder_list_free(out_list);
                    return r;
                }
            }
        }
    }

    if (local) {
        for (size_t i = 0; i < local->local_route_count; ++i) {
            char *resolved = NULL;
            CfgResult r = cfg_path_normalize(local->local_routes[i].path, sep, &resolved);
            if (r != CFG_OK) {
                cfg_folder_list_free(out_list);
                return r;
            }
            r = append_folder_unique(out_list, CFG_ORIGIN_LOCAL,
                                     local->local_routes[i].tag, resolved,
                                     NULL, case_insensitive);
            free(resolved);
            if (r != CFG_OK) {
                cfg_folder_list_free(out_list);
                return r;
            }
        }
    }

    return CFG_OK;
}

const char *cfg_infer_tag_for_folder(const CfgLocalConfig *local,
                                     const CfgSharedRoutes *shared,
                                     const char *folder_path,
                                     bool case_insensitive) {
    if (!folder_path || !folder_path[0]) {
        return NULL;
    }

    if (local) {
        for (size_t i = 0; i < local->local_route_count; ++i) {
            if (cfg_paths_equal(local->local_routes[i].path, folder_path, case_insensitive)) {
                return local->local_routes[i].tag;
            }
        }
    }

    if (local && local->sync_root && local->sync_root[0] && shared) {
        for (size_t i = 0; i < shared->route_count; ++i) {
            char *resolved = NULL;
            if (cfg_path_resolve(local->sync_root, shared->routes[i].path, CFG_SEP_POSIX, &resolved) == CFG_OK) {
                bool match = cfg_paths_equal(resolved, folder_path, case_insensitive);
                free(resolved);
                if (match) {
                    return shared->routes[i].tag;
                }
            }
        }
    }

    return NULL;
}

/* --------------------------------------------------------------------------
 * Filename Sanitization & Collision Resolution
 * -------------------------------------------------------------------------- */

static bool is_illegal_filename_char(unsigned char c) {
    if (is_ctrl(c)) {
        return true;
    }
    switch (c) {
    case '<':
    case '>':
    case ':':
    case '"':
    case '/':
    case '\\':
    case '|':
    case '?':
    case '*':
        return true;
    default:
        return false;
    }
}

static bool is_windows_reserved_stem(const char *stem) {
    static const char *const reserved[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };
    /* Windows treats "CON.txt" or "CON" alike. Check stem up to first '.' or full stem. */
    size_t base_len = 0;
    while (stem[base_len] && stem[base_len] != '.') {
        base_len++;
    }
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
        if (strlen(reserved[i]) == base_len && str_prefix_eq(stem, reserved[i], base_len, true)) {
            return true;
        }
    }
    return false;
}

static bool ends_with_ci(const char *s, size_t len, const char *suffix) {
    size_t slen = strlen(suffix);
    if (len < slen) {
        return false;
    }
    return str_prefix_eq(s + (len - slen), suffix, slen, true);
}

static CfgResult sanitize_stem(const char *raw, char **out_stem) {
    *out_stem = NULL;
    if (!raw) {
        return CFG_OK;
    }
    /* Strip any directory prefix. */
    const char *base = raw;
    for (const char *p = raw; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    size_t len = strlen(base);
    if (ends_with_ci(base, len, ".md")) {
        len -= 3;
    }

    char *buf = (char *)malloc(len + 2);
    if (!buf) {
        return CFG_ERR_NOMEM;
    }
    size_t w = 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)base[i];
        buf[w++] = is_illegal_filename_char(c) ? '-' : (char)c;
    }
    buf[w] = '\0';

    /* Trim leading spaces/tabs and trailing spaces/tabs/dots. */
    size_t start = 0;
    while (start < w && is_hws((unsigned char)buf[start])) {
        start++;
    }
    while (w > start && (is_hws((unsigned char)buf[w - 1]) || buf[w - 1] == '.')) {
        w--;
    }

    size_t clean_len = w - start;
    if (clean_len == 0) {
        free(buf);
        return CFG_OK;
    }

    /* Check if stem is only '.' or '-'. Wait: "." and ".." are already reduced to empty because trailing '.' stripped! */
    if (start > 0) {
        memmove(buf, buf + start, clean_len);
    }
    buf[clean_len] = '\0';

    if (is_windows_reserved_stem(buf)) {
        memmove(buf + 1, buf, clean_len + 1);
        buf[0] = '_';
    }

    *out_stem = buf;
    return CFG_OK;
}

CfgResult cfg_sanitize_filename(const char *raw_name,
                                const char *fallback_id,
                                char **out_filename) {
    if (!out_filename) {
        return CFG_ERR_INVALID;
    }
    *out_filename = NULL;

    char *stem = NULL;
    CfgResult r = sanitize_stem(raw_name, &stem);
    if (r != CFG_OK) {
        return r;
    }
    if (!stem && fallback_id && fallback_id[0]) {
        r = sanitize_stem(fallback_id, &stem);
        if (r != CFG_OK) {
            return r;
        }
    }
    if (!stem) {
        stem = c_strdup("note");
        if (!stem) {
            return CFG_ERR_NOMEM;
        }
    }

    size_t slen = strlen(stem);
    char *out = (char *)malloc(slen + 4);
    if (!out) {
        free(stem);
        return CFG_ERR_NOMEM;
    }
    memcpy(out, stem, slen);
    memcpy(out + slen, ".md", 4);
    free(stem);
    *out_filename = out;
    return CFG_OK;
}

static bool stem_already_has_id(const char *stem, const char *id_stem) {
    size_t slen = strlen(stem);
    size_t ilen = strlen(id_stem);
    if (str_eq(stem, id_stem, true)) {
        return true;
    }
    if (slen > ilen + 1 && stem[slen - ilen - 1] == '-' &&
        str_prefix_eq(stem + (slen - ilen), id_stem, ilen, true)) {
        return true;
    }
    return false;
}

CfgResult cfg_resolve_filename_collision(const char *desired_filename,
                                         const char *note_id,
                                         CfgFileExistsFn exists_fn,
                                         void *exists_ctx,
                                         char **out_filename) {
    if (!out_filename) {
        return CFG_ERR_INVALID;
    }
    *out_filename = NULL;

    char *base = NULL;
    CfgResult r = cfg_sanitize_filename(desired_filename, note_id, &base);
    if (r != CFG_OK) {
        return r;
    }

    if (!exists_fn || !exists_fn(base, exists_ctx)) {
        *out_filename = base;
        return CFG_OK;
    }

    size_t blen = strlen(base);
    size_t stem_len = (blen >= 3) ? blen - 3 : blen;
    char *stem = c_strdup_n(base, stem_len);
    free(base);
    if (!stem) {
        return CFG_ERR_NOMEM;
    }

    char *id_stem = NULL;
    if (note_id && note_id[0]) {
        r = sanitize_stem(note_id, &id_stem);
        if (r != CFG_OK) {
            free(stem);
            return r;
        }
    }

    char *prefix = NULL;
    if (id_stem && id_stem[0] && !stem_already_has_id(stem, id_stem)) {
        size_t p_len = strlen(stem) + 1 + strlen(id_stem);
        prefix = (char *)malloc(p_len + 1);
        if (!prefix) {
            free(stem);
            free(id_stem);
            return CFG_ERR_NOMEM;
        }
        memcpy(prefix, stem, strlen(stem));
        prefix[strlen(stem)] = '-';
        memcpy(prefix + strlen(stem) + 1, id_stem, strlen(id_stem) + 1);

        char *cand = (char *)malloc(p_len + 4);
        if (!cand) {
            free(prefix);
            free(stem);
            free(id_stem);
            return CFG_ERR_NOMEM;
        }
        memcpy(cand, prefix, p_len);
        memcpy(cand + p_len, ".md", 4);
        if (!exists_fn(cand, exists_ctx)) {
            free(prefix);
            free(stem);
            free(id_stem);
            *out_filename = cand;
            return CFG_OK;
        }
        free(cand);
    } else {
        prefix = stem;
        stem = NULL;
    }

    free(stem);
    free(id_stem);

    size_t plen = strlen(prefix);
    for (unsigned n = 2; n <= 10000u; ++n) {
        char num[16];
        unsigned tmp = n;
        size_t digits = 0;
        do {
            num[digits++] = (char)('0' + (tmp % 10u));
            tmp /= 10u;
        } while (tmp > 0);
        char *cand = (char *)malloc(plen + 1 + digits + 4);
        if (!cand) {
            free(prefix);
            return CFG_ERR_NOMEM;
        }
        memcpy(cand, prefix, plen);
        cand[plen] = '-';
        for (size_t d = 0; d < digits; ++d) {
            cand[plen + 1 + d] = num[digits - 1 - d];
        }
        memcpy(cand + plen + 1 + digits, ".md", 4);
        if (!exists_fn(cand, exists_ctx)) {
            free(prefix);
            *out_filename = cand;
            return CFG_OK;
        }
        free(cand);
    }

    free(prefix);
    return CFG_ERR_COLLISION;
}
