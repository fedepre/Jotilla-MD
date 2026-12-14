#ifndef JOTILLA_WATCHER_H
#define JOTILLA_WATCHER_H

#include <windows.h>
#include <stddef.h>

typedef struct Watcher Watcher;

typedef struct WatcherBatch {
    BOOL full_rescan;
    wchar_t **paths;
    size_t path_count;
} WatcherBatch;

Watcher *watcher_create(HWND notify_hwnd, UINT notify_msg);
void watcher_destroy(Watcher *w);
void watcher_set_debounce_ms(Watcher *w, DWORD debounce_ms);
BOOL watcher_watch_directories(Watcher *w, const wchar_t *const *dirs, size_t dir_count);
BOOL watcher_is_running(const Watcher *w);
WatcherBatch *watcher_take_batch(Watcher *w);
void watcher_batch_free(WatcherBatch *batch);

#endif /* JOTILLA_WATCHER_H */
