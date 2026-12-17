#ifndef JOTILLA_SETTINGS_H
#define JOTILLA_SETTINGS_H

#include <windows.h>
#include "store.h"

typedef struct SettingsActions {
    BOOL (*flush_all)(void);
    void (*on_sync_root_changed)(BOOL detected_routes);
    void (*on_routes_changed)(void);
} SettingsActions;

HRESULT settings_pick_folder(HWND owner, const wchar_t *initial, const wchar_t *title,
                             const wchar_t *ok_label, wchar_t out_path[STORE_PATH_CAP]);
HWND settings_show(HWND owner, Store *store, const SettingsActions *actions);
void settings_refresh(void);
void settings_close(void);
HWND settings_show_about(HWND owner);
void settings_close_about(void);

#endif /* JOTILLA_SETTINGS_H */
