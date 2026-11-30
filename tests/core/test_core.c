#include "core/md_doc.h"
#include "core/md_format.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                        \
    } while (0)

#define CHECK_STR_EQ(a, b)                                                       \
    do {                                                                         \
        const char *_a = (a);                                                    \
        const char *_b = (b);                                                    \
        ++g_checks;                                                              \
        if (!_a || !_b || strcmp(_a, _b) != 0) {                                 \
            ++g_failures;                                                        \
            fprintf(stderr, "FAIL %s:%d: '%s' != '%s'\n",                        \
                    __FILE__, __LINE__, _a ? _a : "(null)", _b ? _b : "(null)"); \
        }                                                                        \
    } while (0)

static void test_spec_3_1_roundtrip(void) {
    const char *spec_doc =
        "---\n"
        "id: 20261126-104500-a1b2\n"
        "title: Piano rilascio Q4\n"
        "created: 2026-11-26T10:45:00Z\n"
        "updated: 2026-11-26T11:20:00Z\n"
        "date: 2026-11-26\n"
        "tags: [cliente-a, urgente]\n"
        "color: yellow\n"
        "---\n"
        "\n"
        "# Obiettivi settimana\n"
        "- [ ] Verificare build Windows\n"
        "- [x] Aggiornare documentazione\n"
        "\n"
        "Ricordare di **condividere il report** con *Marco*, <u>entro venerdì</u>, ~~senza allegati pesanti~~.\n";

    MdDoc doc;
    CHECK(md_doc_parse(spec_doc, strlen(spec_doc), &doc) == MD_OK);
    CHECK(doc.has_frontmatter == true);
    CHECK_STR_EQ(doc.id, "20261126-104500-a1b2");
    CHECK_STR_EQ(doc.title, "Piano rilascio Q4");
    CHECK_STR_EQ(doc.created, "2026-11-26T10:45:00Z");
    CHECK_STR_EQ(doc.updated, "2026-11-26T11:20:00Z");
    CHECK_STR_EQ(doc.date, "2026-11-26");
    CHECK_STR_EQ(doc.color, "yellow");
    CHECK(doc.tag_count == 2);
    CHECK_STR_EQ(doc.tags[0], "cliente-a");
    CHECK_STR_EQ(doc.tags[1], "urgente");
    CHECK(doc.extra_count == 0);

    char *out = NULL;
    size_t out_len = 0;
    CHECK(md_doc_serialize(&doc, &out, &out_len) == MD_OK);
    CHECK_STR_EQ(out, spec_doc);

    MdDoc doc2;
    CHECK(md_doc_parse(out, out_len, &doc2) == MD_OK);
    CHECK_STR_EQ(doc2.id, doc.id);
    CHECK_STR_EQ(doc2.title, doc.title);
    CHECK_STR_EQ(md_doc_body(&doc2), md_doc_body(&doc));

    free(out);
    md_doc_free(&doc2);
    md_doc_free(&doc);
}

