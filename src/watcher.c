#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#include "watcher.h"
#include "store.h"
#include "core/config_routes.h"

#define WATCHER_BUF_BYTES 65536u
#define WATCHER_KEY_STOP ((ULONG_PTR)1)
#define WATCHER_KEY_RECONFIGURE ((ULONG_PTR)2)

typedef struct WatchRoot {
    OVERLAPPED ov;
    HANDLE dir_handle;
    BYTE *buf;
    wchar_t *path;
    BOOL io_pending;
    BOOL closing;
} WatchRoot;

typedef struct WatcherStrList {
    wchar_t **items;
    size_t count;
    size_t cap;
} WatcherStrList;

struct Watcher {
    HWND notify_hwnd;
    UINT notify_msg;
    HANDLE iocp;
    HANDLE thread;
    HANDLE config_done_event;
    CRITICAL_SECTION lock;

    DWORD debounce_ms;
    BOOL running;

    /* Desired configuration written under lock, read on reconfigure */
    WatcherStrList desired_dirs;

    /* Worker-owned state */
    WatcherStrList target_keys;
    WatcherStrList stream_roots;
    WatchRoot **roots;
    size_t root_count;
    WatcherStrList pending_paths;
    BOOL needs_full_rescan;
    BOOL debounce_armed;
    ULONGLONG debounce_deadline;

    /* Worker scratch buffers (heap-allocated to keep stack small) */
    wchar_t *scratch_raw;
    wchar_t *scratch_canon;
    wchar_t *scratch_key;
    wchar_t *scratch_parent;
    wchar_t *scratch_parent_key;

    /* Outbound UI batch guarded by lock */
    WatcherStrList out_paths;
    BOOL out_full_rescan;
    BOOL out_notified;
};

static void str_list_free(WatcherStrList *list) {
    size_t i;
    if (!list) return;
    for (i = 0; i < list->count; ++i) free(list->items[i]);
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static BOOL str_list_contains(const WatcherStrList *list, const wchar_t *s) {
    size_t i;
    for (i = 0; i < list->count; ++i) {
        if (wcscmp(list->items[i], s) == 0) return TRUE;
    }
    return FALSE;
}

static BOOL str_list_add_unique(WatcherStrList *list, const wchar_t *s) {
    wchar_t *copy;
    if (!s || !*s) return TRUE;
    if (str_list_contains(list, s)) return TRUE;
    if (list->count == list->cap) {
        size_t next = list->cap ? list->cap * 2 : 8;
        wchar_t **g = (wchar_t **)realloc(list->items, next * sizeof(*g));
        if (!g) return FALSE;
        list->items = g;
        list->cap = next;
    }
    copy = _wcsdup(s);
    if (!copy) return FALSE;
    list->items[list->count++] = copy;
    return TRUE;
}

static BOOL str_list_equal(const WatcherStrList *a, const WatcherStrList *b) {
    size_t i;
    if (a->count != b->count) return FALSE;
    for (i = 0; i < a->count; ++i) {
        if (wcscmp(a->items[i], b->items[i]) != 0) return FALSE;
    }
    return TRUE;
}

static int cmp_wchar_alpha(const void *a, const void *b) {
    const wchar_t *sa = *(const wchar_t *const *)a;
    const wchar_t *sb = *(const wchar_t *const *)b;
    return wcscmp(sa, sb);
}

static int cmp_wchar_len_then_alpha(const void *a, const void *b) {
    const wchar_t *sa = *(const wchar_t *const *)a;
    const wchar_t *sb = *(const wchar_t *const *)b;
    size_t la = wcslen(sa), lb = wcslen(sb);
    if (la != lb) return la < lb ? -1 : 1;
    return wcscmp(sa, sb);
}

static BOOL canonicalize_path_win(const wchar_t *input, wchar_t *out, size_t out_cap) {
    wchar_t *full = NULL;
    char *u8 = NULL, *norm = NULL;
    DWORD n;
    int needed;
    if (!input || !*input || !out || !out_cap) return FALSE;
    full = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    if (!full) return FALSE;
    n = GetFullPathNameW(input, STORE_PATH_CAP, full, NULL);
    if (!n || n >= STORE_PATH_CAP - 32) {
        free(full);
        return FALSE;
    }
    if (!store_utf16_to_utf8(full, &u8, NULL)) {
        free(full);
        return FALSE;
    }
    free(full);
    if (cfg_path_normalize(u8, CFG_SEP_WINDOWS, &norm) != CFG_OK || !norm) {
        free(u8);
        free(norm);
        return FALSE;
    }
    free(u8);
    needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, norm, -1, out, (int)out_cap);
    free(norm);
    return needed > 0;
}

