#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#include "store.h"
#include "colors.h"
#include "date.h"

#define MAX_NOTE_BYTES (64u * 1024u * 1024u)
static const char *DEFAULT_REL_INBOX = CFG_DEFAULT_INBOX_REL;
static const char *PASTEL_NAMES[6] = {"yellow", "blue", "green", "pink", "purple", "orange"};

/* --------------------------------------------------------------------------
 * UTF-8 / UTF-16 & Filesystem Helpers
 * -------------------------------------------------------------------------- */

_Success_(return != FALSE)
BOOL store_utf16_to_utf8(_In_opt_z_ const wchar_t *src,
                         _Outptr_result_nullonfailure_ char **out_utf8,
                         _Out_opt_ size_t *out_len) {
    int src_len, needed;
    char *buf;
    if (!out_utf8) return FALSE;
    *out_utf8 = NULL;
    if (out_len) *out_len = 0;
    if (!src || !*src) {
        buf = (char *)calloc(1, 1);
        if (!buf) return FALSE;
        *out_utf8 = buf;
        return TRUE;
    }
    src_len = (int)wcslen(src);
    needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, src, src_len, NULL, 0, NULL, NULL);
    if (needed <= 0) return FALSE;
    buf = (char *)malloc((size_t)needed + 1);
    if (!buf) return FALSE;
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, src, src_len, buf, needed, NULL, NULL) != needed) {
        free(buf);
        return FALSE;
    }
    buf[needed] = '\0';
    *out_utf8 = buf;
    if (out_len) *out_len = (size_t)needed;
    return TRUE;
}

_Success_(return != FALSE)
BOOL store_utf8_to_utf16(_In_reads_opt_(len) const char *src, size_t len,
                         _Outptr_result_nullonfailure_ wchar_t **out_wide,
                         _Out_opt_ size_t *out_len) {
    int needed;
    wchar_t *buf;
    if (!out_wide) return FALSE;
    *out_wide = NULL;
    if (out_len) *out_len = 0;
    if (!src || !len) {
        buf = (wchar_t *)calloc(1, sizeof(wchar_t));
        if (!buf) return FALSE;
        *out_wide = buf;
        return TRUE;
    }
    if (len > (size_t)INT_MAX) return FALSE;
    needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, (int)len, NULL, 0);
    if (needed <= 0) return FALSE;
    buf = (wchar_t *)malloc(((size_t)needed + 1) * sizeof(wchar_t));
    if (!buf) return FALSE;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, (int)len, buf, needed) != needed) {
        free(buf);
        return FALSE;
    }
    buf[needed] = L'\0';
    *out_wide = buf;
    if (out_len) *out_len = (size_t)needed;
    return TRUE;
}

static BOOL utf8_to_wide_buf(const char *src, wchar_t *dst, size_t dst_cap) {
    int n;
    if (!dst || !dst_cap) return FALSE;
    dst[0] = L'\0';
    if (!src || !*src) return TRUE;
    n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, -1, dst, (int)dst_cap);
    return n > 0;
}

BOOL store_ensure_dir(const wchar_t *dir) {
    wchar_t buf[STORE_PATH_CAP];
    size_t len, i;
    DWORD attr;
    if (!dir || !*dir) return FALSE;
    if (wcscpy_s(buf, STORE_PATH_CAP, dir)) return FALSE;
    len = wcslen(buf);
    while (len > 3 && (buf[len - 1] == L'\\' || buf[len - 1] == L'/')) buf[--len] = L'\0';
    attr = GetFileAttributesW(buf);
    if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;

    for (i = 0; i < len; ++i) {
        if (buf[i] == L'/') buf[i] = L'\\';
    }
    i = 0;
    if (len >= 2 && buf[0] == L'\\' && buf[1] == L'\\') {
        /* Skip \\server\share */
        int slashes = 0;
        for (i = 2; i < len; ++i) {
            if (buf[i] == L'\\') {
                ++slashes;
                if (slashes == 2) break;
            }
        }
    } else if (len >= 3 && buf[1] == L':' && buf[2] == L'\\') {
        i = 3;
    }
    for (; i <= len; ++i) {
        if (buf[i] == L'\\' || buf[i] == L'\0') {
            wchar_t saved = buf[i];
            buf[i] = L'\0';
            if (buf[0]) {
                attr = GetFileAttributesW(buf);
                if (attr == INVALID_FILE_ATTRIBUTES) {
                    if (!CreateDirectoryW(buf, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return FALSE;
                } else if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                    return FALSE;
                }
            }
            buf[i] = saved;
        }
    }
    return TRUE;
}

BOOL store_read_file(const wchar_t *path, char **out_buf, size_t *out_len, size_t max_bytes) {
    HANDLE file = INVALID_HANDLE_VALUE;
    LARGE_INTEGER size;
    DWORD read = 0, err = ERROR_SUCCESS;
    char *buf;
    BOOL ok;
    int attempt;
    if (!out_buf || !out_len) return FALSE;
    *out_buf = NULL;
    *out_len = 0;
    for (attempt = 0; attempt < 3; ++attempt) {
        file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) break;
        err = GetLastError();
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION) return FALSE;
        Sleep(15);
    }
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || (unsigned long long)size.QuadPart > max_bytes) {
        CloseHandle(file);
        SetLastError(ERROR_FILE_TOO_LARGE);
        return FALSE;
    }
    buf = (char *)malloc((size_t)size.QuadPart + 1);
    if (!buf) {
        CloseHandle(file);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    ok = TRUE;
    if (size.QuadPart > 0) {
        ok = ReadFile(file, buf, (DWORD)size.QuadPart, &read, NULL) && read == (DWORD)size.QuadPart;
    }
    CloseHandle(file);
    if (!ok) {
        free(buf);
        return FALSE;
    }
    buf[read] = '\0';
    *out_buf = buf;
    *out_len = (size_t)read;
    return TRUE;
}

BOOL store_write_atomic(const wchar_t *path, const void *data, size_t len) {
    static volatile LONG tmp_seq = 0;
    wchar_t parent[STORE_PATH_CAP], tmp_path[STORE_PATH_CAP];
    const wchar_t *slash;
    HANDLE file;
    DWORD written = 0, err = ERROR_SUCCESS;
    BOOL ok;
    int attempt;
    if (!path || !*path || len > (size_t)MAXDWORD) return FALSE;
    slash = wcsrchr(path, L'\\');
    if (!slash) slash = wcsrchr(path, L'/');
    if (slash) {
        size_t plen = (size_t)(slash - path);
        if (plen >= STORE_PATH_CAP) return FALSE;
        wmemcpy(parent, path, plen);
        parent[plen] = L'\0';
        if (!store_ensure_dir(parent)) return FALSE;
        if (swprintf_s(tmp_path, STORE_PATH_CAP, L"%s\\.jotilla-tmp-%lu-%ld.tmp",
                       parent, GetCurrentProcessId(), InterlockedIncrement(&tmp_seq)) < 0) return FALSE;
    } else {
        if (swprintf_s(tmp_path, STORE_PATH_CAP, L".jotilla-tmp-%lu-%ld.tmp",
                       GetCurrentProcessId(), InterlockedIncrement(&tmp_seq)) < 0) return FALSE;
    }
    file = CreateFileW(tmp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    ok = TRUE;
    if (len > 0) {
        ok = WriteFile(file, data, (DWORD)len, &written, NULL) && written == (DWORD)len;
    }
    if (ok) ok = FlushFileBuffers(file);
    err = GetLastError();
    if (!CloseHandle(file)) { ok = FALSE; err = GetLastError(); }
    if (ok) {
        ok = FALSE;
        for (attempt = 0; attempt < 3; ++attempt) {
            if (MoveFileExW(tmp_path, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                ok = TRUE;
                break;
            }
            err = GetLastError();
            if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED) break;
            Sleep(15);
        }
    }
    if (!ok) {
        DeleteFileW(tmp_path);
        SetLastError(err);
    }
    return ok;
}

static BOOL canonical_dir_win(const wchar_t *input, wchar_t out[STORE_PATH_CAP]) {
    wchar_t full[STORE_PATH_CAP];
    char *u8 = NULL, *norm = NULL;
    DWORD n;
    if (!input || !*input) return FALSE;
    n = GetFullPathNameW(input, STORE_PATH_CAP, full, NULL);
    if (!n || n >= STORE_PATH_CAP - 32) return FALSE;
    if (!store_utf16_to_utf8(full, &u8, NULL)) return FALSE;
    if (cfg_path_normalize(u8, CFG_SEP_WINDOWS, &norm) != CFG_OK || !norm) {
        free(u8);
        free(norm);
        return FALSE;
    }
    free(u8);
    if (!utf8_to_wide_buf(norm, out, STORE_PATH_CAP)) {
        free(norm);
        return FALSE;
    }
    free(norm);
    return TRUE;
}

static void make_folder_key(const wchar_t *dir, wchar_t out[STORE_PATH_CAP]) {
    wchar_t norm[STORE_PATH_CAP];
    size_t i;
    if (!canonical_dir_win(dir, norm)) {
        wcscpy_s(norm, STORE_PATH_CAP, dir ? dir : L"");
    }
    if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, norm, -1, out, STORE_PATH_CAP, NULL, NULL, 0) <= 0) {
        wcscpy_s(out, STORE_PATH_CAP, norm);
        for (i = 0; out[i]; ++i) out[i] = (wchar_t)towlower(out[i]);
    }
}

static const wchar_t *path_basename(const wchar_t *path) {
    const wchar_t *s1 = wcsrchr(path, L'\\');
    const wchar_t *s2 = wcsrchr(path, L'/');
    const wchar_t *s = s1 > s2 ? s1 : s2;
    return s && s[1] ? s + 1 : path;
}

static BOOL is_regular_file_win(const wchar_t *path) {
    DWORD attr = GetFileAttributesW(path);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static BOOL parent_dir_win(const wchar_t *canon_dir, wchar_t out_parent[STORE_PATH_CAP]) {
    const wchar_t *s1, *s2, *s;
    size_t len, plen;
    if (!canon_dir || !*canon_dir) return FALSE;
    len = wcslen(canon_dir);
    /* Already at drive root ("C:\") or POSIX root ("/") */
    if (len <= 3 && ((len == 3 && canon_dir[1] == L':' && canon_dir[2] == L'\\') ||
                     (len == 1 && (canon_dir[0] == L'\\' || canon_dir[0] == L'/')))) {
        return FALSE;
    }
    s1 = wcsrchr(canon_dir, L'\\');
    s2 = wcsrchr(canon_dir, L'/');
    s = s1 > s2 ? s1 : s2;
    if (!s || s == canon_dir) return FALSE;
    /* Preserve trailing backslash on drive root ("C:\") or UNC share check */
    if (s == canon_dir + 2 && canon_dir[1] == L':') {
        plen = 3;
    } else if (canon_dir[0] == L'\\' && canon_dir[1] == L'\\') {
        /* Reject climbing above \\server\share */
        const wchar_t *p = canon_dir + 2;
        int slashes = 0;
        while (p < s) {
            if (*p == L'\\') ++slashes;
            ++p;
        }
        if (slashes < 1) return FALSE;
        plen = (size_t)(s - canon_dir);
    } else {
        plen = (size_t)(s - canon_dir);
    }
    if (plen == 0 || plen >= STORE_PATH_CAP) return FALSE;
    wmemcpy(out_parent, canon_dir, plen);
    out_parent[plen] = L'\0';
    return TRUE;
}

static BOOL is_cloud_folder_name(const wchar_t *name) {
    return _wcsicmp(name, L"Jotilla-MD") == 0 || _wcsicmp(name, L"Jotilla") == 0;
}

static BOOL resolve_routes_path_for_sync_root(const char *sync_root_u8, wchar_t out_routes[STORE_PATH_CAP]) {
    char *primary_u8 = NULL, *legacy_u8 = NULL;
    wchar_t primary_w[STORE_PATH_CAP], legacy_w[STORE_PATH_CAP];
    if (!sync_root_u8 || !sync_root_u8[0]) return FALSE;
    if (cfg_routes_file_path(sync_root_u8, CFG_SEP_WINDOWS, &primary_u8) != CFG_OK || !primary_u8) {
        free(primary_u8);
        return FALSE;
    }
    if (!utf8_to_wide_buf(primary_u8, primary_w, STORE_PATH_CAP)) {
        free(primary_u8);
        return FALSE;
    }
    free(primary_u8);
    if (is_regular_file_win(primary_w)) {
        wcscpy_s(out_routes, STORE_PATH_CAP, primary_w);
        return TRUE;
    }
    if (cfg_legacy_routes_file_path(sync_root_u8, CFG_SEP_WINDOWS, &legacy_u8) == CFG_OK && legacy_u8) {
        if (utf8_to_wide_buf(legacy_u8, legacy_w, STORE_PATH_CAP) && is_regular_file_win(legacy_w)) {
            free(legacy_u8);
            wcscpy_s(out_routes, STORE_PATH_CAP, legacy_w);
            return TRUE;
        }
    }
    free(legacy_u8);
    wcscpy_s(out_routes, STORE_PATH_CAP, primary_w);
    return TRUE;
}

static void resolve_effective_sync_root(const wchar_t *picked_canon, wchar_t out_root[STORE_PATH_CAP]) {
    typedef struct RootProbe {
        wchar_t probe[STORE_PATH_CAP];
        wchar_t p1[STORE_PATH_CAP];
        wchar_t p2[STORE_PATH_CAP];
    } RootProbe;
    RootProbe *rp;
    const wchar_t *base;
    const wchar_t *sep;
    DWORD attr;

    wcscpy_s(out_root, STORE_PATH_CAP, picked_canon);
    rp = (RootProbe *)calloc(1, sizeof(*rp));
    if (!rp) return;

    sep = picked_canon[wcslen(picked_canon) - 1] == L'\\' ? L"" : L"\\";
    if ((swprintf_s(rp->probe, STORE_PATH_CAP, L"%s%sJotilla-MD\\routes.json", picked_canon, sep) >= 0 &&
         is_regular_file_win(rp->probe)) ||
        (swprintf_s(rp->probe, STORE_PATH_CAP, L"%s%sJotilla\\routes.json", picked_canon, sep) >= 0 &&
         is_regular_file_win(rp->probe))) {
        free(rp);
        return;
    }

    base = path_basename(picked_canon);
    if (is_cloud_folder_name(base) &&
        swprintf_s(rp->probe, STORE_PATH_CAP, L"%s\\routes.json", picked_canon) >= 0 &&
        is_regular_file_win(rp->probe) &&
        parent_dir_win(picked_canon, rp->p1)) {
        attr = GetFileAttributesW(rp->p1);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            wcscpy_s(out_root, STORE_PATH_CAP, rp->p1);
            free(rp);
            return;
        }
    }

    if (parent_dir_win(picked_canon, rp->p1)) {
        attr = GetFileAttributesW(rp->p1);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) &&
            is_cloud_folder_name(path_basename(rp->p1)) &&
            swprintf_s(rp->probe, STORE_PATH_CAP, L"%s\\routes.json", rp->p1) >= 0 &&
            is_regular_file_win(rp->probe) &&
            parent_dir_win(rp->p1, rp->p2)) {
            attr = GetFileAttributesW(rp->p2);
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
                wcscpy_s(out_root, STORE_PATH_CAP, rp->p2);
            }
        }
    }
    free(rp);
}

/* --------------------------------------------------------------------------
 * SHA-256, File Version & Self-Write Tracking Helpers
 * -------------------------------------------------------------------------- */

