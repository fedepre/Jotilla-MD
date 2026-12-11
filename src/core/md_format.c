#include "md_format.h"

#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Internal helpers
 * -------------------------------------------------------------------------- */

static bool is_ascii_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static unsigned char ascii_lower(unsigned char c) {
    if (c >= 'A' && c <= 'Z') {
        return (unsigned char)(c + ('a' - 'A'));
    }
    return c;
}

static bool ci_eq_n(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (ascii_lower((unsigned char)a[i]) != ascii_lower((unsigned char)b[i])) {
            return false;
        }
    }
    return true;
}

typedef struct MdBuf {
    char *data;
    size_t len;
    size_t cap;
} MdBuf;

static void buf_init(MdBuf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void buf_free(MdBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static bool buf_reserve(MdBuf *b, size_t add) {
    if (add > SIZE_MAX - b->len - 1) {
        return false;
    }
    size_t need = b->len + add + 1;
    if (need <= b->cap) {
        return true;
    }
    size_t new_cap = b->cap ? b->cap : 64;
    while (new_cap < need) {
        if (new_cap > SIZE_MAX / 2) {
            new_cap = need;
            break;
        }
        new_cap *= 2;
    }
    char *p = (char *)realloc(b->data, new_cap);
    if (!p) {
        return false;
    }
    b->data = p;
    b->cap = new_cap;
    return true;
}

static bool buf_append(MdBuf *b, const char *s, size_t n) {
    if (!buf_reserve(b, n)) {
        return false;
    }
    if (n > 0) {
        memcpy(b->data + b->len, s, n);
        b->len += n;
    }
    b->data[b->len] = '\0';
    return true;
}

static bool buf_append_ch(MdBuf *b, char ch) {
    return buf_append(b, &ch, 1);
}

static MdResult normalize_lf(const char *in, size_t len, char **out_buf, size_t *out_len) {
    MdBuf b;
    buf_init(&b);
    if (!buf_reserve(&b, len)) {
        return MD_ERR_NOMEM;
    }
    b.data[0] = '\0';
    for (size_t i = 0; i < len; ++i) {
        if (in[i] == '\r') {
            if (i + 1 < len && in[i + 1] == '\n') {
                ++i;
            }
            if (!buf_append_ch(&b, '\n')) {
                buf_free(&b);
                return MD_ERR_NOMEM;
            }
        } else {
            if (!buf_append_ch(&b, in[i])) {
                buf_free(&b);
                return MD_ERR_NOMEM;
            }
        }
    }
    *out_buf = b.data;
    *out_len = b.len;
    return MD_OK;
}

/* --------------------------------------------------------------------------
 * Block list lifecycle
 * -------------------------------------------------------------------------- */

void md_blocks_init(MdBlockList *list) {
    if (!list) {
        return;
    }
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

void md_blocks_free(MdBlockList *list) {
    if (!list) {
        return;
    }
    for (size_t i = 0; i < list->count; ++i) {
        MdBlock *blk = &list->items[i];
        if (blk->spans) {
            for (size_t j = 0; j < blk->span_count; ++j) {
                free(blk->spans[j].text);
                blk->spans[j].text = NULL;
            }
            free(blk->spans);
            blk->spans = NULL;
        }
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

MdResult md_blocks_append(MdBlockList *list, MdBlockType type, uint8_t indent, MdBlock **out_block) {
    if (!list) {
        return MD_ERR_INVALID;
    }
    if (list->count == list->cap) {
        size_t new_cap = list->cap ? list->cap * 2 : 8;
        if (new_cap < list->cap || new_cap > SIZE_MAX / sizeof(MdBlock)) {
            return MD_ERR_NOMEM;
        }
        MdBlock *p = (MdBlock *)realloc(list->items, new_cap * sizeof(MdBlock));
        if (!p) {
            return MD_ERR_NOMEM;
        }
        list->items = p;
        list->cap = new_cap;
    }
    MdBlock *blk = &list->items[list->count++];
    blk->type = type;
    blk->indent = indent;
    blk->spans = NULL;
    blk->span_count = 0;
    blk->span_cap = 0;
    if (out_block) {
        *out_block = blk;
    }
    return MD_OK;
}

MdResult md_block_append_span(MdBlock *block, const char *text, size_t len, uint8_t style) {
    if (!block || (!text && len > 0)) {
        return MD_ERR_INVALID;
    }
    if (len == 0) {
        return MD_OK;
    }
    if (block->span_count > 0) {
        MdSpan *last = &block->spans[block->span_count - 1];
        if (last->style == style) {
            if (len > SIZE_MAX - last->len - 1) {
                return MD_ERR_NOMEM;
            }
            char *p = (char *)realloc(last->text, last->len + len + 1);
            if (!p) {
                return MD_ERR_NOMEM;
            }
            memcpy(p + last->len, text, len);
            last->len += len;
            p[last->len] = '\0';
            last->text = p;
            return MD_OK;
        }
    }
    if (block->span_count == block->span_cap) {
        size_t new_cap = block->span_cap ? block->span_cap * 2 : 4;
        if (new_cap < block->span_cap || new_cap > SIZE_MAX / sizeof(MdSpan)) {
            return MD_ERR_NOMEM;
        }
        MdSpan *p = (MdSpan *)realloc(block->spans, new_cap * sizeof(MdSpan));
        if (!p) {
            return MD_ERR_NOMEM;
        }
        block->spans = p;
        block->span_cap = new_cap;
    }
    char *copy = (char *)malloc(len + 1);
    if (!copy) {
        return MD_ERR_NOMEM;
    }
    memcpy(copy, text, len);
    copy[len] = '\0';

    MdSpan *sp = &block->spans[block->span_count++];
    sp->text = copy;
    sp->len = len;
    sp->style = style;
    return MD_OK;
}

/* --------------------------------------------------------------------------
 * Inline parser
 * -------------------------------------------------------------------------- */

typedef enum DelimKind {
    DELIM_STAR = 0,
    DELIM_TILDE,
    DELIM_U_OPEN,
    DELIM_U_CLOSE
} DelimKind;

typedef struct Delim {
    DelimKind kind;
    size_t start;
    size_t len;
    size_t open_pos;   /* grows leftward as opening bytes are consumed */
    size_t close_pos;  /* grows rightward as closing bytes are consumed */
    size_t rem;
    bool can_open;
    bool can_close;
    bool active;
} Delim;

static bool is_ascii_punct(unsigned char c) {
    return (c >= 0x21 && c <= 0x2F) ||
           (c >= 0x3A && c <= 0x40) ||
           (c >= 0x5B && c <= 0x60) ||
           (c >= 0x7B && c <= 0x7E);
}

static bool at_u_open(const char *line, size_t len, size_t pos) {
    return pos + 3 <= len && ci_eq_n(line + pos, "<u>", 3);
}

static bool at_u_close(const char *line, size_t len, size_t pos) {
    return pos + 4 <= len && ci_eq_n(line + pos, "</u>", 4);
}

static bool ends_with_u_open(const char *line, size_t pos) {
    return pos >= 3 && ci_eq_n(line + pos - 3, "<u>", 3);
}

static bool ends_with_u_close(const char *line, size_t pos) {
    return pos >= 4 && ci_eq_n(line + pos - 4, "</u>", 4);
}

static bool at_tilde_delim(const char *line, size_t len, size_t pos) {
    return pos + 2 <= len && line[pos] == '~' && line[pos + 1] == '~' &&
           (pos + 2 == len || line[pos + 2] != '~');
}

static bool ends_with_tilde_delim(const char *line, size_t pos) {
    return pos >= 2 && line[pos - 1] == '~' && line[pos - 2] == '~' &&
           (pos < 3 || line[pos - 3] != '~');
}

static void compute_delim_flanking(const char *line,
                                   size_t len,
                                   size_t i,
                                   size_t j,
                                   bool *out_can_open,
                                   bool *out_can_close) {
    bool prev_u_open = ends_with_u_open(line, i);
    bool next_u_close = at_u_close(line, len, j);
    if (prev_u_open && next_u_close) {
        *out_can_open = false;
        *out_can_close = false;
        return;
    }
    if (prev_u_open) {
        *out_can_open = (j < len) && !is_ascii_space((unsigned char)line[j]);
        *out_can_close = false;
        return;
    }
    if (next_u_close) {
        *out_can_open = false;
        *out_can_close = (i > 0) && !is_ascii_space((unsigned char)line[i - 1]);
        return;
    }

    bool before_space = (i == 0) || is_ascii_space((unsigned char)line[i - 1]);
    bool after_space  = (j >= len) || is_ascii_space((unsigned char)line[j]);
    bool before_delim = (i > 0) && (ends_with_u_close(line, i) || line[i - 1] == '*' || ends_with_tilde_delim(line, i));
    bool after_delim  = (j < len) && (at_u_open(line, len, j) || line[j] == '*' || at_tilde_delim(line, len, j));
    bool before_punct = !before_space && !before_delim && is_ascii_punct((unsigned char)line[i - 1]);
    bool after_punct  = !after_space && !after_delim && is_ascii_punct((unsigned char)line[j]);

    *out_can_open  = !after_space  && (!after_punct  || before_space || before_punct || before_delim);
    *out_can_close = !before_space && (!before_punct || after_space  || after_punct  || after_delim);
}

static bool has_real_content(const uint8_t *consumed,
                             const Delim *delims,
                             size_t open_idx,
                             size_t close_idx,
                             size_t from,
                             size_t to) {
    for (size_t i = from; i < to; ++i) {
        if (consumed[i]) {
            continue;
        }
        bool in_active_delim = false;
        for (size_t m = open_idx + 1; m < close_idx; ++m) {
            if (delims[m].active && delims[m].rem > 0 &&
                i >= delims[m].close_pos && i < delims[m].open_pos) {
                in_active_delim = true;
                break;
            }
        }
        if (!in_active_delim) {
            return true;
        }
    }
    return false;
}

static bool star_pair_compatible(const Delim *op, const Delim *cl) {
    if (cl->can_open && ((op->rem == 1 && cl->rem == 2) || (op->rem == 2 && cl->rem == 1))) {
        return false;
    }
    return true;
}

static MdResult parse_inline_line(const char *line, size_t len, MdBlock *block) {
    if (len == 0) {
        return MD_OK;
    }

    uint8_t *consumed = (uint8_t *)calloc(len, sizeof(uint8_t));
    uint8_t *styles = (uint8_t *)calloc(len, sizeof(uint8_t));
    if (!consumed || !styles) {
        free(consumed);
        free(styles);
        return MD_ERR_NOMEM;
    }

    Delim *delims = NULL;
    size_t delim_count = 0;
    size_t delim_cap = 0;
    MdResult res = MD_OK;

    /* 1. Tokenize delimiter candidates. */
    for (size_t i = 0; i < len;) {
        Delim d;
        bool matched = false;
        memset(&d, 0, sizeof(d));

        if (line[i] == '*') {
            size_t j = i;
            while (j < len && line[j] == '*') {
                ++j;
            }
            size_t k = j - i;
            d.kind = DELIM_STAR;
            d.start = i;
            d.len = k;
            d.open_pos = j;
            d.close_pos = i;
            d.rem = k;
            compute_delim_flanking(line, len, i, j, &d.can_open, &d.can_close);
            d.active = d.can_open || d.can_close;
            matched = true;
            i = j;
        } else if (line[i] == '~' && i + 1 < len && line[i + 1] == '~') {
            /* Only treat exact "~~" runs (not ~~~) or runs of 2 tildes. */
            size_t j = i;
            while (j < len && line[j] == '~') {
                ++j;
            }
            if (j - i == 2) {
                d.kind = DELIM_TILDE;
                d.start = i;
                d.len = 2;
                d.open_pos = j;
                d.close_pos = i;
                d.rem = 2;
                compute_delim_flanking(line, len, i, j, &d.can_open, &d.can_close);
                d.active = d.can_open || d.can_close;
                matched = true;
            }
            i = j;
        } else if (line[i] == '<') {
            if (i + 3 <= len && ci_eq_n(line + i, "<u>", 3)) {
                d.kind = DELIM_U_OPEN;
                d.start = i;
                d.len = 3;
                d.open_pos = i + 3;
                d.close_pos = i;
                d.rem = 3;
                d.can_open = true;
                d.can_close = false;
                d.active = true;
                matched = true;
                i += 3;
            } else if (i + 4 <= len && ci_eq_n(line + i, "</u>", 4)) {
                d.kind = DELIM_U_CLOSE;
                d.start = i;
                d.len = 4;
                d.open_pos = i + 4;
                d.close_pos = i;
                d.rem = 4;
                d.can_open = false;
                d.can_close = true;
                d.active = true;
                matched = true;
                i += 4;
            } else {
                ++i;
            }
        } else {
            ++i;
        }

        if (matched && d.active) {
            if (delim_count == delim_cap) {
                size_t new_cap = delim_cap ? delim_cap * 2 : 16;
                if (new_cap > SIZE_MAX / sizeof(Delim)) {
                    res = MD_ERR_NOMEM;
                    goto cleanup;
                }
                Delim *p = (Delim *)realloc(delims, new_cap * sizeof(Delim));
                if (!p) {
                    res = MD_ERR_NOMEM;
                    goto cleanup;
                }
                delims = p;
                delim_cap = new_cap;
            }
            delims[delim_count++] = d;
        }
    }

    /* 2. Match closers left-to-right against nearest compatible active opener. */
    for (size_t ci = 0; ci < delim_count; ++ci) {
        Delim *cl = &delims[ci];
        while (cl->active && cl->can_close && cl->rem > 0) {
            size_t match_idx = SIZE_MAX;

            if (cl->kind == DELIM_U_CLOSE) {
                for (size_t oi = ci; oi > 0; --oi) {
                    Delim *op = &delims[oi - 1];
                    if (op->active && op->can_open && op->kind == DELIM_U_OPEN && op->rem > 0) {
                        if (has_real_content(consumed, delims, oi - 1, ci, op->open_pos, cl->close_pos)) {
                            match_idx = oi - 1;
                            break;
                        }
                    }
                }
            } else if (cl->kind == DELIM_TILDE) {
                for (size_t oi = ci; oi > 0; --oi) {
                    Delim *op = &delims[oi - 1];
                    if (op->active && op->can_open && op->kind == DELIM_TILDE && op->rem == 2) {
                        if (has_real_content(consumed, delims, oi - 1, ci, op->open_pos, cl->close_pos)) {
                            match_idx = oi - 1;
                            break;
                        }
                    }
                }
            } else if (cl->kind == DELIM_STAR) {
                /* When closing with exactly 2 stars ("**"), prefer an active opener
                   with >= 2 stars if available so "**a *b**" yields bold "a *b". */
                if (cl->rem == 2) {
                    for (size_t oi = ci; oi > 0; --oi) {
                        Delim *op = &delims[oi - 1];
                        if (op->active && op->can_open && op->kind == DELIM_STAR && op->rem >= 2 && star_pair_compatible(op, cl)) {
                            if (has_real_content(consumed, delims, oi - 1, ci, op->open_pos, cl->close_pos)) {
                                match_idx = oi - 1;
                                break;
                            }
                        }
                    }
                }
                if (match_idx == SIZE_MAX) {
                    for (size_t oi = ci; oi > 0; --oi) {
                        Delim *op = &delims[oi - 1];
                        if (op->active && op->can_open && op->kind == DELIM_STAR && op->rem > 0 && star_pair_compatible(op, cl)) {
                            if (has_real_content(consumed, delims, oi - 1, ci, op->open_pos, cl->close_pos)) {
                                match_idx = oi - 1;
                                break;
                            }
                        }
                    }
                }
            }

            if (match_idx == SIZE_MAX) {
                break;
            }

            Delim *op = &delims[match_idx];
            size_t take_op = 0;
            size_t take_cl = 0;
            uint8_t style_bit = 0;

            if (cl->kind == DELIM_U_CLOSE) {
                take_op = 3;
                take_cl = 4;
                style_bit = MD_STYLE_UNDERLINE;
            } else if (cl->kind == DELIM_TILDE) {
                take_op = 2;
                take_cl = 2;
                style_bit = MD_STYLE_STRIKE;
            } else {
                size_t take = (op->rem >= 2 && cl->rem >= 2) ? 2 : 1;
                take_op = take;
                take_cl = take;
                style_bit = (take == 2) ? MD_STYLE_BOLD : MD_STYLE_ITALIC;
            }

            size_t span_start = op->open_pos;
            size_t span_end = cl->close_pos;

            for (size_t k = 0; k < take_op; ++k) {
                consumed[op->open_pos - 1 - k] = 1;
            }
            op->open_pos -= take_op;
            op->rem -= take_op;
            if (op->rem == 0) {
                op->active = false;
            }

            for (size_t k = 0; k < take_cl; ++k) {
                consumed[cl->close_pos + k] = 1;
            }
            cl->close_pos += take_cl;
            cl->rem -= take_cl;
            if (cl->rem == 0) {
                cl->active = false;
            }

            for (size_t p = span_start; p < span_end; ++p) {
                styles[p] |= style_bit;
            }

            /* Keep nesting strictly hierarchical: deactivate unmatched delimiters
               strictly between the matched pair. */
            for (size_t mid = match_idx + 1; mid < ci; ++mid) {
                delims[mid].active = false;
            }
        }

        /* If an opener/closer wasn't consumed as a closer, allow it to stay active
           only if it can open. */
        if (cl->active && !cl->can_open) {
            cl->active = false;
        }
    }

    /* 3. Emit coalesced spans for non-consumed bytes. */
    size_t i = 0;
    while (i < len) {
        if (consumed[i]) {
            ++i;
            continue;
        }
        uint8_t st = styles[i];
        size_t j = i + 1;
        while (j < len && !consumed[j] && styles[j] == st) {
            ++j;
        }
        res = md_block_append_span(block, line + i, j - i, st);
        if (res != MD_OK) {
            goto cleanup;
        }
        i = j;
    }

cleanup:
    free(delims);
    free(consumed);
    free(styles);
    return res;
}

/* --------------------------------------------------------------------------
 * Block parser
 * -------------------------------------------------------------------------- */

static void parse_line_prefix(const char *line, size_t len,
                              MdBlockType *out_type, uint8_t *out_indent,
                              const char **out_content, size_t *out_content_len) {
    if (len >= 4 && line[0] == '#' && line[1] == '#' && line[2] == '#' && line[3] == ' ') {
        *out_type = MD_BLOCK_H3;
        *out_indent = 0;
        *out_content = line + 4;
        *out_content_len = len - 4;
        return;
    }
    if (len >= 3 && line[0] == '#' && line[1] == '#' && line[2] == ' ') {
        *out_type = MD_BLOCK_H2;
        *out_indent = 0;
        *out_content = line + 3;
        *out_content_len = len - 3;
        return;
    }
    if (len >= 2 && line[0] == '#' && line[1] == ' ') {
        *out_type = MD_BLOCK_H1;
        *out_indent = 0;
        *out_content = line + 2;
        *out_content_len = len - 2;
        return;
    }

    size_t sp = 0;
    while (sp < len && line[sp] == ' ' && sp < 255) {
        ++sp;
    }
    size_t rem = len - sp;
    const char *p = line + sp;
    if (rem >= 5 && p[0] == '-' && p[1] == ' ' && p[2] == '[' &&
        (p[3] == ' ' || p[3] == 'x' || p[3] == 'X') && p[4] == ']') {
        if (rem == 5 || p[5] == ' ') {
            *out_type = (p[3] == ' ') ? MD_BLOCK_CHECKBOX_UNCHECKED : MD_BLOCK_CHECKBOX_CHECKED;
            *out_indent = (uint8_t)sp;
            if (rem == 5) {
                *out_content = p + 5;
                *out_content_len = 0;
            } else {
                *out_content = p + 6;
                *out_content_len = rem - 6;
            }
            return;
        }
    }

    *out_type = MD_BLOCK_PARAGRAPH;
    *out_indent = 0;
    *out_content = line;
    *out_content_len = len;
}

MdResult md_format_parse(const char *markdown, size_t len, MdBlockList *out_blocks) {
    if (!out_blocks || (!markdown && len > 0)) {
        return MD_ERR_INVALID;
    }
    md_blocks_init(out_blocks);
    if (len == 0) {
        return MD_OK;
    }

    char *norm = NULL;
    size_t norm_len = 0;
    MdResult res = normalize_lf(markdown, len, &norm, &norm_len);
    if (res != MD_OK) {
        return res;
    }

    size_t pos = 0;
    while (pos < norm_len) {
        const char *nl = (const char *)memchr(norm + pos, '\n', norm_len - pos);
        size_t line_end = nl ? (size_t)(nl - norm) : norm_len;
        size_t line_len = line_end - pos;
        const char *line = norm + pos;

        MdBlockType type = MD_BLOCK_PARAGRAPH;
        uint8_t indent = 0;
        const char *content = line;
        size_t content_len = line_len;
        parse_line_prefix(line, line_len, &type, &indent, &content, &content_len);

        MdBlock *blk = NULL;
        res = md_blocks_append(out_blocks, type, indent, &blk);
        if (res != MD_OK) {
            md_blocks_free(out_blocks);
            free(norm);
            return res;
        }
        res = parse_inline_line(content, content_len, blk);
        if (res != MD_OK) {
            md_blocks_free(out_blocks);
            free(norm);
            return res;
        }

        pos = nl ? line_end + 1 : norm_len;
    }

    free(norm);
    return MD_OK;
}

/* --------------------------------------------------------------------------
 * Block serializer (LIFO style stack)
 * -------------------------------------------------------------------------- */

static const char *style_open_token(uint8_t bit) {
    switch (bit) {
    case MD_STYLE_BOLD:      return "**";
    case MD_STYLE_ITALIC:    return "*";
    case MD_STYLE_STRIKE:    return "~~";
    case MD_STYLE_UNDERLINE: return "<u>";
    default:                 return "";
    }
}

static const char *style_close_token(uint8_t bit) {
    switch (bit) {
    case MD_STYLE_BOLD:      return "**";
    case MD_STYLE_ITALIC:    return "*";
    case MD_STYLE_STRIKE:    return "~~";
    case MD_STYLE_UNDERLINE: return "</u>";
    default:                 return "";
    }
}

static size_t style_run_len(const MdBlock *blk, size_t start_idx, uint8_t bit) {
    size_t count = 0;
    for (size_t i = start_idx; i < blk->span_count; ++i) {
        if ((blk->spans[i].style & bit) == 0) {
            break;
        }
        ++count;
    }
    return count;
}

static bool emit_str(MdBuf *b, const char *s) {
    return buf_append(b, s, strlen(s));
}

MdResult md_format_serialize(const MdBlockList *blocks, char **out_buf, size_t *out_len) {
    if (!blocks || !out_buf) {
        return MD_ERR_INVALID;
    }
    MdBuf b;
    buf_init(&b);
    if (!buf_reserve(&b, 64)) {
        return MD_ERR_NOMEM;
    }
    b.data[0] = '\0';

    static const uint8_t style_order[4] = {
        MD_STYLE_STRIKE, MD_STYLE_BOLD, MD_STYLE_ITALIC, MD_STYLE_UNDERLINE
    };

    for (size_t bi = 0; bi < blocks->count; ++bi) {
        const MdBlock *blk = &blocks->items[bi];

        switch (blk->type) {
        case MD_BLOCK_H1:
            if (!emit_str(&b, "# ")) { buf_free(&b); return MD_ERR_NOMEM; }
            break;
        case MD_BLOCK_H2:
            if (!emit_str(&b, "## ")) { buf_free(&b); return MD_ERR_NOMEM; }
            break;
        case MD_BLOCK_H3:
            if (!emit_str(&b, "### ")) { buf_free(&b); return MD_ERR_NOMEM; }
            break;
        case MD_BLOCK_CHECKBOX_UNCHECKED:
        case MD_BLOCK_CHECKBOX_CHECKED: {
            for (uint8_t s = 0; s < blk->indent; ++s) {
                if (!buf_append_ch(&b, ' ')) { buf_free(&b); return MD_ERR_NOMEM; }
            }
            const char *box = (blk->type == MD_BLOCK_CHECKBOX_CHECKED) ? "- [x]" : "- [ ]";
            if (!emit_str(&b, box)) { buf_free(&b); return MD_ERR_NOMEM; }
            if (blk->span_count > 0) {
                if (!buf_append_ch(&b, ' ')) { buf_free(&b); return MD_ERR_NOMEM; }
            }
            break;
        }
        case MD_BLOCK_PARAGRAPH:
        default:
            break;
        }

        uint8_t stack[4] = {0, 0, 0, 0};
        size_t sp = 0;
        uint8_t active_mask = 0;

        for (size_t si = 0; si < blk->span_count; ++si) {
            const MdSpan *span = &blk->spans[si];
            uint8_t target = span->style & (MD_STYLE_BOLD | MD_STYLE_ITALIC | MD_STYLE_STRIKE | MD_STYLE_UNDERLINE);

            /* Close down to the lowest active style on stack that is NOT in target. */
            if ((active_mask & ~target) != 0) {
                size_t keep_until = sp;
                for (size_t idx = 0; idx < sp; ++idx) {
                    if ((target & stack[idx]) == 0) {
                        keep_until = idx;
                        break;
                    }
                }
                while (sp > keep_until) {
                    --sp;
                    active_mask &= (uint8_t)(~stack[sp]);
                    if (!emit_str(&b, style_close_token(stack[sp]))) {
                        buf_free(&b);
                        return MD_ERR_NOMEM;
                    }
                }
            }

            /* Open missing styles sorted by descending run length (then canonical order). */
            uint8_t to_open = target & (uint8_t)(~active_mask);
            if (to_open != 0) {
                uint8_t cand[4];
                size_t cand_count = 0;
                for (size_t k = 0; k < 4; ++k) {
                    if (to_open & style_order[k]) {
                        cand[cand_count++] = style_order[k];
                    }
                }
                for (size_t a = 0; a < cand_count; ++a) {
                    for (size_t c = a + 1; c < cand_count; ++c) {
                        size_t ra = style_run_len(blk, si, cand[a]);
                        size_t rc = style_run_len(blk, si, cand[c]);
                        if (rc > ra) {
                            uint8_t tmp = cand[a];
                            cand[a] = cand[c];
                            cand[c] = tmp;
                        }
                    }
                }
                for (size_t a = 0; a < cand_count; ++a) {
                    stack[sp++] = cand[a];
                    active_mask |= cand[a];
                    if (!emit_str(&b, style_open_token(cand[a]))) {
                        buf_free(&b);
                        return MD_ERR_NOMEM;
                    }
                }
            }

            if (!buf_append(&b, span->text, span->len)) {
                buf_free(&b);
                return MD_ERR_NOMEM;
            }
        }

        while (sp > 0) {
            --sp;
            if (!emit_str(&b, style_close_token(stack[sp]))) {
                buf_free(&b);
                return MD_ERR_NOMEM;
            }
        }

        if (!buf_append_ch(&b, '\n')) {
            buf_free(&b);
            return MD_ERR_NOMEM;
        }
    }

    *out_buf = b.data;
    if (out_len) {
        *out_len = b.len;
    }
    return MD_OK;
}

/* --------------------------------------------------------------------------
 * Plain text & checkbox toggle helpers
 * -------------------------------------------------------------------------- */

MdResult md_format_to_plain(const char *markdown, size_t len, char **out_buf, size_t *out_len) {
    if (!out_buf || (!markdown && len > 0)) {
        return MD_ERR_INVALID;
    }
    MdBlockList blocks;
    MdResult res = md_format_parse(markdown, len, &blocks);
    if (res != MD_OK) {
        return res;
    }

    MdBuf b;
    buf_init(&b);
    if (!buf_reserve(&b, len + 16)) {
        md_blocks_free(&blocks);
        return MD_ERR_NOMEM;
    }
    b.data[0] = '\0';

    for (size_t bi = 0; bi < blocks.count; ++bi) {
        const MdBlock *blk = &blocks.items[bi];
        if (bi > 0) {
            if (!buf_append_ch(&b, '\n')) {
                md_blocks_free(&blocks);
                buf_free(&b);
                return MD_ERR_NOMEM;
            }
        }
        if (blk->type == MD_BLOCK_CHECKBOX_UNCHECKED || blk->type == MD_BLOCK_CHECKBOX_CHECKED) {
            for (uint8_t s = 0; s < blk->indent; ++s) {
                if (!buf_append_ch(&b, ' ')) {
                    md_blocks_free(&blocks);
                    buf_free(&b);
                    return MD_ERR_NOMEM;
                }
            }
        }
        for (size_t si = 0; si < blk->span_count; ++si) {
            if (!buf_append(&b, blk->spans[si].text, blk->spans[si].len)) {
                md_blocks_free(&blocks);
                buf_free(&b);
                return MD_ERR_NOMEM;
            }
        }
    }

    md_blocks_free(&blocks);
    *out_buf = b.data;
    if (out_len) {
        *out_len = b.len;
    }
    return MD_OK;
}

MdResult md_format_toggle_checkbox(const char *markdown, size_t len, size_t line_index,
                                   char **out_buf, size_t *out_len) {
    if (!out_buf || (!markdown && len > 0)) {
        return MD_ERR_INVALID;
    }
    if (len == 0) {
        return MD_ERR_INVALID;
    }

    char *norm = NULL;
    size_t norm_len = 0;
    MdResult res = normalize_lf(markdown, len, &norm, &norm_len);
    if (res != MD_OK) {
        return res;
    }

    size_t pos = 0;
    size_t cur_line = 0;
    bool found = false;

    while (pos < norm_len) {
        const char *nl = (const char *)memchr(norm + pos, '\n', norm_len - pos);
        size_t line_end = nl ? (size_t)(nl - norm) : norm_len;
        size_t line_len = line_end - pos;

        if (cur_line == line_index) {
            MdBlockType type = MD_BLOCK_PARAGRAPH;
            uint8_t indent = 0;
            const char *content = NULL;
            size_t content_len = 0;
            parse_line_prefix(norm + pos, line_len, &type, &indent, &content, &content_len);
            if (type != MD_BLOCK_CHECKBOX_UNCHECKED && type != MD_BLOCK_CHECKBOX_CHECKED) {
                free(norm);
                return MD_ERR_INVALID;
            }
            size_t box_offset = pos + (size_t)indent + 3;
            norm[box_offset] = (type == MD_BLOCK_CHECKBOX_UNCHECKED) ? 'x' : ' ';
            found = true;
            break;
        }

        pos = nl ? line_end + 1 : norm_len;
        ++cur_line;
    }

    if (!found) {
        free(norm);
        return MD_ERR_INVALID;
    }

    *out_buf = norm;
    if (out_len) {
        *out_len = norm_len;
    }
    return MD_OK;
}
