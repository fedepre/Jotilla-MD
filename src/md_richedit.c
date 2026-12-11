#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <richedit.h>
#include <tom.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "md_richedit.h"
#include "store.h"

BOOL md_richedit_is_heading(MdBlockType type) {
    return type == MD_BLOCK_H1 || type == MD_BLOCK_H2 || type == MD_BLOCK_H3;
}

LONG md_richedit_twips_for_block(MdBlockType type) {
    switch (type) {
    case MD_BLOCK_H1: return MD_RE_SIZE_H1;
    case MD_BLOCK_H2: return MD_RE_SIZE_H2;
    case MD_BLOCK_H3: return MD_RE_SIZE_H3;
    default:          return MD_RE_SIZE_BODY;
    }
}

MdBlockType md_richedit_block_from_twips(LONG y_height) {
    if (y_height >= 320) return MD_BLOCK_H1;
    if (y_height >= 280) return MD_BLOCK_H2;
    if (y_height >= 240) return MD_BLOCK_H3;
    return MD_BLOCK_PARAGRAPH;
}

MdBlockType md_richedit_block_from_pt(float size_pt) {
    if (size_pt >= 16.0f) return MD_BLOCK_H1;
    if (size_pt >= 14.0f) return MD_BLOCK_H2;
    if (size_pt >= 12.0f) return MD_BLOCK_H3;
    return MD_BLOCK_PARAGRAPH;
}

void md_richedit_fill_charformat(CHARFORMAT2W *cf, MdBlockType block_type, uint8_t style, COLORREF ink) {
    memset(cf, 0, sizeof(*cf));
    cf->cbSize = sizeof(*cf);
    cf->dwMask = CFM_FACE | CFM_SIZE | CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT | CFM_COLOR;
    wcscpy_s(cf->szFaceName, LF_FACESIZE, L"Consolas");
    cf->yHeight = md_richedit_twips_for_block(block_type);
    cf->crTextColor = ink;
    cf->dwEffects = 0;
    if (md_richedit_is_heading(block_type) || (style & MD_STYLE_BOLD)) cf->dwEffects |= CFE_BOLD;
    if (style & MD_STYLE_ITALIC) cf->dwEffects |= CFE_ITALIC;
    if (style & MD_STYLE_UNDERLINE) cf->dwEffects |= CFE_UNDERLINE;
    if ((style & MD_STYLE_STRIKE) || block_type == MD_BLOCK_CHECKBOX_CHECKED) cf->dwEffects |= CFE_STRIKEOUT;
}

BOOL md_richedit_parse_checkbox_line(const wchar_t *line, size_t len,
                                     size_t *out_indent, BOOL *out_checked, size_t *out_prefix_len) {
    size_t sp = 0;
    while (sp < len && line[sp] == L' ' && sp < 255) ++sp;
    if (sp < len && (line[sp] == L'\x2610' || line[sp] == L'\x2611')) {
        size_t rem = len - sp;
        if (rem == 1 || line[sp + 1] == L' ') {
            if (out_indent) *out_indent = sp;
            if (out_checked) *out_checked = (line[sp] == L'\x2611');
            if (out_prefix_len) *out_prefix_len = (rem == 1 ? 1 : 2);
            return TRUE;
        }
    }
    return FALSE;
}

static void append_formatted(HWND edit, const wchar_t *text, const CHARFORMAT2W *cf) {
    SendMessageW(edit, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
    SendMessageW(edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)cf);
    SendMessageW(edit, EM_REPLACESEL, FALSE, (LPARAM)text);
}