#define SHA_ROTR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_transform(uint32_t state[8], const unsigned char block[64]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t w[64], a, b, c, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (i = 16; i < 64; ++i) {
        uint32_t s0 = SHA_ROTR(w[i - 15], 7) ^ SHA_ROTR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = SHA_ROTR(w[i - 2], 17) ^ SHA_ROTR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = state[0]; b = state[1]; c = state[2]; d = state[3];
    e = state[4]; f = state[5]; g = state[6]; h = state[7];
    for (i = 0; i < 64; ++i) {
        uint32_t S1 = SHA_ROTR(e, 6) ^ SHA_ROTR(e, 11) ^ SHA_ROTR(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + k[i] + w[i];
        uint32_t S0 = SHA_ROTR(a, 2) ^ SHA_ROTR(a, 13) ^ SHA_ROTR(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

void store_sha256(const void *data, size_t len, unsigned char out_hash[32]) {
    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    const unsigned char *bytes = (const unsigned char *)data;
    unsigned char buf[64];
    uint64_t bit_len = (uint64_t)len * 8u;
    size_t i;

    while (len >= 64) {
        sha256_transform(state, bytes);
        bytes += 64;
        len -= 64;
    }
    memset(buf, 0, sizeof(buf));
    if (len > 0 && bytes) memcpy(buf, bytes, len);
    buf[len] = 0x80u;
    if (len >= 56) {
        sha256_transform(state, buf);
        memset(buf, 0, sizeof(buf));
    }
    for (i = 0; i < 8; ++i) {
        buf[56 + i] = (unsigned char)((bit_len >> (56 - i * 8)) & 0xFFu);
    }
    sha256_transform(state, buf);
    for (i = 0; i < 8; ++i) {
        out_hash[i * 4] = (unsigned char)((state[i] >> 24) & 0xFFu);
        out_hash[i * 4 + 1] = (unsigned char)((state[i] >> 16) & 0xFFu);
        out_hash[i * 4 + 2] = (unsigned char)((state[i] >> 8) & 0xFFu);
        out_hash[i * 4 + 3] = (unsigned char)(state[i] & 0xFFu);
    }
}

static void file_version_stat(const wchar_t *path, StoreFileVersion *out) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    memset(out, 0, sizeof(*out));
    if (!path || !*path) return;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) return;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return;
    out->exists = TRUE;
    out->size_high = fad.nFileSizeHigh;
    out->size_low = fad.nFileSizeLow;
    out->mtime = fad.ftLastWriteTime;
    out->ctime = fad.ftCreationTime;
}

static BOOL file_version_equal(const StoreFileVersion *a, const StoreFileVersion *b) {
    if (!a->exists && !b->exists) return TRUE;
    if (a->exists != b->exists) return FALSE;
    return a->size_high == b->size_high &&
           a->size_low == b->size_low &&
           a->mtime.dwLowDateTime == b->mtime.dwLowDateTime &&
           a->mtime.dwHighDateTime == b->mtime.dwHighDateTime &&
           a->ctime.dwLowDateTime == b->ctime.dwLowDateTime &&
           a->ctime.dwHighDateTime == b->ctime.dwHighDateTime;
}

static void make_path_key(const wchar_t *path, wchar_t out[STORE_PATH_CAP]) {
    make_folder_key(path, out);
}

static StoreTrackEntry *track_find(Store *store, const wchar_t *id) {
    size_t i;
    if (!store || !id) return NULL;
    for (i = 0; i < store->tracked_count; ++i) {
        if (wcscmp(store->tracked[i].id, id) == 0) return &store->tracked[i];
    }
    return NULL;
}

static StoreTrackEntry *track_upsert(Store *store, const wchar_t *id,
                                     const StoreFileVersion *ver,
                                     const unsigned char hash[32], BOOL has_hash) {
    StoreTrackEntry *e = track_find(store, id);
    if (!e) {
        if (store->tracked_count == store->tracked_cap) {
            size_t next = store->tracked_cap ? store->tracked_cap * 2 : 32;
            StoreTrackEntry *g = (StoreTrackEntry *)realloc(store->tracked, next * sizeof(*g));
            if (!g) return NULL;
            store->tracked = g;
            store->tracked_cap = next;
        }
        e = &store->tracked[store->tracked_count++];
        memset(e, 0, sizeof(*e));
        wcscpy_s(e->id, STORE_ID_CAP, id);
    }
    if (ver) e->version = *ver;
    if (has_hash && hash) {
        memcpy(e->hash, hash, 32);
        e->has_hash = TRUE;
    } else if (!has_hash) {
        memset(e->hash, 0, 32);
        e->has_hash = FALSE;
    }
    return e;
}

static void track_remove(Store *store, const wchar_t *id) {
    size_t i;
    if (!store || !id) return;
    for (i = 0; i < store->tracked_count; ++i) {
        if (wcscmp(store->tracked[i].id, id) == 0) {
            if (i + 1 < store->tracked_count) {
                memmove(&store->tracked[i], &store->tracked[i + 1],
                        (store->tracked_count - i - 1) * sizeof(StoreTrackEntry));
            }
            --store->tracked_count;
            return;
        }
    }
}

static void self_delete_prune(Store *store) {
    ULONGLONG now = GetTickCount64();
    size_t i = 0;
    while (i < store->self_delete_count) {
        if (now - store->self_deletes[i].tick_ms > 3000u) {
            if (i + 1 < store->self_delete_count) {
                memmove(&store->self_deletes[i], &store->self_deletes[i + 1],
                        (store->self_delete_count - i - 1) * sizeof(StoreSelfDelete));
            }
            --store->self_delete_count;
        } else {
            ++i;
        }
    }
}

static void self_delete_add(Store *store, const wchar_t *path) {
    wchar_t key[STORE_PATH_CAP];
    size_t i;
    ULONGLONG now = GetTickCount64();
    if (!store || !path || !*path) return;
    make_path_key(path, key);
    for (i = 0; i < store->self_delete_count; ++i) {
        if (wcscmp(store->self_deletes[i].path_key, key) == 0) {
            store->self_deletes[i].tick_ms = now;
            return;
        }
    }
    if (store->self_delete_count == store->self_delete_cap) {
        size_t next = store->self_delete_cap ? store->self_delete_cap * 2 : 16;
        StoreSelfDelete *g = (StoreSelfDelete *)realloc(store->self_deletes, next * sizeof(*g));
        if (!g) return;
        store->self_deletes = g;
        store->self_delete_cap = next;
    }
    wcscpy_s(store->self_deletes[store->self_delete_count].path_key, STORE_PATH_CAP, key);
    store->self_deletes[store->self_delete_count].tick_ms = now;
    ++store->self_delete_count;
}

static void self_delete_remove(Store *store, const wchar_t *path) {
    wchar_t key[STORE_PATH_CAP];
    size_t i;
    if (!store || !path || !*path) return;
    make_path_key(path, key);
    for (i = 0; i < store->self_delete_count; ++i) {
        if (wcscmp(store->self_deletes[i].path_key, key) == 0) {
            if (i + 1 < store->self_delete_count) {
                memmove(&store->self_deletes[i], &store->self_deletes[i + 1],
                        (store->self_delete_count - i - 1) * sizeof(StoreSelfDelete));
            }
            --store->self_delete_count;
            return;
        }
    }
}

/* --------------------------------------------------------------------------
 * Color, Timestamp, ID & Tag Helpers
 * -------------------------------------------------------------------------- */

void store_color_name(int palette, int color, char out[32]) {
    if (palette < 0 || palette >= PALETTE_COUNT) palette = 0;
    if (color < 0 || color >= PALETTE_SIZES[palette]) color = 0;
    if (palette == 0 && color < 6) {
        strcpy_s(out, 32, PASTEL_NAMES[color]);
    } else {
        sprintf_s(out, 32, "%d:%d", palette, color);
    }
}

BOOL store_parse_color(const char *name, int *out_palette, int *out_color) {
    char buf[64];
    size_t i = 0, len;
    const char *p, *colon;
    if (!name) return FALSE;
    p = name;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    len = strlen(p);
    while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t' || p[len - 1] == '\r' || p[len - 1] == '\n')) --len;
    if (!len || len >= sizeof(buf)) return FALSE;
    for (i = 0; i < len; ++i) {
        char c = p[i];
        buf[i] = (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
    }
    buf[len] = '\0';
    for (i = 0; i < 6; ++i) {
        if (strcmp(buf, PASTEL_NAMES[i]) == 0) {
            if (out_palette) *out_palette = 0;
            if (out_color) *out_color = (int)i;
            return TRUE;
        }
    }
    colon = strchr(buf, ':');
    if (colon && colon > buf && colon[1]) {
        char *end1 = NULL, *end2 = NULL;
        long pal = strtol(buf, &end1, 10);
        long col = strtol(colon + 1, &end2, 10);
        if (end1 == colon && end2 && *end2 == '\0' &&
            pal >= 0 && pal < PALETTE_COUNT && col >= 0 && col < PALETTE_SIZES[pal]) {
            if (out_palette) *out_palette = (int)pal;
            if (out_color) *out_color = (int)col;
            return TRUE;
        }
    }
    return FALSE;
}

void store_format_utc_now(char out_iso[32], unsigned *out_ymd) {
    SYSTEMTIME st;
    GetSystemTime(&st);
    sprintf_s(out_iso, 32, "%04u-%02u-%02uT%02u:%02u:%02uZ",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    if (out_ymd) *out_ymd = st.wYear * 10000u + st.wMonth * 100u + st.wDay;
}

void store_generate_id(wchar_t out_id[STORE_ID_CAP], char out_iso[32], unsigned *out_ymd) {
    static volatile LONG counter = 0;
    SYSTEMTIME st;
    LARGE_INTEGER qpc;
    uint16_t suffix;
    char id_buf[21];
    GetSystemTime(&st);
    QueryPerformanceCounter(&qpc);
    suffix = (uint16_t)((qpc.LowPart ^ (DWORD)qpc.HighPart ^ GetCurrentProcessId() ^ (DWORD)InterlockedIncrement(&counter) * 2654435761u) & 0xFFFFu);
    md_doc_format_id(st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, suffix, id_buf);
    utf8_to_wide_buf(id_buf, out_id, STORE_ID_CAP);
    if (out_iso) {
        sprintf_s(out_iso, 32, "%04u-%02u-%02uT%02u:%02u:%02uZ",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    }
    if (out_ymd) *out_ymd = st.wYear * 10000u + st.wMonth * 100u + st.wDay;
}

/* Preserve order (unlike legacy Windows tags_normalize which sorted alphabetically)
   so the first mapped tag always drives tag-based routing, matching macOS. */
BOOL store_normalize_tags(const wchar_t *input, wchar_t output[TAGS_CAP]) {
    wchar_t names[TAGS_MAX][TAG_NAME_CAP], raw[TAG_NAME_CAP], normal[TAG_NAME_CAP];
    int count = 0, i, length;
    size_t used = 0;
    output[0] = L'\0';
    if (!input) return TRUE;
    while (*input) {
        const wchar_t *end = input + wcscspn(input, L";");
        const wchar_t *next = end + (*end == L';');
        while (input < end && iswspace(*input)) ++input;
        if (input < end && *input == L'#') {
            ++input;
            while (input < end && iswspace(*input)) ++input;
        }
        while (end > input && iswspace(end[-1])) --end;
        length = (int)(end - input);
        if (length) {
            BOOL ascii = TRUE;
            if (length >= TAG_NAME_CAP) return FALSE;
            for (i = 0; i < length; ++i) {
                if (input[i] < L' ' || input[i] == L'"' || input[i] == L'#') return FALSE;
                if (input[i] >= 128) ascii = FALSE;
            }
            if (ascii) {
                for (i = 0; i < length; ++i) {
                    normal[i] = (input[i] >= L'A' && input[i] <= L'Z') ? (wchar_t)(input[i] + (L'a' - L'A')) : input[i];
                }
                normal[length] = L'\0';
            } else {
                wcsncpy_s(raw, TAG_NAME_CAP, input, (size_t)length);
                if (NormalizeString(NormalizationC, raw, -1, normal, TAG_NAME_CAP) <= 0 ||
                    !LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, normal, -1,
                                   raw, TAG_NAME_CAP, NULL, NULL, 0)) return FALSE;
                wcscpy_s(normal, TAG_NAME_CAP, raw);
            }
            for (i = 0; i < count; ++i) {
                if (CompareStringOrdinal(names[i], -1, normal, -1, TRUE) == CSTR_EQUAL) break;
            }
            if (i < count) { input = next; continue; }
            if (count == TAGS_MAX) return FALSE;
            wcscpy_s(names[count], TAG_NAME_CAP, normal);
            ++count;
        }
        input = next;
    }
    for (i = 0; i < count; ++i) {
        size_t size = wcslen(names[i]);
        if (used + size + 2 > TAGS_CAP) return FALSE;
        if (used) output[used++] = L';';
        wmemcpy(output + used, names[i], size);
        used += size;
    }
    output[used] = L'\0';
    return TRUE;
}

/* --------------------------------------------------------------------------
 * Managed Filename & Collision Helpers (matching macOS Store.m)
 * -------------------------------------------------------------------------- */

static BOOL is_jotilla_id(const wchar_t *id) {
    size_t i;
    if (!id || wcslen(id) != 20) return FALSE;
    if (id[8] != L'-' || id[15] != L'-') return FALSE;
    for (i = 0; i < 20; ++i) {
        wchar_t c = id[i];
        if (i == 8 || i == 15) continue;
        if (i < 15) {
            if (c < L'0' || c > L'9') return FALSE;
        } else {
            BOOL hex = (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
            if (!hex) return FALSE;
        }
    }
    return TRUE;
}

static BOOL date_prefix_for_record(const StoreRecord *rec, wchar_t out[10]) {
    if (is_jotilla_id(rec->id)) {
        wmemcpy(out, rec->id, 8);
        out[8] = L'\0';
        return TRUE;
    }
    if (rec->created_day && date_valid(rec->created_day)) {
        swprintf_s(out, 10, L"%08u", rec->created_day);
        return TRUE;
    }
    return FALSE;
}

static BOOL is_managed_filename(const StoreRecord *rec, BOOL is_new_file) {
    wchar_t id_md[STORE_NAME_CAP], id_dash[STORE_NAME_CAP], dp[10], dp_prefix[16];
    if (!is_jotilla_id(rec->id)) return FALSE;
    if (is_new_file || !rec->filename[0]) return TRUE;
    swprintf_s(id_md, STORE_NAME_CAP, L"%s.md", rec->id);
    if (_wcsicmp(rec->filename, id_md) == 0) return TRUE;
    swprintf_s(id_dash, STORE_NAME_CAP, L"%s-", rec->id);
    if (_wcsnicmp(rec->filename, id_dash, wcslen(id_dash)) == 0) return TRUE;
    if (date_prefix_for_record(rec, dp)) {
        swprintf_s(dp_prefix, 16, L"%s - ", dp);
        if (_wcsnicmp(rec->filename, dp_prefix, wcslen(dp_prefix)) == 0) return TRUE;
    }
    return FALSE;
}

static BOOL sanitize_title_component(const wchar_t *raw_title, wchar_t out[128]) {
    wchar_t norm[256], tmp[256];
    int norm_len;
    size_t i, used = 0, start = 0, end;
    wchar_t last = 0;
    out[0] = L'\0';
    if (!raw_title || !*raw_title) return FALSE;
    norm_len = NormalizeString(NormalizationC, raw_title, -1, norm, 256);
    if (norm_len <= 0) {
        wcsncpy_s(norm, 256, raw_title, 255);
    }
    for (i = 0; norm[i] && used < 250; ++i) {
        wchar_t c = norm[i], mapped = c;
        if (c == L'\r' || c == L'\n' || c == L'\t' || iswspace(c)) {
            mapped = L' ';
        } else if (c < 0x20 || c == 0x7F ||
                   c == L'<' || c == L'>' || c == L':' || c == L'"' ||
                   c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*') {
            mapped = L'-';
        }
        if ((mapped == L' ' || mapped == L'-') && mapped == last) continue;
        tmp[used++] = mapped;
        last = mapped;
    }
    tmp[used] = L'\0';
    end = used;
    while (start < end && (tmp[start] == L' ' || tmp[start] == L'.' || tmp[start] == L'-' || tmp[start] == L'\t')) ++start;
    while (end > start && (tmp[end - 1] == L' ' || tmp[end - 1] == L'.' || tmp[end - 1] == L'-' || tmp[end - 1] == L'\t')) --end;
    if (end - start >= 3 && _wcsnicmp(tmp + end - 3, L".md", 3) == 0) {
        end -= 3;
        while (end > start && (tmp[end - 1] == L' ' || tmp[end - 1] == L'.' || tmp[end - 1] == L'-' || tmp[end - 1] == L'\t')) --end;
    }
    if (end - start > 80) {
        end = start + 80;
        if (end > start && tmp[end - 1] >= 0xD800 && tmp[end - 1] <= 0xDBFF) --end;
        while (end > start && (tmp[end - 1] == L' ' || tmp[end - 1] == L'.' || tmp[end - 1] == L'-' || tmp[end - 1] == L'\t')) --end;
    }
    if (end <= start) return FALSE;
    wmemcpy(out, tmp + start, end - start);
    out[end - start] = L'\0';
    return TRUE;
}

static void desired_managed_filename(const StoreRecord *rec, const wchar_t *derived_title, wchar_t out[STORE_NAME_CAP]) {
    wchar_t clean[128], dp[10];
    if (sanitize_title_component(derived_title, clean) && date_prefix_for_record(rec, dp)) {
        swprintf_s(out, STORE_NAME_CAP, L"%s - %s.md", dp, clean);
    } else {
        swprintf_s(out, STORE_NAME_CAP, L"%s.md", rec->id);
    }
}

typedef struct WinCollisionCtx {
    const wchar_t *dir;
    const wchar_t *self_filename; /* NULL if relocating/new */
} WinCollisionCtx;

static bool win_file_exists_excluding_self(const char *filename, void *ctx) {
    WinCollisionCtx *c = (WinCollisionCtx *)ctx;
    wchar_t wname[STORE_NAME_CAP], full[STORE_PATH_CAP];
    if (!filename || !*filename) return false;
    if (!utf8_to_wide_buf(filename, wname, STORE_NAME_CAP)) return true;
    if (c->self_filename && _wcsicmp(wname, c->self_filename) == 0) return false;
    if (swprintf_s(full, STORE_PATH_CAP, L"%s\\%s", c->dir, wname) < 0) return true;
    return GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES;
}

/* --------------------------------------------------------------------------
 * Record Memory Management
 * -------------------------------------------------------------------------- */

void store_record_free_fields(StoreRecord *rec) {
    size_t i;
    if (!rec) return;
    free(rec->title); rec->title = NULL;
    free(rec->display_title); rec->display_title = NULL;
    free(rec->tags); rec->tags = NULL;
    for (i = 0; i < rec->yaml_extra_count; ++i) {
        free(rec->yaml_extras[i].key); rec->yaml_extras[i].key = NULL;
        free(rec->yaml_extras[i].raw_block); rec->yaml_extras[i].raw_block = NULL;
    }
    free(rec->yaml_extras);
    rec->yaml_extras = NULL;
    rec->yaml_extra_count = 0;
}

BOOL store_record_copy(StoreRecord *dst, const StoreRecord *src) {
    size_t i;
    memset(dst, 0, sizeof(*dst));
    wcscpy_s(dst->id, STORE_ID_CAP, src->id);
    wcscpy_s(dst->filename, STORE_NAME_CAP, src->filename);
    wcscpy_s(dst->dir, STORE_PATH_CAP, src->dir);
    wcscpy_s(dst->folder_key, STORE_PATH_CAP, src->folder_key);
    dst->route_origin = src->route_origin;
    wcscpy_s(dst->route_tag, TAG_NAME_CAP, src->route_tag);
    strcpy_s(dst->created_iso, sizeof(dst->created_iso), src->created_iso);
    strcpy_s(dst->updated_iso, sizeof(dst->updated_iso), src->updated_iso);
    dst->created_day = src->created_day;
    dst->calendar_date = src->calendar_date;
    dst->palette = src->palette;
    dst->color = src->color;
    dst->persisted = src->persisted;
    dst->has_frontmatter = src->has_frontmatter;
    dst->revision = src->revision;

    if (src->title && !(dst->title = _wcsdup(src->title))) goto fail;
    if (src->display_title && !(dst->display_title = _wcsdup(src->display_title))) goto fail;
    if (src->tags && !(dst->tags = _wcsdup(src->tags))) goto fail;
    if (src->yaml_extra_count) {
        dst->yaml_extras = (MdYamlExtra *)calloc(src->yaml_extra_count, sizeof(MdYamlExtra));
        if (!dst->yaml_extras) goto fail;
        for (i = 0; i < src->yaml_extra_count; ++i) {
            dst->yaml_extras[i].key = _strdup(src->yaml_extras[i].key);
            dst->yaml_extras[i].raw_block = _strdup(src->yaml_extras[i].raw_block);
            if (!dst->yaml_extras[i].key || !dst->yaml_extras[i].raw_block) {
                dst->yaml_extra_count = i + 1;
                goto fail;
            }
            dst->yaml_extra_count = i + 1;
        }
    }
    return TRUE;
fail:
    store_record_free_fields(dst);
    return FALSE;
}

BOOL store_record_init_new(const Store *store, StoreRecord *rec, int palette, int color) {
    memset(rec, 0, sizeof(*rec));
    store_generate_id(rec->id, rec->created_iso, &rec->created_day);
    swprintf_s(rec->filename, STORE_NAME_CAP, L"%s.md", rec->id);
    wcscpy_s(rec->dir, STORE_PATH_CAP, store->active_dir);
    make_folder_key(rec->dir, rec->folder_key);
    rec->route_origin = CFG_ORIGIN_DEFAULT;
    rec->palette = (palette >= 0 && palette < PALETTE_COUNT) ? palette : 0;
    rec->color = (color >= 0 && color < PALETTE_SIZES[rec->palette]) ? color : 0;
    rec->persisted = FALSE;
    rec->has_frontmatter = FALSE;
    return TRUE;
}

BOOL store_record_path(const Store *store, const StoreRecord *rec, wchar_t out_path[STORE_PATH_CAP]) {
    const wchar_t *dir = rec->dir[0] ? rec->dir : store->active_dir;
    if (!dir || !*dir) return FALSE;
    if (rec->filename[0]) {
        return swprintf_s(out_path, STORE_PATH_CAP, L"%s\\%s", dir, rec->filename) >= 0;
    }
    return swprintf_s(out_path, STORE_PATH_CAP, L"%s\\%s.md", dir, rec->id) >= 0;
}

/* --------------------------------------------------------------------------
 * Populate Record from MdDoc
 * -------------------------------------------------------------------------- */

static unsigned resolve_created_day(const MdDoc *doc, const wchar_t *id, const FILETIME *ft_creation) {
    unsigned ymd = 0;
    if (doc && doc->created && strlen(doc->created) >= 10) {
        char prefix[11];
        memcpy(prefix, doc->created, 10);
        prefix[10] = '\0';
        if (md_doc_date_to_ymd(prefix, &ymd) && date_valid(ymd)) return ymd;
    }
    if (id && wcslen(id) >= 8) {
        unsigned y = 0, m = 0, d = 0;
        if (swscanf_s(id, L"%4u%2u%2u", &y, &m, &d) == 3) {
            ymd = y * 10000u + m * 100u + d;
            if (date_valid(ymd)) return ymd;
        }
    }
    if (ft_creation) {
        FILETIME local;
        SYSTEMTIME st;
        if (FileTimeToLocalFileTime(ft_creation, &local) && FileTimeToSystemTime(&local, &st)) {
            ymd = st.wYear * 10000u + st.wMonth * 100u + st.wDay;
            if (date_valid(ymd)) return ymd;
        }
    }
    return 0;
}

static BOOL populate_record_from_doc(StoreRecord *rec, const MdDoc *doc,
                                     const wchar_t *filename_hint, const wchar_t *inferred_tag) {
    char *fn_u8 = NULL, *derived_u8 = NULL;
    wchar_t *w;
    size_t i;

    rec->has_frontmatter = doc->has_frontmatter ? TRUE : FALSE;

    free(rec->title); rec->title = NULL;
    if (doc->title && doc->title[0]) {
        if (!store_utf8_to_utf16(doc->title, strlen(doc->title), &rec->title, NULL)) return FALSE;
    }

    free(rec->display_title); rec->display_title = NULL;
    if (!doc->has_frontmatter && filename_hint && *filename_hint) {
        store_utf16_to_utf8(filename_hint, &fn_u8, NULL);
    }
    if (md_doc_derive_title(doc, fn_u8, &derived_u8) == MD_OK && derived_u8) {
        if (derived_u8[0]) store_utf8_to_utf16(derived_u8, strlen(derived_u8), &rec->display_title, NULL);
        free(derived_u8);
    } else if (rec->title) {
        rec->display_title = _wcsdup(rec->title);
    }
    free(fn_u8);

    rec->created_iso[0] = '\0';
    if (doc->created) strcpy_s(rec->created_iso, sizeof(rec->created_iso), doc->created);
    rec->updated_iso[0] = '\0';
    if (doc->updated) strcpy_s(rec->updated_iso, sizeof(rec->updated_iso), doc->updated);

    rec->calendar_date = 0;
    if (doc->date) {
        unsigned ymd = 0;
        if (md_doc_date_to_ymd(doc->date, &ymd) && date_valid(ymd)) rec->calendar_date = ymd;
    }

    free(rec->tags); rec->tags = NULL;
    if (doc->tag_count > 0) {
        wchar_t joined[TAGS_CAP];
        size_t used = 0;
        joined[0] = L'\0';
        for (i = 0; i < doc->tag_count; ++i) {
            w = NULL;
            if (!store_utf8_to_utf16(doc->tags[i], strlen(doc->tags[i]), &w, NULL) || !w) continue;
            if (w[0] != L'\0') {
                size_t wl = wcslen(w);
                if (used + wl + 2 < TAGS_CAP) {
                    if (used) joined[used++] = L';';
                    wmemcpy(joined + used, w, wl);
                    used += wl;
                    joined[used] = L'\0';
                }
            }
            free(w);
            w = NULL;
        }
        if (joined[0]) rec->tags = _wcsdup(joined);
    } else if (inferred_tag && *inferred_tag) {
        rec->tags = _wcsdup(inferred_tag);
    }

    for (i = 0; i < rec->yaml_extra_count; ++i) {
        free(rec->yaml_extras[i].key); rec->yaml_extras[i].key = NULL;
        free(rec->yaml_extras[i].raw_block); rec->yaml_extras[i].raw_block = NULL;
    }
    free(rec->yaml_extras);
    rec->yaml_extras = NULL;
    rec->yaml_extra_count = 0;
    if (doc->extra_count > 0) {
        rec->yaml_extras = (MdYamlExtra *)calloc(doc->extra_count, sizeof(MdYamlExtra));
        if (rec->yaml_extras) {
            for (i = 0; i < doc->extra_count; ++i) {
                rec->yaml_extras[i].key = _strdup(doc->extras[i].key);
                rec->yaml_extras[i].raw_block = _strdup(doc->extras[i].raw_block);
                if (!rec->yaml_extras[i].key || !rec->yaml_extras[i].raw_block) break;
                rec->yaml_extra_count = i + 1;
            }
        }
    }

    rec->palette = 0;
    rec->color = 0;
    if (doc->color) store_parse_color(doc->color, &rec->palette, &rec->color);
    return TRUE;
}

/* --------------------------------------------------------------------------
 * Store Lifecycle & Reload
 * -------------------------------------------------------------------------- */

void store_init_empty(Store *store) {
    memset(store, 0, sizeof(*store));
    cfg_local_init(&store->local_cfg);
    cfg_shared_init(&store->shared_cfg);
    wcscpy_s(store->default_rel, STORE_PATH_CAP, L"Jotilla-MD/Inbox");
}

static void free_records(StoreRecord *records, size_t count) {
    size_t i;
    for (i = 0; i < count; ++i) store_record_free_fields(&records[i]);
    free(records);
}

void store_free(Store *store) {
    if (!store) return;
    cfg_local_free(&store->local_cfg);
    cfg_shared_free(&store->shared_cfg);
    free(store->folders);
    free(store->configured_routes);
    free_records(store->records, store->record_count);
    free(store->tracked);
    free(store->self_deletes);
    memset(store, 0, sizeof(*store));
}

static int compare_records(const void *a, const void *b) {
    const StoreRecord *ra = (const StoreRecord *)a;
    const StoreRecord *rb = (const StoreRecord *)b;
    if (ra->created_day != rb->created_day) {
        return ra->created_day > rb->created_day ? -1 : 1;
    }
    return wcscmp(rb->id, ra->id);
}

static BOOL folder_key_seen(const StoreFolder *list, size_t count, const wchar_t *key) {
    size_t i;
    for (i = 0; i < count; ++i) {
        if (wcscmp(list[i].folder_key, key) == 0) return TRUE;
    }
    return FALSE;
}

static BOOL collect_folders_and_routes(const CfgLocalConfig *local,
                                       const CfgSharedRoutes *shared,
                                       const wchar_t *active_dir,
                                       StoreFolder **out_folders, size_t *out_folder_count,
                                       StoreFolder **out_routes, size_t *out_route_count) {
    StoreFolder *folders = NULL, *routes = NULL;
    size_t fcount = 0, fcap = 0, rcount = 0, rcap = 0, i;
    BOOL has_sync = (local->sync_root && local->sync_root[0] && shared != NULL);

    *out_folders = NULL; *out_folder_count = 0;
    *out_routes = NULL; *out_route_count = 0;

    if (has_sync) {
        CfgFolderList cfl;
        if (cfg_collect_folders(local, shared, CFG_SEP_WINDOWS, true, &cfl) != CFG_OK) return FALSE;
        for (i = 0; i < cfl.count; ++i) {
            const CfgFolderItem *it = &cfl.items[i];
            wchar_t wdir[STORE_PATH_CAP], canon[STORE_PATH_CAP], fkey[STORE_PATH_CAP];
            StoreFolder *f;
            if (!it->resolved_dir || !utf8_to_wide_buf(it->resolved_dir, wdir, STORE_PATH_CAP)) continue;
            if (!canonical_dir_win(wdir, canon)) wcscpy_s(canon, STORE_PATH_CAP, wdir);
            make_folder_key(canon, fkey);
            if (folder_key_seen(folders, fcount, fkey)) continue;
            if (fcount == fcap) {
                size_t next = fcap ? fcap * 2 : 8;
                StoreFolder *g = (StoreFolder *)realloc(folders, next * sizeof(*g));
                if (!g) { cfg_folder_list_free(&cfl); free(folders); return FALSE; }
                folders = g; fcap = next;
            }
            f = &folders[fcount++];
            memset(f, 0, sizeof(*f));
            f->origin = it->origin;
            if (it->tag) utf8_to_wide_buf(it->tag, f->tag, TAG_NAME_CAP);
            wcscpy_s(f->dir, STORE_PATH_CAP, canon);
            if (it->relative_dir) utf8_to_wide_buf(it->relative_dir, f->rel_path, STORE_PATH_CAP);
            wcscpy_s(f->folder_key, STORE_PATH_CAP, fkey);
            if (f->origin == CFG_ORIGIN_DEFAULT) {
                const wchar_t *base = path_basename(canon);
                wcscpy_s(f->display_name, STORE_PATH_CAP, base && *base ? base : L"Inbox");
            } else {
                const wchar_t *tail = f->rel_path[0] ? f->rel_path : path_basename(canon);
                swprintf_s(f->display_name, STORE_PATH_CAP, L"#%s - %s", f->tag, tail);
            }
        }
        cfg_folder_list_free(&cfl);
    } else {
        CfgFolderList cfl;
        StoreFolder *def;
        folders = (StoreFolder *)calloc(8, sizeof(StoreFolder));
        if (!folders) return FALSE;
        fcap = 8;
        def = &folders[fcount++];
        def->origin = CFG_ORIGIN_DEFAULT;
        wcscpy_s(def->dir, STORE_PATH_CAP, active_dir);
        make_folder_key(active_dir, def->folder_key);
        {
            const wchar_t *base = path_basename(active_dir);
            wcscpy_s(def->display_name, STORE_PATH_CAP, base && *base ? base : L"Notes");
        }
        if (cfg_collect_folders(local, NULL, CFG_SEP_WINDOWS, true, &cfl) == CFG_OK) {
            for (i = 0; i < cfl.count; ++i) {
                const CfgFolderItem *it = &cfl.items[i];
                wchar_t wdir[STORE_PATH_CAP], canon[STORE_PATH_CAP], fkey[STORE_PATH_CAP];
                StoreFolder *f;
                if (!it->resolved_dir || !utf8_to_wide_buf(it->resolved_dir, wdir, STORE_PATH_CAP)) continue;
                if (!canonical_dir_win(wdir, canon)) wcscpy_s(canon, STORE_PATH_CAP, wdir);
                make_folder_key(canon, fkey);
                if (folder_key_seen(folders, fcount, fkey)) continue;
                if (fcount == fcap) {
                    size_t next = fcap * 2;
                    StoreFolder *g = (StoreFolder *)realloc(folders, next * sizeof(*g));
                    if (!g) { cfg_folder_list_free(&cfl); free(folders); return FALSE; }
                    folders = g; fcap = next;
                }
                f = &folders[fcount++];
                memset(f, 0, sizeof(*f));
                f->origin = it->origin;
                if (it->tag) utf8_to_wide_buf(it->tag, f->tag, TAG_NAME_CAP);
                wcscpy_s(f->dir, STORE_PATH_CAP, canon);
                wcscpy_s(f->folder_key, STORE_PATH_CAP, fkey);
                swprintf_s(f->display_name, STORE_PATH_CAP, L"#%s - %s", f->tag, path_basename(canon));
            }
            cfg_folder_list_free(&cfl);
        }
    }

    if (has_sync) {
        for (i = 0; i < shared->route_count; ++i) {
            char *resolved = NULL;
            wchar_t wdir[STORE_PATH_CAP], canon[STORE_PATH_CAP];
            StoreFolder *r;
            if (cfg_path_resolve(local->sync_root, shared->routes[i].path, CFG_SEP_WINDOWS, &resolved) != CFG_OK || !resolved) {
                free(resolved);
                continue;
            }
            if (!utf8_to_wide_buf(resolved, wdir, STORE_PATH_CAP)) { free(resolved); continue; }
            free(resolved);
            if (!canonical_dir_win(wdir, canon)) wcscpy_s(canon, STORE_PATH_CAP, wdir);
            if (rcount == rcap) {
                size_t next = rcap ? rcap * 2 : 8;
                StoreFolder *g = (StoreFolder *)realloc(routes, next * sizeof(*g));
                if (!g) { free(folders); free(routes); return FALSE; }
                routes = g; rcap = next;
            }
            r = &routes[rcount++];
            memset(r, 0, sizeof(*r));
            r->origin = CFG_ORIGIN_SHARED;
            utf8_to_wide_buf(shared->routes[i].tag, r->tag, TAG_NAME_CAP);
            wcscpy_s(r->dir, STORE_PATH_CAP, canon);
            utf8_to_wide_buf(shared->routes[i].path, r->rel_path, STORE_PATH_CAP);
            make_folder_key(canon, r->folder_key);
            r->shadowed = cfg_local_get_route(local, shared->routes[i].tag) != NULL;
            wcscpy_s(r->display_name, STORE_PATH_CAP, r->rel_path);
        }
    }
    for (i = 0; i < local->local_route_count; ++i) {
        wchar_t wdir[STORE_PATH_CAP], canon[STORE_PATH_CAP];
        StoreFolder *r;
        if (!utf8_to_wide_buf(local->local_routes[i].path, wdir, STORE_PATH_CAP)) continue;
        if (!canonical_dir_win(wdir, canon)) wcscpy_s(canon, STORE_PATH_CAP, wdir);
        if (rcount == rcap) {
            size_t next = rcap ? rcap * 2 : 8;
            StoreFolder *g = (StoreFolder *)realloc(routes, next * sizeof(*g));
            if (!g) { free(folders); free(routes); return FALSE; }
            routes = g; rcap = next;
        }
        r = &routes[rcount++];
        memset(r, 0, sizeof(*r));
        r->origin = CFG_ORIGIN_LOCAL;
        utf8_to_wide_buf(local->local_routes[i].tag, r->tag, TAG_NAME_CAP);
        wcscpy_s(r->dir, STORE_PATH_CAP, canon);
        make_folder_key(canon, r->folder_key);
        wcscpy_s(r->display_name, STORE_PATH_CAP, canon);
    }

    *out_folders = folders;
    *out_folder_count = fcount;
    *out_routes = routes;
    *out_route_count = rcount;
    return TRUE;
}

static BOOL id_seen(const StoreRecord *records, size_t count, const wchar_t *id) {
    size_t i;
    for (i = 0; i < count; ++i) {
        if (wcscmp(records[i].id, id) == 0) return TRUE;
    }
    return FALSE;
}

static BOOL is_blank_utf8(const char *s, size_t len) {
    size_t i;
    if (!s) return TRUE;
    for (i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c > ' ') return FALSE;
    }
    return TRUE;
}

static BOOL write_shared_routes_file(Store *store, const CfgSharedRoutes *shared, const wchar_t *path) {
    char *buf = NULL;
    size_t len = 0;
    BOOL ok;
    if (cfg_shared_serialize(shared, &buf, &len) != CFG_OK || !buf) {
        free(buf);
        return FALSE;
    }
    ok = store_write_atomic(path, buf, len);
    if (ok && store && store->routes_path[0] && _wcsicmp(path, store->routes_path) == 0) {
        file_version_stat(path, &store->routes_version);
        store_sha256(buf, len, store->routes_hash);
        store->has_routes_hash = TRUE;
    }
    free(buf);
    return ok;
}

BOOL store_open(Store *store, const wchar_t *local_config_path, const wchar_t *fallback_dir) {
    wchar_t parent[STORE_PATH_CAP];
    const wchar_t *slash;
    store_init_empty(store);
    if (!local_config_path || !*local_config_path || !fallback_dir || !*fallback_dir) return FALSE;
    if (wcscpy_s(store->local_config_path, STORE_PATH_CAP, local_config_path)) return FALSE;
    if (!canonical_dir_win(fallback_dir, store->fallback_dir)) {
        if (wcscpy_s(store->fallback_dir, STORE_PATH_CAP, fallback_dir)) return FALSE;
    }
    slash = wcsrchr(store->local_config_path, L'\\');
    if (slash) {
        size_t plen = (size_t)(slash - store->local_config_path);
        if (plen >= STORE_PATH_CAP) return FALSE;
        wmemcpy(parent, store->local_config_path, plen);
        parent[plen] = L'\0';
        if (!store_ensure_dir(parent)) return FALSE;
    }
    return store_reload(store);
}

static BOOL sync_all_store_tags_to_shared(Store *store);

BOOL store_reload(Store *store) {
    CfgLocalConfig local_cfg;
    CfgSharedRoutes shared_cfg;
    wchar_t sync_root[STORE_PATH_CAP] = L"";
    wchar_t routes_path[STORE_PATH_CAP] = L"";
    wchar_t active_dir[STORE_PATH_CAP] = L"";
    wchar_t default_rel[STORE_PATH_CAP] = L"Jotilla-MD/Inbox";
    BOOL has_sync = FALSE;
    StoreFileVersion routes_ver = {0};
    unsigned char routes_hash[32] = {0};
    BOOL has_routes_hash = FALSE;
    StoreFolder *folders = NULL, *routes = NULL;
    size_t fcount = 0, rcount = 0, fi;
    StoreRecord *records = NULL;
    size_t rec_count = 0, rec_cap = 0;
    StoreTrackEntry *tracked = NULL;
    size_t tracked_count = 0, tracked_cap = 0;

    cfg_local_init(&local_cfg);
    cfg_shared_init(&shared_cfg);

    if (GetFileAttributesW(store->local_config_path) != INVALID_FILE_ATTRIBUTES) {
        char *buf = NULL;
        size_t len = 0;
        if (!store_read_file(store->local_config_path, &buf, &len, MAX_NOTE_BYTES)) goto fail;
        if (len > 0 && cfg_local_parse(buf, len, &local_cfg) != CFG_OK) {
            free(buf);
            goto fail;
        }
        free(buf);
    }

    has_sync = (local_cfg.sync_root && local_cfg.sync_root[0] != '\0');
    if (has_sync) {
        wchar_t raw_sr[STORE_PATH_CAP];
        char *sr_u8 = NULL, *def_u8 = NULL;
        DWORD attr;
        const char *def_rel_c;
        if (!utf8_to_wide_buf(local_cfg.sync_root, raw_sr, STORE_PATH_CAP) ||
            !canonical_dir_win(raw_sr, sync_root)) goto fail;
        attr = GetFileAttributesW(sync_root);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) goto fail;
        if (!store_utf16_to_utf8(sync_root, &sr_u8, NULL)) goto fail;
        cfg_local_set_sync_root(&local_cfg, sr_u8);
        free(sr_u8);

        if (!resolve_routes_path_for_sync_root(local_cfg.sync_root, routes_path)) goto fail;

        file_version_stat(routes_path, &routes_ver);
        if (routes_ver.exists) {
            char *rbuf = NULL;
            size_t rlen = 0;
            if (!store_read_file(routes_path, &rbuf, &rlen, MAX_NOTE_BYTES)) goto fail;
            store_sha256(rbuf, rlen, routes_hash);
            has_routes_hash = TRUE;
            if (rlen > 0 && cfg_shared_parse(rbuf, rlen, &shared_cfg) != CFG_OK) {
                free(rbuf);
                goto fail;
            }
            free(rbuf);
        }
        def_rel_c = (shared_cfg.default_dir && shared_cfg.default_dir[0]) ? shared_cfg.default_dir : DEFAULT_REL_INBOX;
        utf8_to_wide_buf(def_rel_c, default_rel, STORE_PATH_CAP);
        if (cfg_path_resolve(local_cfg.sync_root, def_rel_c, CFG_SEP_WINDOWS, &def_u8) != CFG_OK || !def_u8) {
            free(def_u8);
            goto fail;
        }
        if (!utf8_to_wide_buf(def_u8, active_dir, STORE_PATH_CAP)) { free(def_u8); goto fail; }
        free(def_u8);
        if (!store_ensure_dir(active_dir)) goto fail;
    } else {
        wcscpy_s(active_dir, STORE_PATH_CAP, store->fallback_dir);
        if (!store_ensure_dir(active_dir)) goto fail;
    }

    if (!collect_folders_and_routes(&local_cfg, has_sync ? &shared_cfg : NULL, active_dir,
                                    &folders, &fcount, &routes, &rcount)) goto fail;

    for (fi = 0; fi < fcount; ++fi) {
        const StoreFolder *folder = &folders[fi];
        wchar_t pattern[STORE_PATH_CAP], inferred_w[TAG_NAME_CAP] = L"";
        char *dir_u8 = NULL;
        const char *inferred_c = NULL;
        WIN32_FIND_DATAW fd;
        HANDLE find;
        DWORD attr = GetFileAttributesW(folder->dir);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) continue;

        if (store_utf16_to_utf8(folder->dir, &dir_u8, NULL)) {
            inferred_c = cfg_infer_tag_for_folder(&local_cfg, has_sync ? &shared_cfg : NULL, dir_u8, true);
            if (inferred_c) utf8_to_wide_buf(inferred_c, inferred_w, TAG_NAME_CAP);
            free(dir_u8);
        }

        if (swprintf_s(pattern, STORE_PATH_CAP, L"%s\\*.md", folder->dir) < 0) continue;
        find = FindFirstFileW(pattern, &fd);
        if (find == INVALID_HANDLE_VALUE) continue;
        do {
            wchar_t full_path[STORE_PATH_CAP], stem[STORE_NAME_CAP], cand_id[STORE_ID_CAP];
            size_t fn_len;
            char *data = NULL;
            size_t data_len = 0;
            MdDoc doc;
            StoreRecord *rec;
            StoreFileVersion fver;
            unsigned char fhash[32];
            StoreTrackEntry *te;

            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            if (fd.cFileName[0] == L'.') continue;
            if (!fd.nFileSizeHigh && !fd.nFileSizeLow) continue;
            fn_len = wcslen(fd.cFileName);
            if (fn_len < 4 || fn_len >= STORE_NAME_CAP || _wcsicmp(fd.cFileName + fn_len - 3, L".md") != 0) continue;
            if (swprintf_s(full_path, STORE_PATH_CAP, L"%s\\%s", folder->dir, fd.cFileName) < 0) continue;

            wcsncpy_s(stem, STORE_NAME_CAP, fd.cFileName, fn_len - 3);
            file_version_stat(full_path, &fver);
            if (!store_read_file(full_path, &data, &data_len, MAX_NOTE_BYTES)) continue;
            /* Verify valid UTF-8 before parsing */
            if (data_len > 0 && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, (int)data_len, NULL, 0) <= 0) {
                free(data);
                continue;
            }
            store_sha256(data, data_len, fhash);
            if (md_doc_parse(data, data_len, &doc) != MD_OK) {
                free(data);
                continue;
            }
            free(data);

            if ((!doc.title || is_blank_utf8(doc.title, strlen(doc.title))) &&
                is_blank_utf8(md_doc_body(&doc), doc.body_len)) {
                md_doc_free(&doc);
                continue;
            }

            cand_id[0] = L'\0';
            if (doc.id && doc.id[0]) utf8_to_wide_buf(doc.id, cand_id, STORE_ID_CAP);
            if (!cand_id[0] || id_seen(records, rec_count, cand_id)) {
                unsigned suffix = 2;
                wcsncpy_s(cand_id, STORE_ID_CAP, stem, STORE_ID_CAP - 1);
                while (id_seen(records, rec_count, cand_id)) {
                    wchar_t base[64];
                    wcsncpy_s(base, 64, stem, 60);
                    swprintf_s(cand_id, STORE_ID_CAP, L"%s~%u", base, suffix++);
                }
            }

            if (rec_count == rec_cap) {
                size_t next = rec_cap ? rec_cap * 2 : 32;
                StoreRecord *g = (StoreRecord *)realloc(records, next * sizeof(*g));
                if (!g) { md_doc_free(&doc); FindClose(find); goto fail; }
                records = g; rec_cap = next;
            }
            if (tracked_count == tracked_cap) {
                size_t next = tracked_cap ? tracked_cap * 2 : 32;
                StoreTrackEntry *tg = (StoreTrackEntry *)realloc(tracked, next * sizeof(*tg));
                if (!tg) { md_doc_free(&doc); FindClose(find); goto fail; }
                tracked = tg; tracked_cap = next;
            }

            rec = &records[rec_count++];
            memset(rec, 0, sizeof(*rec));
            wcscpy_s(rec->id, STORE_ID_CAP, cand_id);
            wcscpy_s(rec->filename, STORE_NAME_CAP, fd.cFileName);
            wcscpy_s(rec->dir, STORE_PATH_CAP, folder->dir);
            wcscpy_s(rec->folder_key, STORE_PATH_CAP, folder->folder_key);
            rec->route_origin = folder->origin;
            wcscpy_s(rec->route_tag, TAG_NAME_CAP, inferred_w);
            rec->persisted = TRUE;
            populate_record_from_doc(rec, &doc, fd.cFileName, inferred_w);
            rec->created_day = resolve_created_day(&doc, rec->id, &fd.ftCreationTime);
            md_doc_free(&doc);

            te = &tracked[tracked_count++];
            memset(te, 0, sizeof(*te));
            wcscpy_s(te->id, STORE_ID_CAP, cand_id);
            te->version = fver;
            memcpy(te->hash, fhash, 32);
            te->has_hash = TRUE;
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }

    if (rec_count > 1) qsort(records, rec_count, sizeof(*records), compare_records);

    cfg_local_free(&store->local_cfg);
    cfg_shared_free(&store->shared_cfg);
    free(store->folders);
    free(store->configured_routes);
    free_records(store->records, store->record_count);
    free(store->tracked);

    store->local_cfg = local_cfg;
    store->shared_cfg = shared_cfg;
    store->has_sync_root = has_sync;
    wcscpy_s(store->sync_root, STORE_PATH_CAP, sync_root);
    wcscpy_s(store->routes_path, STORE_PATH_CAP, routes_path);
    wcscpy_s(store->active_dir, STORE_PATH_CAP, active_dir);
    wcscpy_s(store->default_rel, STORE_PATH_CAP, default_rel);
    store->folders = folders;
    store->folder_count = fcount;
    store->configured_routes = routes;
    store->configured_route_count = rcount;
    store->records = records;
    store->record_count = rec_count;
    store->record_cap = rec_cap;
    store->tracked = tracked;
    store->tracked_count = tracked_count;
    store->tracked_cap = tracked_cap;
    store->self_delete_count = 0;
    store->routes_version = routes_ver;
    if (has_routes_hash) memcpy(store->routes_hash, routes_hash, 32);
    else memset(store->routes_hash, 0, 32);
    store->has_routes_hash = has_routes_hash;
    store->last_save_conflict = FALSE;
    if (store->has_sync_root && store->routes_version.exists) {
        sync_all_store_tags_to_shared(store);
    }
    return TRUE;

fail:
    cfg_local_free(&local_cfg);
    cfg_shared_free(&shared_cfg);
    free(folders);
    free(routes);
    free_records(records, rec_count);
    free(tracked);
    return FALSE;
}

StoreRecord *store_find(Store *store, const wchar_t *id) {
    size_t i;
    if (!store || !id) return NULL;
    for (i = 0; i < store->record_count; ++i) {
        if (wcscmp(store->records[i].id, id) == 0) return &store->records[i];
    }
    return NULL;
}

const StoreRecord *store_find_const(const Store *store, const wchar_t *id) {
    size_t i;
    if (!store || !id) return NULL;
    for (i = 0; i < store->record_count; ++i) {
        if (wcscmp(store->records[i].id, id) == 0) return &store->records[i];
    }
    return NULL;
}

/* --------------------------------------------------------------------------
 * Read, Serialize, Save & Delete Notes
 * -------------------------------------------------------------------------- */

BOOL store_read_body(Store *store, StoreRecord *rec, char **out_body_utf8, size_t *out_len) {
    wchar_t path[STORE_PATH_CAP], inferred_w[TAG_NAME_CAP] = L"";
    char *data = NULL, *dir_u8 = NULL, *body_copy = NULL;
    size_t data_len = 0;
    StoreFileVersion fver;
    unsigned char fhash[32];
    MdDoc doc;
    if (!out_body_utf8 || !out_len) return FALSE;
    *out_body_utf8 = NULL;
    *out_len = 0;
    if (!store_record_path(store, rec, path)) return FALSE;
    file_version_stat(path, &fver);
    if (!store_read_file(path, &data, &data_len, MAX_NOTE_BYTES)) return FALSE;
    if (data_len > 0 && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, (int)data_len, NULL, 0) <= 0) {
        free(data);
        return FALSE;
    }
    store_sha256(data, data_len, fhash);
    if (md_doc_parse(data, data_len, &doc) != MD_OK) {
        free(data);
        return FALSE;
    }
    free(data);

    track_upsert(store, rec->id, &fver, fhash, TRUE);

    if (store_utf16_to_utf8(rec->dir[0] ? rec->dir : store->active_dir, &dir_u8, NULL)) {
        const char *inf = cfg_infer_tag_for_folder(&store->local_cfg,
                                                   store->has_sync_root ? &store->shared_cfg : NULL,
                                                   dir_u8, true);
        if (inf) utf8_to_wide_buf(inf, inferred_w, TAG_NAME_CAP);
        free(dir_u8);
    }
    populate_record_from_doc(rec, &doc, rec->filename, inferred_w);

    body_copy = (char *)malloc(doc.body_len + 1);
    if (!body_copy) {
        md_doc_free(&doc);
        return FALSE;
    }
    if (doc.body_len) memcpy(body_copy, md_doc_body(&doc), doc.body_len);
    body_copy[doc.body_len] = '\0';
    *out_body_utf8 = body_copy;
    *out_len = doc.body_len;
    md_doc_free(&doc);
    return TRUE;
}

