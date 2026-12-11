/* Multi-folder Markdown Unicode search worker. */
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#include "search.h"
#include "tags.h"
#include "store.h"
#include "core/md_doc.h"
#include "core/md_format.h"

typedef struct FoldBuffer {
    wchar_t *normal, *folded;
    WORD *types;
    int normal_cap, folded_cap;
} FoldBuffer;

typedef struct SearchTerm {
    wchar_t *raw, *pattern;
    int *failure, length;
    BOOL tag, untagged;
} SearchTerm;

typedef struct Query {
    wchar_t text[SEARCH_CAP];
    SearchTerm terms[SEARCH_TERMS];
    int count;
} Query;

typedef struct SearchJob {
    wchar_t query[SEARCH_CAP];
    wchar_t tag[TAG_NAME_CAP];
    SearchItem *items;
    int count;
    LONG generation;
    SearchResult *result;
} SearchJob;

struct SearchWorker {
    HANDLE thread, wake;
    CRITICAL_SECTION lock;
    volatile LONG generation, stopping;
    SearchJob *pending;
    SearchResult *completed;
    HWND window;
    UINT message;
};

static void fold_free(FoldBuffer *buffer) {
    free(buffer->normal); free(buffer->folded); free(buffer->types);
}

static BOOL fold_reserve(FoldBuffer *buffer, int length) {
    if (length > buffer->folded_cap) {
        wchar_t *next = (wchar_t *)realloc(buffer->folded, (size_t)length * sizeof(wchar_t));
        WORD *types;
        if (!next) return FALSE;
        buffer->folded = next;
        types = (WORD *)realloc(buffer->types, (size_t)length * sizeof(WORD));
        if (!types) return FALSE;
        buffer->types = types;
        buffer->folded_cap = length;
    }
    return TRUE;
}

static int fold_text(FoldBuffer *buffer, const wchar_t *text, int length) {
    int normal, folded, i, count = 0;
    if (!length) return 0;
    for (i = 0; i < length && text[i] < 128; ++i) {}
    if (i == length) {
        if (!fold_reserve(buffer, length)) return -1;
        for (i = 0; i < length; ++i) {
            buffer->folded[i] = (text[i] >= L'a' && text[i] <= L'z') ? (wchar_t)(text[i] - (L'a' - L'A')) : text[i];
        }
        return length;
    }
    normal = NormalizeString(NormalizationD, text, length, NULL, 0);
    if (normal <= 0) return -1;
    if (normal > buffer->normal_cap) {
        wchar_t *next = (wchar_t *)realloc(buffer->normal, (size_t)normal * sizeof(wchar_t));
        if (!next) return -1;
        buffer->normal = next;
        buffer->normal_cap = normal;
    }
    normal = NormalizeString(NormalizationD, text, length, buffer->normal, buffer->normal_cap);
    if (normal <= 0) return -1;
    folded = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, buffer->normal, normal, NULL, 0, NULL, NULL, 0);
    if (!folded) return -1;
    if (!fold_reserve(buffer, folded)) return -1;
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, buffer->normal, normal,
                       buffer->folded, buffer->folded_cap, NULL, NULL, 0) ||
        !GetStringTypeW(CT_CTYPE3, buffer->folded, folded, buffer->types)) return -1;
    for (i = 0; i < folded; ++i) {
        if (!(buffer->types[i] & C3_NONSPACING)) buffer->folded[count++] = buffer->folded[i];
    }
    return count;
}

static void query_free(Query *query) {
    int i;
    for (i = 0; i < query->count; ++i) {
        free(query->terms[i].pattern); query->terms[i].pattern = NULL;
        free(query->terms[i].failure); query->terms[i].failure = NULL;
    }
}

static void build_failure(const wchar_t *pattern, int *failure, int length) {
    int i, prefix = 0;
    failure[0] = 0;
    for (i = 1; i < length; ++i) {
        while (prefix && pattern[i] != pattern[prefix]) prefix = failure[prefix - 1];
        if (pattern[i] == pattern[prefix]) ++prefix;
        failure[i] = prefix;
    }
}

