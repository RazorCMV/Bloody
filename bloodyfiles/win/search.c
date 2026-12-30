#include <windows.h>
#include <shlwapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

int64_t blood_bf_local(int64_t unix_s);

#define BLOCK 4096
#define BLOCKS 4096
#define BATCH 20000

typedef struct { char *name; uint32_t attr; uint64_t size; int64_t when; } Found;
typedef struct Folder { struct Folder *next; wchar_t path[]; } Folder;
typedef struct { LONG generation; wchar_t *root, *needle; int wild, hidden, dots; } Search;

static SRWLOCK lock = SRWLOCK_INIT;
static volatile LONG generation, running;
static Found *blocks[BLOCKS];
#define AT(i) blocks[(i) / BLOCK][(i) % BLOCK]
static int found_count, taken_from, taken_to;

static Folder *folder(const wchar_t *dir, const wchar_t *name) {
    size_t a = wcslen(dir), b = wcslen(name);
    Folder *f = malloc(sizeof *f + (a + b + 2) * sizeof(wchar_t));
    if (!f) return NULL;
    f->next = NULL;
    memcpy(f->path, dir, a * sizeof(wchar_t));
    if (a && b && f->path[a - 1] != L'\\') f->path[a++] = L'\\';
    memcpy(f->path + a, name, (b + 1) * sizeof(wchar_t));
    return f;
}

static int keep(Search *s, const wchar_t *under, const WIN32_FIND_DATAW *d) {
    wchar_t *full = NULL;
    size_t a = wcslen(under), b = wcslen(d->cFileName);
    full = malloc((a + b + 2) * sizeof *full);
    if (!full) return 0;
    memcpy(full, under, a * sizeof *full);
    if (a) full[a++] = L'\\';
    memcpy(full + a, d->cFileName, (b + 1) * sizeof *full);
    int n = WideCharToMultiByte(CP_UTF8, 0, full, -1, NULL, 0, NULL, NULL);
    char *name = n > 0 ? malloc((size_t)n) : NULL;
    if (name) WideCharToMultiByte(CP_UTF8, 0, full, -1, name, n, NULL, NULL);
    free(full);
    if (!name) return 0;
    ULARGE_INTEGER t = { .LowPart = d->ftLastWriteTime.dwLowDateTime, .HighPart = d->ftLastWriteTime.dwHighDateTime };
    int more = 0;
    AcquireSRWLockExclusive(&lock);
    if (s->generation == generation && found_count < BLOCK * BLOCKS &&
        (blocks[found_count / BLOCK] || (blocks[found_count / BLOCK] = malloc(BLOCK * sizeof(Found))))) {
        AT(found_count) = (Found){ name, d->dwFileAttributes, ((uint64_t)d->nFileSizeHigh << 32) | d->nFileSizeLow,
                                   blood_bf_local((int64_t)(t.QuadPart / 10000000ULL) - 11644473600LL) };
        found_count++;
        name = NULL;
        more = 1;
    }
    ReleaseSRWLockExclusive(&lock);
    free(name);
    return more;
}

static DWORD WINAPI walk(void *arg) {
    Search *s = arg;
    size_t root = wcslen(s->root);
    Folder *head = folder(s->root, L""), *tail = head;
    int going = 1;
    while (head && going && s->generation == generation) {
        Folder *now = head;
        Folder *pattern = folder(now->path, L"*");
        WIN32_FIND_DATAW d;
        HANDLE h = pattern ? FindFirstFileExW(pattern->path, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH)
                           : INVALID_HANDLE_VALUE;
        free(pattern);
        if (h != INVALID_HANDLE_VALUE) {
            const wchar_t *under = now->path + root;
            while (*under == L'\\') under++;
            do {
                if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
                if (!s->hidden && (d.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)) continue;
                if (!s->dots && d.cFileName[0] == L'.') continue;
                int hit = s->wild ? PathMatchSpecW(d.cFileName, s->needle)
                                  : FindStringOrdinal(FIND_FROMSTART, d.cFileName, -1, s->needle, -1, TRUE) >= 0;
                if (hit) going = keep(s, under, &d);
                if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                    Folder *next = folder(now->path, d.cFileName);
                    if (next) { tail->next = next; tail = next; }
                }
            } while (going && s->generation == generation && FindNextFileW(h, &d));
            FindClose(h);
        }
        head = now->next;
        free(now);
    }
    while (head) { Folder *next = head->next; free(head); head = next; }
    AcquireSRWLockExclusive(&lock);
    if (s->generation == generation) running = 0;
    ReleaseSRWLockExclusive(&lock);
    free(s->root);
    free(s->needle);
    free(s);
    return 0;
}

static wchar_t *wide(const uint8_t *p, size_t len) {
    int n = len ? MultiByteToWideChar(CP_UTF8, 0, (const char *)p, (int)len, NULL, 0) : 0;
    wchar_t *w = calloc((size_t)n + 1, sizeof *w);
    if (w && n) MultiByteToWideChar(CP_UTF8, 0, (const char *)p, (int)len, w, n);
    return w;
}

void blood_bf_search_stop(void) {
    AcquireSRWLockExclusive(&lock);
    InterlockedIncrement(&generation);
    for (int k = 0; k < found_count; k++) free(AT(k).name);
    for (int k = 0; k < BLOCKS && blocks[k]; k++) { free(blocks[k]); blocks[k] = NULL; }
    found_count = taken_from = taken_to = 0;
    running = 0;
    ReleaseSRWLockExclusive(&lock);
}

void blood_bf_search_start(const uint8_t *dir, size_t dir_len, const uint8_t *needle, size_t len, uint32_t flags) {
    blood_bf_search_stop();
    Search *s = calloc(1, sizeof *s);
    if (!s) return;
    s->root = wide(dir, dir_len);
    s->needle = wide(needle, len);
    if (!s->root || !s->needle || !s->root[0] || !s->needle[0]) { free(s->root); free(s->needle); free(s); return; }
    s->wild = wcschr(s->needle, L'*') || wcschr(s->needle, L'?');
    s->hidden = flags & 1;
    s->dots = (flags & 2) != 0;
    s->generation = generation;
    running = 1;
    HANDLE t = CreateThread(NULL, 0, walk, s, 0, NULL);
    if (!t) { running = 0; free(s->root); free(s->needle); free(s); return; }
    CloseHandle(t);
}

uint32_t blood_bf_search_running(void) { return running || taken_to < found_count; }
uint32_t blood_bf_search_take(void) {
    AcquireSRWLockShared(&lock);
    taken_from = taken_to;
    taken_to = found_count - taken_from > BATCH ? taken_from + BATCH : found_count;
    ReleaseSRWLockShared(&lock);
    return (uint32_t)(taken_to - taken_from);
}
// Only the window's thread starts and stops searches, so entries taken cannot go away under it.
static const Found *one(uint32_t i) { return taken_from + (int)i < taken_to ? &AT(taken_from + i) : NULL; }
uint32_t blood_bf_search_name_len(uint32_t i) { const Found *f = one(i); return f ? (uint32_t)strlen(f->name) : 0; }
uint32_t blood_bf_search_name_byte(uint32_t i, uint32_t k) { const Found *f = one(i); return f ? (uint8_t)f->name[k] : 0; }
uint32_t blood_bf_search_attr(uint32_t i) { const Found *f = one(i); return f ? f->attr : 0; }
uint64_t blood_bf_search_size(uint32_t i) { const Found *f = one(i); return f ? f->size : 0; }
int64_t blood_bf_search_time(uint32_t i) { const Found *f = one(i); return f ? f->when : 0; }