BOOL store_serialize_markdown(const StoreRecord *rec, const char *body_utf8, size_t body_len,
                              char **out_buf, size_t *out_len) {
    MdDoc doc;
    char *id_u8 = NULL, *title_u8 = NULL;
    char now_iso[32], date_iso[11], color_str[32];
    size_t i;
    MdResult res;

    md_doc_init(&doc);
    if (rec->id[0] && store_utf16_to_utf8(rec->id, &id_u8, NULL)) {
        md_doc_set_id(&doc, id_u8);
        free(id_u8);
    }
    if (rec->title && rec->title[0] && store_utf16_to_utf8(rec->title, &title_u8, NULL)) {
        md_doc_set_title(&doc, title_u8);
        free(title_u8);
    }
    store_format_utc_now(now_iso, NULL);
    md_doc_set_created(&doc, rec->created_iso[0] ? rec->created_iso : now_iso);
    md_doc_set_updated(&doc, rec->updated_iso[0] ? rec->updated_iso : now_iso);

    if (rec->calendar_date && date_valid(rec->calendar_date) && md_doc_ymd_to_date(rec->calendar_date, date_iso)) {
        md_doc_set_date(&doc, date_iso);
    }
    if (rec->tags && rec->tags[0]) {
        const wchar_t *cursor = rec->tags;
        wchar_t tag[TAG_NAME_CAP];
        while (tags_next(&cursor, tag)) {
            char *t_u8 = NULL;
            if (store_utf16_to_utf8(tag, &t_u8, NULL)) {
                md_doc_add_tag(&doc, t_u8);
                free(t_u8);
            }
        }
    }
    store_color_name(rec->palette, rec->color, color_str);
    md_doc_set_color(&doc, color_str);

    for (i = 0; i < rec->yaml_extra_count; ++i) {
        md_doc_set_extra(&doc, rec->yaml_extras[i].key, rec->yaml_extras[i].raw_block);
    }
    if (md_doc_set_body(&doc, body_utf8 ? body_utf8 : "", body_len) != MD_OK) {
        md_doc_free(&doc);
        return FALSE;
    }

    res = md_doc_serialize(&doc, out_buf, out_len);
    md_doc_free(&doc);
    return res == MD_OK && *out_buf != NULL;
}