static void test_yaml_scalars_tags_bom_crlf(void) {
    const char *raw =
        "\xEF\xBB\xBF"
        "---\r\n"
        "id: \"20261127-090000-00ff\"\r\n"
        "title: 'Note: caffè & it''s fine'\r\n"
        "date: 2024-02-29\r\n"
        "tags:\r\n"
        "  - #Cliente-A\r\n"
        "  - Urgente\r\n"
        "  - cliente-a\r\n"
        "  - \"tag con spazi\"\r\n"
        "color: pastel-0 # inline comment\r\n"
        "...\r\n"
        "\r\n"
        "Corpo con emoji 🚀 e accento è.\r\n";

    MdDoc doc;
    CHECK(md_doc_parse(raw, strlen(raw), &doc) == MD_OK);
    CHECK(doc.has_frontmatter == true);
    CHECK_STR_EQ(doc.id, "20261127-090000-00ff");
    CHECK_STR_EQ(doc.title, "Note: caffè & it's fine");
    CHECK_STR_EQ(doc.date, "2024-02-29");
    CHECK_STR_EQ(doc.color, "pastel-0");
    CHECK(doc.tag_count == 3);
    /* Preserves insertion order after normalization & deduplication. */
    CHECK_STR_EQ(doc.tags[0], "cliente-a");
    CHECK_STR_EQ(doc.tags[1], "urgente");
    CHECK_STR_EQ(doc.tags[2], "tag con spazi");
    CHECK(md_doc_has_tag(&doc, "  #CLIENTE-A "));
    CHECK(!md_doc_has_tag(&doc, "altro"));
    CHECK_STR_EQ(md_doc_body(&doc), "Corpo con emoji 🚀 e accento è.\n");

    char *ser = NULL;
    size_t ser_len = 0;
    CHECK(md_doc_serialize(&doc, &ser, &ser_len) == MD_OK);

    MdDoc doc2;
    CHECK(md_doc_parse(ser, ser_len, &doc2) == MD_OK);
    CHECK_STR_EQ(doc2.title, "Note: caffè & it's fine");
    CHECK(doc2.tag_count == 3);
    CHECK_STR_EQ(doc2.tags[0], "cliente-a");
    CHECK_STR_EQ(doc2.tags[1], "urgente");
    CHECK_STR_EQ(doc2.tags[2], "tag con spazi");
    CHECK_STR_EQ(md_doc_body(&doc2), "Corpo con emoji 🚀 e accento è.\n");

    /* Quoted escapes and special scalars (booleans, hashes, colons). */
    CHECK(md_doc_set_title(&doc2, "true") == MD_OK);
    char *ser2 = NULL;
    CHECK(md_doc_serialize(&doc2, &ser2, NULL) == MD_OK);
    CHECK(strstr(ser2, "title: \"true\"\n") != NULL);

    MdDoc doc3;
    CHECK(md_doc_parse(ser2, strlen(ser2), &doc3) == MD_OK);
    CHECK_STR_EQ(doc3.title, "true");

    free(ser2);
    free(ser);
    md_doc_free(&doc3);
    md_doc_free(&doc2);
    md_doc_free(&doc);
}

static void test_extra_yaml_preservation(void) {
    const char *raw =
        "---\n"
        "id: 20261126-104500-a1b2\n"
        "title: AI Task\n"
        "agent_owner: claude-code\n"
        "priority: 1\n"
        "labels: [ai, generated]\n"
        "nested_meta:\n"
        "  repo: jotilla-fork\n"
        "  checks:\n"
        "    - lint\n"
        "    - unit\n"
        "notes_block: |\n"
        "  line one\n"
        "  line two\n"
        "tags: [ai]\n"
        "---\n"
        "\n"
        "Body\n";

    MdDoc doc;
    CHECK(md_doc_parse(raw, strlen(raw), &doc) == MD_OK);
    CHECK(doc.has_frontmatter == true);
    CHECK(doc.extra_count == 5);
    CHECK_STR_EQ(md_doc_get_extra(&doc, "agent_owner"), "agent_owner: claude-code");
    CHECK_STR_EQ(md_doc_get_extra(&doc, "priority"), "priority: 1");
    CHECK_STR_EQ(md_doc_get_extra(&doc, "labels"), "labels: [ai, generated]");
    CHECK_STR_EQ(md_doc_get_extra(&doc, "nested_meta"),
                 "nested_meta:\n  repo: jotilla-fork\n  checks:\n    - lint\n    - unit");
    CHECK_STR_EQ(md_doc_get_extra(&doc, "notes_block"),
                 "notes_block: |\n  line one\n  line two");
    CHECK(md_doc_get_extra(&doc, "missing") == NULL);

    /* Modify standard fields and re-serialize: extras must survive verbatim & in order. */
    CHECK(md_doc_set_color(&doc, "blue") == MD_OK);
    CHECK(md_doc_add_tag(&doc, "review") == MD_OK);
    CHECK(md_doc_set_body(&doc, "Updated body\n", 13) == MD_OK);

    char *out = NULL;
    size_t out_len = 0;
    CHECK(md_doc_serialize(&doc, &out, &out_len) == MD_OK);

    MdDoc doc2;
    CHECK(md_doc_parse(out, out_len, &doc2) == MD_OK);
    CHECK_STR_EQ(doc2.color, "blue");
    CHECK(doc2.tag_count == 2);
    CHECK_STR_EQ(doc2.tags[0], "ai");
    CHECK_STR_EQ(doc2.tags[1], "review");
    CHECK(doc2.extra_count == 5);
    CHECK_STR_EQ(doc2.extras[0].key, "agent_owner");
    CHECK_STR_EQ(doc2.extras[3].key, "nested_meta");
    CHECK_STR_EQ(md_doc_get_extra(&doc2, "nested_meta"),
                 "nested_meta:\n  repo: jotilla-fork\n  checks:\n    - lint\n    - unit");
    CHECK_STR_EQ(md_doc_get_extra(&doc2, "notes_block"),
                 "notes_block: |\n  line one\n  line two");

    free(out);
    md_doc_free(&doc2);
    md_doc_free(&doc);
}

