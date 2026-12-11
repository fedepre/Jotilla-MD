#ifndef JOTILLA_SHORTCUTS_HINT_H
#define JOTILLA_SHORTCUTS_HINT_H

#include <windows.h>

typedef struct ShortcutsHint ShortcutsHint;

ShortcutsHint *shortcuts_hint_create(HWND owner);
void shortcuts_hint_destroy(ShortcutsHint *hint);
void shortcuts_hint_hover(ShortcutsHint *hint, BOOL hovered, RECT anchor_screen, RECT note_screen);
void shortcuts_hint_toggle_pin(ShortcutsHint *hint, RECT anchor_screen, RECT note_screen);
void shortcuts_hint_hide(ShortcutsHint *hint);
BOOL shortcuts_hint_visible(const ShortcutsHint *hint);
BOOL shortcuts_hint_pinned(const ShortcutsHint *hint);

#endif /* JOTILLA_SHORTCUTS_HINT_H */
