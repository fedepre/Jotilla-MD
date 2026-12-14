#ifndef JOTILLA_ARCHIVE_H
#define JOTILLA_ARCHIVE_H

#include <windows.h>
#include "store.h"

typedef struct ArchiveActions {
    BOOL (*save)(void);
    BOOL (*reload_store)(void);
    BOOL (*open)(const wchar_t *id);
    BOOL (*remove)(const wchar_t *id);
    void (*settings)(HWND owner);
    void (*create_note)(void);
} ArchiveActions;

HWND archive_show(HWND owner, Store *store, const ArchiveActions *actions);
enum {
    ARCHIVE_TAGS_CHANGED = 1,
    ARCHIVE_ROUTES_CHANGED = 2
};
void archive_changed(const wchar_t *id, BOOL present, unsigned changes);
void archive_date_changed(const wchar_t *id, unsigned date);
void archive_refresh_all(void);
void archive_close(void);
void archive_search(void);
void archive_notes(void);

#endif /* JOTILLA_ARCHIVE_H */
