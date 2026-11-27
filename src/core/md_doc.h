#ifndef JOTILLA_MD_DOC_H
#define JOTILLA_MD_DOC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MdResult {
    MD_OK = 0,
    MD_ERR_NOMEM = 1,
    MD_ERR_INVALID = 2
} MdResult;

/* Unknown YAML frontmatter key preserved verbatim as a block of lines
   (without trailing newline), e.g. "priority: high" or "meta:\n  a: 1". */
typedef struct MdYamlExtra {
    char *key;
    char *raw_block;
} MdYamlExtra;

typedef struct MdDoc {
    bool has_frontmatter;

    /* Standard optional UTF-8 fields (NULL when absent). */
    char *id;
    char *title;
    char *created;
    char *updated;
    char *date;   /* YYYY-MM-DD */
    char *color;

    /* Ordered, lowercase, deduplicated tags. */
    char **tags;
    size_t tag_count;
    size_t tag_cap;

    /* Unknown YAML keys preserved in original order. */
    MdYamlExtra *extras;
    size_t extra_count;
    size_t extra_cap;

    /* Normalized LF UTF-8 Markdown body. */
    char *body;
    size_t body_len;
} MdDoc;

/* Lifecycle */
void md_doc_init(MdDoc *doc);
void md_doc_free(MdDoc *doc);
const char *md_doc_body(const MdDoc *doc);

/* Parse a UTF-8 .md buffer (strips optional BOM, normalizes CRLF/CR to LF). */
MdResult md_doc_parse(const char *input, size_t len, MdDoc *out_doc);

/* Serialize MdDoc to UTF-8 .md with YAML frontmatter. Caller frees *out_buf. */
MdResult md_doc_serialize(const MdDoc *doc, char **out_buf, size_t *out_len);

/* Field mutators (pass NULL or "" to clear optional string fields). */
MdResult md_doc_set_id(MdDoc *doc, const char *val);
MdResult md_doc_set_title(MdDoc *doc, const char *val);
MdResult md_doc_set_created(MdDoc *doc, const char *val);
MdResult md_doc_set_updated(MdDoc *doc, const char *val);
MdResult md_doc_set_date(MdDoc *doc, const char *val);
MdResult md_doc_set_color(MdDoc *doc, const char *val);
MdResult md_doc_set_body(MdDoc *doc, const char *body, size_t len);

/* Tag management (normalizes, strips leading '#', lowercases ASCII, preserves order). */
MdResult md_doc_add_tag(MdDoc *doc, const char *tag);
void md_doc_clear_tags(MdDoc *doc);
bool md_doc_has_tag(const MdDoc *doc, const char *tag);

/* Extra unknown YAML field lookup/mutation (returns preserved raw_block or NULL). */
const char *md_doc_get_extra(const MdDoc *doc, const char *key);
MdResult md_doc_set_extra(MdDoc *doc, const char *key, const char *raw_block);

/* Utilities */
/* Derive display title: (1) trimmed doc->title, (2) first '# Heading' in body
   with inline Markdown stripped, (3) filename_hint stem without .md, (4) "".
   Caller frees *out_title. */
MdResult md_doc_derive_title(const MdDoc *doc, const char *filename_hint, char **out_title);
bool md_doc_body_is_blank(const MdDoc *doc);

/* Date helpers between ISO "YYYY-MM-DD" and packed civil YYYYMMDD. */
bool md_doc_date_to_ymd(const char *iso_date, unsigned *out_yyyymmdd);
bool md_doc_ymd_to_date(unsigned yyyymmdd, char out_iso[11]);

/* Format note ID as "YYYYMMDD-HHMMSS-xxxx" (lowercase hex suffix). */
void md_doc_format_id(int year, int month, int day,
                      int hour, int min, int sec,
                      uint16_t suffix, char out_id[21]);

#ifdef __cplusplus
}
#endif

#endif /* JOTILLA_MD_DOC_H */