static BOOL resolve_dest_for_tags(const Store *store, const wchar_t *tags,
                                  wchar_t out_dir[STORE_PATH_CAP],
                                  CfgRouteOrigin *out_origin,
                                  wchar_t out_tag[TAG_NAME_CAP]) {
    char *tag_ptrs[TAGS_MAX];
    size_t tag_count = 0, i;
    CfgResolvedRoute resolved;
    CfgResult r;
    const wchar_t *cursor = tags;
    wchar_t item[TAG_NAME_CAP];

    wcscpy_s(out_dir, STORE_PATH_CAP, store->active_dir);
    if (out_origin) *out_origin = CFG_ORIGIN_DEFAULT;
    if (out_tag) out_tag[0] = L'\0';

    while (cursor && *cursor && tag_count < TAGS_MAX && tags_next(&cursor, item)) {
        char *u8 = NULL;
        if (store_utf16_to_utf8(item, &u8, NULL)) tag_ptrs[tag_count++] = u8;
    }

    r = cfg_route_resolve(&store->local_cfg,
                          store->has_sync_root ? &store->shared_cfg : NULL,
                          (const char *const *)tag_ptrs, tag_count,
                          CFG_SEP_WINDOWS, &resolved);
    for (i = 0; i < tag_count; ++i) free(tag_ptrs[i]);

    if (r == CFG_OK && resolved.resolved_dir) {
        wchar_t raw[STORE_PATH_CAP];
        if (utf8_to_wide_buf(resolved.resolved_dir, raw, STORE_PATH_CAP)) {
            if (!canonical_dir_win(raw, out_dir)) wcscpy_s(out_dir, STORE_PATH_CAP, raw);
        }
        if (out_origin) *out_origin = resolved.origin;
        if (out_tag && resolved.matched_tag) utf8_to_wide_buf(resolved.matched_tag, out_tag, TAG_NAME_CAP);
    }
    cfg_resolved_route_free(&resolved);
    return TRUE;
}

