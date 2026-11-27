#ifndef JOTILLA_MD_FORMAT_H
#define JOTILLA_MD_FORMAT_H

#include "md_doc.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MdBlockType {
    MD_BLOCK_PARAGRAPH = 0,
    MD_BLOCK_H1,
    MD_BLOCK_H2,
    MD_BLOCK_H3,
    MD_BLOCK_CHECKBOX_UNCHECKED,
    MD_BLOCK_CHECKBOX_CHECKED
} MdBlockType;

enum {
    MD_STYLE_NONE      = 0,
    MD_STYLE_BOLD      = (1u << 0),
    MD_STYLE_ITALIC    = (1u << 1),
    MD_STYLE_STRIKE    = (1u << 2),
    MD_STYLE_UNDERLINE = (1u << 3)
};

typedef struct MdSpan {
    char *text;
    size_t len;
    uint8_t style;
} MdSpan;

typedef struct MdBlock {
    MdBlockType type;
    uint8_t indent;
    MdSpan *spans;
    size_t span_count;
    size_t span_cap;
} MdBlock;

typedef struct MdBlockList {
    MdBlock *items;
    size_t count;
    size_t cap;
} MdBlockList;

void md_blocks_init(MdBlockList *list);
void md_blocks_free(MdBlockList *list);
MdResult md_blocks_append(MdBlockList *list, MdBlockType type, uint8_t indent, MdBlock **out_block);
MdResult md_block_append_span(MdBlock *block, const char *text, size_t len, uint8_t style);

/* Parse normalized or raw Markdown into structured blocks + inline spans. */
MdResult md_format_parse(const char *markdown, size_t len, MdBlockList *out_blocks);

/* Serialize structured blocks back to normalized LF Markdown. Caller frees *out_buf. */
MdResult md_format_serialize(const MdBlockList *blocks, char **out_buf, size_t *out_len);

/* Strip formatting markers to plain text (preserving line structure and checklist text).
   Caller frees *out_buf. */
MdResult md_format_to_plain(const char *markdown, size_t len, char **out_buf, size_t *out_len);

/* Toggle a checkbox on 0-based line_index (- [ ] <-> - [x]).
   Returns MD_ERR_INVALID if line_index is out of range or not a checkbox line.
   Caller frees *out_buf. */
MdResult md_format_toggle_checkbox(const char *markdown, size_t len, size_t line_index,
                                   char **out_buf, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* JOTILLA_MD_FORMAT_H */