static void test_external_md_and_title_derivation(void) {
    /* 1. External markdown starting with H1 (with inline markup), no frontmatter. */
    const char *ext =
        "\n"
        "# **Piano** *Q4* <u>Urgente</u>\n"
        "- [ ] Task 1\n";
    MdDoc doc;
    CHECK(md_doc_parse(ext, strlen(ext), &doc) == MD_OK);
    CHECK(doc.has_frontmatter == false);
    CHECK(doc.title == NULL);
    CHECK(!md_doc_body_is_blank(&doc));

    char *title = NULL;
    CHECK(md_doc_derive_title(&doc, "/Users/mario/Clienti/note-01.md", &title) == MD_OK);
    CHECK_STR_EQ(title, "Piano Q4 Urgente");
    free(title);

    /* Adding metadata on save emits frontmatter + body. */
    CHECK(md_doc_set_id(&doc, "20261127-150000-abcd") == MD_OK);
    CHECK(md_doc_add_tag(&doc, "cliente-a") == MD_OK);
    char *saved = NULL;
    CHECK(md_doc_serialize(&doc, &saved, NULL) == MD_OK);
    MdDoc reloaded;
    CHECK(md_doc_parse(saved, strlen(saved), &reloaded) == MD_OK);
    CHECK(reloaded.has_frontmatter == true);
    CHECK_STR_EQ(reloaded.id, "20261127-150000-abcd");
    CHECK(reloaded.tag_count == 1);
    CHECK_STR_EQ(reloaded.tags[0], "cliente-a");
    free(saved);
    md_doc_free(&reloaded);
    md_doc_free(&doc);

    /* 2. Horizontal rule "---" in external markdown must NOT be mistaken for YAML frontmatter. */
    const char *hr_doc =
        "---\n"
        "Questo non è YAML ma un paragrafo normale\n"
        "---\n";
    CHECK(md_doc_parse(hr_doc, strlen(hr_doc), &doc) == MD_OK);
    CHECK(doc.has_frontmatter == false);
    CHECK_STR_EQ(md_doc_body(&doc), hr_doc);

    /* Filename fallback for Unix & Windows paths when no frontmatter title or H1. */
    CHECK(md_doc_derive_title(&doc, "C:\\Users\\Mario\\Docs\\verbale-riunione.MD", &title) == MD_OK);
    CHECK_STR_EQ(title, "verbale-riunione");
    free(title);

    CHECK(md_doc_derive_title(&doc, NULL, &title) == MD_OK);
    CHECK_STR_EQ(title, "");
    free(title);

    /* Frontmatter title takes precedence over H1 & filename. */
    CHECK(md_doc_set_title(&doc, "  Titolo Esplicito  ") == MD_OK);
    CHECK(md_doc_set_body(&doc, "# Altro H1\n", 11) == MD_OK);
    CHECK(md_doc_derive_title(&doc, "file.md", &title) == MD_OK);
    CHECK_STR_EQ(title, "Titolo Esplicito");
    free(title);
    md_doc_free(&doc);

    /* Unclosed "---" at top is also treated as plain body. */
    const char *unclosed = "---\nid: 1\nbody without close\n";
    CHECK(md_doc_parse(unclosed, strlen(unclosed), &doc) == MD_OK);
    CHECK(doc.has_frontmatter == false);
    CHECK_STR_EQ(md_doc_body(&doc), unclosed);
    md_doc_free(&doc);
}