static BOOL upsert_store_record(Store *store, const StoreRecord *rec) {
    StoreRecord *existing = store_find(store, rec->id);
    if (existing) {
        StoreRecord copy;
        if (!store_record_copy(&copy, rec)) return FALSE;
        store_record_free_fields(existing);
        *existing = copy;
        return TRUE;
    }
    if (store->record_count == store->record_cap) {
        size_t next = store->record_cap ? store->record_cap * 2 : 32;
        StoreRecord *g = (StoreRecord *)realloc(store->records, next * sizeof(*g));
        if (!g) return FALSE;
        store->records = g;
        store->record_cap = next;
    }
    if (!store_record_copy(&store->records[store->record_count], rec)) return FALSE;
    ++store->record_count;
    if (store->record_count > 1) qsort(store->records, store->record_count, sizeof(*store->records), compare_records);
    return TRUE;
}

static void add_csv_tags_to_shared(CfgSharedRoutes *shared, const wchar_t *csv, bool *any_added) {
    const wchar_t *cursor = csv;
    wchar_t tag_buf[TAG_NAME_CAP];
    while (tags_next(&cursor, tag_buf)) {
        char *u8 = NULL;
        if (store_utf16_to_utf8(tag_buf, &u8, NULL)) {
            bool added = false;
            if (cfg_shared_add_tag(shared, u8, &added) == CFG_OK && added) {
                *any_added = true;
            }
            free(u8);
        }
    }
}

static BOOL sync_shared_tags_from_csv(Store *store, const wchar_t *csv) {
    CfgSharedRoutes next_shared;
    bool any_added = false;
    if (!store || !store->has_sync_root || !store->routes_path[0] || !csv || !*csv) return TRUE;
    if (cfg_shared_copy(&store->shared_cfg, &next_shared) != CFG_OK) return FALSE;
    add_csv_tags_to_shared(&next_shared, csv, &any_added);
    if (any_added) {
        if (!write_shared_routes_file(store, &next_shared, store->routes_path)) {
            cfg_shared_free(&next_shared);
            return FALSE;
        }
        cfg_shared_free(&store->shared_cfg);
        store->shared_cfg = next_shared;
    } else {
        cfg_shared_free(&next_shared);
    }
    return TRUE;
}

static BOOL store_save_note_core(Store *store, StoreRecord *rec, const char *body_utf8, size_t body_len) {
    wchar_t cur_path[STORE_PATH_CAP], dest_dir[STORE_PATH_CAP], dest_tag[TAG_NAME_CAP] = L"";
    wchar_t desired_name[STORE_NAME_CAP], target_name[STORE_NAME_CAP], target_path[STORE_PATH_CAP];
    wchar_t *derived_w = NULL;
    CfgRouteOrigin dest_origin = CFG_ORIGIN_DEFAULT;
    BOOL is_new = !rec->persisted;
    BOOL dir_changed, same_exact, same_ci, case_only_rename = FALSE;
    char *md_buf = NULL, *title_u8 = NULL, *derived_u8 = NULL;
    size_t md_len = 0;
    MdDoc title_doc;
    char now_iso[32];

    store->last_save_conflict = FALSE;
    if (!store_record_path(store, rec, cur_path)) return FALSE;

    if (rec->persisted) {
        StoreTrackEntry *tracked = track_find(store, rec->id);
        if (tracked) {
            StoreFileVersion disk_ver;
            file_version_stat(cur_path, &disk_ver);
            if (!file_version_equal(&disk_ver, &tracked->version)) {
                BOOL same_content = FALSE;
                if (tracked->version.exists && disk_ver.exists && tracked->has_hash) {
                    unsigned long long sz = ((unsigned long long)disk_ver.size_high << 32) | disk_ver.size_low;
                    if (sz <= MAX_NOTE_BYTES) {
                        char *disk_buf = NULL;
                        size_t disk_len = 0;
                        if (store_read_file(cur_path, &disk_buf, &disk_len, MAX_NOTE_BYTES)) {
                            unsigned char disk_hash[32];
                            store_sha256(disk_buf, disk_len, disk_hash);
                            if (memcmp(disk_hash, tracked->hash, 32) == 0) {
                                same_content = TRUE;
                                tracked->version = disk_ver;
                            }
                            free(disk_buf);
                        }
                    }
                }
                if (!same_content) {
                    store->last_save_conflict = TRUE;
                    return FALSE;
                }
            }
        }
    }

    /* Blank note: delete if previously persisted, otherwise no-op */
    {
        BOOL title_blank = TRUE;
        if (rec->title) {
            const wchar_t *p = rec->title;
            while (*p) { if (!iswspace(*p)) { title_blank = FALSE; break; } ++p; }
        }
        if (title_blank && is_blank_utf8(body_utf8, body_len)) {
            if (!rec->persisted) return TRUE;
            if (!store_remove_note(store, rec->id)) return FALSE;
            rec->persisted = FALSE;
            rec->calendar_date = 0;
            return TRUE;
        }
    }

    /* Derive title from frontmatter title or first # H1 */
    md_doc_init(&title_doc);
    if (rec->title && rec->title[0] && store_utf16_to_utf8(rec->title, &title_u8, NULL)) {
        md_doc_set_title(&title_doc, title_u8);
        free(title_u8);
    }
    if (body_utf8 && body_len) md_doc_set_body(&title_doc, body_utf8, body_len);
    if (md_doc_derive_title(&title_doc, NULL, &derived_u8) == MD_OK && derived_u8) {
        if (derived_u8[0]) store_utf8_to_utf16(derived_u8, strlen(derived_u8), &derived_w, NULL);
        free(derived_u8);
    }
    md_doc_free(&title_doc);

    /* Resolve destination directory by tag routing */
    resolve_dest_for_tags(store, rec->tags, dest_dir, &dest_origin, dest_tag);
    if (!store_ensure_dir(dest_dir)) { free(derived_w); return FALSE; }

    {
        wchar_t cur_dir_canon[STORE_PATH_CAP];
        if (!canonical_dir_win(rec->dir[0] ? rec->dir : store->active_dir, cur_dir_canon)) {
            wcscpy_s(cur_dir_canon, STORE_PATH_CAP, store->active_dir);
        }
        dir_changed = !is_new && (_wcsicmp(cur_dir_canon, dest_dir) != 0);
    }

    if (is_managed_filename(rec, is_new)) {
        desired_managed_filename(rec, derived_w ? derived_w : L"", desired_name);
    } else if (rec->filename[0]) {
        wcscpy_s(desired_name, STORE_NAME_CAP, rec->filename);
    } else {
        swprintf_s(desired_name, STORE_NAME_CAP, L"%s.md", rec->id);
    }

    same_exact = !dir_changed && rec->filename[0] && (wcscmp(rec->filename, desired_name) == 0);
    same_ci = !dir_changed && rec->filename[0] && (_wcsicmp(rec->filename, desired_name) == 0);

    if (!is_new && same_exact) {
        wcscpy_s(target_name, STORE_NAME_CAP, rec->filename);
    } else if (!is_new && same_ci) {
        char *des_u8 = NULL, *id_u8 = NULL, *san = NULL;
        if (!store_utf16_to_utf8(desired_name, &des_u8, NULL) ||
            !store_utf16_to_utf8(rec->id, &id_u8, NULL)) {
            free(des_u8); free(id_u8); free(derived_w); return FALSE;
        }
        if (cfg_sanitize_filename(des_u8, id_u8, &san) != CFG_OK || !san) {
            free(des_u8); free(id_u8); free(san); free(derived_w); return FALSE;
        }
        utf8_to_wide_buf(san, target_name, STORE_NAME_CAP);
        free(des_u8); free(id_u8); free(san);
        if (wcscmp(rec->filename, target_name) != 0) case_only_rename = TRUE;
    } else {
        char *des_u8 = NULL, *id_u8 = NULL, *res_name = NULL;
        WinCollisionCtx ctx;
        ctx.dir = dest_dir;
        ctx.self_filename = (!is_new && !dir_changed) ? rec->filename : NULL;
        if (!store_utf16_to_utf8(desired_name, &des_u8, NULL) ||
            !store_utf16_to_utf8(rec->id, &id_u8, NULL)) {
            free(des_u8); free(id_u8); free(derived_w); return FALSE;
        }
        if (cfg_resolve_filename_collision(des_u8, id_u8, win_file_exists_excluding_self, &ctx, &res_name) != CFG_OK || !res_name) {
            free(des_u8); free(id_u8); free(res_name); free(derived_w); return FALSE;
        }
        utf8_to_wide_buf(res_name, target_name, STORE_NAME_CAP);
        free(des_u8); free(id_u8); free(res_name);
        if (!is_new && !dir_changed && _wcsicmp(rec->filename, target_name) == 0 && wcscmp(rec->filename, target_name) != 0) {
            case_only_rename = TRUE;
        }
    }

    if (swprintf_s(target_path, STORE_PATH_CAP, L"%s\\%s", dest_dir, target_name) < 0) {
        free(derived_w);
        return FALSE;
    }

    store_format_utc_now(now_iso, NULL);
    if (!rec->created_iso[0]) strcpy_s(rec->created_iso, sizeof(rec->created_iso), now_iso);
    strcpy_s(rec->updated_iso, sizeof(rec->updated_iso), now_iso);

    if (!store_serialize_markdown(rec, body_utf8, body_len, &md_buf, &md_len)) {
        free(derived_w);
        return FALSE;
    }

    if (case_only_rename) {
        if (!store_write_atomic(cur_path, md_buf, md_len)) {
            free(md_buf); free(derived_w); return FALSE;
        }
        if (!MoveFileExW(cur_path, target_path, MOVEFILE_REPLACE_EXISTING)) {
            free(md_buf); free(derived_w); return FALSE;
        }
    } else {
        if (!store_write_atomic(target_path, md_buf, md_len)) {
            free(md_buf); free(derived_w); return FALSE;
        }
        if (!is_new && _wcsicmp(cur_path, target_path) != 0 &&
            GetFileAttributesW(cur_path) != INVALID_FILE_ATTRIBUTES) {
            self_delete_add(store, cur_path);
            if (!DeleteFileW(cur_path)) {
                self_delete_remove(store, cur_path);
                DeleteFileW(target_path);
                free(md_buf); free(derived_w); return FALSE;
            }
        }
    }
    {
        StoreFileVersion new_ver;
        unsigned char new_hash[32];
        file_version_stat(target_path, &new_ver);
        store_sha256(md_buf, md_len, new_hash);
        track_upsert(store, rec->id, &new_ver, new_hash, TRUE);
        self_delete_remove(store, target_path);
    }
    free(md_buf);

    wcscpy_s(rec->dir, STORE_PATH_CAP, dest_dir);
    wcscpy_s(rec->filename, STORE_NAME_CAP, target_name);
    make_folder_key(dest_dir, rec->folder_key);
    rec->route_origin = dest_origin;
    wcscpy_s(rec->route_tag, TAG_NAME_CAP, dest_tag);
    rec->persisted = TRUE;
    rec->has_frontmatter = TRUE;
    ++rec->revision;
    free(rec->display_title);
    rec->display_title = derived_w;

    upsert_store_record(store, rec);
    return TRUE;
}

BOOL store_save_note(Store *store, StoreRecord *rec, const char *body_utf8, size_t body_len) {
    if (!store_save_note_core(store, rec, body_utf8, body_len)) return FALSE;
    if (store->has_sync_root && rec->tags && rec->tags[0]) {
        sync_shared_tags_from_csv(store, rec->tags);
    }
    return TRUE;
}

BOOL store_remove_note(Store *store, const wchar_t *id) {
    size_t i;
    wchar_t path[STORE_PATH_CAP];
    StoreRecord *rec = store_find(store, id);
    if (!rec) return TRUE;
    if (store_record_path(store, rec, path) && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
        self_delete_add(store, path);
        if (store->testing) {
            if (!DeleteFileW(path) && GetLastError() != ERROR_FILE_NOT_FOUND) {
                self_delete_remove(store, path);
                return FALSE;
            }
        } else {
            wchar_t zz[STORE_PATH_CAP + 2];
            SHFILEOPSTRUCTW op = {0};
            size_t len = wcslen(path);
            wmemcpy(zz, path, len);
            zz[len] = L'\0';
            zz[len + 1] = L'\0';
            op.wFunc = FO_DELETE;
            op.pFrom = zz;
            op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
            if (SHFileOperationW(&op) != 0 || op.fAnyOperationsAborted) {
                if (!DeleteFileW(path) && GetLastError() != ERROR_FILE_NOT_FOUND) {
                    self_delete_remove(store, path);
                    return FALSE;
                }
            }
        }
    }
    for (i = 0; i < store->record_count; ++i) {
        if (&store->records[i] == rec) {
            store_record_free_fields(rec);
            if (i + 1 < store->record_count) {
                memmove(&store->records[i], &store->records[i + 1],
                        (store->record_count - i - 1) * sizeof(StoreRecord));
            }
            --store->record_count;
            break;
        }
    }
    track_remove(store, id);
    store_remove_window_state(store, id);
    store_save_local_config(store);
    return TRUE;
}

BOOL store_discard_deleted_record(Store *store, const wchar_t *id) {
    size_t i;
    StoreRecord *rec = store_find(store, id);
    if (rec) {
        for (i = 0; i < store->record_count; ++i) {
            if (&store->records[i] == rec) {
                store_record_free_fields(rec);
                if (i + 1 < store->record_count) {
                    memmove(&store->records[i], &store->records[i + 1],
                            (store->record_count - i - 1) * sizeof(StoreRecord));
                }
                --store->record_count;
                break;
            }
        }
    }
    track_remove(store, id);
    store_remove_window_state(store, id);
    return store_save_local_config(store);
}

BOOL store_reload_note(Store *store, StoreRecord *rec, char **out_body_utf8, size_t *out_len) {
    StoreTrackEntry *tracked;
    if (!store || !rec || !out_body_utf8 || !out_len) return FALSE;
    tracked = track_find(store, rec->id);
    if (tracked && tracked->has_pending_reloc) {
        wcscpy_s(rec->dir, STORE_PATH_CAP, tracked->reloc_dir);
        wcscpy_s(rec->filename, STORE_NAME_CAP, tracked->reloc_filename);
        wcscpy_s(rec->folder_key, STORE_PATH_CAP, tracked->reloc_folder_key);
        rec->route_origin = tracked->reloc_origin;
        wcscpy_s(rec->route_tag, TAG_NAME_CAP, tracked->reloc_tag);
        tracked->has_pending_reloc = FALSE;
    } else {
        const StoreRecord *sr = store_find_const(store, rec->id);
        if (sr) {
            wcscpy_s(rec->dir, STORE_PATH_CAP, sr->dir);
            wcscpy_s(rec->filename, STORE_NAME_CAP, sr->filename);
            wcscpy_s(rec->folder_key, STORE_PATH_CAP, sr->folder_key);
            rec->route_origin = sr->route_origin;
            wcscpy_s(rec->route_tag, TAG_NAME_CAP, sr->route_tag);
        }
    }
    if (!store_read_body(store, rec, out_body_utf8, out_len)) return FALSE;
    rec->persisted = TRUE;
    ++rec->revision;
    upsert_store_record(store, rec);
    return TRUE;
}

BOOL store_record_changed_on_disk(Store *store, const StoreRecord *rec) {
    wchar_t cur_path[STORE_PATH_CAP];
    StoreTrackEntry *tracked;
    StoreFileVersion disk_ver;
    if (!store || !rec || !rec->persisted) return FALSE;
    tracked = track_find(store, rec->id);
    if (!tracked || !tracked->version.exists) return FALSE;
    if (!store_record_path(store, rec, cur_path)) return FALSE;
    file_version_stat(cur_path, &disk_ver);
    if (!disk_ver.exists || file_version_equal(&disk_ver, &tracked->version)) return FALSE;
    if (tracked->has_hash) {
        unsigned long long sz = ((unsigned long long)disk_ver.size_high << 32) | disk_ver.size_low;
        if (sz <= MAX_NOTE_BYTES) {
            char *disk_buf = NULL;
            size_t disk_len = 0;
            if (store_read_file(cur_path, &disk_buf, &disk_len, MAX_NOTE_BYTES)) {
                unsigned char disk_hash[32];
                store_sha256(disk_buf, disk_len, disk_hash);
                free(disk_buf);
                if (memcmp(disk_hash, tracked->hash, 32) == 0) {
                    tracked->version = disk_ver;
                    return FALSE;
                }
            }
        }
    }
    return TRUE;
}

