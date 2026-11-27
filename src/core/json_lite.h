#ifndef JOTILLA_JSON_LITE_H
#define JOTILLA_JSON_LITE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum JsonResult {
    JSON_OK = 0,
    JSON_ERR_NOMEM = 1,
    JSON_ERR_SYNTAX = 2,
    JSON_ERR_INVALID = 3
} JsonResult;

typedef enum JsonType {
    JSON_NULL = 0,
    JSON_BOOL,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT
} JsonType;

typedef struct JsonValue JsonValue;

typedef struct JsonMember {
    char *key;
    JsonValue *value;
} JsonMember;

struct JsonValue {
    JsonType type;
    union {
        bool boolean;
        struct {
            double num;
            int64_t i64;
            bool is_int;
        } number;
        struct {
            char *data;
            size_t len;
        } string;
        struct {
            JsonValue **items;
            size_t count;
            size_t cap;
        } array;
        struct {
            JsonMember *members;
            size_t count;
            size_t cap;
        } object;
    } u;
};

/* Parse UTF-8 JSON (strips optional UTF-8 BOM). Caller frees *out_val with json_free(). */
JsonResult json_parse(const char *input, size_t len, JsonValue **out_val);

/* Serialize JSON value to UTF-8. Caller frees *out_buf. */
JsonResult json_serialize(const JsonValue *val, bool pretty, char **out_buf, size_t *out_len);

/* Free a JsonValue tree recursively (safe on NULL). */
void json_free(JsonValue *val);

/* Constructors (return NULL on allocation failure). */
JsonValue *json_new_null(void);
JsonValue *json_new_bool(bool b);
JsonValue *json_new_int(int64_t n);
JsonValue *json_new_double(double n);
JsonValue *json_new_string(const char *s);
JsonValue *json_new_string_n(const char *s, size_t len);
JsonValue *json_new_array(void);
JsonValue *json_new_object(void);

/* Object / array helpers.
   json_object_set transfers ownership of val to obj ONLY on JSON_OK;
   on error, the caller retains ownership of val.
   json_array_push transfers ownership of val to arr ONLY on JSON_OK. */
const JsonValue *json_object_get(const JsonValue *obj, const char *key);
JsonValue *json_object_get_mut(JsonValue *obj, const char *key);
JsonResult json_object_set(JsonValue *obj, const char *key, JsonValue *val);
bool json_object_remove(JsonValue *obj, const char *key);
JsonResult json_array_push(JsonValue *arr, JsonValue *val);

#ifdef __cplusplus
}
#endif

#endif /* JOTILLA_JSON_LITE_H */