static BOOL query_compile(Query *query, const wchar_t *text, FoldBuffer *buffer) {
    wchar_t *read, *write;
    memset(query, 0, sizeof(*query));
    wcscpy_s(query->text, SEARCH_CAP, text);
    read = write = query->text;
    while (*read) {
        SearchTerm *term;
        BOOL quoted = FALSE;
        int length;
        while (iswspace(*read)) ++read;
        if (!*read) break;
        if (query->count == SEARCH_TERMS) return FALSE;
        term = &query->terms[query->count++];
        if (read[0] == L'-' && read[1] == L'#' && (!read[2] || iswspace(read[2]))) {
            term->tag = term->untagged = TRUE;
            read += 2;
            continue;
        }
        term->tag = (*read == L'#');
        if (term->tag) ++read;
        term->raw = write;
        if (*read == L'"') { quoted = TRUE; ++read; }
        while (*read && (quoted ? *read != L'"' : !iswspace(*read))) *write++ = *read++;
        if (quoted) {
            if (*read != L'"') return FALSE;
            ++read;
        }
        while (iswspace(*read)) ++read;
        *write++ = 0;
        if (!*term->raw) return FALSE;
        if (term->tag) {
            wchar_t canonical[TAGS_CAP];
            if (!store_normalize_tags(term->raw, canonical) || !*canonical || wcschr(canonical, L';')) return FALSE;
            term->pattern = _wcsdup(canonical);
            if (!term->pattern) return FALSE;
            continue;
        }
        length = fold_text(buffer, term->raw, (int)wcslen(term->raw));
        if (length <= 0) return FALSE;
        term->length = length;
        term->pattern = (wchar_t *)malloc((size_t)length * sizeof(wchar_t));
        term->failure = (int *)malloc((size_t)length * sizeof(int));
        if (!term->pattern || !term->failure) return FALSE;
        memcpy(term->pattern, buffer->folded, (size_t)length * sizeof(wchar_t));
        build_failure(term->pattern, term->failure, length);
    }
    return TRUE;
}

static BOOL term_match(const SearchTerm *term, const wchar_t *text, int length) {
    int i, prefix = 0;
    for (i = 0; i < length; ++i) {
        while (prefix && text[i] != term->pattern[prefix]) prefix = term->failure[prefix - 1];
        if (text[i] == term->pattern[prefix]) ++prefix;
        if (prefix == term->length) return TRUE;
    }
    return FALSE;
}

static BOOL cancelled(SearchWorker *worker, LONG generation) {
    return InterlockedCompareExchange(&worker->generation, 0, 0) != generation;
}

static void build_excerpt(SearchHit *hit, const wchar_t *haystack, int total_len, const SearchTerm *term) {
    int matched = 0, pos;
    int start, end, out_len, prefix_dots, suffix_dots;
    wchar_t *buf;
    if (hit->excerpt) return;
    pos = FindNLSStringEx(LOCALE_NAME_INVARIANT,
                          FIND_FROMSTART | NORM_IGNORECASE | NORM_IGNORENONSPACE,
                          haystack, total_len, term->raw, -1, &matched, NULL, NULL, 0);
    if (pos < 0 || matched <= 0) return;
    start = pos > 60 ? pos - 60 : 0;
    if (start > 0 && haystack[start] >= 0xDC00 && haystack[start] <= 0xDFFF) ++start;
    end = min(total_len, pos + matched + 220);
    if (end < total_len && haystack[end - 1] >= 0xD800 && haystack[end - 1] <= 0xDBFF) --end;
    prefix_dots = start > 0 ? 1 : 0;
    suffix_dots = end < total_len ? 1 : 0;
    out_len = prefix_dots + (end - start) + suffix_dots;
    buf = (wchar_t *)calloc((size_t)out_len + 1, sizeof(wchar_t));
    if (!buf) return;
    if (prefix_dots) buf[0] = L'\x2026';
    wmemcpy(buf + prefix_dots, haystack + start, (size_t)(end - start));
    if (suffix_dots) buf[prefix_dots + (end - start)] = L'\x2026';
    hit->excerpt = buf;
    hit->highlight = prefix_dots + (pos - start);
    hit->highlight_length = matched;
}