static void lowercase_invariant(const wchar_t *src, wchar_t *dst, size_t dst_cap) {
    size_t i;
    if (!src || !dst || !dst_cap) return;
    if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, src, -1, dst, (int)dst_cap, NULL, NULL, 0) > 0) {
        return;
    }
    wcsncpy_s(dst, dst_cap, src, _TRUNCATE);
    for (i = 0; dst[i]; ++i) dst[i] = (wchar_t)towlower(dst[i]);
}

static BOOL path_is_equal_or_descendant(const wchar_t *cand_key, const wchar_t *parent_key) {
    size_t plen;
    if (wcscmp(cand_key, parent_key) == 0) return TRUE;
    plen = wcslen(parent_key);
    if (!plen || wcsncmp(cand_key, parent_key, plen) != 0) return FALSE;
    if (parent_key[plen - 1] == L'\\') return TRUE;
    return cand_key[plen] == L'\\';
}

static BOOL nearest_existing_ancestor(const wchar_t *dir, wchar_t *out, size_t out_cap) {
    wchar_t *cur = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    BOOL ok = FALSE;
    if (!cur) return FALSE;
    wcscpy_s(cur, STORE_PATH_CAP, dir);

    while (cur[0]) {
        DWORD attr = GetFileAttributesW(cur);
        wchar_t *slash;
        size_t len;
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            ok = canonicalize_path_win(cur, out, out_cap);
            break;
        }
        len = wcslen(cur);
        if (len <= 3 && cur[1] == L':' && cur[2] == L'\\') break;
        slash = wcsrchr(cur, L'\\');
        if (!slash || slash == cur) break;
        if (cur[0] == L'\\' && cur[1] == L'\\') {
            /* UNC \\server\share: do not walk above share */
            const wchar_t *s3 = wcschr(cur + 2, L'\\');
            if (!s3 || slash <= s3) break;
        }
        if ((size_t)(slash - cur) == 2 && cur[1] == L':') {
            cur[3] = L'\0';
        } else {
            *slash = L'\0';
        }
    }
    free(cur);
    return ok;
}

static BOOL issue_read_changes(WatchRoot *root) {
    BOOL ok;
    DWORD err;
    if (!root || root->dir_handle == INVALID_HANDLE_VALUE || root->closing) return FALSE;
    memset(&root->ov, 0, sizeof(root->ov));
    ok = ReadDirectoryChangesW(
        root->dir_handle,
        root->buf,
        WATCHER_BUF_BYTES,
        TRUE,
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
        FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE |
        FILE_NOTIFY_CHANGE_CREATION,
        NULL,
        &root->ov,
        NULL);
    if (ok) {
        root->io_pending = TRUE;
        return TRUE;
    }
    err = GetLastError();
    if (err == ERROR_IO_PENDING) {
        root->io_pending = TRUE;
        return TRUE;
    }
    root->io_pending = FALSE;
    return FALSE;
}

static void free_root(WatchRoot *root) {
    if (!root) return;
    if (root->dir_handle != INVALID_HANDLE_VALUE) CloseHandle(root->dir_handle);
    free(root->buf);
    free(root->path);
    free(root);
}