BOOL store_force_save_note(Store *store, StoreRecord *rec, const char *body_utf8, size_t body_len) {
    wchar_t cur_path[STORE_PATH_CAP], reloc_path[STORE_PATH_CAP] = L"";
    BOOL has_reloc = FALSE;
    StoreTrackEntry *tracked;
    StoreFileVersion cur_ver;
    if (!store || !rec) return FALSE;
    tracked = track_find(store, rec->id);
    if (tracked && tracked->has_pending_reloc &&
        tracked->reloc_dir[0] && tracked->reloc_filename[0]) {
        if (swprintf_s(reloc_path, STORE_PATH_CAP, L"%s\\%s", tracked->reloc_dir, tracked->reloc_filename) >= 0) {
            has_reloc = TRUE;
        }
    }
    if (!store_record_path(store, rec, cur_path)) return FALSE;
    file_version_stat(cur_path, &cur_ver);
    if (!tracked) {
        track_upsert(store, rec->id, &cur_ver, NULL, FALSE);
    } else {
        tracked->version = cur_ver;
        tracked->has_hash = FALSE;
    }
    if (!store_save_note(store, rec, body_utf8, body_len)) return FALSE;

    tracked = track_find(store, rec->id);
    if (tracked) tracked->has_pending_reloc = FALSE;
    if (has_reloc) {
        wchar_t final_path[STORE_PATH_CAP];
        if (store_record_path(store, rec, final_path) &&
            _wcsicmp(reloc_path, final_path) != 0 &&
            GetFileAttributesW(reloc_path) != INVALID_FILE_ATTRIBUTES) {
            self_delete_add(store, reloc_path);
            DeleteFileW(reloc_path);
        }
    }
    return TRUE;
}

/* --------------------------------------------------------------------------
 * Local Config Window & App State
 * -------------------------------------------------------------------------- */

static const char *find_ws_extra(const CfgWindowState *ws, const char *key) {
    size_t i;
    if (!ws || !key) return NULL;
    for (i = 0; i < ws->extra_count; ++i) {
        if (strcmp(ws->extras[i].key, key) == 0) return ws->extras[i].value;
    }
    return NULL;
}

BOOL store_get_window_state(const Store *store, const wchar_t *id, StoreWindowState *out) {
    char *id_u8 = NULL;
    const CfgWindowState *ws;
    const char *v;
    memset(out, 0, sizeof(*out));
    if (!store || !id || !store_utf16_to_utf8(id, &id_u8, NULL)) return FALSE;
    ws = cfg_local_get_window_state(&store->local_cfg, id_u8);
    free(id_u8);
    if (!ws) return FALSE;
    if (ws->has_geometry) {
        out->has_geometry = TRUE;
        out->x = ws->x; out->y = ws->y; out->w = ws->w; out->h = ws->h;
    }
    if (ws->has_open) { out->has_open = TRUE; out->open = ws->open ? TRUE : FALSE; }
    if ((v = find_ws_extra(ws, "collapsed")) != NULL) { out->has_collapsed = TRUE; out->collapsed = atoi(v) != 0; }
    if ((v = find_ws_extra(ws, "pinned")) != NULL) { out->has_pinned = TRUE; out->pinned = atoi(v) != 0; }
    if ((v = find_ws_extra(ws, "opacity")) != NULL) { out->has_opacity = TRUE; out->opacity = atoi(v); }
    if ((v = find_ws_extra(ws, "size")) != NULL) { out->has_size = TRUE; out->size = atoi(v); }
    if ((v = find_ws_extra(ws, "scroll")) != NULL) { out->has_scroll = TRUE; out->scroll = atoi(v) != 0; }
    return TRUE;
}

BOOL store_set_window_state(Store *store, const wchar_t *id, const StoreWindowState *ws) {
    char *id_u8 = NULL;
    char num[32];
    BOOL ok = TRUE;
    if (!store || !id || !ws || !store_utf16_to_utf8(id, &id_u8, NULL)) return FALSE;
    if (cfg_local_set_window_state(&store->local_cfg, id_u8,
                                   ws->has_geometry != FALSE, ws->x, ws->y, ws->w, ws->h,
                                   ws->has_open != FALSE, ws->open != FALSE) != CFG_OK) ok = FALSE;
    if (ok && ws->has_collapsed) {
        sprintf_s(num, sizeof(num), "%d", ws->collapsed ? 1 : 0);
        if (cfg_local_set_window_extra(&store->local_cfg, id_u8, "collapsed", num) != CFG_OK) ok = FALSE;
    }
    if (ok && ws->has_pinned) {
        sprintf_s(num, sizeof(num), "%d", ws->pinned ? 1 : 0);
        if (cfg_local_set_window_extra(&store->local_cfg, id_u8, "pinned", num) != CFG_OK) ok = FALSE;
    }
    if (ok && ws->has_opacity) {
        sprintf_s(num, sizeof(num), "%d", ws->opacity);
        if (cfg_local_set_window_extra(&store->local_cfg, id_u8, "opacity", num) != CFG_OK) ok = FALSE;
    }
    if (ok && ws->has_size) {
        sprintf_s(num, sizeof(num), "%d", ws->size);
        if (cfg_local_set_window_extra(&store->local_cfg, id_u8, "size", num) != CFG_OK) ok = FALSE;
    }
    if (ok && ws->has_scroll) {
        sprintf_s(num, sizeof(num), "%d", ws->scroll ? 1 : 0);
        if (cfg_local_set_window_extra(&store->local_cfg, id_u8, "scroll", num) != CFG_OK) ok = FALSE;
    }
    free(id_u8);
    return ok;
}

BOOL store_remove_window_state(Store *store, const wchar_t *id) {
    char *id_u8 = NULL;
    BOOL removed;
    if (!store || !id || !store_utf16_to_utf8(id, &id_u8, NULL)) return FALSE;
    removed = cfg_local_remove_window_state(&store->local_cfg, id_u8) ? TRUE : FALSE;
    free(id_u8);
    return removed;
}

const char *store_get_app_state(const Store *store, const char *key) {
    return store ? cfg_local_get_app_state(&store->local_cfg, key) : NULL;
}

int store_get_app_int(const Store *store, const char *key, int fallback) {
    const char *v = store_get_app_state(store, key);
    return (v && *v) ? atoi(v) : fallback;
}

BOOL store_set_app_state(Store *store, const char *key, const char *value) {
    if (!store || !key) return FALSE;
    return cfg_local_set_app_state(&store->local_cfg, key, value) == CFG_OK;
}

BOOL store_set_app_int(Store *store, const char *key, int value) {
    char num[32];
    sprintf_s(num, sizeof(num), "%d", value);
    return store_set_app_state(store, key, num);
}

BOOL store_save_local_config(Store *store) {
    char *buf = NULL;
    size_t len = 0;
    BOOL ok;
    if (!store || !store->local_config_path[0]) return FALSE;
    if (cfg_local_serialize(&store->local_cfg, &buf, &len) != CFG_OK || !buf) {
        free(buf);
        return FALSE;
    }
    ok = store_write_atomic(store->local_config_path, buf, len);
    free(buf);
    return ok;
}

/* --------------------------------------------------------------------------
 * Sync Root, Tag Routing & Retroactive Relocation
 * -------------------------------------------------------------------------- */

static BOOL sync_all_store_tags_to_shared(Store *store) {
    CfgSharedRoutes next_shared;
    bool any_added = false;
    size_t i;
    if (!store || !store->has_sync_root || !store->routes_path[0]) return TRUE;
    if (cfg_shared_copy(&store->shared_cfg, &next_shared) != CFG_OK) return FALSE;
    for (i = 0; i < next_shared.route_count; ++i) {
        bool added = false;
        if (cfg_shared_add_tag(&next_shared, next_shared.routes[i].tag, &added) == CFG_OK && added) {
            any_added = true;
        }
    }
    for (i = 0; i < store->record_count; ++i) {
        if (store->records[i].tags && store->records[i].tags[0]) {
            add_csv_tags_to_shared(&next_shared, store->records[i].tags, &any_added);
        }
    }
    if (any_added) {
        if (!write_shared_routes_file(store, &next_shared, store->routes_path)) {
            cfg_shared_free(&next_shared);
            return FALSE;
        }
        cfg_shared_free(&store->shared_cfg);
        store->shared_cfg = next_shared;
    } else {
        cfg_shared_free(&next_shared);
    }
    return TRUE;
}

BOOL store_set_sync_root(Store *store, const wchar_t *sync_root_dir, BOOL *out_detected_routes) {
    wchar_t canon[STORE_PATH_CAP], effective[STORE_PATH_CAP], routes_w[STORE_PATH_CAP];
    char *sr_u8 = NULL;
    if (out_detected_routes) *out_detected_routes = FALSE;
    if (!store) return FALSE;

    if (sync_root_dir && *sync_root_dir) {
        if (!canonical_dir_win(sync_root_dir, canon)) return FALSE;
        resolve_effective_sync_root(canon, effective);
        if (!store_ensure_dir(effective)) return FALSE;
        if (!store_utf16_to_utf8(effective, &sr_u8, NULL)) return FALSE;
        if (!resolve_routes_path_for_sync_root(sr_u8, routes_w)) {
            free(sr_u8); return FALSE;
        }

        if (GetFileAttributesW(routes_w) != INVALID_FILE_ATTRIBUTES) {
            char *rbuf = NULL;
            size_t rlen = 0;
            CfgSharedRoutes probe;
            cfg_shared_init(&probe);
            if (!store_read_file(routes_w, &rbuf, &rlen, MAX_NOTE_BYTES)) { free(sr_u8); return FALSE; }
            if (rlen > 0 && cfg_shared_parse(rbuf, rlen, &probe) != CFG_OK) {
                free(rbuf); cfg_shared_free(&probe); free(sr_u8); return FALSE;
            }
            free(rbuf);
            cfg_shared_free(&probe);
            if (out_detected_routes) *out_detected_routes = TRUE;
        } else {
            CfgSharedRoutes fresh;
            cfg_shared_init(&fresh);
            cfg_shared_set_default(&fresh, DEFAULT_REL_INBOX);
            if (!write_shared_routes_file(store, &fresh, routes_w)) {
                cfg_shared_free(&fresh); free(sr_u8); return FALSE;
            }
            cfg_shared_free(&fresh);
        }

        if (cfg_local_set_sync_root(&store->local_cfg, sr_u8) != CFG_OK) { free(sr_u8); return FALSE; }
        free(sr_u8);
    } else {
        cfg_local_set_sync_root(&store->local_cfg, NULL);
    }

    if (!store_save_local_config(store)) return FALSE;
    return store_reload(store);
}

BOOL store_set_default_dir(Store *store, const wchar_t *folder_path) {
    wchar_t canon[STORE_PATH_CAP], stored_rel[STORE_PATH_CAP];
    CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
    char *rel_u8 = NULL;
    CfgSharedRoutes next_shared;
    BOOL ok;

    if (!store || !store->has_sync_root || !store->routes_path[0] || !folder_path || !*folder_path) return FALSE;
    if (!canonical_dir_win(folder_path, canon)) return FALSE;
    if (!store_classify_folder(store, canon, &origin, stored_rel) || origin != CFG_ORIGIN_SHARED || !stored_rel[0]) {
        return FALSE;
    }
    if (!store_ensure_dir(canon)) return FALSE;
    if (!store_utf16_to_utf8(stored_rel, &rel_u8, NULL) || !rel_u8) {
        free(rel_u8);
        return FALSE;
    }
    if (cfg_shared_copy(&store->shared_cfg, &next_shared) != CFG_OK) {
        free(rel_u8);
        return FALSE;
    }
    if (cfg_shared_set_default(&next_shared, rel_u8) != CFG_OK) {
        free(rel_u8);
        cfg_shared_free(&next_shared);
        return FALSE;
    }
    free(rel_u8);
    ok = write_shared_routes_file(store, &next_shared, store->routes_path);
    cfg_shared_free(&next_shared);
    if (!ok) return FALSE;
    return store_reload(store);
}

BOOL store_classify_folder(const Store *store, const wchar_t *folder_path,
                           CfgRouteOrigin *out_origin, wchar_t stored_path[STORE_PATH_CAP]) {
    wchar_t canon[STORE_PATH_CAP];
    char *fp_u8 = NULL, *sr_u8 = NULL, *stored_u8 = NULL;
    CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
    CfgResult r;
    if (!store || !folder_path || !*folder_path) return FALSE;
    if (!canonical_dir_win(folder_path, canon)) wcscpy_s(canon, STORE_PATH_CAP, folder_path);
    if (!store_utf16_to_utf8(canon, &fp_u8, NULL)) return FALSE;
    if (store->has_sync_root) store_utf16_to_utf8(store->sync_root, &sr_u8, NULL);
    r = cfg_classify_folder(sr_u8, fp_u8, true, &origin, &stored_u8);
    free(fp_u8);
    free(sr_u8);
    if (r != CFG_OK || !stored_u8) {
        free(stored_u8);
        return FALSE;
    }
    if (out_origin) *out_origin = origin;
    if (stored_path) utf8_to_wide_buf(stored_u8, stored_path, STORE_PATH_CAP);
    free(stored_u8);
    return TRUE;
}

static BOOL relocate_matching_records(Store *store, const wchar_t *norm_tag, unsigned *out_moved_count) {
    size_t i;
    unsigned moved = 0;
    for (i = 0; i < store->record_count; ++i) {
        StoreRecord *rec = &store->records[i];
        wchar_t dest_dir[STORE_PATH_CAP], dest_tag[TAG_NAME_CAP] = L"";
        wchar_t cur_path[STORE_PATH_CAP], target_name[STORE_NAME_CAP], target_path[STORE_PATH_CAP];
        CfgRouteOrigin dest_origin = CFG_ORIGIN_DEFAULT;
        char *data = NULL, *des_u8 = NULL, *id_u8 = NULL, *res_name = NULL;
        size_t data_len = 0;
        WinCollisionCtx ctx;

        if (!rec->persisted || !rec->tags || !rec->tags[0]) continue;
        resolve_dest_for_tags(store, rec->tags, dest_dir, &dest_origin, dest_tag);
        if (!dest_tag[0] || _wcsicmp(dest_tag, norm_tag) != 0) continue;
        if (_wcsicmp(rec->dir, dest_dir) == 0) continue;
        if (!store_record_path(store, rec, cur_path)) continue;
        if (GetFileAttributesW(cur_path) == INVALID_FILE_ATTRIBUTES) continue;
        if (!store_ensure_dir(dest_dir)) return FALSE;
        if (!store_read_file(cur_path, &data, &data_len, MAX_NOTE_BYTES)) return FALSE;

        ctx.dir = dest_dir;
        ctx.self_filename = NULL;
        if (!store_utf16_to_utf8(rec->filename[0] ? rec->filename : rec->id, &des_u8, NULL) ||
            !store_utf16_to_utf8(rec->id, &id_u8, NULL)) {
            free(data); free(des_u8); free(id_u8); return FALSE;
        }
        if (cfg_resolve_filename_collision(des_u8, id_u8, win_file_exists_excluding_self, &ctx, &res_name) != CFG_OK || !res_name) {
            free(data); free(des_u8); free(id_u8); free(res_name); return FALSE;
        }
        utf8_to_wide_buf(res_name, target_name, STORE_NAME_CAP);
        free(des_u8); free(id_u8); free(res_name);

        if (swprintf_s(target_path, STORE_PATH_CAP, L"%s\\%s", dest_dir, target_name) < 0) {
            free(data); return FALSE;
        }
        if (!store_write_atomic(target_path, data, data_len)) {
            free(data); return FALSE;
        }
        {
            unsigned char new_hash[32];
            StoreFileVersion new_ver;
            store_sha256(data, data_len, new_hash);
            free(data);
            self_delete_add(store, cur_path);
            if (!DeleteFileW(cur_path)) {
                self_delete_remove(store, cur_path);
                DeleteFileW(target_path);
                return FALSE;
            }
            file_version_stat(target_path, &new_ver);
            track_upsert(store, rec->id, &new_ver, new_hash, TRUE);
            self_delete_remove(store, target_path);
        }

        wcscpy_s(rec->dir, STORE_PATH_CAP, dest_dir);
        wcscpy_s(rec->filename, STORE_NAME_CAP, target_name);
        make_folder_key(dest_dir, rec->folder_key);
        rec->route_origin = dest_origin;
        wcscpy_s(rec->route_tag, TAG_NAME_CAP, dest_tag);
        ++rec->revision;
        ++moved;
    }
    if (out_moved_count) *out_moved_count = moved;
    return TRUE;
}

BOOL store_assign_tag_route(Store *store, const wchar_t *tag, const wchar_t *folder_path,
                            CfgRouteOrigin *out_origin, unsigned *out_moved_count) {
    wchar_t canon[STORE_PATH_CAP], norm_tag_w[TAG_NAME_CAP];
    char *tag_u8 = NULL, *norm_u8 = NULL, *fp_u8 = NULL;
    CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
    CfgSharedRoutes next_shared;

    if (out_moved_count) *out_moved_count = 0;
    if (!store || !tag || !*tag || !folder_path || !*folder_path) return FALSE;
    if (!store_utf16_to_utf8(tag, &tag_u8, NULL)) return FALSE;
    if (cfg_normalize_tag(tag_u8, &norm_u8) != CFG_OK || !norm_u8) {
        free(tag_u8); free(norm_u8); return FALSE;
    }
    free(tag_u8);
    if (!utf8_to_wide_buf(norm_u8, norm_tag_w, TAG_NAME_CAP)) { free(norm_u8); return FALSE; }

    if (!canonical_dir_win(folder_path, canon) || !store_ensure_dir(canon)) {
        free(norm_u8); return FALSE;
    }
    if (!store_utf16_to_utf8(canon, &fp_u8, NULL)) { free(norm_u8); return FALSE; }

    if (cfg_shared_copy(&store->shared_cfg, &next_shared) != CFG_OK) {
        free(norm_u8); free(fp_u8); return FALSE;
    }

    if (cfg_assign_tag_folder(&store->local_cfg, &next_shared, norm_u8, fp_u8, true, &origin, NULL) != CFG_OK) {
        free(norm_u8); free(fp_u8); cfg_shared_free(&next_shared); return FALSE;
    }
    free(norm_u8);
    free(fp_u8);

    if (origin == CFG_ORIGIN_SHARED) {
        if (!store->has_sync_root || !store->routes_path[0] || !write_shared_routes_file(store, &next_shared, store->routes_path)) {
            cfg_shared_free(&next_shared);
            return FALSE;
        }
    }
    cfg_shared_free(&next_shared);

    if (!store_save_local_config(store)) return FALSE;
    if (out_origin) *out_origin = origin;
    if (!store_reload(store)) return FALSE;
    return relocate_matching_records(store, norm_tag_w, out_moved_count);
}