static void test_date_and_id_helpers(void) {
    unsigned ymd = 0;
    CHECK(md_doc_date_to_ymd("2026-11-27", &ymd) && ymd == 20261127u);
    CHECK(md_doc_date_to_ymd("2024-02-29", &ymd) && ymd == 20240229u);
    CHECK(!md_doc_date_to_ymd("2025-02-29", &ymd));
    CHECK(!md_doc_date_to_ymd("2026-13-01", &ymd));
    CHECK(!md_doc_date_to_ymd("2026/11/27", &ymd));
    CHECK(!md_doc_date_to_ymd("2026-1-7", &ymd));
    CHECK(!md_doc_date_to_ymd(NULL, &ymd));

    char iso[11];
    CHECK(md_doc_ymd_to_date(20261127u, iso));
    CHECK_STR_EQ(iso, "2026-11-27");
    CHECK(!md_doc_ymd_to_date(20250229u, iso));
    CHECK(!md_doc_ymd_to_date(0u, iso));

    char id[21];
    md_doc_format_id(2026, 11, 27, 9, 5, 3, 0x0a1b, id);
    CHECK_STR_EQ(id, "20261127-090503-0a1b");
}

static void test_format_blocks_and_inline(void) {
    const char *md =
        "# Obiettivi settimana\n"
        "## Sottotitolo\n"
        "### Sezione\n"
        "- [ ] Verificare build Windows\n"
        "  - [X] Aggiornare documentazione\n"
        "Ricordare di **condividere il report** con *Marco*, <u>entro venerdì</u>, ~~senza allegati pesanti~~.\n";

    MdBlockList blocks;
    CHECK(md_format_parse(md, strlen(md), &blocks) == MD_OK);
    CHECK(blocks.count == 6);

    CHECK(blocks.items[0].type == MD_BLOCK_H1);
    CHECK(blocks.items[0].span_count == 1);
    CHECK_STR_EQ(blocks.items[0].spans[0].text, "Obiettivi settimana");
    CHECK(blocks.items[0].spans[0].style == MD_STYLE_NONE);

    CHECK(blocks.items[1].type == MD_BLOCK_H2);
    CHECK(blocks.items[2].type == MD_BLOCK_H3);

    CHECK(blocks.items[3].type == MD_BLOCK_CHECKBOX_UNCHECKED);
    CHECK(blocks.items[3].indent == 0);
    CHECK_STR_EQ(blocks.items[3].spans[0].text, "Verificare build Windows");

    CHECK(blocks.items[4].type == MD_BLOCK_CHECKBOX_CHECKED);
    CHECK(blocks.items[4].indent == 2);
    CHECK_STR_EQ(blocks.items[4].spans[0].text, "Aggiornare documentazione");

    const MdBlock *p = &blocks.items[5];
    CHECK(p->type == MD_BLOCK_PARAGRAPH);
    CHECK(p->span_count == 9);
    CHECK_STR_EQ(p->spans[0].text, "Ricordare di ");
    CHECK(p->spans[0].style == MD_STYLE_NONE);
    CHECK_STR_EQ(p->spans[1].text, "condividere il report");
    CHECK(p->spans[1].style == MD_STYLE_BOLD);
    CHECK_STR_EQ(p->spans[3].text, "Marco");
    CHECK(p->spans[3].style == MD_STYLE_ITALIC);
    CHECK_STR_EQ(p->spans[5].text, "entro venerdì");
    CHECK(p->spans[5].style == MD_STYLE_UNDERLINE);
    CHECK_STR_EQ(p->spans[7].text, "senza allegati pesanti");
    CHECK(p->spans[7].style == MD_STYLE_STRIKE);
    CHECK_STR_EQ(p->spans[8].text, ".");

    char *ser = NULL;
    size_t ser_len = 0;
    CHECK(md_format_serialize(&blocks, &ser, &ser_len) == MD_OK);
    const char *expected_ser =
        "# Obiettivi settimana\n"
        "## Sottotitolo\n"
        "### Sezione\n"
        "- [ ] Verificare build Windows\n"
        "  - [x] Aggiornare documentazione\n"
        "Ricordare di **condividere il report** con *Marco*, <u>entro venerdì</u>, ~~senza allegati pesanti~~.\n";
    CHECK_STR_EQ(ser, expected_ser);

    char *plain = NULL;
    CHECK(md_format_to_plain(md, strlen(md), &plain, NULL) == MD_OK);
    CHECK_STR_EQ(plain,
                 "Obiettivi settimana\n"
                 "Sottotitolo\n"
                 "Sezione\n"
                 "Verificare build Windows\n"
                 "  Aggiornare documentazione\n"
                 "Ricordare di condividere il report con Marco, entro venerdì, senza allegati pesanti.");

    free(plain);
    free(ser);
    md_blocks_free(&blocks);
}

