#include "md_doc.h"
#include "md_format.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Internal string & buffer utilities (pure C17, no POSIX/Win32 deps)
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

static unsigned char ascii_lower(unsigned char c) {
    if (c >= 'A' && c <= 'Z') {
        return (unsigned char)(c + ('a' - 'A'));
    }
    return c;
}

static bool ascii_ci_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (ascii_lower((unsigned char)*a) != ascii_lower((unsigned char)*b)) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static char *c17_strdup_n(const char *s, size_t n) {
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

static char *c17_strdup(const char *s) {
    if (!s) {
        return NULL;
    }
    return c17_strdup_n(s, strlen(s));
}

typedef struct DocBuf {
    char *data;
    size_t len;
    size_t cap;
} DocBuf;

static void dbuf_init(DocBuf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void dbuf_free(DocBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static bool dbuf_reserve(DocBuf *b, size_t add) {
    if (add > SIZE_MAX - b->len - 1) {
        return false;
    }
    size_t need = b->len + add + 1;
    if (need <= b->cap) {
        return true;
    }
    size_t new_cap = b->cap ? b->cap : 128;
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

static bool dbuf_append(DocBuf *b, const char *s, size_t n) {
    if (!dbuf_reserve(b, n)) {
        return false;
    }
    if (n > 0) {
        memcpy(b->data + b->len, s, n);
        b->len += n;
    }
    b->data[b->len] = '\0';
    return true;
}

static bool dbuf_append_str(DocBuf *b, const char *s) {
    return dbuf_append(b, s, strlen(s));
}

static bool dbuf_append_ch(DocBuf *b, char ch) {
    return dbuf_append(b, &ch, 1);
}

static MdResult normalize_input(const char *in, size_t len, char **out_buf, size_t *out_len) {
    size_t start = 0;
    if (len >= 3 &&
        (unsigned char)in[0] == 0xEF &&
        (unsigned char)in[1] == 0xBB &&
        (unsigned char)in[2] == 0xBF) {
        start = 3;
    }
    DocBuf b;
    dbuf_init(&b);
    if (!dbuf_reserve(&b, len - start)) {
        return MD_ERR_NOMEM;
    }
    b.data[0] = '\0';
    for (size_t i = start; i < len; ++i) {
        if (in[i] == '\r') {
            if (i + 1 < len && in[i + 1] == '\n') {
                ++i;
            }
            if (!dbuf_append_ch(&b, '\n')) {
                dbuf_free(&b);
                return MD_ERR_NOMEM;
            }
        } else {
            if (!dbuf_append_ch(&b, in[i])) {
                dbuf_free(&b);
                return MD_ERR_NOMEM;
            }
        }
    }
    *out_buf = b.data;
    *out_len = b.len;
    return MD_OK;
}

/* --------------------------------------------------------------------------
 * Lifecycle & mutators
 * -------------------------------------------------------------------------- */

void md_doc_init(MdDoc *doc) {
    if (!doc) {
        return;
    }
    memset(doc, 0, sizeof(*doc));
}

void md_doc_free(MdDoc *doc) {
    if (!doc) {
        return;
    }
    free(doc->id);
    free(doc->title);
    free(doc->created);
    free(doc->updated);
    free(doc->date);
    free(doc->color);
    md_doc_clear_tags(doc);
    free(doc->tags);
    for (size_t i = 0; i < doc->extra_count; ++i) {
        free(doc->extras[i].key);
        doc->extras[i].key = NULL;
        free(doc->extras[i].raw_block);
        doc->extras[i].raw_block = NULL;
    }
    free(doc->extras);
    free(doc->body);
    memset(doc, 0, sizeof(*doc));
}

const char *md_doc_body(const MdDoc *doc) {
    if (!doc || !doc->body) {
        return "";
    }
    return doc->body;
}

static MdResult set_opt_str(char **slot, const char *val) {
    if (!val || val[0] == '\0') {
        free(*slot);
        *slot = NULL;
        return MD_OK;
    }
    char *copy = c17_strdup(val);
    if (!copy) {
        return MD_ERR_NOMEM;
    }
    free(*slot);
    *slot = copy;
    return MD_OK;
}

MdResult md_doc_set_id(MdDoc *doc, const char *val) {
    return doc ? set_opt_str(&doc->id, val) : MD_ERR_INVALID;
}

MdResult md_doc_set_title(MdDoc *doc, const char *val) {
    return doc ? set_opt_str(&doc->title, val) : MD_ERR_INVALID;
}

MdResult md_doc_set_created(MdDoc *doc, const char *val) {
    return doc ? set_opt_str(&doc->created, val) : MD_ERR_INVALID;
}

MdResult md_doc_set_updated(MdDoc *doc, const char *val) {
    return doc ? set_opt_str(&doc->updated, val) : MD_ERR_INVALID;
}

MdResult md_doc_set_date(MdDoc *doc, const char *val) {
    return doc ? set_opt_str(&doc->date, val) : MD_ERR_INVALID;
}

MdResult md_doc_set_color(MdDoc *doc, const char *val) {
    return doc ? set_opt_str(&doc->color, val) : MD_ERR_INVALID;
}

MdResult md_doc_set_body(MdDoc *doc, const char *body, size_t len) {
    if (!doc || (!body && len > 0)) {
        return MD_ERR_INVALID;
    }
    if (len == 0) {
        char *empty = c17_strdup_n("", 0);
        if (!empty) {
            return MD_ERR_NOMEM;
        }
        free(doc->body);
        doc->body = empty;
        doc->body_len = 0;
        return MD_OK;
    }
    char *norm = NULL;
    size_t norm_len = 0;
    MdResult res = normalize_input(body, len, &norm, &norm_len);
    if (res != MD_OK) {
        return res;
    }
    free(doc->body);
    doc->body = norm;
    doc->body_len = norm_len;
    return MD_OK;
}

static MdResult normalize_tag_string(const char *raw, char **out_norm) {
    if (!raw) {
        return MD_ERR_INVALID;
    }
    size_t len = strlen(raw);
    size_t s = 0;
    while (s < len && is_ws((unsigned char)raw[s])) {
        ++s;
    }
    size_t e = len;
    while (e > s && is_ws((unsigned char)raw[e - 1])) {
        --e;
    }
    if (s < e && raw[s] == '#') {
        ++s;
        while (s < e && is_hws((unsigned char)raw[s])) {
            ++s;
        }
    }
    while (e > s && is_ws((unsigned char)raw[e - 1])) {
        --e;
    }
    if (s >= e) {
        return MD_ERR_INVALID;
    }
    for (size_t i = s; i < e; ++i) {
        unsigned char c = (unsigned char)raw[i];
        if (is_ctrl(c) || c == '"' || c == '#') {
            return MD_ERR_INVALID;
        }
    }
    char *norm = (char *)malloc((e - s) + 1);
    if (!norm) {
        return MD_ERR_NOMEM;
    }
    for (size_t i = s; i < e; ++i) {
        norm[i - s] = (char)ascii_lower((unsigned char)raw[i]);
    }
    norm[e - s] = '\0';
    *out_norm = norm;
    return MD_OK;
}

MdResult md_doc_add_tag(MdDoc *doc, const char *tag) {
    if (!doc || !tag) {
        return MD_ERR_INVALID;
    }
    char *norm = NULL;
    MdResult res = normalize_tag_string(tag, &norm);
    if (res != MD_OK) {
        return res;
    }
    for (size_t i = 0; i < doc->tag_count; ++i) {
        if (strcmp(doc->tags[i], norm) == 0) {
            free(norm);
            return MD_OK;
        }
    }
    if (doc->tag_count == doc->tag_cap) {
        size_t new_cap = doc->tag_cap ? doc->tag_cap * 2 : 8;
        if (new_cap > SIZE_MAX / sizeof(char *)) {
            free(norm);
            return MD_ERR_NOMEM;
        }
        char **p = (char **)realloc(doc->tags, new_cap * sizeof(char *));
        if (!p) {
            free(norm);
            return MD_ERR_NOMEM;
        }
        doc->tags = p;
        doc->tag_cap = new_cap;
    }
    doc->tags[doc->tag_count++] = norm;
    return MD_OK;
}

void md_doc_clear_tags(MdDoc *doc) {
    if (!doc) {
        return;
    }
    for (size_t i = 0; i < doc->tag_count; ++i) {
        free(doc->tags[i]);
    }
    doc->tag_count = 0;
}

bool md_doc_has_tag(const MdDoc *doc, const char *tag) {
    if (!doc || !tag) {
        return false;
    }
    char *norm = NULL;
    if (normalize_tag_string(tag, &norm) != MD_OK) {
        return false;
    }
    bool found = false;
    for (size_t i = 0; i < doc->tag_count; ++i) {
        if (strcmp(doc->tags[i], norm) == 0) {
            found = true;
            break;
        }
    }
    free(norm);
    return found;
}

const char *md_doc_get_extra(const MdDoc *doc, const char *key) {
    if (!doc || !key) {
        return NULL;
    }
    for (size_t i = 0; i < doc->extra_count; ++i) {
        if (strcmp(doc->extras[i].key, key) == 0) {
            return doc->extras[i].raw_block;
        }
    }
    return NULL;
}

static MdResult add_or_replace_extra(MdDoc *doc, const char *key, size_t key_len,
                                     const char *raw_block, size_t raw_len);

MdResult md_doc_set_extra(MdDoc *doc, const char *key, const char *raw_block) {
    if (!doc || !key || key[0] == '\0' || !raw_block) {
        return MD_ERR_INVALID;
    }
    return add_or_replace_extra(doc, key, strlen(key), raw_block, strlen(raw_block));
}

static MdResult add_or_replace_extra(MdDoc *doc, const char *key, size_t key_len,
                                     const char *raw_block, size_t raw_len) {
    for (size_t i = 0; i < doc->extra_count; ++i) {
        if (strlen(doc->extras[i].key) == key_len &&
            memcmp(doc->extras[i].key, key, key_len) == 0) {
            char *copy = c17_strdup_n(raw_block, raw_len);
            if (!copy) {
                return MD_ERR_NOMEM;
            }
            free(doc->extras[i].raw_block);
            doc->extras[i].raw_block = copy;
            return MD_OK;
        }
    }

    if (doc->extra_count == doc->extra_cap) {
        size_t new_cap = doc->extra_cap ? doc->extra_cap * 2 : 8;
        if (new_cap > SIZE_MAX / sizeof(MdYamlExtra)) {
            return MD_ERR_NOMEM;
        }
        MdYamlExtra *p = (MdYamlExtra *)realloc(doc->extras, new_cap * sizeof(MdYamlExtra));
        if (!p) {
            return MD_ERR_NOMEM;
        }
        doc->extras = p;
        doc->extra_cap = new_cap;
    }

    char *kcopy = c17_strdup_n(key, key_len);
    char *bcopy = c17_strdup_n(raw_block, raw_len);
    if (!kcopy || !bcopy) {
        free(kcopy);
        free(bcopy);
        return MD_ERR_NOMEM;
    }
    doc->extras[doc->extra_count].key = kcopy;
    doc->extras[doc->extra_count].raw_block = bcopy;
    doc->extra_count++;
    return MD_OK;
}

/* --------------------------------------------------------------------------
 * YAML frontmatter parser
 * -------------------------------------------------------------------------- */

static bool is_dash_delimiter(const char *line, size_t len) {
    if (len < 3 || line[0] != '-' || line[1] != '-' || line[2] != '-') {
        return false;
    }
    for (size_t i = 3; i < len; ++i) {
        if (!is_hws((unsigned char)line[i])) {
            return false;
        }
    }
    return true;
}

static bool is_closing_delimiter(const char *line, size_t len) {
    if (len < 3) {
        return false;
    }
    bool dashes = (line[0] == '-' && line[1] == '-' && line[2] == '-');
    bool dots = (line[0] == '.' && line[1] == '.' && line[2] == '.');
    if (!dashes && !dots) {
        return false;
    }
    for (size_t i = 3; i < len; ++i) {
        if (!is_hws((unsigned char)line[i])) {
            return false;
        }
    }
    return true;
}

static bool is_blank_or_comment_line(const char *line, size_t len) {
    size_t i = 0;
    while (i < len && is_hws((unsigned char)line[i])) {
        ++i;
    }
    return i == len || line[i] == '#';
}

static bool parse_yaml_key_line(const char *line, size_t len,
                                size_t *out_key_len, size_t *out_val_start) {
    if (len == 0 || is_hws((unsigned char)line[0]) || line[0] == '#' || line[0] == '-') {
        return false;
    }
    size_t colon = SIZE_MAX;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)line[i];
        if (c == ':') {
            if (i + 1 == len || is_hws((unsigned char)line[i + 1])) {
                colon = i;
                break;
            }
        }
        if (is_ws(c) || is_ctrl(c)) {
            return false;
        }
    }
    if (colon == SIZE_MAX || colon == 0) {
        return false;
    }
    *out_key_len = colon;
    size_t vs = colon + 1;
    while (vs < len && is_hws((unsigned char)line[vs])) {
        ++vs;
    }
    *out_val_start = vs;
    return true;
}

static bool is_block_seq_item_line(const char *line, size_t len, size_t *out_item_start) {
    size_t i = 0;
    while (i < len && is_hws((unsigned char)line[i])) {
        ++i;
    }
    if (i < len && line[i] == '-' && (i + 1 == len || is_hws((unsigned char)line[i + 1]))) {
        size_t j = i + 1;
        while (j < len && is_hws((unsigned char)line[j])) {
            ++j;
        }
        *out_item_start = j;
        return true;
    }
    return false;
}

static size_t strip_unquoted_comment(const char *s, size_t len, bool allow_leading_hash) {
    for (size_t i = 0; i < len; ++i) {
        if (s[i] == '#') {
            if (i == 0) {
                if (!allow_leading_hash || (len > 1 && is_hws((unsigned char)s[1])) || len == 1) {
                    len = 0;
                    break;
                }
            } else if (is_hws((unsigned char)s[i - 1])) {
                len = i;
                break;
            }
        }
    }
    while (len > 0 && is_hws((unsigned char)s[len - 1])) {
        --len;
    }
    return len;
}

static MdResult parse_yaml_scalar_ex(const char *s, size_t len, bool allow_leading_hash, char **out_val) {
    *out_val = NULL;
    while (len > 0 && is_hws((unsigned char)*s)) {
        ++s;
        --len;
    }
    while (len > 0 && is_hws((unsigned char)s[len - 1])) {
        --len;
    }
    if (len == 0) {
        *out_val = c17_strdup_n("", 0);
        return *out_val ? MD_OK : MD_ERR_NOMEM;
    }

    if (s[0] == '\'') {
        size_t close = SIZE_MAX;
        for (size_t i = 1; i < len; ++i) {
            if (s[i] == '\'') {
                if (i + 1 < len && s[i + 1] == '\'') {
                    ++i;
                } else {
                    close = i;
                    break;
                }
            }
        }
        if (close != SIZE_MAX) {
            DocBuf b;
            dbuf_init(&b);
            if (!dbuf_reserve(&b, close)) {
                return MD_ERR_NOMEM;
            }
            b.data[0] = '\0';
            for (size_t i = 1; i < close; ++i) {
                if (s[i] == '\'' && i + 1 < close && s[i + 1] == '\'') {
                    if (!dbuf_append_ch(&b, '\'')) { dbuf_free(&b); return MD_ERR_NOMEM; }
                    ++i;
                } else {
                    if (!dbuf_append_ch(&b, s[i])) { dbuf_free(&b); return MD_ERR_NOMEM; }
                }
            }
            *out_val = b.data;
            return MD_OK;
        }
    } else if (s[0] == '"') {
        size_t close = SIZE_MAX;
        for (size_t i = 1; i < len; ++i) {
            if (s[i] == '\\' && i + 1 < len) {
                ++i;
            } else if (s[i] == '"') {
                close = i;
                break;
            }
        }
        if (close != SIZE_MAX) {
            DocBuf b;
            dbuf_init(&b);
            if (!dbuf_reserve(&b, close)) {
                return MD_ERR_NOMEM;
            }
            b.data[0] = '\0';
            for (size_t i = 1; i < close; ++i) {
                if (s[i] == '\\' && i + 1 < close) {
                    ++i;
                    char ch = s[i];
                    switch (ch) {
                    case 'n':  ch = '\n'; break;
                    case 'r':  ch = '\r'; break;
                    case 't':  ch = '\t'; break;
                    case '\\': ch = '\\'; break;
                    case '"':  ch = '"';  break;
                    default:   break;
                    }
                    if (!dbuf_append_ch(&b, ch)) { dbuf_free(&b); return MD_ERR_NOMEM; }
                } else {
                    if (!dbuf_append_ch(&b, s[i])) { dbuf_free(&b); return MD_ERR_NOMEM; }
                }
            }
            *out_val = b.data;
            return MD_OK;
        }
    }

    size_t clean_len = strip_unquoted_comment(s, len, allow_leading_hash);
    *out_val = c17_strdup_n(s, clean_len);
    return *out_val ? MD_OK : MD_ERR_NOMEM;
}

static MdResult parse_yaml_scalar(const char *s, size_t len, char **out_val) {
    return parse_yaml_scalar_ex(s, len, false, out_val);
}

static MdResult parse_tags_flow_list(MdDoc *doc, const char *s, size_t len) {
    /* Expects s[0] == '['. Finds matching ']' outside quotes. */
    size_t i = 1;
    char quote = 0;
    size_t close = SIZE_MAX;
    for (size_t p = 1; p < len; ++p) {
        if (quote) {
            if (quote == '"' && s[p] == '\\' && p + 1 < len) {
                ++p;
            } else if (quote == '\'' && s[p] == '\'' && p + 1 < len && s[p + 1] == '\'') {
                ++p;
            } else if (s[p] == quote) {
                quote = 0;
            }
        } else {
            if (s[p] == '\'' || s[p] == '"') {
                quote = s[p];
            } else if (s[p] == ']') {
                close = p;
                break;
            }
        }
    }
    if (close == SIZE_MAX) {
        close = len;
    }

    size_t item_start = i;
    quote = 0;
    for (size_t p = i; p <= close; ++p) {
        bool at_sep = false;
        if (p == close) {
            at_sep = true;
        } else if (quote) {
            if (quote == '"' && s[p] == '\\' && p + 1 < close) {
                ++p;
            } else if (quote == '\'' && s[p] == '\'' && p + 1 < close && s[p + 1] == '\'') {
                ++p;
            } else if (s[p] == quote) {
                quote = 0;
            }
        } else {
            if (s[p] == '\'' || s[p] == '"') {
                quote = s[p];
            } else if (s[p] == ',') {
                at_sep = true;
            }
        }

        if (at_sep) {
            char *item = NULL;
            MdResult res = parse_yaml_scalar_ex(s + item_start, p - item_start, true, &item);
            if (res != MD_OK || !item) {
                free(item);
                return res != MD_OK ? res : MD_ERR_NOMEM;
            }
            if (item[0] != '\0') {
                res = md_doc_add_tag(doc, item);
                free(item);
                item = NULL;
                if (res != MD_OK && res != MD_ERR_INVALID) {
                    return res;
                }
            } else {
                free(item);
                item = NULL;
            }
            item_start = p + 1;
        }
    }
    return MD_OK;
}

static bool is_standard_key(const char *key, size_t key_len) {
    char buf[16];
    if (key_len >= sizeof(buf)) {
        return false;
    }
    memcpy(buf, key, key_len);
    buf[key_len] = '\0';
    return strcmp(buf, "id") == 0 ||
           strcmp(buf, "title") == 0 ||
           strcmp(buf, "created") == 0 ||
           strcmp(buf, "updated") == 0 ||
           strcmp(buf, "date") == 0 ||
           strcmp(buf, "tags") == 0 ||
           strcmp(buf, "color") == 0;
}

static MdResult assign_standard_scalar(MdDoc *doc, const char *key, size_t key_len, const char *val) {
    char k[16];
    memcpy(k, key, key_len);
    k[key_len] = '\0';
    if (strcmp(k, "id") == 0)      return md_doc_set_id(doc, val);
    if (strcmp(k, "title") == 0)   return md_doc_set_title(doc, val);
    if (strcmp(k, "created") == 0) return md_doc_set_created(doc, val);
    if (strcmp(k, "updated") == 0) return md_doc_set_updated(doc, val);
    if (strcmp(k, "date") == 0)    return md_doc_set_date(doc, val);
    if (strcmp(k, "color") == 0)   return md_doc_set_color(doc, val);
    return MD_OK;
}

static bool find_frontmatter_bounds(const char *text, size_t len,
                                    size_t *out_yaml_start, size_t *out_yaml_end,
                                    size_t *out_body_start) {
    const char *nl1 = (const char *)memchr(text, '\n', len);
    if (!nl1) {
        return false;
    }
    size_t l1_len = (size_t)(nl1 - text);
    if (!is_dash_delimiter(text, l1_len)) {
        return false;
    }

    size_t yaml_start = l1_len + 1;
    size_t pos = yaml_start;
    bool seen_key = false;

    while (pos < len) {
        const char *nl = (const char *)memchr(text + pos, '\n', len - pos);
        size_t line_end = nl ? (size_t)(nl - text) : len;
        size_t line_len = line_end - pos;
        const char *line = text + pos;

        if (is_closing_delimiter(line, line_len)) {
            size_t body_start = nl ? line_end + 1 : len;
            /* Skip at most one blank separator line after closing '---'. */
            if (body_start < len && text[body_start] == '\n') {
                body_start++;
            }
            *out_yaml_start = yaml_start;
            *out_yaml_end = pos;
            *out_body_start = body_start;
            return true;
        }

        if (!is_blank_or_comment_line(line, line_len)) {
            if (!is_hws((unsigned char)line[0])) {
                size_t kl = 0, vs = 0, item_s = 0;
                if (parse_yaml_key_line(line, line_len, &kl, &vs)) {
                    seen_key = true;
                } else if (seen_key && is_block_seq_item_line(line, line_len, &item_s)) {
                    /* Allow column-0 sequence items under a preceding key. */
                } else {
                    return false;
                }
            }
        }

        if (!nl) {
            break;
        }
        pos = line_end + 1;
    }
    return false;
}

static MdResult parse_yaml_block(MdDoc *doc, const char *yaml, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        const char *nl = (const char *)memchr(yaml + pos, '\n', len - pos);
        size_t line_end = nl ? (size_t)(nl - yaml) : len;
        size_t line_len = line_end - pos;
        const char *line = yaml + pos;

        if (is_blank_or_comment_line(line, line_len)) {
            pos = nl ? line_end + 1 : len;
            continue;
        }

        size_t key_len = 0, val_start = 0;
        if (!parse_yaml_key_line(line, line_len, &key_len, &val_start)) {
            pos = nl ? line_end + 1 : len;
            continue;
        }

        size_t block_start = pos;
        size_t block_end = line_end;
        size_t next_pos = nl ? line_end + 1 : len;

        /* Gather continuation lines belonging to this key (indented, blank/comment,
           or column-0 sequence items '- ...'). */
        size_t scan = next_pos;
        while (scan < len) {
            const char *snl = (const char *)memchr(yaml + scan, '\n', len - scan);
            size_t send = snl ? (size_t)(snl - yaml) : len;
            size_t slen = send - scan;
            const char *sline = yaml + scan;

            size_t dummy_k = 0, dummy_v = 0, dummy_item = 0;
            if (is_blank_or_comment_line(sline, slen)) {
                scan = snl ? send + 1 : len;
                continue;
            }
            if (is_hws((unsigned char)sline[0]) || is_block_seq_item_line(sline, slen, &dummy_item)) {
                block_end = send;
                scan = snl ? send + 1 : len;
                continue;
            }
            (void)dummy_k;
            (void)dummy_v;
            break;
        }
        next_pos = scan;

        if (is_standard_key(line, key_len)) {
            if (key_len == 4 && memcmp(line, "tags", 4) == 0) {
                md_doc_clear_tags(doc);
                const char *val = line + val_start;
                size_t vlen = strip_unquoted_comment(val, line_len - val_start, true);
                if (vlen > 0 && val[0] == '[') {
                    MdResult res = parse_tags_flow_list(doc, val, vlen);
                    if (res != MD_OK) {
                        return res;
                    }
                } else if (vlen > 0) {
                    char *scalar = NULL;
                    MdResult res = parse_yaml_scalar_ex(line + val_start, line_len - val_start, true, &scalar);
                    if (res != MD_OK) {
                        return res;
                    }
                    if (scalar[0] != '\0') {
                        res = md_doc_add_tag(doc, scalar);
                        free(scalar);
                        if (res != MD_OK && res != MD_ERR_INVALID) {
                            return res;
                        }
                    } else {
                        free(scalar);
                    }
                } else {
                    /* Check for block list lines inside [next_line .. block_end]. */
                    size_t lp = nl ? line_end + 1 : len;
                    while (lp < block_end) {
                        const char *lnl = (const char *)memchr(yaml + lp, '\n', block_end - lp);
                        size_t lend = lnl ? (size_t)(lnl - yaml) : block_end;
                        size_t llen = lend - lp;
                        size_t item_s = 0;
                        if (is_block_seq_item_line(yaml + lp, llen, &item_s)) {
                            char *item = NULL;
                            MdResult res = parse_yaml_scalar_ex(yaml + lp + item_s, llen - item_s, true, &item);
                            if (res != MD_OK || !item) {
                                free(item);
                                return res != MD_OK ? res : MD_ERR_NOMEM;
                            }
                            if (item[0] != '\0') {
                                res = md_doc_add_tag(doc, item);
                                free(item);
                                item = NULL;
                                if (res != MD_OK && res != MD_ERR_INVALID) {
                                    return res;
                                }
                            } else {
                                free(item);
                                item = NULL;
                            }
                        }
                        lp = lnl ? lend + 1 : block_end;
                    }
                }
            } else {
                char *scalar = NULL;
                MdResult res = parse_yaml_scalar(line + val_start, line_len - val_start, &scalar);
                if (res != MD_OK) {
                    return res;
                }
                res = assign_standard_scalar(doc, line, key_len, scalar);
                free(scalar);
                if (res != MD_OK) {
                    return res;
                }
            }
        } else {
            MdResult res = add_or_replace_extra(doc, line, key_len,
                                                yaml + block_start, block_end - block_start);
            if (res != MD_OK) {
                return res;
            }
        }

        pos = next_pos;
    }
    return MD_OK;
}

MdResult md_doc_parse(const char *input, size_t len, MdDoc *out_doc) {
    if (!out_doc || (!input && len > 0)) {
        return MD_ERR_INVALID;
    }
    md_doc_init(out_doc);

    if (len == 0) {
        return md_doc_set_body(out_doc, "", 0);
    }

    char *norm = NULL;
    size_t norm_len = 0;
    MdResult res = normalize_input(input, len, &norm, &norm_len);
    if (res != MD_OK) {
        return res;
    }

    size_t yaml_start = 0, yaml_end = 0, body_start = 0;
    if (find_frontmatter_bounds(norm, norm_len, &yaml_start, &yaml_end, &body_start)) {
        out_doc->has_frontmatter = true;
        res = parse_yaml_block(out_doc, norm + yaml_start, yaml_end - yaml_start);
        if (res != MD_OK) {
            md_doc_free(out_doc);
            free(norm);
            return res;
        }
        out_doc->body = c17_strdup_n(norm + body_start, norm_len - body_start);
        if (!out_doc->body) {
            md_doc_free(out_doc);
            free(norm);
            return MD_ERR_NOMEM;
        }
        out_doc->body_len = norm_len - body_start;
        free(norm);
        return MD_OK;
    }

    out_doc->has_frontmatter = false;
    out_doc->body = norm;
    out_doc->body_len = norm_len;
    return MD_OK;
}

/* --------------------------------------------------------------------------
 * YAML frontmatter serializer
 * -------------------------------------------------------------------------- */

static bool needs_yaml_quoting(const char *s, bool in_flow) {
    size_t len = strlen(s);
    if (len == 0) {
        return true;
    }
    if (is_hws((unsigned char)s[0]) || is_hws((unsigned char)s[len - 1])) {
        return true;
    }
    const char *ind = "-?:,[]{}#&*!|>'\"%@`";
    if (strchr(ind, s[0]) != NULL) {
        return true;
    }
    if (ascii_ci_eq(s, "true") || ascii_ci_eq(s, "false") ||
        ascii_ci_eq(s, "null") || ascii_ci_eq(s, "yes") ||
        ascii_ci_eq(s, "no") || ascii_ci_eq(s, "on") ||
        ascii_ci_eq(s, "off") || strcmp(s, "~") == 0) {
        return true;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (is_ctrl(c) || c == '"' || c == '\\') {
            return true;
        }
        if (c == ':' && (i + 1 == len || is_hws((unsigned char)s[i + 1]))) {
            return true;
        }
        if (c == '#' && i > 0 && is_hws((unsigned char)s[i - 1])) {
            return true;
        }
        if (in_flow && (c == ',' || c == '[' || c == ']' || c == '{' || c == '}')) {
            return true;
        }
    }
    return false;
}

static bool append_yaml_scalar(DocBuf *b, const char *s, bool in_flow) {
    if (!needs_yaml_quoting(s, in_flow)) {
        return dbuf_append_str(b, s);
    }
    if (!dbuf_append_ch(b, '"')) {
        return false;
    }
    for (const char *p = s; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        switch (c) {
        case '\\': if (!dbuf_append_str(b, "\\\\")) return false; break;
        case '"':  if (!dbuf_append_str(b, "\\\"")) return false; break;
        case '\n': if (!dbuf_append_str(b, "\\n"))  return false; break;
        case '\r': if (!dbuf_append_str(b, "\\r"))  return false; break;
        case '\t': if (!dbuf_append_str(b, "\\t"))  return false; break;
        default:   if (!dbuf_append_ch(b, (char)c))  return false; break;
        }
    }
    return dbuf_append_ch(b, '"');
}

static bool append_kv_line(DocBuf *b, const char *key, const char *val) {
    if (!val || val[0] == '\0') {
        return true;
    }
    return dbuf_append_str(b, key) &&
           dbuf_append_str(b, ": ") &&
           append_yaml_scalar(b, val, false) &&
           dbuf_append_ch(b, '\n');
}

MdResult md_doc_serialize(const MdDoc *doc, char **out_buf, size_t *out_len) {
    if (!doc || !out_buf) {
        return MD_ERR_INVALID;
    }
    DocBuf b;
    dbuf_init(&b);

    if (!dbuf_append_str(&b, "---\n")) {
        dbuf_free(&b);
        return MD_ERR_NOMEM;
    }

    if (!append_kv_line(&b, "id", doc->id) ||
        !append_kv_line(&b, "title", doc->title) ||
        !append_kv_line(&b, "created", doc->created) ||
        !append_kv_line(&b, "updated", doc->updated) ||
        !append_kv_line(&b, "date", doc->date)) {
        dbuf_free(&b);
        return MD_ERR_NOMEM;
    }

    if (doc->tag_count > 0) {
        if (!dbuf_append_str(&b, "tags: [")) {
            dbuf_free(&b);
            return MD_ERR_NOMEM;
        }
        for (size_t i = 0; i < doc->tag_count; ++i) {
            if (i > 0 && !dbuf_append_str(&b, ", ")) {
                dbuf_free(&b);
                return MD_ERR_NOMEM;
            }
            if (!append_yaml_scalar(&b, doc->tags[i], true)) {
                dbuf_free(&b);
                return MD_ERR_NOMEM;
            }
        }
        if (!dbuf_append_str(&b, "]\n")) {
            dbuf_free(&b);
            return MD_ERR_NOMEM;
        }
    }

    if (!append_kv_line(&b, "color", doc->color)) {
        dbuf_free(&b);
        return MD_ERR_NOMEM;
    }

    for (size_t i = 0; i < doc->extra_count; ++i) {
        const char *blk = doc->extras[i].raw_block;
        size_t blen = strlen(blk);
        if (!dbuf_append(&b, blk, blen)) {
            dbuf_free(&b);
            return MD_ERR_NOMEM;
        }
        if (blen == 0 || blk[blen - 1] != '\n') {
            if (!dbuf_append_ch(&b, '\n')) {
                dbuf_free(&b);
                return MD_ERR_NOMEM;
            }
        }
    }

    if (!dbuf_append_str(&b, "---\n")) {
        dbuf_free(&b);
        return MD_ERR_NOMEM;
    }

    if (doc->body && doc->body_len > 0) {
        if (!dbuf_append_ch(&b, '\n') ||
            !dbuf_append(&b, doc->body, doc->body_len)) {
            dbuf_free(&b);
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
 * Utilities
 * -------------------------------------------------------------------------- */

static char *trim_dup(const char *s, size_t len) {
    size_t a = 0;
    while (a < len && is_ws((unsigned char)s[a])) {
        ++a;
    }
    size_t b = len;
    while (b > a && is_ws((unsigned char)s[b - 1])) {
        --b;
    }
    return c17_strdup_n(s + a, b - a);
}

MdResult md_doc_derive_title(const MdDoc *doc, const char *filename_hint, char **out_title) {
    if (!out_title) {
        return MD_ERR_INVALID;
    }
    *out_title = NULL;

    /* 1. Frontmatter title (trimmed, non-empty). */
    if (doc && doc->title) {
        char *t = trim_dup(doc->title, strlen(doc->title));
        if (!t) {
            return MD_ERR_NOMEM;
        }
        if (t[0] != '\0') {
            *out_title = t;
            return MD_OK;
        }
        free(t);
    }

    /* 2. First "# Heading" (H1) in body, with inline formatting stripped. */
    if (doc && doc->body && doc->body_len > 0) {
        size_t pos = 0;
        while (pos < doc->body_len) {
            const char *nl = (const char *)memchr(doc->body + pos, '\n', doc->body_len - pos);
            size_t line_end = nl ? (size_t)(nl - doc->body) : doc->body_len;
            size_t line_len = line_end - pos;
            const char *line = doc->body + pos;

            if (line_len >= 2 && line[0] == '#' && line[1] == ' ') {
                char *plain = NULL;
                size_t plain_len = 0;
                MdResult res = md_format_to_plain(line, line_len, &plain, &plain_len);
                if (res != MD_OK) {
                    return res;
                }
                char *trimmed = trim_dup(plain, plain_len);
                free(plain);
                if (!trimmed) {
                    return MD_ERR_NOMEM;
                }
                if (trimmed[0] != '\0') {
                    *out_title = trimmed;
                    return MD_OK;
                }
                free(trimmed);
            }
            pos = nl ? line_end + 1 : doc->body_len;
        }
    }

    /* 3. Filename stem (supports '/' and '\' separators, strips .md/.MD suffix). */
    if (filename_hint && filename_hint[0] != '\0') {
        const char *base = filename_hint;
        for (const char *p = filename_hint; *p; ++p) {
            if (*p == '/' || *p == '\\') {
                base = p + 1;
            }
        }
        size_t blen = strlen(base);
        if (blen >= 3 && ascii_ci_eq(base + blen - 3, ".md")) {
            blen -= 3;
        }
        char *stem = trim_dup(base, blen);
        if (!stem) {
            return MD_ERR_NOMEM;
        }
        if (stem[0] != '\0') {
            *out_title = stem;
            return MD_OK;
        }
        free(stem);
    }

    /* 4. Fallback empty string. */
    *out_title = c17_strdup_n("", 0);
    return *out_title ? MD_OK : MD_ERR_NOMEM;
}

bool md_doc_body_is_blank(const MdDoc *doc) {
    if (!doc || !doc->body || doc->body_len == 0) {
        return true;
    }
    for (size_t i = 0; i < doc->body_len; ++i) {
        if (!is_ws((unsigned char)doc->body[i])) {
            return false;
        }
    }
    return true;
}

static int civil_days_in_month(int year, int month) {
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (year < 1601 || year > 9999 || month < 1 || month > 12) {
        return 0;
    }
    int leap = (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) ? 1 : 0;
    return days[month - 1] + (month == 2 ? leap : 0);
}

static bool civil_date_valid(int y, int m, int d) {
    int mdays = civil_days_in_month(y, m);
    return mdays > 0 && d >= 1 && d <= mdays;
}

static bool parse_digits(const char *s, size_t count, int *out_val) {
    int val = 0;
    for (size_t i = 0; i < count; ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
        val = val * 10 + (s[i] - '0');
    }
    *out_val = val;
    return true;
}

bool md_doc_date_to_ymd(const char *iso_date, unsigned *out_yyyymmdd) {
    if (!iso_date || strlen(iso_date) != 10) {
        return false;
    }
    if (iso_date[4] != '-' || iso_date[7] != '-') {
        return false;
    }
    int y = 0, m = 0, d = 0;
    if (!parse_digits(iso_date, 4, &y) ||
        !parse_digits(iso_date + 5, 2, &m) ||
        !parse_digits(iso_date + 8, 2, &d)) {
        return false;
    }
    if (!civil_date_valid(y, m, d)) {
        return false;
    }
    if (out_yyyymmdd) {
        *out_yyyymmdd = (unsigned)(y * 10000 + m * 100 + d);
    }
    return true;
}

bool md_doc_ymd_to_date(unsigned yyyymmdd, char out_iso[11]) {
    if (!out_iso) {
        return false;
    }
    int y = (int)(yyyymmdd / 10000u);
    int m = (int)((yyyymmdd / 100u) % 100u);
    int d = (int)(yyyymmdd % 100u);
    if (!civil_date_valid(y, m, d)) {
        return false;
    }
    snprintf(out_iso, 11, "%04d-%02d-%02d", y, m, d);
    return true;
}

void md_doc_format_id(int year, int month, int day,
                      int hour, int min, int sec,
                      uint16_t suffix, char out_id[21]) {
    if (!out_id) {
        return;
    }
    snprintf(out_id, 21, "%04d%02d%02d-%02d%02d%02d-%04x",
             year, month, day, hour, min, sec, (unsigned)suffix);
}
