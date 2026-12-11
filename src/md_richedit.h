#ifndef JOTILLA_MD_RICHEDIT_H
#define JOTILLA_MD_RICHEDIT_H

#include <windows.h>
#include <richedit.h>
#include <tom.h>
#include <stddef.h>
#include <stdint.h>
#include "core/md_format.h"

/* Twips (1 pt = 20 twips) used to uniquely identify heading levels in RichEdit. */
#define MD_RE_SIZE_BODY 220
#define MD_RE_SIZE_H3   260
#define MD_RE_SIZE_H2   300
#define MD_RE_SIZE_H1   340

BOOL md_richedit_is_heading(MdBlockType type);
LONG md_richedit_twips_for_block(MdBlockType type);
MdBlockType md_richedit_block_from_twips(LONG y_height);
MdBlockType md_richedit_block_from_pt(float size_pt);

void md_richedit_fill_charformat(CHARFORMAT2W *cf, MdBlockType block_type, uint8_t style, COLORREF ink);

/* Load UTF-8 Markdown into RichEdit (clears undo buffer; caller sets validating flag). */
BOOL md_richedit_load(HWND edit, ITextDocument *doc, const char *markdown, size_t len, COLORREF ink);

/* Serialize RichEdit content + formatting to UTF-8 Markdown. Caller frees *out_md. */
BOOL md_richedit_serialize(HWND edit, ITextDocument *doc, char **out_md, size_t *out_len);

/* Parse leading spaces + checkbox glyph on a single line (no CR/LF). */
BOOL md_richedit_parse_checkbox_line(const wchar_t *line, size_t len,
                                     size_t *out_indent, BOOL *out_checked, size_t *out_prefix_len);

#endif /* JOTILLA_MD_RICHEDIT_H */