static void test_format_nested_and_edge_cases(void) {
    /* Nested styles */
    const char *nested =
        "***tutto***\n"
        "**grassetto *anche corsivo***\n"
        "**<u>grassetto sott</u>**\n"
        "~~*barrato corsivo*~~\n"
        "<U>maiuscolo</U>\n";

    MdBlockList blocks;
    CHECK(md_format_parse(nested, strlen(nested), &blocks) == MD_OK);
    CHECK(blocks.count == 5);

    CHECK(blocks.items[0].span_count == 1);
    CHECK_STR_EQ(blocks.items[0].spans[0].text, "tutto");
    CHECK(blocks.items[0].spans[0].style == (MD_STYLE_BOLD | MD_STYLE_ITALIC));

    CHECK(blocks.items[1].span_count == 2);
    CHECK_STR_EQ(blocks.items[1].spans[0].text, "grassetto ");
    CHECK(blocks.items[1].spans[0].style == MD_STYLE_BOLD);
    CHECK_STR_EQ(blocks.items[1].spans[1].text, "anche corsivo");
    CHECK(blocks.items[1].spans[1].style == (MD_STYLE_BOLD | MD_STYLE_ITALIC));

    CHECK(blocks.items[2].span_count == 1);
    CHECK_STR_EQ(blocks.items[2].spans[0].text, "grassetto sott");
    CHECK(blocks.items[2].spans[0].style == (MD_STYLE_BOLD | MD_STYLE_UNDERLINE));

    CHECK(blocks.items[3].span_count == 1);
    CHECK_STR_EQ(blocks.items[3].spans[0].text, "barrato corsivo");
    CHECK(blocks.items[3].spans[0].style == (MD_STYLE_STRIKE | MD_STYLE_ITALIC));

    CHECK(blocks.items[4].span_count == 1);
    CHECK_STR_EQ(blocks.items[4].spans[0].text, "maiuscolo");
    CHECK(blocks.items[4].spans[0].style == MD_STYLE_UNDERLINE);

    /* Round-trip stability: serialize -> parse -> serialize must be identical. */
    char *s1 = NULL, *s2 = NULL;
    CHECK(md_format_serialize(&blocks, &s1, NULL) == MD_OK);
    MdBlockList blocks2;
    CHECK(md_format_parse(s1, strlen(s1), &blocks2) == MD_OK);
    CHECK(md_format_serialize(&blocks2, &s2, NULL) == MD_OK);
    CHECK_STR_EQ(s1, s2);
    free(s1);
    free(s2);
    md_blocks_free(&blocks2);
    md_blocks_free(&blocks);

    /* Literal edge cases that must NOT be misinterpreted. */
    const char *literals =
        "2 * 3 * 4 = 24\n"
        "snake_case_name\n"
        "#tag senza spazio\n"
        "#### h4 resta paragrafo\n"
        "*non chiuso e **ok**\n"
        "<u></u> e ****\n";
    CHECK(md_format_parse(literals, strlen(literals), &blocks) == MD_OK);
    CHECK(blocks.count == 6);
    for (size_t i = 0; i < 4; ++i) {
        CHECK(blocks.items[i].type == MD_BLOCK_PARAGRAPH);
        CHECK(blocks.items[i].span_count == 1);
        CHECK(blocks.items[i].spans[0].style == MD_STYLE_NONE);
    }
    CHECK_STR_EQ(blocks.items[0].spans[0].text, "2 * 3 * 4 = 24");
    CHECK_STR_EQ(blocks.items[1].spans[0].text, "snake_case_name");
    CHECK_STR_EQ(blocks.items[2].spans[0].text, "#tag senza spazio");
    CHECK_STR_EQ(blocks.items[3].spans[0].text, "#### h4 resta paragrafo");

    CHECK(blocks.items[4].span_count == 2);
    CHECK_STR_EQ(blocks.items[4].spans[0].text, "*non chiuso e ");
    CHECK(blocks.items[4].spans[0].style == MD_STYLE_NONE);
    CHECK_STR_EQ(blocks.items[4].spans[1].text, "ok");
    CHECK(blocks.items[4].spans[1].style == MD_STYLE_BOLD);

    CHECK(blocks.items[5].span_count == 1);
    CHECK_STR_EQ(blocks.items[5].spans[0].text, "<u></u> e ****");
    CHECK(blocks.items[5].spans[0].style == MD_STYLE_NONE);
    md_blocks_free(&blocks);
}