static void stop_active_roots(Watcher *w, BOOL *out_stop_seen, BOOL *out_reconfig_seen) {
    size_t i, pending = 0;
    ULONGLONG deadline;
    if (!w->roots || !w->root_count) return;

    for (i = 0; i < w->root_count; ++i) {
        WatchRoot *r = w->roots[i];
        if (!r) continue;
        r->closing = TRUE;
        if (r->dir_handle != INVALID_HANDLE_VALUE) {
            if (r->io_pending) {
                CancelIoEx(r->dir_handle, &r->ov);
                ++pending;
            }
            CloseHandle(r->dir_handle);
            r->dir_handle = INVALID_HANDLE_VALUE;
        }
    }

    deadline = GetTickCount64() + 1000u;
    while (pending > 0) {
        DWORD bytes = 0;
        ULONG_PTR key = 0;
        LPOVERLAPPED pov = NULL;
        ULONGLONG now = GetTickCount64();
        DWORD wait_ms = (now >= deadline) ? 0 : (DWORD)(deadline - now);
        BOOL ok = GetQueuedCompletionStatus(w->iocp, &bytes, &key, &pov, wait_ms);
        (void)ok;
        if (!pov) {
            if (key == WATCHER_KEY_STOP && out_stop_seen) {
                *out_stop_seen = TRUE;
                continue;
            }
            if (key == WATCHER_KEY_RECONFIGURE && out_reconfig_seen) {
                *out_reconfig_seen = TRUE;
                continue;
            }
            break;
        }
        for (i = 0; i < w->root_count; ++i) {
            WatchRoot *r = w->roots[i];
            if (r && (key == (ULONG_PTR)r || pov == &r->ov)) {
                if (r->io_pending) {
                    r->io_pending = FALSE;
                    --pending;
                }
                break;
            }
        }
    }

    for (i = 0; i < w->root_count; ++i) {
        WatchRoot *r = w->roots[i];
        if (r && !r->io_pending) free_root(r);
    }
    free(w->roots);
    w->roots = NULL;
    w->root_count = 0;
}

static void apply_reconfigure(Watcher *w, BOOL *out_stop_seen) {
    WatcherStrList desired_copy = {0};
    WatcherStrList target_keys = {0};
    WatcherStrList candidates = {0};
    WatcherStrList candidate_keys = {0};
    WatcherStrList stream_roots = {0};
    WatcherStrList stream_root_keys = {0};
    wchar_t *canon = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    wchar_t *key = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    size_t i, j;

    if (!canon || !key) {
        free(canon);
        free(key);
        SetEvent(w->config_done_event);
        return;
    }

    EnterCriticalSection(&w->lock);
    for (i = 0; i < w->desired_dirs.count; ++i) {
        str_list_add_unique(&desired_copy, w->desired_dirs.items[i]);
    }
    LeaveCriticalSection(&w->lock);

    for (i = 0; i < desired_copy.count; ++i) {
        if (!canonicalize_path_win(desired_copy.items[i], canon, STORE_PATH_CAP)) continue;
        lowercase_invariant(canon, key, STORE_PATH_CAP);
        str_list_add_unique(&target_keys, key);
        if (nearest_existing_ancestor(canon, canon, STORE_PATH_CAP)) {
            lowercase_invariant(canon, key, STORE_PATH_CAP);
            if (!str_list_contains(&candidate_keys, key)) {
                str_list_add_unique(&candidate_keys, key);
                str_list_add_unique(&candidates, canon);
            }
        }
    }
    str_list_free(&desired_copy);
    str_list_free(&candidate_keys);

    if (target_keys.count > 1) {
        qsort(target_keys.items, target_keys.count, sizeof(wchar_t *), cmp_wchar_alpha);
    }
    if (candidates.count > 1) {
        qsort(candidates.items, candidates.count, sizeof(wchar_t *), cmp_wchar_len_then_alpha);
    }

    for (i = 0; i < candidates.count; ++i) {
        BOOL covered = FALSE;
        lowercase_invariant(candidates.items[i], key, STORE_PATH_CAP);
        for (j = 0; j < stream_root_keys.count; ++j) {
            if (path_is_equal_or_descendant(key, stream_root_keys.items[j])) {
                covered = TRUE;
                break;
            }
        }
        if (!covered) {
            str_list_add_unique(&stream_roots, candidates.items[i]);
            str_list_add_unique(&stream_root_keys, key);
        }
    }
    str_list_free(&candidates);
    str_list_free(&stream_root_keys);
    free(canon);
    free(key);

    if (w->root_count > 0 &&
        str_list_equal(&target_keys, &w->target_keys) &&
        str_list_equal(&stream_roots, &w->stream_roots)) {
        str_list_free(&target_keys);
        str_list_free(&stream_roots);
        SetEvent(w->config_done_event);
        return;
    }

    {
        BOOL reconfig_dummy = FALSE;
        stop_active_roots(w, out_stop_seen, &reconfig_dummy);
    }
    str_list_free(&w->target_keys);
    str_list_free(&w->stream_roots);
    str_list_free(&w->pending_paths);
    w->needs_full_rescan = FALSE;
    w->debounce_armed = FALSE;

    w->target_keys = target_keys;
    w->stream_roots = stream_roots;

    if (w->stream_roots.count > 0) {
        size_t cap = w->stream_roots.count;
        WatchRoot **roots = (WatchRoot **)calloc(cap, sizeof(WatchRoot *));
        size_t root_count = 0;
        if (roots) {
            for (i = 0; i < cap; ++i) {
                HANDLE h = CreateFileW(
                    w->stream_roots.items[i],
                    FILE_LIST_DIRECTORY,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL,
                    OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
                    NULL);
                WatchRoot *r;
                if (h == INVALID_HANDLE_VALUE) continue;
                r = (WatchRoot *)calloc(1, sizeof(WatchRoot));
                if (!r) { CloseHandle(h); continue; }
                r->dir_handle = h;
                r->buf = (BYTE *)malloc(WATCHER_BUF_BYTES);
                r->path = _wcsdup(w->stream_roots.items[i]);
                if (!r->buf || !r->path) {
                    free_root(r);
                    continue;
                }
                if (!CreateIoCompletionPort(h, w->iocp, (ULONG_PTR)r, 0)) {
                    free_root(r);
                    continue;
                }
                if (!issue_read_changes(r)) {
                    free_root(r);
                    continue;
                }
                _Analysis_assume_(root_count < cap);
                roots[root_count++] = r;
            }
            w->roots = roots;
            w->root_count = root_count;
        }
    }

    EnterCriticalSection(&w->lock);
    w->running = (w->root_count > 0);
    LeaveCriticalSection(&w->lock);
    SetEvent(w->config_done_event);
}