BOOL store_remove_tag_route(Store *store, const wchar_t *tag, CfgRouteOrigin origin) {
    char *tag_u8 = NULL;
    if (!store || !tag || !*tag) return FALSE;
    if (!store_utf16_to_utf8(tag, &tag_u8, NULL)) return FALSE;

    if (origin == CFG_ORIGIN_SHARED) {
        CfgSharedRoutes next_shared;
        bool removed;
        if (!store->has_sync_root || !store->routes_path[0]) { free(tag_u8); return FALSE; }
        if (cfg_shared_copy(&store->shared_cfg, &next_shared) != CFG_OK) { free(tag_u8); return FALSE; }
        removed = cfg_shared_remove_route(&next_shared, tag_u8);
        free(tag_u8);
        if (removed && !write_shared_routes_file(store, &next_shared, store->routes_path)) {
            cfg_shared_free(&next_shared);
            return FALSE;
        }
        cfg_shared_free(&next_shared);
        return removed ? store_reload(store) : TRUE;
    }

    if (origin == CFG_ORIGIN_LOCAL) {
        bool removed = cfg_local_remove_route(&store->local_cfg, tag_u8);
        free(tag_u8);
        if (!removed) return TRUE;
        if (!store_save_local_config(store)) return FALSE;
        return store_reload(store);
    }

    free(tag_u8);
    return TRUE;
}

size_t store_count_promotable_local_routes(const Store *store) {
    size_t i, count = 0;
    if (!store || !store->has_sync_root) return 0;
    for (i = 0; i < store->configured_route_count; ++i) {
        const StoreFolder *r = &store->configured_routes[i];
        CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
        wchar_t stored[STORE_PATH_CAP] = L"";
        if (r->origin != CFG_ORIGIN_LOCAL || !r->tag[0] || !r->dir[0]) continue;
        if (store_classify_folder(store, r->dir, &origin, stored) && origin == CFG_ORIGIN_SHARED && stored[0]) {
            ++count;
        }
    }
    return count;
}

BOOL store_promote_local_routes(Store *store, const wchar_t *only_tag, size_t *out_promoted) {
    CfgSharedRoutes next_shared;
    size_t i, promoted = 0;
    char *filter_u8 = NULL;
    if (out_promoted) *out_promoted = 0;
    if (!store || !store->has_sync_root || !store->routes_path[0]) return FALSE;
    if (only_tag && *only_tag) {
        char *raw = NULL;
        if (!store_utf16_to_utf8(only_tag, &raw, NULL)) return FALSE;
        if (cfg_normalize_tag(raw, &filter_u8) != CFG_OK || !filter_u8) {
            free(raw);
            free(filter_u8);
            return FALSE;
        }
        free(raw);
    }
    if (cfg_shared_copy(&store->shared_cfg, &next_shared) != CFG_OK) {
        free(filter_u8);
        return FALSE;
    }
    for (i = 0; i < store->configured_route_count; ++i) {
        const StoreFolder *r = &store->configured_routes[i];
        CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
        wchar_t stored[STORE_PATH_CAP] = L"";
        char *tag_u8 = NULL, *rel_u8 = NULL;
        if (r->origin != CFG_ORIGIN_LOCAL || !r->tag[0] || !r->dir[0]) continue;
        if (!store_classify_folder(store, r->dir, &origin, stored) || origin != CFG_ORIGIN_SHARED || !stored[0]) continue;
        if (!store_utf16_to_utf8(r->tag, &tag_u8, NULL)) { cfg_shared_free(&next_shared); free(filter_u8); return FALSE; }
        if (filter_u8 && _stricmp(tag_u8, filter_u8) != 0) {
            free(tag_u8);
            continue;
        }
        if (!store_utf16_to_utf8(stored, &rel_u8, NULL)) {
            free(tag_u8); cfg_shared_free(&next_shared); free(filter_u8); return FALSE;
        }
        if (cfg_shared_set_route(&next_shared, tag_u8, rel_u8) != CFG_OK) {
            free(tag_u8); free(rel_u8); cfg_shared_free(&next_shared); free(filter_u8); return FALSE;
        }
        cfg_shared_add_tag(&next_shared, tag_u8, NULL);
        cfg_local_remove_route(&store->local_cfg, tag_u8);
        free(tag_u8);
        free(rel_u8);
        ++promoted;
    }
    free(filter_u8);
    if (promoted == 0) {
        cfg_shared_free(&next_shared);
        return TRUE;
    }
    if (!write_shared_routes_file(store, &next_shared, store->routes_path)) {
        cfg_shared_free(&next_shared);
        return FALSE;
    }
    cfg_shared_free(&next_shared);
    if (!store_save_local_config(store)) return FALSE;
    if (out_promoted) *out_promoted = promoted;
    return store_reload(store);
}

static int tag_count_compare(const void *a, const void *b) {
    const TagCount *ta = (const TagCount *)a;
    const TagCount *tb = (const TagCount *)b;
    return CompareStringOrdinal(ta->name, -1, tb->name, -1, TRUE) - CSTR_EQUAL;
}

static BOOL catalog_merge_tag(TagCatalog *catalog, const wchar_t *tag, BOOL *out_added) {
    size_t i;
    TagCount *grown;
    if (!tag || !*tag) return TRUE;
    for (i = 0; i < catalog->count; ++i) {
        if (CompareStringOrdinal(catalog->items[i].name, -1, tag, -1, TRUE) == CSTR_EQUAL) return TRUE;
    }
    grown = (TagCount *)realloc(catalog->items, (catalog->count + 1) * sizeof(*grown));
    if (!grown) return FALSE;
    catalog->items = grown;
    wcscpy_s(catalog->items[catalog->count].name, TAG_NAME_CAP, tag);
    catalog->items[catalog->count].uses = 0;
    ++catalog->count;
    *out_added = TRUE;
    return TRUE;
}

BOOL store_build_tag_catalog(const Store *store, TagCatalog *catalog) {
    TagStore ts = {0};
    size_t i;
    BOOL ok = TRUE, added_extra = FALSE;
    memset(catalog, 0, sizeof(*catalog));
    if (!store) return TRUE;
    if (store->record_count > 0) {
        ts.items = (TagRecord *)calloc(store->record_count, sizeof(TagRecord));
        if (!ts.items) return FALSE;
        for (i = 0; i < store->record_count; ++i) {
            if (store->records[i].tags && store->records[i].tags[0]) {
                wcscpy_s(ts.items[ts.count].id, 80, store->records[i].id);
                ts.items[ts.count].tags = _wcsdup(store->records[i].tags);
                if (!ts.items[ts.count].tags) { tags_store_free(&ts); return FALSE; }
                ++ts.count;
            }
        }
        ok = tags_catalog_build(&ts, catalog);
        tags_store_free(&ts);
        if (!ok) return FALSE;
    }
    for (i = 0; i < store->configured_route_count; ++i) {
        if (!catalog_merge_tag(catalog, store->configured_routes[i].tag, &added_extra)) {
            tags_catalog_free(catalog);
            return FALSE;
        }
    }
    if (store->has_sync_root) {
        for (i = 0; i < store->shared_cfg.tag_count; ++i) {
            wchar_t wtag[TAG_NAME_CAP];
            if (utf8_to_wide_buf(store->shared_cfg.tags[i], wtag, TAG_NAME_CAP)) {
                if (!catalog_merge_tag(catalog, wtag, &added_extra)) {
                    tags_catalog_free(catalog);
                    return FALSE;
                }
            }
        }
    }
    if (added_extra && catalog->count > 1) {
        qsort(catalog->items, catalog->count, sizeof(*catalog->items), tag_count_compare);
    }
    return TRUE;
}

/* --------------------------------------------------------------------------
 * External Change Reconciliation (Parity with macOS Store.m)
 * -------------------------------------------------------------------------- */

typedef struct ReconcilePathList {
    wchar_t (*keys)[STORE_PATH_CAP];
    size_t count;
    size_t cap;
} ReconcilePathList;

typedef struct DiscoveredFile {
    wchar_t path[STORE_PATH_CAP];
    wchar_t filename[STORE_NAME_CAP];
    wchar_t stem[STORE_NAME_CAP];
    wchar_t id[STORE_ID_CAP];
    wchar_t inferred_tag[TAG_NAME_CAP];
    size_t folder_idx;
    StoreFileVersion version;
    unsigned char hash[32];
    FILETIME ft_creation;
    char *raw;
    size_t raw_len;
    BOOL oversized;
    BOOL invalid_utf8;
    BOOL consumed;
    struct DiscoveredFile *next;
} DiscoveredFile;

typedef struct ReconcileScratch {
    wchar_t (*tracked_keys)[STORE_PATH_CAP];
    BOOL *seen_existing;
    BOOL *folder_scanned;
    BOOL *to_remove;
    ReconcilePathList changed_keys;
    ReconcilePathList changed_parents;
    ReconcilePathList scanned_folder_keys;
    DiscoveredFile *discovered_head;
    DiscoveredFile *discovered_tail;
    wchar_t path_buf[STORE_PATH_CAP];
    wchar_t key_buf[STORE_PATH_CAP];
    wchar_t pattern_buf[STORE_PATH_CAP];
    wchar_t inferred_buf[TAG_NAME_CAP];
} ReconcileScratch;

static BOOL path_list_contains(const ReconcilePathList *list, const wchar_t *key) {
    size_t i;
    for (i = 0; i < list->count; ++i) {
        if (wcscmp(list->keys[i], key) == 0) return TRUE;
    }
    return FALSE;
}

static BOOL path_list_add(ReconcilePathList *list, const wchar_t *key) {
    if (!key || !*key) return TRUE;
    if (path_list_contains(list, key)) return TRUE;
    if (list->count == list->cap) {
        size_t next = list->cap ? list->cap * 2 : 16;
        wchar_t (*g)[STORE_PATH_CAP] = (wchar_t (*)[STORE_PATH_CAP])realloc(list->keys, next * sizeof(*g));
        if (!g) return FALSE;
        list->keys = g;
        list->cap = next;
    }
    wcscpy_s(list->keys[list->count], STORE_PATH_CAP, key);
    ++list->count;
    return TRUE;
}

static BOOL append_id_list(wchar_t (**arr)[STORE_ID_CAP], size_t *count, const wchar_t *id) {
    wchar_t (*g)[STORE_ID_CAP] = (wchar_t (*)[STORE_ID_CAP])realloc(*arr, (*count + 1) * sizeof(*g));
    if (!g) return FALSE;
    *arr = g;
    wcscpy_s((*arr)[*count], STORE_ID_CAP, id);
    ++(*count);
    return TRUE;
}

static BOOL append_conflict(StoreExternalChanges *changes, const wchar_t *id, BOOL deleted) {
    size_t i;
    StoreConflictItem *g;
    for (i = 0; i < changes->conflict_count; ++i) {
        if (wcscmp(changes->conflicts[i].id, id) == 0) {
            if (deleted) changes->conflicts[i].deleted = TRUE;
            return TRUE;
        }
    }
    g = (StoreConflictItem *)realloc(changes->conflicts, (changes->conflict_count + 1) * sizeof(*g));
    if (!g) return FALSE;
    changes->conflicts = g;
    wcscpy_s(changes->conflicts[changes->conflict_count].id, STORE_ID_CAP, id);
    changes->conflicts[changes->conflict_count].deleted = deleted;
    ++changes->conflict_count;
    return TRUE;
}

static BOOL append_discovered(ReconcileScratch *sc, DiscoveredFile *item) {
    item->next = NULL;
    if (sc->discovered_tail) {
        sc->discovered_tail->next = item;
    } else {
        sc->discovered_head = item;
    }
    sc->discovered_tail = item;
    return TRUE;
}

static void free_reconcile_scratch(ReconcileScratch *sc) {
    DiscoveredFile *df;
    if (!sc) return;
    free(sc->tracked_keys);
    free(sc->seen_existing);
    free(sc->folder_scanned);
    free(sc->to_remove);
    free(sc->changed_keys.keys);
    free(sc->changed_parents.keys);
    free(sc->scanned_folder_keys.keys);
    df = sc->discovered_head;
    while (df) {
        DiscoveredFile *next = df->next;
        free(df->raw);
        free(df);
        df = next;
    }
    free(sc);
}

void store_external_changes_free(StoreExternalChanges *changes) {
    if (!changes) return;
    free(changes->added_ids);
    free(changes->updated_ids);
    free(changes->removed_ids);
    free(changes->conflicts);
    memset(changes, 0, sizeof(*changes));
}

BOOL store_external_changes_any(const StoreExternalChanges *changes) {
    if (!changes) return FALSE;
    return changes->routes_changed ||
           changes->added_count > 0 ||
           changes->updated_count > 0 ||
           changes->removed_count > 0 ||
           changes->conflict_count > 0;
}

static void reconcile_routes_json(Store *store, ReconcileScratch *sc,
                                  BOOL check_filter, StoreExternalChanges *out_changes) {
    const wchar_t *slash;
    BOOL should_check = TRUE;
    StoreFileVersion cur_ver;
    char *rdata = NULL;
    size_t rlen = 0;
    unsigned char cur_hash[32];
    CfgSharedRoutes next_shared;
    const char *def_rel_c;
    char *def_u8 = NULL;
    wchar_t *next_active = NULL;
    StoreFolder *next_folders = NULL, *next_routes = NULL;
    size_t next_fcount = 0, next_rcount = 0;

    if (!store->has_sync_root || !store->routes_path[0]) return;
    if (check_filter) {
        make_path_key(store->routes_path, sc->key_buf);
        should_check = path_list_contains(&sc->changed_keys, sc->key_buf);
        if (!should_check) {
            wcscpy_s(sc->path_buf, STORE_PATH_CAP, store->routes_path);
            slash = wcsrchr(sc->path_buf, L'\\');
            if (slash && slash > sc->path_buf) {
                sc->path_buf[slash - sc->path_buf] = L'\0';
                make_folder_key(sc->path_buf, sc->key_buf);
                should_check = path_list_contains(&sc->changed_parents, sc->key_buf);
            }
        }
    }
    if (!should_check) return;

    file_version_stat(store->routes_path, &cur_ver);
    if (file_version_equal(&cur_ver, &store->routes_version)) return;

    if (!cur_ver.exists) {
        store->routes_version = cur_ver;
        store->has_routes_hash = FALSE;
        memset(store->routes_hash, 0, 32);
        return;
    }

    if (!store_read_file(store->routes_path, &rdata, &rlen, MAX_NOTE_BYTES)) return;
    store_sha256(rdata, rlen, cur_hash);
    if (store->has_routes_hash && memcmp(cur_hash, store->routes_hash, 32) == 0) {
        store->routes_version = cur_ver;
        free(rdata);
        return;
    }

    cfg_shared_init(&next_shared);
    if (rlen > 0 && cfg_shared_parse(rdata, rlen, &next_shared) != CFG_OK) {
        cfg_shared_free(&next_shared);
        free(rdata);
        return;
    }
    free(rdata);

    def_rel_c = (next_shared.default_dir && next_shared.default_dir[0]) ? next_shared.default_dir : DEFAULT_REL_INBOX;
    if (cfg_path_resolve(store->local_cfg.sync_root, def_rel_c, CFG_SEP_WINDOWS, &def_u8) != CFG_OK || !def_u8) {
        free(def_u8);
        cfg_shared_free(&next_shared);
        return;
    }
    next_active = (wchar_t *)calloc(STORE_PATH_CAP, sizeof(wchar_t));
    if (!next_active || !utf8_to_wide_buf(def_u8, next_active, STORE_PATH_CAP) || !store_ensure_dir(next_active)) {
        free(next_active);
        free(def_u8);
        cfg_shared_free(&next_shared);
        return;
    }
    free(def_u8);

    if (!collect_folders_and_routes(&store->local_cfg, &next_shared, next_active,
                                    &next_folders, &next_fcount, &next_routes, &next_rcount)) {
        free(next_active);
        cfg_shared_free(&next_shared);
        return;
    }

    cfg_shared_free(&store->shared_cfg);
    store->shared_cfg = next_shared;
    wcscpy_s(store->active_dir, STORE_PATH_CAP, next_active);
    free(next_active);
    utf8_to_wide_buf(def_rel_c, store->default_rel, STORE_PATH_CAP);
    free(store->folders);
    store->folders = next_folders;
    store->folder_count = next_fcount;
    free(store->configured_routes);
    store->configured_routes = next_routes;
    store->configured_route_count = next_rcount;
    store->routes_version = cur_ver;
    memcpy(store->routes_hash, cur_hash, 32);
    store->has_routes_hash = TRUE;
    out_changes->routes_changed = TRUE;
}