/* -1 unreadable/invalid, 0 no match, 1 match */
static int match_md_file(SearchWorker *worker, const SearchJob *job, const Query *query,
                         const wchar_t *path, unsigned matched, FoldBuffer *buffer,
                         SearchHit *hit, SearchResult *result) {
    char *raw = NULL, *plain = NULL;
    size_t raw_len = 0, plain_len = 0;
    wchar_t *wtitle = NULL, *wbody = NULL, *haystack = NULL;
    size_t wtitle_len = 0, wbody_len = 0, total_len = 0;
    MdDoc doc;
    unsigned all = (1u << query->count) - 1u;
    int folded, i, ret = 0;

    if (cancelled(worker, job->generation)) return 0;
    if (!store_read_file(path, &raw, &raw_len, 64u * 1024u * 1024u)) return -1;
    ++result->files_read;
    result->bytes_read += raw_len;
    if (cancelled(worker, job->generation)) { free(raw); return 0; }

    if (raw_len > 0 && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, (int)raw_len, NULL, 0) <= 0) {
        free(raw);
        return -1;
    }
    if (md_doc_parse(raw, raw_len, &doc) != MD_OK) {
        free(raw);
        return -1;
    }
    free(raw);

    if (doc.title && doc.title[0]) {
        store_utf8_to_utf16(doc.title, strlen(doc.title), &wtitle, &wtitle_len);
    }
    if (md_format_to_plain(md_doc_body(&doc), doc.body_len, &plain, &plain_len) == MD_OK && plain) {
        store_utf8_to_utf16(plain, plain_len, &wbody, &wbody_len);
        free(plain);
    }
    md_doc_free(&doc);

    if (wtitle && wtitle_len && wbody && wbody_len) {
        total_len = wtitle_len + 1 + wbody_len;
        haystack = (wchar_t *)malloc((total_len + 1) * sizeof(wchar_t));
        if (haystack) {
            wmemcpy(haystack, wtitle, wtitle_len);
            haystack[wtitle_len] = L'\n';
            wmemcpy(haystack + wtitle_len + 1, wbody, wbody_len);
            haystack[total_len] = L'\0';
        }
    } else if (wtitle && wtitle_len) {
        haystack = wtitle; wtitle = NULL; total_len = wtitle_len;
    } else if (wbody && wbody_len) {
        haystack = wbody; wbody = NULL; total_len = wbody_len;
    }
    free(wtitle);
    free(wbody);
    if (!haystack || !total_len) {
        free(haystack);
        return 0;
    }

    folded = fold_text(buffer, haystack, (int)total_len);
    if (folded < 0) {
        free(haystack);
        return -1;
    }
    for (i = 0; i < query->count; ++i) {
        if (!(matched & (1u << i)) && term_match(&query->terms[i], buffer->folded, folded)) {
            matched |= 1u << i;
            if (!hit->excerpt) build_excerpt(hit, haystack, (int)total_len, &query->terms[i]);
        }
    }
    if (matched == all) ret = 1;
    else {
        free(hit->excerpt);
        hit->excerpt = NULL;
        hit->highlight = hit->highlight_length = 0;
    }
    free(haystack);
    return ret;
}

static SearchResult *run_search(SearchWorker *worker, SearchJob *job) {
    SearchResult *result = job->result;
    FoldBuffer buffer = {0};
    Query query;
    int i;
    job->result = NULL;
    if (!query_compile(&query, job->query, &buffer)) {
        result->error = L"Use up to 16 words or phrases; write a tag after #.";
        goto done;
    }
    if (job->count) {
        result->hits = (SearchHit *)calloc((size_t)job->count, sizeof(*result->hits));
        if (!result->hits) {
            result->error = L"Not enough memory to search.";
            goto done;
        }
        result->capacity = job->count;
    }
    for (i = 0; i < job->count && !cancelled(worker, job->generation); ++i) {
        const wchar_t *tags = job->items[i].tags;
        unsigned matched = 0, all = (1u << query.count) - 1u;
        SearchHit hit = {0};
        int term, folded, match = 0;
        BOOL excluded = FALSE;
        hit.index = job->items[i].index;

        if (*job->tag) {
            if (wcscmp(job->tag, L"-#") == 0) {
                if (*tags != 0) continue;
            } else if (!tags_contains(tags, job->tag)) {
                continue;
            }
        }
        for (term = 0; term < query.count; ++term) {
            if (query.terms[term].tag) {
                if (query.terms[term].untagged ? *tags != 0 : !tags_contains(tags, query.terms[term].pattern)) {
                    excluded = TRUE;
                    break;
                }
                matched |= 1u << term;
            }
        }
        if (excluded) continue;
        if (matched == all) {
            result->hits[result->count++] = hit;
            continue;
        }
        if (*tags) {
            folded = fold_text(&buffer, tags, (int)wcslen(tags));
            if (folded < 0) { result->error = L"Tags could not be searched."; break; }
            for (term = 0; term < query.count; ++term) {
                if (!(matched & (1u << term)) && term_match(&query.terms[term], buffer.folded, folded)) {
                    matched |= 1u << term;
                }
            }
        }
        if (matched == all) {
            match = 1;
        } else {
            match = match_md_file(worker, job, &query, job->items[i].path, matched, &buffer, &hit, result);
        }
        if (match > 0) result->hits[result->count++] = hit;
        else {
            free(hit.excerpt);
            if (match < 0) ++result->unreadable;
        }
    }
done:
    query_free(&query);
    fold_free(&buffer);
    return result;
}

