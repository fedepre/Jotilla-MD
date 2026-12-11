#ifndef JOTILLA_SEARCH_H
#define JOTILLA_SEARCH_H
#include <windows.h>
#include "tags.h"

#define SEARCH_CAP 512
#define SEARCH_TERMS 16

typedef struct SearchItem {
    int index;
    wchar_t path[1024];
    wchar_t tags[TAGS_CAP];
} SearchItem;

typedef struct SearchHit {
    int index;
    wchar_t *excerpt;
    int highlight;
    int highlight_length;
} SearchHit;

typedef struct SearchResult {
    SearchHit *hits;
    int count, capacity, unreadable;
    unsigned files_read;
    ULONGLONG bytes_read;
    const wchar_t *error;
} SearchResult;

typedef struct SearchWorker SearchWorker;

SearchWorker *search_create(HWND window, UINT message);
BOOL search_submit_filtered(SearchWorker *worker, const wchar_t *query, const wchar_t *tag,
                            const SearchItem *items, int count);
void search_cancel(SearchWorker *worker);
SearchResult *search_take(SearchWorker *worker);
void search_result_free(SearchResult *result);
void search_destroy(SearchWorker *worker);

#endif /* JOTILLA_SEARCH_H */