BOOL md_richedit_load(HWND edit, ITextDocument *doc, const char *markdown, size_t len, COLORREF ink) {
    CHARFORMAT2W body_cf;
    MdBlockList blocks;
    LONG undo_count = 0;
    BOOL suspended = FALSE;
    size_t bi, si;

    md_richedit_fill_charformat(&body_cf, MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink);
    SendMessageW(edit, WM_SETREDRAW, FALSE, 0);
    if (doc && SUCCEEDED(doc->lpVtbl->Undo(doc, tomSuspend, &undo_count))) suspended = TRUE;

    SetWindowTextW(edit, L"");
    SendMessageW(edit, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&body_cf);
    SendMessageW(edit, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&body_cf);

    if (markdown && len > 0) {
        if (md_format_parse(markdown, len, &blocks) != MD_OK) {
            wchar_t *fallback = NULL;
            if (store_utf8_to_utf16(markdown, len, &fallback, NULL)) {
                append_formatted(edit, fallback, &body_cf);
                free(fallback);
            }
        } else {
            for (bi = 0; bi < blocks.count; ++bi) {
                const MdBlock *blk = &blocks.items[bi];
                if (bi > 0) {
                    append_formatted(edit, L"\r\n", &body_cf);
                }
                if (blk->type == MD_BLOCK_CHECKBOX_UNCHECKED || blk->type == MD_BLOCK_CHECKBOX_CHECKED) {
                    wchar_t prefix[260];
                    size_t ind = blk->indent < 255 ? blk->indent : 255;
                    size_t k;
                    for (k = 0; k < ind; ++k) prefix[k] = L' ';
                    prefix[ind] = (blk->type == MD_BLOCK_CHECKBOX_CHECKED) ? L'\x2611' : L'\x2610';
                    prefix[ind + 1] = L' ';
                    prefix[ind + 2] = L'\0';
                    append_formatted(edit, prefix, &body_cf);
                }
                if (blk->span_count == 0 && md_richedit_is_heading(blk->type)) {
                    CHARFORMAT2W hcf;
                    md_richedit_fill_charformat(&hcf, blk->type, MD_STYLE_NONE, ink);
                    SendMessageW(edit, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
                    SendMessageW(edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&hcf);
                }
                for (si = 0; si < blk->span_count; ++si) {
                    const MdSpan *sp = &blk->spans[si];
                    wchar_t *wide = NULL;
                    CHARFORMAT2W cf;
                    if (!sp->len) continue;
                    if (!store_utf8_to_utf16(sp->text, sp->len, &wide, NULL)) continue;
                    md_richedit_fill_charformat(&cf, blk->type, sp->style, ink);
                    append_formatted(edit, wide, &cf);
                    free(wide);
                }
            }
            md_blocks_free(&blocks);
        }
    }

    SendMessageW(edit, EM_SETSEL, 0, 0);
    SendMessageW(edit, EM_EMPTYUNDOBUFFER, 0, 0);
    if (suspended && doc) doc->lpVtbl->Undo(doc, tomResume, &undo_count);
    SendMessageW(edit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(edit, NULL, TRUE);
    return TRUE;
}

static void trim_style_boundary_spaces(const char *bytes, uint8_t *styles, size_t len, uint8_t bit) {
    size_t i = 0;
    while (i < len) {
        size_t s, e, next;
        if ((styles[i] & bit) == 0) { ++i; continue; }
        s = e = i;
        while (e < len && (styles[e] & bit) != 0) ++e;
        next = e;
        while (s < e && (bytes[s] == ' ' || bytes[s] == '\t')) {
            styles[s] &= (uint8_t)(~bit);
            ++s;
        }
        while (e > s && (bytes[e - 1] == ' ' || bytes[e - 1] == '\t')) {
            --e;
            styles[e] &= (uint8_t)(~bit);
        }
        i = next;
    }
}

static MdBlockType query_block_type_at(ITextDocument *doc, LONG pos) {
    ITextRange *range = NULL;
    ITextFont *font = NULL;
    float size_pt = 11.0f;
    if (!doc) return MD_BLOCK_PARAGRAPH;
    if (SUCCEEDED(doc->lpVtbl->Range(doc, pos, pos + 1, &range)) && range) {
        if (SUCCEEDED(range->lpVtbl->GetFont(range, &font)) && font) {
            font->lpVtbl->GetSize(font, &size_pt);
            font->lpVtbl->Release(font);
        }
        range->lpVtbl->Release(range);
    }
    return md_richedit_block_from_pt(size_pt);
}

BOOL md_richedit_serialize(HWND edit, ITextDocument *doc, char **out_md, size_t *out_len) {
    GETTEXTLENGTHEX gtl = {GTL_PRECISE | GTL_NUMCHARS, 1200};
    GETTEXTEX gte = {0};
    LRESULT total_chars;
    wchar_t *text = NULL;
    MdBlockList blocks;
    size_t pos = 0, total;
    BOOL ok = FALSE;

    if (!out_md || !out_len) return FALSE;
    *out_md = NULL;
    *out_len = 0;

    total_chars = SendMessageW(edit, EM_GETTEXTLENGTHEX, (WPARAM)&gtl, 0);
    if (total_chars < 0) return FALSE;
    total = (size_t)total_chars;
    if (total == 0) {
        *out_md = (char *)calloc(1, 1);
        return *out_md != NULL;
    }

    text = (wchar_t *)calloc(total + 2, sizeof(wchar_t));
    if (!text) return FALSE;
    gte.cb = (DWORD)((total + 2) * sizeof(wchar_t));
    gte.flags = GT_DEFAULT;
    gte.codepage = 1200;
    total = (size_t)SendMessageW(edit, EM_GETTEXTEX, (WPARAM)&gte, (LPARAM)text);

    md_blocks_init(&blocks);

    while (pos <= total) {
        size_t line_end = pos;
        size_t next_pos;
        size_t line_len;
        MdBlockType block_type = MD_BLOCK_PARAGRAPH;
        uint8_t indent = 0;
        size_t content_start = pos;
        size_t cb_indent = 0, cb_plen = 0;
        BOOL cb_checked = FALSE;
        MdBlock *blk = NULL;

        while (line_end < total && text[line_end] != L'\r' && text[line_end] != L'\n') ++line_end;
        line_len = line_end - pos;

        if (md_richedit_parse_checkbox_line(text + pos, line_len, &cb_indent, &cb_checked, &cb_plen)) {
            block_type = cb_checked ? MD_BLOCK_CHECKBOX_CHECKED : MD_BLOCK_CHECKBOX_UNCHECKED;
            indent = (uint8_t)cb_indent;
            content_start = pos + cb_indent + cb_plen;
        } else if (line_len > 0) {
            block_type = query_block_type_at(doc, (LONG)pos);
        } else if (line_end < total) {
            block_type = query_block_type_at(doc, (LONG)line_end);
        }

        if (md_blocks_append(&blocks, block_type, indent, &blk) != MD_OK) goto done;

        if (content_start < line_end) {
            size_t cap = (line_end - content_start) * 3 + 16;
            char *line_bytes = (char *)malloc(cap);
            uint8_t *line_styles = (uint8_t *)malloc(cap);
            size_t blen = 0;
            size_t cur = content_start;

            if (!line_bytes || !line_styles) {
                free(line_bytes); free(line_styles); goto done;
            }

            while (cur < line_end) {
                size_t run_end = line_end;
                uint8_t st = MD_STYLE_NONE;
                if (doc) {
                    ITextRange *range = NULL;
                    if (SUCCEEDED(doc->lpVtbl->Range(doc, (LONG)cur, (LONG)cur, &range)) && range) {
                        LONG moved = 0, end_cp = (LONG)cur;
                        ITextFont *font = NULL;
                        range->lpVtbl->MoveEnd(range, tomCharFormat, 1, &moved);
                        range->lpVtbl->GetEnd(range, &end_cp);
                        if (end_cp <= (LONG)cur) end_cp = (LONG)cur + 1;
                        if ((size_t)end_cp > line_end) end_cp = (LONG)line_end;
                        run_end = (size_t)end_cp;

                        if (SUCCEEDED(range->lpVtbl->GetFont(range, &font)) && font) {
                            LONG bold = 0, italic = 0, underline = 0, strike = 0;
                            font->lpVtbl->GetBold(font, &bold);
                            font->lpVtbl->GetItalic(font, &italic);
                            font->lpVtbl->GetUnderline(font, &underline);
                            font->lpVtbl->GetStrikeThrough(font, &strike);
                            if (!md_richedit_is_heading(block_type) && bold == tomTrue) st |= MD_STYLE_BOLD;
                            if (italic == tomTrue) st |= MD_STYLE_ITALIC;
                            if (underline != tomNone && underline != 0 && underline != tomUndefined) st |= MD_STYLE_UNDERLINE;
                            if (block_type != MD_BLOCK_CHECKBOX_CHECKED && strike == tomTrue) st |= MD_STYLE_STRIKE;
                            font->lpVtbl->Release(font);
                        }
                        range->lpVtbl->Release(range);
                    }
                }
                {
                    int wlen = (int)(run_end - cur);
                    int u8len = WideCharToMultiByte(CP_UTF8, 0, text + cur, wlen, NULL, 0, NULL, NULL);
                    if (u8len > 0) {
                        if (blen + (size_t)u8len > cap) {
                            size_t next_cap = max(cap * 2, blen + (size_t)u8len + 64);
                            char *nb = (char *)realloc(line_bytes, next_cap);
                            uint8_t *ns = (uint8_t *)realloc(line_styles, next_cap);
                            if (!nb || !ns) {
                                free(nb ? nb : line_bytes);
                                free(ns ? ns : line_styles);
                                goto done;
                            }
                            line_bytes = nb;
                            line_styles = ns;
                            cap = next_cap;
                        }
                        WideCharToMultiByte(CP_UTF8, 0, text + cur, wlen, line_bytes + blen, u8len, NULL, NULL);
                        memset(line_styles + blen, st, (size_t)u8len);
                        blen += (size_t)u8len;
                    }
                }
                cur = run_end;
            }

            trim_style_boundary_spaces(line_bytes, line_styles, blen, MD_STYLE_BOLD);
            trim_style_boundary_spaces(line_bytes, line_styles, blen, MD_STYLE_ITALIC);
            trim_style_boundary_spaces(line_bytes, line_styles, blen, MD_STYLE_STRIKE);

            {
                size_t i = 0;
                while (i < blen) {
                    uint8_t st = line_styles[i];
                    size_t j = i + 1;
                    while (j < blen && line_styles[j] == st) ++j;
                    if (md_block_append_span(blk, line_bytes + i, j - i, st) != MD_OK) {
                        free(line_bytes); free(line_styles); goto done;
                    }
                    i = j;
                }
            }
            free(line_bytes);
            free(line_styles);
        }

        if (line_end >= total) break;
        next_pos = line_end + 1;
        if (text[line_end] == L'\r' && next_pos < total && text[next_pos] == L'\n') ++next_pos;
        pos = next_pos;
    }

    ok = (md_format_serialize(&blocks, out_md, out_len) == MD_OK && *out_md != NULL);
done:
    md_blocks_free(&blocks);
    free(text);
    return ok;
}