static void job_free(SearchJob *job) {
    if (!job) return;
    search_result_free(job->result);
    free(job->items);
    free(job);
}

void search_result_free(SearchResult *result) {
    int i;
    if (!result) return;
    for (i = 0; i < result->count; ++i) {
        free(result->hits[i].excerpt);
        result->hits[i].excerpt = NULL;
    }
    free(result->hits);
    free(result);
}

static DWORD WINAPI search_thread(void *parameter) {
    SearchWorker *worker = (SearchWorker *)parameter;
    for (;;) {
        SearchJob *job;
        SearchResult *result;
        WaitForSingleObject(worker->wake, INFINITE);
        if (InterlockedCompareExchange(&worker->stopping, 0, 0)) break;
        EnterCriticalSection(&worker->lock);
        job = worker->pending;
        worker->pending = NULL;
        LeaveCriticalSection(&worker->lock);
        if (!job) continue;
        result = run_search(worker, job);
        EnterCriticalSection(&worker->lock);
        if (!cancelled(worker, job->generation)) {
            search_result_free(worker->completed);
            worker->completed = result;
            result = NULL;
            PostMessageW(worker->window, worker->message, 0, 0);
        }
        LeaveCriticalSection(&worker->lock);
        search_result_free(result);
        job_free(job);
    }
    return 0;
}

SearchWorker *search_create(HWND window, UINT message) {
    SearchWorker *worker = (SearchWorker *)calloc(1, sizeof(*worker));
    if (!worker) return NULL;
    worker->window = window;
    worker->message = message;
    InitializeCriticalSection(&worker->lock);
    worker->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (worker->wake) worker->thread = CreateThread(NULL, 0, search_thread, worker, 0, NULL);
    if (!worker->thread) { search_destroy(worker); return NULL; }
    return worker;
}

void search_cancel(SearchWorker *worker) {
    if (!worker) return;
    EnterCriticalSection(&worker->lock);
    InterlockedIncrement(&worker->generation);
    job_free(worker->pending); worker->pending = NULL;
    search_result_free(worker->completed); worker->completed = NULL;
    LeaveCriticalSection(&worker->lock);
}

BOOL search_submit_filtered(SearchWorker *worker, const wchar_t *query, const wchar_t *tag,
                            const SearchItem *items, int count) {
    SearchJob *job;
    if (!worker || !query || !tag || count < 0 || (count && !items) ||
        wcslen(query) >= SEARCH_CAP || wcslen(tag) >= TAG_NAME_CAP) return FALSE;
    job = (SearchJob *)calloc(1, sizeof(*job));
    if (!job) return FALSE;
    if (wcscpy_s(job->query, SEARCH_CAP, query) || wcscpy_s(job->tag, TAG_NAME_CAP, tag)) {
        free(job);
        return FALSE;
    }
    if (count) {
        job->items = (SearchItem *)malloc((size_t)count * sizeof(*items));
        if (!job->items) { free(job); return FALSE; }
        memcpy(job->items, items, (size_t)count * sizeof(*items));
    }
    job->result = (SearchResult *)calloc(1, sizeof(*job->result));
    if (!job->result) { job_free(job); return FALSE; }
    job->count = count;
    EnterCriticalSection(&worker->lock);
    job->generation = InterlockedIncrement(&worker->generation);
    job_free(worker->pending); worker->pending = job;
    search_result_free(worker->completed); worker->completed = NULL;
    LeaveCriticalSection(&worker->lock);
    SetEvent(worker->wake);
    return TRUE;
}

SearchResult *search_take(SearchWorker *worker) {
    SearchResult *result;
    EnterCriticalSection(&worker->lock);
    result = worker->completed;
    worker->completed = NULL;
    LeaveCriticalSection(&worker->lock);
    return result;
}

void search_destroy(SearchWorker *worker) {
    if (!worker) return;
    InterlockedExchange(&worker->stopping, TRUE);
    search_cancel(worker);
    if (worker->thread) {
        SetEvent(worker->wake);
        WaitForSingleObject(worker->thread, INFINITE);
        CloseHandle(worker->thread);
    }
    if (worker->wake) CloseHandle(worker->wake);
    job_free(worker->pending);
    search_result_free(worker->completed);
    DeleteCriticalSection(&worker->lock);
    free(worker);
}