static void test_checkbox_toggle_and_empty_inputs(void) {
    const char *md =
        "# Lista\n"
        "- [ ] Uno\n"
        "  - [X] Due\n"
        "Paragrafo\n";

    char *t1 = NULL;
    CHECK(md_format_toggle_checkbox(md, strlen(md), 1, &t1, NULL) == MD_OK);
    CHECK_STR_EQ(t1,
                 "# Lista\n"
                 "- [x] Uno\n"
                 "  - [X] Due\n"
                 "Paragrafo\n");

    char *t2 = NULL;
    CHECK(md_format_toggle_checkbox(t1, strlen(t1), 2, &t2, NULL) == MD_OK);
    CHECK_STR_EQ(t2,
                 "# Lista\n"
                 "- [x] Uno\n"
                 "  - [ ] Due\n"
                 "Paragrafo\n");

    char *bad = NULL;
    CHECK(md_format_toggle_checkbox(md, strlen(md), 0, &bad, NULL) == MD_ERR_INVALID);
    CHECK(md_format_toggle_checkbox(md, strlen(md), 3, &bad, NULL) == MD_ERR_INVALID);
    CHECK(md_format_toggle_checkbox(md, strlen(md), 99, &bad, NULL) == MD_ERR_INVALID);
    CHECK(md_format_toggle_checkbox("", 0, 0, &bad, NULL) == MD_ERR_INVALID);
    free(t1);
    free(t2);

    /* Empty / boundary inputs */
    MdDoc empty_doc;
    CHECK(md_doc_parse("", 0, &empty_doc) == MD_OK);
    CHECK(!empty_doc.has_frontmatter);
    CHECK(md_doc_body_is_blank(&empty_doc));
    CHECK_STR_EQ(md_doc_body(&empty_doc), "");
    char *empty_ser = NULL;
    CHECK(md_doc_serialize(&empty_doc, &empty_ser, NULL) == MD_OK);
    CHECK_STR_EQ(empty_ser, "---\n---\n");
    free(empty_ser);
    md_doc_free(&empty_doc);

    MdBlockList empty_blocks;
    CHECK(md_format_parse("", 0, &empty_blocks) == MD_OK);
    CHECK(empty_blocks.count == 0);
    md_blocks_free(&empty_blocks);
}

static void test_set_extra_yaml(void) {
    MdDoc doc;
    md_doc_init(&doc);
    CHECK(md_doc_set_id(&doc, "20261127-120000-abcd") == MD_OK);
    CHECK(md_doc_set_extra(NULL, "a", "a: 1") == MD_ERR_INVALID);
    CHECK(md_doc_set_extra(&doc, NULL, "a: 1") == MD_ERR_INVALID);
    CHECK(md_doc_set_extra(&doc, "", "a: 1") == MD_ERR_INVALID);
    CHECK(md_doc_set_extra(&doc, "a", NULL) == MD_ERR_INVALID);

    CHECK(md_doc_set_extra(&doc, "priority", "priority: high") == MD_OK);
    CHECK(md_doc_set_extra(&doc, "meta", "meta:\n  owner: mario\n  stage: 2") == MD_OK);
    CHECK(md_doc_set_extra(&doc, "priority", "priority: urgent") == MD_OK);
    CHECK(doc.extra_count == 2);
    CHECK_STR_EQ(md_doc_get_extra(&doc, "priority"), "priority: urgent");
    CHECK_STR_EQ(md_doc_get_extra(&doc, "meta"), "meta:\n  owner: mario\n  stage: 2");

    char *ser = NULL;
    CHECK(md_doc_serialize(&doc, &ser, NULL) == MD_OK);
    MdDoc reparsed;
    CHECK(md_doc_parse(ser, strlen(ser), &reparsed) == MD_OK);
    CHECK(reparsed.extra_count == 2);
    CHECK_STR_EQ(md_doc_get_extra(&reparsed, "priority"), "priority: urgent");
    CHECK_STR_EQ(md_doc_get_extra(&reparsed, "meta"), "meta:\n  owner: mario\n  stage: 2");

    free(ser);
    md_doc_free(&reparsed);
    md_doc_free(&doc);
}