static void flush_pending_batch(Watcher *w) {
    BOOL should_notify = FALSE;
    size_t i;

    w->debounce_armed = FALSE;
    if (!w->needs_full_rescan && w->pending_paths.count == 0) return;

    EnterCriticalSection(&w->lock);
    if (w->needs_full_rescan) {
        w->out_full_rescan = TRUE;
        str_list_free(&w->out_paths);
    } else if (!w->out_full_rescan) {
        for (i = 0; i < w->pending_paths.count; ++i) {
            str_list_add_unique(&w->out_paths, w->pending_paths.items[i]);
        }
    }
    if ((w->out_full_rescan || w->out_paths.count > 0) && !w->out_notified && w->notify_hwnd) {
        w->out_notified = TRUE;
        should_notify = TRUE;
    }
    LeaveCriticalSection(&w->lock);

    str_list_free(&w->pending_paths);
    w->needs_full_rescan = FALSE;

    if (should_notify) {
        PostMessageW(w->notify_hwnd, w->notify_msg, 0, 0);
    }
}

static BOOL handle_notify_event(Watcher *w, WatchRoot *root, DWORD bytes) {
    DWORD offset = 0;
    BOOL relevant = FALSE;

    if (bytes == 0) {
        w->needs_full_rescan = TRUE;
        return TRUE;
    }

    for (;;) {
        const FILE_NOTIFY_INFORMATION *fni;
        size_t name_chars, root_len, plen;
        const wchar_t *base, *dot;
        BOOL has_trailing_slash;

        if (offset + sizeof(DWORD) * 3 + sizeof(WCHAR) > bytes) break;
        fni = (const FILE_NOTIFY_INFORMATION *)(root->buf + offset);
        name_chars = (size_t)fni->FileNameLength / sizeof(WCHAR);
        if (offset + FIELD_OFFSET(FILE_NOTIFY_INFORMATION, FileName) + fni->FileNameLength > bytes) break;

        root_len = wcslen(root->path);
        has_trailing_slash = (root_len > 0 && root->path[root_len - 1] == L'\\');
        if (root_len + (has_trailing_slash ? 0 : 1) + name_chars + 1 < STORE_PATH_CAP) {
            wchar_t *dst = w->scratch_raw;
            wmemcpy(dst, root->path, root_len);
            if (!has_trailing_slash) dst[root_len++] = L'\\';
            wmemcpy(dst + root_len, fni->FileName, name_chars);
            dst[root_len + name_chars] = L'\0';

            if (canonicalize_path_win(w->scratch_raw, w->scratch_canon, STORE_PATH_CAP)) {
                const wchar_t *last_slash = wcsrchr(w->scratch_canon, L'\\');
                base = last_slash ? last_slash + 1 : w->scratch_canon;
                if (base[0] != L'.') {
                    lowercase_invariant(w->scratch_canon, w->scratch_key, STORE_PATH_CAP);
                    if (str_list_contains(&w->target_keys, w->scratch_key)) {
                        if (fni->Action != FILE_ACTION_MODIFIED) {
                            str_list_add_unique(&w->pending_paths, w->scratch_canon);
                            relevant = TRUE;
                        }
                    } else if (last_slash && last_slash > w->scratch_canon) {
                        plen = (size_t)(last_slash - w->scratch_canon);
                        if (plen == 2 && w->scratch_canon[1] == L':') plen = 3;
                        wmemcpy(w->scratch_parent, w->scratch_canon, plen);
                        w->scratch_parent[plen] = L'\0';
                        lowercase_invariant(w->scratch_parent, w->scratch_parent_key, STORE_PATH_CAP);
                        if (str_list_contains(&w->target_keys, w->scratch_parent_key)) {
                            dot = wcsrchr(base, L'.');
                            if ((dot && _wcsicmp(dot, L".md") == 0) || _wcsicmp(base, L"routes.json") == 0) {
                                str_list_add_unique(&w->pending_paths, w->scratch_canon);
                                relevant = TRUE;
                            }
                        }
                    }
                }
            }
        }

        if (fni->NextEntryOffset == 0) break;
        if (fni->NextEntryOffset > bytes - offset) break;
        offset += fni->NextEntryOffset;
    }

    return relevant;
}

