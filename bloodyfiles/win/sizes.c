#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define MOST 4000

typedef struct { char name[780]; uint64_t bytes; uint32_t folder; } Sized;
static Sized *out;
static volatile LONG count, finished, wanted;
static SRWLOCK lock = SRWLOCK_INIT;

static wchar_t *join(const wchar_t *a, const wchar_t *b) {
    size_t n = wcslen(a), m = wcslen(b);
    wchar_t *w = malloc((n + m + 3) * sizeof *w);
    if (!w) return NULL;
    memcpy(w, a, n * sizeof *w);
    if (n && w[n - 1] != L'\\') w[n++] = L'\\';
    memcpy(w + n, b, (m + 1) * sizeof *w);
    return w;
}

static uint64_t total(const wchar_t *dir, LONG stamp, int depth) {
    uint64_t sum = 0;
    wchar_t *pattern = join(dir, L"*");
    if (!pattern || depth > 100) { free(pattern); return 0; }
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileExW(pattern, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    free(pattern);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            wchar_t *inner = join(dir, d.cFileName);
            if (inner) sum += total(inner, stamp, depth + 1);
            free(inner);
        } else sum += ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    } while (stamp == wanted && FindNextFileW(h, &d));
    FindClose(h);
    return sum;
}

typedef struct { wchar_t *dir; LONG stamp; } Walk;

static DWORD WINAPI walk(void *arg) {
    Walk *w = arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (int folders = 0; folders < 2; folders++) {
        wchar_t *pattern = join(w->dir, L"*");
        WIN32_FIND_DATAW d;
        HANDLE h = pattern ? FindFirstFileExW(pattern, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH)
                           : INVALID_HANDLE_VALUE;
        free(pattern);
        if (h == INVALID_HANDLE_VALUE) break;
        do {
            int folder = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (folder != folders || !wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
            uint64_t bytes = ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
            if (folder) {
                bytes = 0;
                wchar_t *inner = join(w->dir, d.cFileName);
                if (inner && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) bytes = total(inner, w->stamp, 0);
                free(inner);
            }
            AcquireSRWLockExclusive(&lock);
            if (w->stamp == wanted && count < MOST) {
                Sized *s = &out[count];
                if (!WideCharToMultiByte(CP_UTF8, 0, d.cFileName, -1, s->name, sizeof s->name, NULL, NULL)) s->name[0] = 0;
                s->bytes = bytes;
                s->folder = folder;
                count++;
            }
            ReleaseSRWLockExclusive(&lock);
        } while (w->stamp == wanted && FindNextFileW(h, &d));
        FindClose(h);
    }
    if (w->stamp == wanted) finished = 1;
    free(w->dir);
    free(w);
    return 0;
}

void blood_bf_size_start(const uint8_t *dir, size_t len) {
    AcquireSRWLockExclusive(&lock);
    LONG stamp = InterlockedIncrement(&wanted);
    count = 0;
    finished = 0;
    if (!out) out = calloc(MOST, sizeof *out);
    ReleaseSRWLockExclusive(&lock);
    if (!len || !out) return;
    Walk *w = calloc(1, sizeof *w);
    if (!w) return;
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)dir, (int)len, NULL, 0);
    w->dir = calloc((size_t)n + 1, sizeof(wchar_t));
    if (!w->dir) { free(w); return; }
    MultiByteToWideChar(CP_UTF8, 0, (const char *)dir, (int)len, w->dir, n);
    w->stamp = stamp;
    HANDLE t = CreateThread(NULL, 0, walk, w, 0, NULL);
    if (t) CloseHandle(t); else { free(w->dir); free(w); }
}
uint32_t blood_bf_size_count(void) { return (uint32_t)count; }
uint32_t blood_bf_size_done(void) { return (uint32_t)finished; }
uint64_t blood_bf_size_bytes(uint32_t i) { return i < (uint32_t)count ? out[i].bytes : 0; }
uint32_t blood_bf_size_folder(uint32_t i) { return i < (uint32_t)count ? out[i].folder : 0; }
uint32_t blood_bf_size_name_len(uint32_t i) { return i < (uint32_t)count ? (uint32_t)strlen(out[i].name) : 0; }
uint32_t blood_bf_size_name_byte(uint32_t i, uint32_t k) { return i < (uint32_t)count && k < sizeof out[i].name ? (uint8_t)out[i].name[k] : 0; }