static void test_format_interleaved_styles(void) {
    /* User regression: underline + italic wrapping partial bold segments */
    const char *user_line =
        "- [ ] *<u>**in nomi dei file che genera hanno la data e va bene, possiamo** inserisce **anche il titolo della nota?**</u>*\n";
    MdBlockList blocks;
    CHECK(md_format_parse(user_line, strlen(user_line), &blocks) == MD_OK);
    CHECK(blocks.count == 1);
    CHECK(blocks.items[0].type == MD_BLOCK_CHECKBOX_UNCHECKED);
    CHECK(blocks.items[0].span_count == 3);
    CHECK_STR_EQ(blocks.items[0].spans[0].text, "in nomi dei file che genera hanno la data e va bene, possiamo");
    CHECK(blocks.items[0].spans[0].style == (MD_STYLE_BOLD | MD_STYLE_ITALIC | MD_STYLE_UNDERLINE));
    CHECK_STR_EQ(blocks.items[0].spans[1].text, " inserisce ");
    CHECK(blocks.items[0].spans[1].style == (MD_STYLE_ITALIC | MD_STYLE_UNDERLINE));
    CHECK_STR_EQ(blocks.items[0].spans[2].text, "anche il titolo della nota?");
    CHECK(blocks.items[0].spans[2].style == (MD_STYLE_BOLD | MD_STYLE_ITALIC | MD_STYLE_UNDERLINE));

    char *ser = NULL;
    CHECK(md_format_serialize(&blocks, &ser, NULL) == MD_OK);
    MdBlockList rt1;
    CHECK(md_format_parse(ser, strlen(ser), &rt1) == MD_OK);
    char *ser2 = NULL;
    CHECK(md_format_serialize(&rt1, &ser2, NULL) == MD_OK);
    CHECK_STR_EQ(ser, ser2);
    CHECK(rt1.count == 1 && rt1.items[0].span_count == 3);
    CHECK_STR_EQ(rt1.items[0].spans[0].text, "in nomi dei file che genera hanno la data e va bene, possiamo");
    CHECK_STR_EQ(rt1.items[0].spans[1].text, " inserisce ");
    CHECK_STR_EQ(rt1.items[0].spans[2].text, "anche il titolo della nota?");
    free(ser);
    free(ser2);
    md_blocks_free(&rt1);
    md_blocks_free(&blocks);

    /* Interleaved & intraword combinations must round-trip cleanly without literal tags/stars. */
    const char *cases[] = {
        "*<u>**?foo**</u>*\n",
        "*<u>**foo**bar**baz**</u>*\n",
        "**<u>*foo*bar*baz*</u>**\n",
        "***foo**bar**baz***\n",
        "***Nor***m~~<u>ale</u>~~\n",
        "a~~**b**~~c\n",
        "*<u>~~**foo**~~</u>*\n",
        "**a*b***m\n",
        "*a**b***m\n"
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        MdBlockList b1, b2;
        char *s1 = NULL, *s2 = NULL;
        CHECK(md_format_parse(cases[i], strlen(cases[i]), &b1) == MD_OK);
        CHECK(b1.count == 1);
        for (size_t si = 0; si < b1.items[0].span_count; ++si) {
            CHECK(strstr(b1.items[0].spans[si].text, "<u>") == NULL);
            CHECK(strstr(b1.items[0].spans[si].text, "</u>") == NULL);
            CHECK(strchr(b1.items[0].spans[si].text, '*') == NULL);
            CHECK(strstr(b1.items[0].spans[si].text, "~~") == NULL);
        }
        CHECK(md_format_serialize(&b1, &s1, NULL) == MD_OK);
        CHECK(md_format_parse(s1, strlen(s1), &b2) == MD_OK);
        CHECK(md_format_serialize(&b2, &s2, NULL) == MD_OK);
        CHECK_STR_EQ(s1, s2);
        free(s1);
        free(s2);
        md_blocks_free(&b2);
        md_blocks_free(&b1);
    }
}

int main(void) {
    test_spec_3_1_roundtrip();
    test_yaml_scalars_tags_bom_crlf();
    test_extra_yaml_preservation();
    test_external_md_and_title_derivation();
    test_date_and_id_helpers();
    test_format_blocks_and_inline();
    test_format_nested_and_edge_cases();
    test_format_interleaved_styles();
    test_checkbox_toggle_and_empty_inputs();
    test_set_extra_yaml();

    printf("core tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