static DWORD WINAPI watcher_worker_proc(LPVOID param) {
    Watcher *w = (Watcher *)param;
    BOOL running = TRUE;

    while (running) {
        DWORD timeout = INFINITE;
        DWORD bytes = 0;
        ULONG_PTR key = 0;
        LPOVERLAPPED pov = NULL;
        BOOL ok;

        if (w->debounce_armed) {
            ULONGLONG now = GetTickCount64();
            timeout = (now >= w->debounce_deadline) ? 0 : (DWORD)(w->debounce_deadline - now);
        }

        ok = GetQueuedCompletionStatus(w->iocp, &bytes, &key, &pov, timeout);
        if (!pov) {
            DWORD err = GetLastError();
            if (!ok && err == WAIT_TIMEOUT) {
                flush_pending_batch(w);
                continue;
            }
            if (key == WATCHER_KEY_STOP) {
                BOOL dummy_reconfig = FALSE;
                stop_active_roots(w, &running, &dummy_reconfig);
                running = FALSE;
                break;
            }
            if (key == WATCHER_KEY_RECONFIGURE) {
                BOOL stop_seen = FALSE;
                apply_reconfigure(w, &stop_seen);
                if (stop_seen) {
                    BOOL dummy_reconfig = FALSE;
                    stop_active_roots(w, &stop_seen, &dummy_reconfig);
                    running = FALSE;
                    break;
                }
                continue;
            }
            continue;
        }

        DWORD deb;
        EnterCriticalSection(&w->lock);
        deb = w->debounce_ms;
        LeaveCriticalSection(&w->lock);

        /* Completion for a WatchRoot */
        {
            WatchRoot *root = (WatchRoot *)key;
            size_t i;
            BOOL known = FALSE;
            for (i = 0; i < w->root_count; ++i) {
                if (w->roots[i] == root) { known = TRUE; break; }
            }
            if (!known) continue;
            root->io_pending = FALSE;
            if (root->closing) continue;

            if (!ok) {
                w->needs_full_rescan = TRUE;
                w->debounce_armed = TRUE;
                w->debounce_deadline = GetTickCount64() + deb;
            } else if (handle_notify_event(w, root, bytes)) {
                w->debounce_armed = TRUE;
                w->debounce_deadline = GetTickCount64() + deb;
            }

            if (!issue_read_changes(root)) {
                w->needs_full_rescan = TRUE;
                w->debounce_armed = TRUE;
                w->debounce_deadline = GetTickCount64() + deb;
            }
        }

        if (w->debounce_armed && GetTickCount64() >= w->debounce_deadline) {
            flush_pending_batch(w);
        }
    }

    EnterCriticalSection(&w->lock);
    w->running = FALSE;
    LeaveCriticalSection(&w->lock);
    return 0;
}

