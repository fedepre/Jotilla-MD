#include "json_lite.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JSON_MAX_DEPTH 64

/* --------------------------------------------------------------------------
 * Internal string / buffer helpers
 * -------------------------------------------------------------------------- */

static char *j_strdup_n(const char *s, size_t n) {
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

static char *j_strdup(const char *s) {
    if (!s) {
        return NULL;
    }
    return j_strdup_n(s, strlen(s));
}

typedef struct JBuf {
    char *data;
    size_t len;
    size_t cap;
} JBuf;

static void jbuf_init(JBuf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void jbuf_free(JBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static bool jbuf_reserve(JBuf *b, size_t add) {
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

static bool jbuf_append(JBuf *b, const char *s, size_t n) {
    if (!jbuf_reserve(b, n)) {
        return false;
    }
    if (n > 0) {
        memcpy(b->data + b->len, s, n);
        b->len += n;
    }
    b->data[b->len] = '\0';
    return true;
}

static bool jbuf_append_ch(JBuf *b, char c) {
    return jbuf_append(b, &c, 1);
}

static bool jbuf_append_str(JBuf *b, const char *s) {
    return jbuf_append(b, s, strlen(s));
}

static bool jbuf_append_indent(JBuf *b, int depth) {
    for (int i = 0; i < depth; ++i) {
        if (!jbuf_append(b, "  ", 2)) {
            return false;
        }
    }
    return true;
}

/* --------------------------------------------------------------------------
 * Constructors & Destructor
 * -------------------------------------------------------------------------- */

static JsonValue *alloc_val(JsonType t) {
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (v) {
        v->type = t;
    }
    return v;
}

JsonValue *json_new_null(void) {
    return alloc_val(JSON_NULL);
}

JsonValue *json_new_bool(bool b) {
    JsonValue *v = alloc_val(JSON_BOOL);
    if (v) {
        v->u.boolean = b;
    }
    return v;
}

JsonValue *json_new_int(int64_t n) {
    JsonValue *v = alloc_val(JSON_NUMBER);
    if (v) {
        v->u.number.i64 = n;
        v->u.number.num = (double)n;
        v->u.number.is_int = true;
    }
    return v;
}

JsonValue *json_new_double(double n) {
    if (!isfinite(n)) {
        return NULL;
    }
    JsonValue *v = alloc_val(JSON_NUMBER);
    if (v) {
        v->u.number.num = n;
        v->u.number.i64 = 0;
        v->u.number.is_int = false;
    }
    return v;
}

JsonValue *json_new_string_n(const char *s, size_t len) {
    if (!s && len > 0) {
        return NULL;
    }
    JsonValue *v = alloc_val(JSON_STRING);
    if (!v) {
        return NULL;
    }
    v->u.string.data = j_strdup_n(s ? s : "", len);
    if (!v->u.string.data) {
        free(v);
        return NULL;
    }
    v->u.string.len = len;
    return v;
}

JsonValue *json_new_string(const char *s) {
    if (!s) {
        return NULL;
    }
    return json_new_string_n(s, strlen(s));
}

JsonValue *json_new_array(void) {
    return alloc_val(JSON_ARRAY);
}

JsonValue *json_new_object(void) {
    return alloc_val(JSON_OBJECT);
}

void json_free(JsonValue *val) {
    if (!val) {
        return;
    }
    switch (val->type) {
    case JSON_STRING:
        free(val->u.string.data);
        break;
    case JSON_ARRAY:
        for (size_t i = 0; i < val->u.array.count; ++i) {
            json_free(val->u.array.items[i]);
        }
        free(val->u.array.items);
        break;
    case JSON_OBJECT:
        for (size_t i = 0; i < val->u.object.count; ++i) {
            free(val->u.object.members[i].key);
            val->u.object.members[i].key = NULL;
            json_free(val->u.object.members[i].value);
            val->u.object.members[i].value = NULL;
        }
        free(val->u.object.members);
        break;
    case JSON_NULL:
    case JSON_BOOL:
    case JSON_NUMBER:
    default:
        break;
    }
    free(val);
}

/* --------------------------------------------------------------------------
 * Object & Array Accessors / Mutators
 * -------------------------------------------------------------------------- */

static ptrdiff_t find_member_index(const JsonValue *obj, const char *key) {
    if (!obj || obj->type != JSON_OBJECT || !key) {
        return -1;
    }
    for (size_t i = 0; i < obj->u.object.count; ++i) {
        if (strcmp(obj->u.object.members[i].key, key) == 0) {
            return (ptrdiff_t)i;
        }
    }
    return -1;
}

const JsonValue *json_object_get(const JsonValue *obj, const char *key) {
    ptrdiff_t idx = find_member_index(obj, key);
    if (idx < 0) {
        return NULL;
    }
    return obj->u.object.members[idx].value;
}

JsonValue *json_object_get_mut(JsonValue *obj, const char *key) {
    ptrdiff_t idx = find_member_index(obj, key);
    if (idx < 0) {
        return NULL;
    }
    return obj->u.object.members[idx].value;
}

JsonResult json_object_set(JsonValue *obj, const char *key, JsonValue *val) {
    if (!obj || obj->type != JSON_OBJECT || !key || !val) {
        return JSON_ERR_INVALID;
    }
    ptrdiff_t idx = find_member_index(obj, key);
    if (idx >= 0) {
        json_free(obj->u.object.members[idx].value);
        obj->u.object.members[idx].value = val;
        return JSON_OK;
    }
    if (obj->u.object.count == obj->u.object.cap) {
        size_t new_cap = obj->u.object.cap ? obj->u.object.cap * 2 : 8;
        if (new_cap > SIZE_MAX / sizeof(JsonMember)) {
            return JSON_ERR_NOMEM;
        }
        JsonMember *m = (JsonMember *)realloc(obj->u.object.members, new_cap * sizeof(JsonMember));
        if (!m) {
            return JSON_ERR_NOMEM;
        }
        memset(m + obj->u.object.cap, 0, (new_cap - obj->u.object.cap) * sizeof(JsonMember));
        obj->u.object.members = m;
        obj->u.object.cap = new_cap;
    }
    char *kcopy = j_strdup(key);
    if (!kcopy) {
        return JSON_ERR_NOMEM;
    }
    obj->u.object.members[obj->u.object.count].key = kcopy;
    obj->u.object.members[obj->u.object.count].value = val;
    obj->u.object.count++;
    return JSON_OK;
}

bool json_object_remove(JsonValue *obj, const char *key) {
    ptrdiff_t idx = find_member_index(obj, key);
    if (idx < 0) {
        return false;
    }
    size_t i = (size_t)idx;
    free(obj->u.object.members[i].key);
    json_free(obj->u.object.members[i].value);
    for (size_t j = i + 1; j < obj->u.object.count; ++j) {
        obj->u.object.members[j - 1] = obj->u.object.members[j];
    }
    obj->u.object.count--;
    return true;
}

JsonResult json_array_push(JsonValue *arr, JsonValue *val) {
    if (!arr || arr->type != JSON_ARRAY || !val) {
        return JSON_ERR_INVALID;
    }
    if (arr->u.array.count == arr->u.array.cap) {
        size_t new_cap = arr->u.array.cap ? arr->u.array.cap * 2 : 8;
        if (new_cap > SIZE_MAX / sizeof(JsonValue *)) {
            return JSON_ERR_NOMEM;
        }
        JsonValue **items = (JsonValue **)realloc(arr->u.array.items, new_cap * sizeof(JsonValue *));
        if (!items) {
            return JSON_ERR_NOMEM;
        }
        memset(items + arr->u.array.cap, 0, (new_cap - arr->u.array.cap) * sizeof(JsonValue *));
        arr->u.array.items = items;
        arr->u.array.cap = new_cap;
    }
    arr->u.array.items[arr->u.array.count++] = val;
    return JSON_OK;
}

/* --------------------------------------------------------------------------
 * Parser (RFC 8259)
 * -------------------------------------------------------------------------- */

typedef struct JParser {
    const char *src;
    size_t len;
    size_t pos;
    int depth;
} JParser;

static bool is_json_ws(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static void skip_ws(JParser *p) {
    while (p->pos < p->len && is_json_ws((unsigned char)p->src[p->pos])) {
        p->pos++;
    }
}

static int hex_val(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool parse_hex4(JParser *p, uint32_t *out) {
    if (p->pos + 4 > p->len) {
        return false;
    }
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        int d = hex_val((unsigned char)p->src[p->pos + (size_t)i]);
        if (d < 0) {
            return false;
        }
        v = (v << 4) | (uint32_t)d;
    }
    p->pos += 4;
    *out = v;
    return true;
}

static bool jbuf_append_utf8(JBuf *b, uint32_t cp) {
    char utf8[4];
    size_t n = 0;
    if (cp <= 0x7Fu) {
        utf8[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FFu) {
        utf8[0] = (char)(0xC0u | (cp >> 6));
        utf8[1] = (char)(0x80u | (cp & 0x3Fu));
        n = 2;
    } else if (cp <= 0xFFFFu) {
        utf8[0] = (char)(0xE0u | (cp >> 12));
        utf8[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        utf8[2] = (char)(0x80u | (cp & 0x3Fu));
        n = 3;
    } else if (cp <= 0x10FFFFu) {
        utf8[0] = (char)(0xF0u | (cp >> 18));
        utf8[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        utf8[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        utf8[3] = (char)(0x80u | (cp & 0x3Fu));
        n = 4;
    } else {
        return false;
    }
    return jbuf_append(b, utf8, n);
}

static JsonResult parse_raw_string(JParser *p, char **out_str, size_t *out_len) {
    if (p->pos >= p->len || p->src[p->pos] != '"') {
        return JSON_ERR_SYNTAX;
    }
    p->pos++;
    JBuf b;
    jbuf_init(&b);
    if (!jbuf_reserve(&b, 16)) {
        return JSON_ERR_NOMEM;
    }

    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->src[p->pos];
        if (c == '"') {
            p->pos++;
            *out_str = b.data ? b.data : j_strdup("");
            if (!*out_str) {
                jbuf_free(&b);
                return JSON_ERR_NOMEM;
            }
            if (out_len) {
                *out_len = b.len;
            }
            return JSON_OK;
        }
        if (c < 0x20) {
            jbuf_free(&b);
            return JSON_ERR_SYNTAX;
        }
        if (c == '\\') {
            p->pos++;
            if (p->pos >= p->len) {
                jbuf_free(&b);
                return JSON_ERR_SYNTAX;
            }
            char esc = p->src[p->pos++];
            switch (esc) {
            case '"':  if (!jbuf_append_ch(&b, '"'))  { jbuf_free(&b); return JSON_ERR_NOMEM; } break;
            case '\\': if (!jbuf_append_ch(&b, '\\')) { jbuf_free(&b); return JSON_ERR_NOMEM; } break;
            case '/':  if (!jbuf_append_ch(&b, '/'))  { jbuf_free(&b); return JSON_ERR_NOMEM; } break;
            case 'b':  if (!jbuf_append_ch(&b, '\b')) { jbuf_free(&b); return JSON_ERR_NOMEM; } break;
            case 'f':  if (!jbuf_append_ch(&b, '\f')) { jbuf_free(&b); return JSON_ERR_NOMEM; } break;
            case 'n':  if (!jbuf_append_ch(&b, '\n')) { jbuf_free(&b); return JSON_ERR_NOMEM; } break;
            case 'r':  if (!jbuf_append_ch(&b, '\r')) { jbuf_free(&b); return JSON_ERR_NOMEM; } break;
            case 't':  if (!jbuf_append_ch(&b, '\t')) { jbuf_free(&b); return JSON_ERR_NOMEM; } break;
            case 'u': {
                uint32_t u1 = 0;
                if (!parse_hex4(p, &u1)) {
                    jbuf_free(&b);
                    return JSON_ERR_SYNTAX;
                }
                uint32_t cp = u1;
                if (u1 >= 0xD800u && u1 <= 0xDBFFu) {
                    if (p->pos + 2 > p->len || p->src[p->pos] != '\\' || p->src[p->pos + 1] != 'u') {
                        jbuf_free(&b);
                        return JSON_ERR_SYNTAX;
                    }
                    p->pos += 2;
                    uint32_t u2 = 0;
                    if (!parse_hex4(p, &u2) || u2 < 0xDC00u || u2 > 0xDFFFu) {
                        jbuf_free(&b);
                        return JSON_ERR_SYNTAX;
                    }
                    cp = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                } else if (u1 >= 0xDC00u && u1 <= 0xDFFFu) {
                    jbuf_free(&b);
                    return JSON_ERR_SYNTAX;
                }
                if (!jbuf_append_utf8(&b, cp)) {
                    jbuf_free(&b);
                    return JSON_ERR_NOMEM;
                }
                break;
            }
            default:
                jbuf_free(&b);
                return JSON_ERR_SYNTAX;
            }
        } else {
            if (!jbuf_append_ch(&b, (char)c)) {
                jbuf_free(&b);
                return JSON_ERR_NOMEM;
            }
            p->pos++;
        }
    }

    jbuf_free(&b);
    return JSON_ERR_SYNTAX;
}

static bool is_digit(unsigned char c) {
    return c >= '0' && c <= '9';
}

static JsonResult parse_number(JParser *p, JsonValue **out_val) {
    size_t start = p->pos;
    if (p->pos < p->len && p->src[p->pos] == '-') {
        p->pos++;
    }
    if (p->pos >= p->len || !is_digit((unsigned char)p->src[p->pos])) {
        return JSON_ERR_SYNTAX;
    }
    if (p->src[p->pos] == '0') {
        p->pos++;
        if (p->pos < p->len && is_digit((unsigned char)p->src[p->pos])) {
            return JSON_ERR_SYNTAX;
        }
    } else {
        while (p->pos < p->len && is_digit((unsigned char)p->src[p->pos])) {
            p->pos++;
        }
    }

    bool is_float = false;
    if (p->pos < p->len && p->src[p->pos] == '.') {
        is_float = true;
        p->pos++;
        if (p->pos >= p->len || !is_digit((unsigned char)p->src[p->pos])) {
            return JSON_ERR_SYNTAX;
        }
        while (p->pos < p->len && is_digit((unsigned char)p->src[p->pos])) {
            p->pos++;
        }
    }
    if (p->pos < p->len && (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
        is_float = true;
        p->pos++;
        if (p->pos < p->len && (p->src[p->pos] == '+' || p->src[p->pos] == '-')) {
            p->pos++;
        }
        if (p->pos >= p->len || !is_digit((unsigned char)p->src[p->pos])) {
            return JSON_ERR_SYNTAX;
        }
        while (p->pos < p->len && is_digit((unsigned char)p->src[p->pos])) {
            p->pos++;
        }
    }

    size_t nlen = p->pos - start;
    char *tmp = j_strdup_n(p->src + start, nlen);
    if (!tmp) {
        return JSON_ERR_NOMEM;
    }

    if (!is_float) {
        errno = 0;
        char *end = NULL;
        long long iv = strtoll(tmp, &end, 10);
        if (errno == 0 && end == tmp + nlen && iv >= INT64_MIN && iv <= INT64_MAX) {
            free(tmp);
            JsonValue *v = json_new_int((int64_t)iv);
            if (!v) return JSON_ERR_NOMEM;
            *out_val = v;
            return JSON_OK;
        }
    }

    errno = 0;
    char *end = NULL;
    double dv = strtod(tmp, &end);
    free(tmp);
    if (end == NULL || !isfinite(dv)) {
        return JSON_ERR_SYNTAX;
    }
    JsonValue *v = json_new_double(dv);
    if (!v) {
        return JSON_ERR_NOMEM;
    }
    *out_val = v;
    return JSON_OK;
}

static JsonResult parse_value(JParser *p, JsonValue **out_val);

static JsonResult parse_array(JParser *p, JsonValue **out_val) {
    if (p->depth >= JSON_MAX_DEPTH) {
        return JSON_ERR_SYNTAX;
    }
    p->pos++; /* '[' */
    p->depth++;
    JsonValue *arr = json_new_array();
    if (!arr) {
        p->depth--;
        return JSON_ERR_NOMEM;
    }

    skip_ws(p);
    if (p->pos < p->len && p->src[p->pos] == ']') {
        p->pos++;
        p->depth--;
        *out_val = arr;
        return JSON_OK;
    }

    for (;;) {
        skip_ws(p);
        JsonValue *item = NULL;
        JsonResult res = parse_value(p, &item);
        if (res != JSON_OK) {
            json_free(arr);
            p->depth--;
            return res;
        }
        res = json_array_push(arr, item);
        if (res != JSON_OK) {
            json_free(item);
            json_free(arr);
            p->depth--;
            return res;
        }
        skip_ws(p);
        if (p->pos >= p->len) {
            json_free(arr);
            p->depth--;
            return JSON_ERR_SYNTAX;
        }
        if (p->src[p->pos] == ']') {
            p->pos++;
            p->depth--;
            *out_val = arr;
            return JSON_OK;
        }
        if (p->src[p->pos] != ',') {
            json_free(arr);
            p->depth--;
            return JSON_ERR_SYNTAX;
        }
        p->pos++;
    }
}

static JsonResult parse_object(JParser *p, JsonValue **out_val) {
    if (p->depth >= JSON_MAX_DEPTH) {
        return JSON_ERR_SYNTAX;
    }
    p->pos++; /* '{' */
    p->depth++;
    JsonValue *obj = json_new_object();
    if (!obj) {
        p->depth--;
        return JSON_ERR_NOMEM;
    }

    skip_ws(p);
    if (p->pos < p->len && p->src[p->pos] == '}') {
        p->pos++;
        p->depth--;
        *out_val = obj;
        return JSON_OK;
    }

    for (;;) {
        skip_ws(p);
        char *key = NULL;
        size_t key_len = 0;
        JsonResult res = parse_raw_string(p, &key, &key_len);
        if (res != JSON_OK) {
            json_free(obj);
            p->depth--;
            return res;
        }
        /* Reject embedded NUL in object keys. */
        if (strlen(key) != key_len) {
            free(key);
            json_free(obj);
            p->depth--;
            return JSON_ERR_SYNTAX;
        }
        skip_ws(p);
        if (p->pos >= p->len || p->src[p->pos] != ':') {
            free(key);
            json_free(obj);
            p->depth--;
            return JSON_ERR_SYNTAX;
        }
        p->pos++;
        skip_ws(p);

        JsonValue *val = NULL;
        res = parse_value(p, &val);
        if (res != JSON_OK) {
            free(key);
            json_free(obj);
            p->depth--;
            return res;
        }
        res = json_object_set(obj, key, val);
        free(key);
        if (res != JSON_OK) {
            json_free(val);
            json_free(obj);
            p->depth--;
            return res;
        }

        skip_ws(p);
        if (p->pos >= p->len) {
            json_free(obj);
            p->depth--;
            return JSON_ERR_SYNTAX;
        }
        if (p->src[p->pos] == '}') {
            p->pos++;
            p->depth--;
            *out_val = obj;
            return JSON_OK;
        }
        if (p->src[p->pos] != ',') {
            json_free(obj);
            p->depth--;
            return JSON_ERR_SYNTAX;
        }
        p->pos++;
    }
}

static JsonResult parse_value(JParser *p, JsonValue **out_val) {
    skip_ws(p);
    if (p->pos >= p->len) {
        return JSON_ERR_SYNTAX;
    }
    char c = p->src[p->pos];
    if (c == '{') {
        return parse_object(p, out_val);
    }
    if (c == '[') {
        return parse_array(p, out_val);
    }
    if (c == '"') {
        char *s = NULL;
        size_t slen = 0;
        JsonResult res = parse_raw_string(p, &s, &slen);
        if (res != JSON_OK) {
            return res;
        }
        JsonValue *v = alloc_val(JSON_STRING);
        if (!v) {
            free(s);
            return JSON_ERR_NOMEM;
        }
        v->u.string.data = s;
        v->u.string.len = slen;
        *out_val = v;
        return JSON_OK;
    }
    if (c == 't') {
        if (p->pos + 4 <= p->len && memcmp(p->src + p->pos, "true", 4) == 0) {
            p->pos += 4;
            JsonValue *v = json_new_bool(true);
            if (!v) return JSON_ERR_NOMEM;
            *out_val = v;
            return JSON_OK;
        }
        return JSON_ERR_SYNTAX;
    }
    if (c == 'f') {
        if (p->pos + 5 <= p->len && memcmp(p->src + p->pos, "false", 5) == 0) {
            p->pos += 5;
            JsonValue *v = json_new_bool(false);
            if (!v) return JSON_ERR_NOMEM;
            *out_val = v;
            return JSON_OK;
        }
        return JSON_ERR_SYNTAX;
    }
    if (c == 'n') {
        if (p->pos + 4 <= p->len && memcmp(p->src + p->pos, "null", 4) == 0) {
            p->pos += 4;
            JsonValue *v = json_new_null();
            if (!v) return JSON_ERR_NOMEM;
            *out_val = v;
            return JSON_OK;
        }
        return JSON_ERR_SYNTAX;
    }
    if (c == '-' || is_digit((unsigned char)c)) {
        return parse_number(p, out_val);
    }
    return JSON_ERR_SYNTAX;
}

JsonResult json_parse(const char *input, size_t len, JsonValue **out_val) {
    if (!input || !out_val) {
        return JSON_ERR_INVALID;
    }
    *out_val = NULL;

    size_t start = 0;
    if (len >= 3 &&
        (unsigned char)input[0] == 0xEF &&
        (unsigned char)input[1] == 0xBB &&
        (unsigned char)input[2] == 0xBF) {
        start = 3;
    }

    JParser p;
    p.src = input;
    p.len = len;
    p.pos = start;
    p.depth = 0;

    JsonValue *root = NULL;
    JsonResult res = parse_value(&p, &root);
    if (res != JSON_OK) {
        return res;
    }
    skip_ws(&p);
    if (p.pos != p.len) {
        json_free(root);
        return JSON_ERR_SYNTAX;
    }
    *out_val = root;
    return JSON_OK;
}

/* --------------------------------------------------------------------------
 * Serializer
 * -------------------------------------------------------------------------- */

static bool serialize_string(JBuf *b, const char *s, size_t len) {
    if (!jbuf_append_ch(b, '"')) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '"':  if (!jbuf_append(b, "\\\"", 2)) return false; break;
        case '\\': if (!jbuf_append(b, "\\\\", 2)) return false; break;
        case '\b': if (!jbuf_append(b, "\\b", 2))  return false; break;
        case '\f': if (!jbuf_append(b, "\\f", 2))  return false; break;
        case '\n': if (!jbuf_append(b, "\\n", 2))  return false; break;
        case '\r': if (!jbuf_append(b, "\\r", 2))  return false; break;
        case '\t': if (!jbuf_append(b, "\\t", 2))  return false; break;
        default:
            if (c < 0x20) {
                char hex[7];
                snprintf(hex, sizeof(hex), "\\u%04x", (unsigned)c);
                if (!jbuf_append(b, hex, 6)) {
                    return false;
                }
            } else {
                if (!jbuf_append_ch(b, (char)c)) {
                    return false;
                }
            }
            break;
        }
    }
    return jbuf_append_ch(b, '"');
}

static JsonResult serialize_val(JBuf *b, const JsonValue *val, bool pretty, int depth) {
    if (!val) {
        return JSON_ERR_INVALID;
    }
    switch (val->type) {
    case JSON_NULL:
        return jbuf_append_str(b, "null") ? JSON_OK : JSON_ERR_NOMEM;
    case JSON_BOOL:
        return jbuf_append_str(b, val->u.boolean ? "true" : "false") ? JSON_OK : JSON_ERR_NOMEM;
    case JSON_NUMBER: {
        char buf[64];
        if (val->u.number.is_int) {
            snprintf(buf, sizeof(buf), "%" PRId64, val->u.number.i64);
        } else {
            if (!isfinite(val->u.number.num)) {
                return JSON_ERR_INVALID;
            }
            snprintf(buf, sizeof(buf), "%.17g", val->u.number.num);
        }
        return jbuf_append_str(b, buf) ? JSON_OK : JSON_ERR_NOMEM;
    }
    case JSON_STRING:
        return serialize_string(b, val->u.string.data ? val->u.string.data : "", val->u.string.len)
                   ? JSON_OK
                   : JSON_ERR_NOMEM;
    case JSON_ARRAY: {
        if (val->u.array.count == 0) {
            return jbuf_append(b, "[]", 2) ? JSON_OK : JSON_ERR_NOMEM;
        }
        if (!jbuf_append_ch(b, '[')) return JSON_ERR_NOMEM;
        for (size_t i = 0; i < val->u.array.count; ++i) {
            if (pretty) {
                if (!jbuf_append_ch(b, '\n') || !jbuf_append_indent(b, depth + 1)) {
                    return JSON_ERR_NOMEM;
                }
            }
            JsonResult res = serialize_val(b, val->u.array.items[i], pretty, depth + 1);
            if (res != JSON_OK) {
                return res;
            }
            if (i + 1 < val->u.array.count) {
                if (!jbuf_append_ch(b, ',')) return JSON_ERR_NOMEM;
            }
        }
        if (pretty) {
            if (!jbuf_append_ch(b, '\n') || !jbuf_append_indent(b, depth)) {
                return JSON_ERR_NOMEM;
            }
        }
        return jbuf_append_ch(b, ']') ? JSON_OK : JSON_ERR_NOMEM;
    }
    case JSON_OBJECT: {
        if (val->u.object.count == 0) {
            return jbuf_append(b, "{}", 2) ? JSON_OK : JSON_ERR_NOMEM;
        }
        if (!jbuf_append_ch(b, '{')) return JSON_ERR_NOMEM;
        for (size_t i = 0; i < val->u.object.count; ++i) {
            if (pretty) {
                if (!jbuf_append_ch(b, '\n') || !jbuf_append_indent(b, depth + 1)) {
                    return JSON_ERR_NOMEM;
                }
            }
            const char *k = val->u.object.members[i].key;
            if (!serialize_string(b, k, strlen(k))) {
                return JSON_ERR_NOMEM;
            }
            if (!jbuf_append(b, pretty ? ": " : ":", pretty ? 2 : 1)) {
                return JSON_ERR_NOMEM;
            }
            JsonResult res = serialize_val(b, val->u.object.members[i].value, pretty, depth + 1);
            if (res != JSON_OK) {
                return res;
            }
            if (i + 1 < val->u.object.count) {
                if (!jbuf_append_ch(b, ',')) return JSON_ERR_NOMEM;
            }
        }
        if (pretty) {
            if (!jbuf_append_ch(b, '\n') || !jbuf_append_indent(b, depth)) {
                return JSON_ERR_NOMEM;
            }
        }
        return jbuf_append_ch(b, '}') ? JSON_OK : JSON_ERR_NOMEM;
    }
    default:
        return JSON_ERR_INVALID;
    }
}

JsonResult json_serialize(const JsonValue *val, bool pretty, char **out_buf, size_t *out_len) {
    if (!val || !out_buf) {
        return JSON_ERR_INVALID;
    }
    *out_buf = NULL;
    if (out_len) {
        *out_len = 0;
    }

    JBuf b;
    jbuf_init(&b);
    JsonResult res = serialize_val(&b, val, pretty, 0);
    if (res != JSON_OK) {
        jbuf_free(&b);
        return res;
    }
    if (pretty) {
        if (!jbuf_append_ch(&b, '\n')) {
            jbuf_free(&b);
            return JSON_ERR_NOMEM;
        }
    }
    if (!b.data) {
        b.data = j_strdup("");
        if (!b.data) {
            return JSON_ERR_NOMEM;
        }
    }
    *out_buf = b.data;
    if (out_len) {
        *out_len = b.len;
    }
    return JSON_OK;
}