static BOOL reconcile_scan_folder(Store *store, size_t fi, size_t orig_record_count,
                                  ReconcileScratch *sc,
                                  StoreDirtyCallback is_dirty, void *dirty_ctx,
                                  StoreExternalChanges *out_changes) {
    const StoreFolder *folder = &store->folders[fi];
    DWORD attr = GetFileAttributesW(folder->dir);
    char *dir_u8 = NULL;
    WIN32_FIND_DATAW fd;
    HANDLE find;

    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return TRUE;

    sc->inferred_buf[0] = L'\0';
    if (store_utf16_to_utf8(folder->dir, &dir_u8, NULL)) {
        const char *inf = cfg_infer_tag_for_folder(&store->local_cfg,
                                                   store->has_sync_root ? &store->shared_cfg : NULL,
                                                   dir_u8, true);
        if (inf) utf8_to_wide_buf(inf, sc->inferred_buf, TAG_NAME_CAP);
        free(dir_u8);
    }

    if (swprintf_s(sc->pattern_buf, STORE_PATH_CAP, L"%s\\*.md", folder->dir) < 0) return TRUE;
    find = FindFirstFileW(sc->pattern_buf, &fd);
    if (find == INVALID_HANDLE_VALUE) return TRUE;

    do {
        size_t fn_len, ri, match_idx = (size_t)-1;
        unsigned long long fsize;
        StoreFileVersion fver;

        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (fd.cFileName[0] == L'.') continue;
        if (!fd.nFileSizeHigh && !fd.nFileSizeLow) continue;
        fn_len = wcslen(fd.cFileName);
        if (fn_len < 4 || fn_len >= STORE_NAME_CAP || _wcsicmp(fd.cFileName + fn_len - 3, L".md") != 0) continue;
        if (swprintf_s(sc->path_buf, STORE_PATH_CAP, L"%s\\%s", folder->dir, fd.cFileName) < 0) continue;

        make_path_key(sc->path_buf, sc->key_buf);
        for (ri = 0; ri < orig_record_count; ++ri) {
            if (wcscmp(sc->tracked_keys[ri], sc->key_buf) == 0) {
                match_idx = ri;
                break;
            }
        }

        file_version_stat(sc->path_buf, &fver);
        fsize = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;

        if (match_idx != (size_t)-1) {
            StoreRecord *existing = &store->records[match_idx];
            StoreTrackEntry *te = track_find(store, existing->id);
            char *data = NULL;
            size_t data_len = 0;
            unsigned char fhash[32];
            MdDoc doc;
            BOOL dirty;

            sc->seen_existing[match_idx] = TRUE;
            if (te && file_version_equal(&fver, &te->version)) continue;

            if (fsize > MAX_NOTE_BYTES) {
                dirty = is_dirty ? is_dirty(existing->id, dirty_ctx) : FALSE;
                if (dirty) {
                    if (!append_conflict(out_changes, existing->id, FALSE)) { FindClose(find); return FALSE; }
                } else {
                    track_upsert(store, existing->id, &fver, NULL, FALSE);
                    ++existing->revision;
                    if (!append_id_list(&out_changes->updated_ids, &out_changes->updated_count, existing->id)) {
                        FindClose(find); return FALSE;
                    }
                }
                continue;
            }

            if (!store_read_file(sc->path_buf, &data, &data_len, MAX_NOTE_BYTES)) {
                continue;
            }
            if (data_len > 0 && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, (int)data_len, NULL, 0) <= 0) {
                free(data);
                dirty = is_dirty ? is_dirty(existing->id, dirty_ctx) : FALSE;
                if (dirty) {
                    if (!append_conflict(out_changes, existing->id, FALSE)) { FindClose(find); return FALSE; }
                } else {
                    track_upsert(store, existing->id, &fver, NULL, FALSE);
                    ++existing->revision;
                    if (!append_id_list(&out_changes->updated_ids, &out_changes->updated_count, existing->id)) {
                        FindClose(find); return FALSE;
                    }
                }
                continue;
            }

            store_sha256(data, data_len, fhash);
            if (te && te->has_hash && memcmp(fhash, te->hash, 32) == 0) {
                te->version = fver;
                free(data);
                continue;
            }

            if (md_doc_parse(data, data_len, &doc) != MD_OK) {
                free(data);
                continue;
            }
            free(data);

            if ((!doc.title || is_blank_utf8(doc.title, strlen(doc.title))) &&
                is_blank_utf8(md_doc_body(&doc), doc.body_len)) {
                md_doc_free(&doc);
                sc->seen_existing[match_idx] = FALSE;
                continue;
            }

            dirty = is_dirty ? is_dirty(existing->id, dirty_ctx) : FALSE;
            if (dirty) {
                if (!append_conflict(out_changes, existing->id, FALSE)) {
                    md_doc_free(&doc); FindClose(find); return FALSE;
                }
            } else {
                populate_record_from_doc(existing, &doc, existing->filename, sc->inferred_buf);
                existing->route_origin = folder->origin;
                wcscpy_s(existing->route_tag, TAG_NAME_CAP, sc->inferred_buf);
                wcscpy_s(existing->folder_key, STORE_PATH_CAP, folder->folder_key);
                track_upsert(store, existing->id, &fver, fhash, TRUE);
                ++existing->revision;
                if (!append_id_list(&out_changes->updated_ids, &out_changes->updated_count, existing->id)) {
                    md_doc_free(&doc); FindClose(find); return FALSE;
                }
            }
            md_doc_free(&doc);
            continue;
        }

        /* Unmatched file -> candidate newly discovered note or moved note */
        {
            DiscoveredFile *df = (DiscoveredFile *)calloc(1, sizeof(*df));
            if (!df) { FindClose(find); return FALSE; }
            wcscpy_s(df->path, STORE_PATH_CAP, sc->path_buf);
            wcscpy_s(df->filename, STORE_NAME_CAP, fd.cFileName);
            wcsncpy_s(df->stem, STORE_NAME_CAP, fd.cFileName, fn_len - 3);
            wcscpy_s(df->inferred_tag, TAG_NAME_CAP, sc->inferred_buf);
            df->folder_idx = fi;
            df->version = fver;
            df->ft_creation = fd.ftCreationTime;

            if (fsize > MAX_NOTE_BYTES) {
                df->oversized = TRUE;
                if (!append_discovered(sc, df)) { free(df); FindClose(find); return FALSE; }
                continue;
            }
            if (!store_read_file(sc->path_buf, &df->raw, &df->raw_len, MAX_NOTE_BYTES)) {
                free(df);
                continue;
            }
            if (df->raw_len > 0 &&
                MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, df->raw, (int)df->raw_len, NULL, 0) <= 0) {
                free(df->raw);
                df->raw = NULL;
                df->raw_len = 0;
                df->invalid_utf8 = TRUE;
                if (!append_discovered(sc, df)) { free(df); FindClose(find); return FALSE; }
                continue;
            }
            {
                MdDoc doc;
                if (md_doc_parse(df->raw, df->raw_len, &doc) != MD_OK) {
                    free(df->raw);
                    free(df);
                    continue;
                }
                if ((!doc.title || is_blank_utf8(doc.title, strlen(doc.title))) &&
                    is_blank_utf8(md_doc_body(&doc), doc.body_len)) {
                    md_doc_free(&doc);
                    free(df->raw);
                    free(df);
                    continue;
                }
                if (doc.id && doc.id[0]) utf8_to_wide_buf(doc.id, df->id, STORE_ID_CAP);
                md_doc_free(&doc);
            }
            store_sha256(df->raw, df->raw_len, df->hash);
            if (!append_discovered(sc, df)) {
                free(df->raw);
                free(df);
                FindClose(find);
                return FALSE;
            }
        }
    } while (FindNextFileW(find, &fd));

    FindClose(find);
    return TRUE;
}

BOOL store_reconcile_external(Store *store,
                              const wchar_t *const *changed_paths, size_t changed_count,
                              StoreDirtyCallback is_dirty, void *dirty_ctx,
                              StoreExternalChanges *out_changes) {
    ReconcileScratch *sc;
    size_t i, orig_count;
    DiscoveredFile *df;
    BOOL scan_all, has_missing = FALSE, any_scanned = FALSE;

    if (!out_changes) return FALSE;
    memset(out_changes, 0, sizeof(*out_changes));
    if (!store) return FALSE;

    self_delete_prune(store);
    if (changed_paths != NULL && changed_count == 0) return TRUE;

    sc = (ReconcileScratch *)calloc(1, sizeof(*sc));
    if (!sc) return FALSE;

    if (changed_paths != NULL) {
        for (i = 0; i < changed_count; ++i) {
            const wchar_t *slash;
            if (!changed_paths[i] || !*changed_paths[i]) continue;
            make_path_key(changed_paths[i], sc->key_buf);
            if (!path_list_add(&sc->changed_keys, sc->key_buf)) goto fail;
            wcscpy_s(sc->path_buf, STORE_PATH_CAP, changed_paths[i]);
            slash = wcsrchr(sc->path_buf, L'\\');
            if (!slash) slash = wcsrchr(sc->path_buf, L'/');
            if (slash && slash > sc->path_buf) {
                size_t plen = (size_t)(slash - sc->path_buf);
                if (plen == 2 && sc->path_buf[1] == L':') plen = 3;
                sc->path_buf[plen] = L'\0';
                make_folder_key(sc->path_buf, sc->key_buf);
                if (!path_list_add(&sc->changed_parents, sc->key_buf)) goto fail;
            }
        }
    }

    reconcile_routes_json(store, sc, changed_paths != NULL, out_changes);

    scan_all = (changed_paths == NULL || out_changes->routes_changed);
    if (store->folder_count > 0) {
        sc->folder_scanned = (BOOL *)calloc(store->folder_count, sizeof(BOOL));
        if (!sc->folder_scanned) goto fail;
        for (i = 0; i < store->folder_count; ++i) {
            if (scan_all ||
                path_list_contains(&sc->changed_keys, store->folders[i].folder_key) ||
                path_list_contains(&sc->changed_parents, store->folders[i].folder_key)) {
                sc->folder_scanned[i] = TRUE;
                if (!path_list_add(&sc->scanned_folder_keys, store->folders[i].folder_key)) goto fail;
                any_scanned = TRUE;
            }
        }
    }

    if (!any_scanned && !out_changes->routes_changed) {
        free_reconcile_scratch(sc);
        return TRUE;
    }

    orig_count = store->record_count;
    if (orig_count > 0) {
        sc->tracked_keys = (wchar_t (*)[STORE_PATH_CAP])calloc(orig_count, sizeof(*sc->tracked_keys));
        sc->seen_existing = (BOOL *)calloc(orig_count, sizeof(BOOL));
        sc->to_remove = (BOOL *)calloc(orig_count, sizeof(BOOL));
        if (!sc->tracked_keys || !sc->seen_existing || !sc->to_remove) goto fail;
        for (i = 0; i < orig_count; ++i) {
            if (store_record_path(store, &store->records[i], sc->path_buf)) {
                make_path_key(sc->path_buf, sc->tracked_keys[i]);
            }
        }
    }

    for (i = 0; i < store->folder_count; ++i) {
        if (sc->folder_scanned[i]) {
            if (!reconcile_scan_folder(store, i, orig_count, sc, is_dirty, dirty_ctx, out_changes)) goto fail;
        }
    }

    for (i = 0; i < orig_count; ++i) {
        if (path_list_contains(&sc->scanned_folder_keys, store->records[i].folder_key) && !sc->seen_existing[i]) {
            has_missing = TRUE;
            break;
        }
    }
    if (has_missing) {
        for (i = 0; i < store->folder_count; ++i) {
            if (!sc->folder_scanned[i]) {
                sc->folder_scanned[i] = TRUE;
                if (!path_list_add(&sc->scanned_folder_keys, store->folders[i].folder_key)) goto fail;
                if (!reconcile_scan_folder(store, i, orig_count, sc, is_dirty, dirty_ctx, out_changes)) goto fail;
            }
        }
    }

    /* Resolve missing records: cross-folder external move vs external deletion */
    for (i = 0; i < orig_count; ++i) {
        StoreRecord *rec = &store->records[i];
        DiscoveredFile *match_df = NULL;
        BOOL dirty;
        if (!path_list_contains(&sc->scanned_folder_keys, rec->folder_key) || sc->seen_existing[i]) continue;

        for (df = sc->discovered_head; df; df = df->next) {
            if (!df->consumed && df->id[0] && wcscmp(df->id, rec->id) == 0) {
                match_df = df;
                break;
            }
        }

        dirty = is_dirty ? is_dirty(rec->id, dirty_ctx) : FALSE;
        if (match_df != NULL) {
            const StoreFolder *dest_folder = &store->folders[match_df->folder_idx];
            match_df->consumed = TRUE;
            if (dirty) {
                StoreTrackEntry *te = track_find(store, rec->id);
                if (!te) te = track_upsert(store, rec->id, NULL, NULL, FALSE);
                if (te) {
                    te->has_pending_reloc = TRUE;
                    wcscpy_s(te->reloc_dir, STORE_PATH_CAP, dest_folder->dir);
                    wcscpy_s(te->reloc_filename, STORE_NAME_CAP, match_df->filename);
                    wcscpy_s(te->reloc_folder_key, STORE_PATH_CAP, dest_folder->folder_key);
                    te->reloc_origin = dest_folder->origin;
                    wcscpy_s(te->reloc_tag, TAG_NAME_CAP, match_df->inferred_tag);
                }
                if (!append_conflict(out_changes, rec->id, FALSE)) goto fail;
            } else {
                MdDoc doc;
                if (match_df->raw && md_doc_parse(match_df->raw, match_df->raw_len, &doc) == MD_OK) {
                    populate_record_from_doc(rec, &doc, match_df->filename, match_df->inferred_tag);
                    md_doc_free(&doc);
                }
                wcscpy_s(rec->dir, STORE_PATH_CAP, dest_folder->dir);
                wcscpy_s(rec->filename, STORE_NAME_CAP, match_df->filename);
                rec->route_origin = dest_folder->origin;
                wcscpy_s(rec->route_tag, TAG_NAME_CAP, match_df->inferred_tag);
                wcscpy_s(rec->folder_key, STORE_PATH_CAP, dest_folder->folder_key);
                track_upsert(store, rec->id, &match_df->version, match_df->hash, TRUE);
                ++rec->revision;
                if (!append_id_list(&out_changes->updated_ids, &out_changes->updated_count, rec->id)) goto fail;
            }
        } else {
            if (dirty) {
                if (!append_conflict(out_changes, rec->id, TRUE)) goto fail;
            } else {
                sc->to_remove[i] = TRUE;
                if (!append_id_list(&out_changes->removed_ids, &out_changes->removed_count, rec->id)) goto fail;
            }
        }
    }

    /* Compact cleanly deleted records */
    if (orig_count > 0) {
        size_t write_idx = 0;
        for (i = 0; i < orig_count; ++i) {
            if (sc->to_remove[i]) {
                track_remove(store, store->records[i].id);
                store_remove_window_state(store, store->records[i].id);
                store_record_free_fields(&store->records[i]);
            } else {
                if (write_idx != i) store->records[write_idx] = store->records[i];
                ++write_idx;
            }
        }
        store->record_count = write_idx;
    }

    /* Add remaining discovered files as new records */
    for (df = sc->discovered_head; df; df = df->next) {
        const StoreFolder *folder = &store->folders[df->folder_idx];
        wchar_t cand_id[STORE_ID_CAP];
        StoreRecord rec;
        if (df->consumed) continue;

        wcscpy_s(cand_id, STORE_ID_CAP, df->id[0] ? df->id : df->stem);
        if (!cand_id[0] || id_seen(store->records, store->record_count, cand_id)) {
            unsigned suffix = 2;
            wcsncpy_s(cand_id, STORE_ID_CAP, df->stem, STORE_ID_CAP - 1);
            while (id_seen(store->records, store->record_count, cand_id)) {
                wchar_t base[64];
                wcsncpy_s(base, 64, df->stem, 60);
                swprintf_s(cand_id, STORE_ID_CAP, L"%s~%u", base, suffix++);
            }
        }

        memset(&rec, 0, sizeof(rec));
        wcscpy_s(rec.id, STORE_ID_CAP, cand_id);
        wcscpy_s(rec.filename, STORE_NAME_CAP, df->filename);
        wcscpy_s(rec.dir, STORE_PATH_CAP, folder->dir);
        wcscpy_s(rec.folder_key, STORE_PATH_CAP, folder->folder_key);
        rec.route_origin = folder->origin;
        wcscpy_s(rec.route_tag, TAG_NAME_CAP, df->inferred_tag);
        rec.persisted = TRUE;

        if (df->oversized || df->invalid_utf8) {
            rec.display_title = _wcsdup(df->stem);
            rec.created_day = resolve_created_day(NULL, rec.id, &df->ft_creation);
        } else {
            MdDoc doc;
            if (!df->raw || md_doc_parse(df->raw, df->raw_len, &doc) != MD_OK) continue;
            populate_record_from_doc(&rec, &doc, df->filename, df->inferred_tag);
            rec.created_day = resolve_created_day(&doc, rec.id, &df->ft_creation);
            md_doc_free(&doc);
        }

        if (store->record_count == store->record_cap) {
            size_t next = store->record_cap ? store->record_cap * 2 : 32;
            StoreRecord *g = (StoreRecord *)realloc(store->records, next * sizeof(*g));
            if (!g) { store_record_free_fields(&rec); goto fail; }
            store->records = g;
            store->record_cap = next;
        }
        store->records[store->record_count++] = rec;
        track_upsert(store, rec.id, &df->version, df->hash, !df->oversized && !df->invalid_utf8);
        if (!append_id_list(&out_changes->added_ids, &out_changes->added_count, rec.id)) goto fail;
    }

    if (out_changes->added_count > 0 && store->record_count > 1) {
        qsort(store->records, store->record_count, sizeof(*store->records), compare_records);
    }

    free_reconcile_scratch(sc);
    return TRUE;

fail:
    free_reconcile_scratch(sc);
    store_external_changes_free(out_changes);
    return FALSE;
}