Watcher *watcher_create(HWND notify_hwnd, UINT notify_msg) {
    Watcher *w = (Watcher *)calloc(1, sizeof(Watcher));
    if (!w) return NULL;
    w->notify_hwnd = notify_hwnd;
    w->notify_msg = notify_msg;
    w->debounce_ms = 250;
    InitializeCriticalSection(&w->lock);

    w->scratch_raw = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    w->scratch_canon = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    w->scratch_key = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    w->scratch_parent = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    w->scratch_parent_key = (wchar_t *)malloc(STORE_PATH_CAP * sizeof(wchar_t));
    w->config_done_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    w->iocp = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);

    if (!w->scratch_raw || !w->scratch_canon || !w->scratch_key ||
        !w->scratch_parent || !w->scratch_parent_key ||
        !w->config_done_event || !w->iocp) {
        watcher_destroy(w);
        return NULL;
    }

    w->thread = CreateThread(NULL, 0, watcher_worker_proc, w, 0, NULL);
    if (!w->thread) {
        watcher_destroy(w);
        return NULL;
    }
    return w;
}

void watcher_destroy(Watcher *w) {
    if (!w) return;
    if (w->thread && w->iocp) {
        PostQueuedCompletionStatus(w->iocp, 0, WATCHER_KEY_STOP, NULL);
        WaitForSingleObject(w->thread, 5000);
        CloseHandle(w->thread);
        w->thread = NULL;
    }
    if (w->iocp) CloseHandle(w->iocp);
    if (w->config_done_event) CloseHandle(w->config_done_event);
    str_list_free(&w->desired_dirs);
    str_list_free(&w->target_keys);
    str_list_free(&w->stream_roots);
    str_list_free(&w->pending_paths);
    str_list_free(&w->out_paths);
    free(w->scratch_raw);
    free(w->scratch_canon);
    free(w->scratch_key);
    free(w->scratch_parent);
    free(w->scratch_parent_key);
    DeleteCriticalSection(&w->lock);
    free(w);
}

void watcher_set_debounce_ms(Watcher *w, DWORD debounce_ms) {
    if (!w) return;
    EnterCriticalSection(&w->lock);
    w->debounce_ms = debounce_ms < 50 ? 50 : debounce_ms;
    LeaveCriticalSection(&w->lock);
}

BOOL watcher_watch_directories(Watcher *w, const wchar_t *const *dirs, size_t dir_count) {
    size_t i;
    if (!w || !w->iocp || !w->config_done_event) return FALSE;

    EnterCriticalSection(&w->lock);
    str_list_free(&w->desired_dirs);
    for (i = 0; i < dir_count; ++i) {
        if (dirs && dirs[i] && dirs[i][0]) {
            str_list_add_unique(&w->desired_dirs, dirs[i]);
        }
    }
    ResetEvent(w->config_done_event);
    LeaveCriticalSection(&w->lock);

    if (!PostQueuedCompletionStatus(w->iocp, 0, WATCHER_KEY_RECONFIGURE, NULL)) return FALSE;
    WaitForSingleObject(w->config_done_event, 2000);
    return TRUE;
}

BOOL watcher_is_running(const Watcher *w) {
    BOOL res;
    if (!w) return FALSE;
    EnterCriticalSection((CRITICAL_SECTION *)&w->lock);
    res = w->running;
    LeaveCriticalSection((CRITICAL_SECTION *)&w->lock);
    return res;
}

WatcherBatch *watcher_take_batch(Watcher *w) {
    WatcherBatch *batch;
    if (!w) return NULL;
    batch = (WatcherBatch *)calloc(1, sizeof(WatcherBatch));
    if (!batch) return NULL;

    EnterCriticalSection(&w->lock);
    batch->full_rescan = w->out_full_rescan;
    batch->paths = w->out_paths.items;
    batch->path_count = w->out_paths.count;
    w->out_paths.items = NULL;
    w->out_paths.count = 0;
    w->out_paths.cap = 0;
    w->out_full_rescan = FALSE;
    w->out_notified = FALSE;
    LeaveCriticalSection(&w->lock);
    return batch;
}

void watcher_batch_free(WatcherBatch *batch) {
    size_t i;
    if (!batch) return;
    for (i = 0; i < batch->path_count; ++i) free(batch->paths[i]);
    free(batch->paths);
    free(batch);
}
