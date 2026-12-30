#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

extern volatile LONG blood_bf_pending_jobs;
void blood_bf_note(wchar_t kind, const wchar_t *from, const wchar_t *to);

static wchar_t *wide(const uint8_t *s, size_t len) {
    int n = len ? MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)len, NULL, 0) : 0;
    wchar_t *w = calloc((size_t)n + 1, sizeof *w);
    if (w && n) MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)len, w, n);
    return w;
}

static wchar_t *join(const wchar_t *a, const wchar_t *b) {
    size_t n = wcslen(a), m = wcslen(b);
    wchar_t *w = malloc((n + m + 3) * sizeof *w);
    if (!w) return NULL;
    memcpy(w, a, n * sizeof *w);
    if (n && w[n - 1] != L'\\') w[n++] = L'\\';
    memcpy(w + n, b, (m + 1) * sizeof *w);
    return w;
}

typedef struct { wchar_t *path; uint64_t size, written; DWORD attr; } Node;
typedef struct { Node *at; size_t len, room; } Nodes;

static void keep(Nodes *l, wchar_t *path, const WIN32_FIND_DATAW *d) {
    if (l->len == l->room) {
        size_t room = l->room * 2 + 256;
        Node *more = realloc(l->at, room * sizeof *more);
        if (!more) { free(path); return; }
        l->at = more;
        l->room = room;
    }
    l->at[l->len++] = (Node){ path, ((uint64_t)d->nFileSizeHigh << 32) | d->nFileSizeLow,
        ((uint64_t)d->ftLastWriteTime.dwHighDateTime << 32) | d->ftLastWriteTime.dwLowDateTime, d->dwFileAttributes };
}

static void drop(Nodes *l) {
    for (size_t k = 0; k < l->len; k++) free(l->at[k].path);
    free(l->at);
    *l = (Nodes){ 0 };
}

static void walk(const wchar_t *dir, Nodes *out, int depth, volatile LONG *stop, LONG stamp) {
    wchar_t *pattern = join(dir, L"*");
    if (!pattern || depth > 64 || out->len > 400000) { free(pattern); return; }
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileExW(pattern, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    free(pattern);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
        wchar_t *path = join(dir, d.cFileName);
        if (!path) break;
        keep(out, path, &d);
        if ((d.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY)
            walk(path, out, depth + 1, stop, stamp);
    } while ((!stop || *stop == stamp) && FindNextFileW(h, &d));
    FindClose(h);
}

static uint64_t mix(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    while (n--) h = (h ^ *b++) * 1099511628211ull;
    return h;
}

uint64_t blood_bf_tree_stamp(const uint8_t *path, size_t len) {
    wchar_t *w = wide(path, len);
    WIN32_FILE_ATTRIBUTE_DATA a;
    uint64_t h = 0;
    if (w && GetFileAttributesExW(w, GetFileExInfoStandard, &a)) {
        h = 1469598103934665603ull;
        if (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            Nodes all = { 0 };
            walk(w, &all, 0, NULL, 0);
            for (size_t k = 0; k < all.len; k++) {
                Node *n = &all.at[k];
                h = mix(h, n->path, wcslen(n->path) * 2);
                if (!(n->attr & FILE_ATTRIBUTE_DIRECTORY)) {
                    h = mix(h, &n->size, 8);
                    h = mix(h, &n->written, 8);
                }
            }
            drop(&all);
        } else {
            h = mix(h, &a.nFileSizeLow, 4);
            h = mix(h, &a.nFileSizeHigh, 4);
            h = mix(h, &a.ftLastWriteTime, sizeof a.ftLastWriteTime);
        }
    }
    free(w);
    return h;
}

static volatile LONG flat_moved, flat_failed;
uint32_t blood_bf_flat_moved(void) { return (uint32_t)flat_moved; }
uint32_t blood_bf_flat_failed(void) { return (uint32_t)flat_failed; }

static int protected_folder(const wchar_t *dir) {
    if (wcslen(dir) <= 3) return 1;
    const KNOWNFOLDERID *ids[] = { &FOLDERID_Windows, &FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86,
        &FOLDERID_Profile, &FOLDERID_ProgramData, &FOLDERID_RoamingAppData, &FOLDERID_LocalAppData };
    for (int k = 0; k < 7; k++) {
        PWSTR at = NULL;
        int hit = 0;
        if (SUCCEEDED(SHGetKnownFolderPath(ids[k], 0, NULL, &at))) hit = !_wcsicmp(dir, at);
        CoTaskMemFree(at);
        if (hit) return 1;
    }
    return 0;
}

static DWORD WINAPI flatten(void *arg) {
    wchar_t *dir = arg;
    Nodes all = { 0 };
    walk(dir, &all, 0, NULL, 0);
    size_t root = wcslen(dir);
    if (root && dir[root - 1] == L'\\') root--;
    for (size_t k = 0; k < all.len; k++) {
        Node *n = &all.at[k];
        const wchar_t *name = wcsrchr(n->path, L'\\') + 1;
        if ((n->attr & FILE_ATTRIBUTE_DIRECTORY) || (size_t)(name - n->path) <= root + 1) continue;
        const wchar_t *dot = wcsrchr(name, L'.');
        int stem = dot && dot != name ? (int)(dot - name) : (int)wcslen(name);
        wchar_t fresh[600];
        int moved = 0;
        for (int i = 1; i < 10000 && !moved; i++) {
            if (i == 1) _snwprintf(fresh, 599, L"%ls", name);
            else _snwprintf(fresh, 599, L"%.*ls (%d)%ls", stem, name, i, name + stem);
            fresh[599] = 0;
            wchar_t *to = join(dir, fresh);
            if (!to) break;
            if (GetFileAttributesW(to) == INVALID_FILE_ATTRIBUTES) {
                if (MoveFileW(n->path, to)) { blood_bf_note(L'M', n->path, to); InterlockedIncrement(&flat_moved); moved = 1; }
                else { free(to); break; }
            }
            free(to);
        }
        if (!moved) InterlockedIncrement(&flat_failed);
    }
    for (size_t k = all.len; k-- > 0;) {
        Node *n = &all.at[k];
        if ((n->attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY && RemoveDirectoryW(n->path))
            blood_bf_note(L'F', n->path, n->path);
    }
    drop(&all);
    free(dir);
    InterlockedDecrement(&blood_bf_pending_jobs);
    return 0;
}

uint32_t blood_bf_flatten(const uint8_t *path, size_t len) {
    wchar_t *dir = wide(path, len);
    if (!dir || protected_folder(dir)) { free(dir); return 1; }
    flat_moved = flat_failed = 0;
    InterlockedIncrement(&blood_bf_pending_jobs);
    HANDLE t = CreateThread(NULL, 0, flatten, dir, 0, NULL);
    if (!t) { InterlockedDecrement(&blood_bf_pending_jobs); free(dir); return 2; }
    CloseHandle(t);
    return 0;
}

typedef struct { char *path; uint64_t size; uint32_t group; } Twin;
static Twin *twins;
static size_t twin_count, twin_room;
static SRWLOCK twin_lock = SRWLOCK_INIT;
static volatile LONG twin_wanted, twin_busy;

typedef struct { Node *node; uint8_t hash[32]; int ok; } Hashed;

static int hash_file(const wchar_t *path, uint64_t most, uint8_t out[32], LONG stamp) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    uint8_t *buffer = malloc(1 << 16);
    int ok = 0;
    if (buffer && !BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) && !BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0)) {
        uint64_t done = 0;
        DWORD got = 0;
        ok = 1;
        while (done < most && twin_wanted == stamp) {
            if (!ReadFile(f, buffer, 1 << 16, &got, NULL)) { ok = 0; break; }
            if (!got) break;
            BCryptHashData(hash, buffer, got, 0);
            done += got;
        }
        if (ok) ok = !BCryptFinishHash(hash, out, 32, 0);
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    free(buffer);
    CloseHandle(f);
    return ok;
}

static int by_size(const void *a, const void *b) {
    const Node *x = a, *y = b;
    if (x->size != y->size) return x->size < y->size ? 1 : -1;
    return x->written < y->written ? -1 : x->written > y->written;
}

static int by_hash(const void *a, const void *b) {
    const Hashed *x = a, *y = b;
    int c = memcmp(x->hash, y->hash, 32);
    if (c) return c;
    return x->node->written < y->node->written ? -1 : x->node->written > y->node->written;
}

static uint64_t file_id(const wchar_t *path) {
    HANDLE f = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    BY_HANDLE_FILE_INFORMATION i = { 0 };
    uint64_t id = 0;
    if (f != INVALID_HANDLE_VALUE) {
        if (GetFileInformationByHandle(f, &i)) id = ((uint64_t)i.nFileIndexHigh << 32) | i.nFileIndexLow;
        CloseHandle(f);
    }
    return id;
}

static void add_twin(const wchar_t *path, uint64_t size, uint32_t group, LONG stamp) {
    int n = WideCharToMultiByte(CP_UTF8, 0, path, -1, NULL, 0, NULL, NULL);
    char *text = n > 0 ? malloc((size_t)n) : NULL;
    if (!text) return;
    WideCharToMultiByte(CP_UTF8, 0, path, -1, text, n, NULL, NULL);
    AcquireSRWLockExclusive(&twin_lock);
    if (stamp == twin_wanted && twin_count == twin_room && twin_room < 20000) {
        Twin *more = realloc(twins, (twin_room * 2 + 64) * sizeof *more);
        if (more) { twins = more; twin_room = twin_room * 2 + 64; }
    }
    if (stamp == twin_wanted && twin_count < twin_room) twins[twin_count++] = (Twin){ text, size, group };
    else free(text);
    ReleaseSRWLockExclusive(&twin_lock);
}

typedef struct { wchar_t *dir; LONG stamp; } Hunt;

static DWORD WINAPI hunt(void *arg) {
    Hunt *h = arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    Nodes all = { 0 };
    walk(h->dir, &all, 0, &twin_wanted, h->stamp);
    size_t n = 0;
    for (size_t k = 0; k < all.len; k++) {
        DWORD skip = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_OFFLINE;
        if (!(all.at[k].attr & skip) && all.at[k].size) {
            Node t = all.at[n];
            all.at[n++] = all.at[k];
            all.at[k] = t;
        }
    }
    qsort(all.at, n, sizeof *all.at, by_size);
    uint32_t group = 0;
    for (size_t a = 0, b; a < n && h->stamp == twin_wanted; a = b) {
        for (b = a + 1; b < n && all.at[b].size == all.at[a].size; b++) {}
        if (b - a < 2) continue;
        Hashed *set = calloc(b - a, sizeof *set);
        if (!set) break;
        size_t m = 0;
        for (size_t k = a; k < b; k++) {
            set[m].node = &all.at[k];
            if (hash_file(all.at[k].path, 1 << 16, set[m].hash, h->stamp)) m++;
        }
        qsort(set, m, sizeof *set, by_hash);
        for (size_t i = 0, j; i < m && h->stamp == twin_wanted; i = j) {
            for (j = i + 1; j < m && !memcmp(set[i].hash, set[j].hash, 32); j++) {}
            if (j - i < 2) continue;
            Hashed *same = calloc(j - i, sizeof *same);
            if (!same) break;
            size_t q = 0;
            for (size_t k = i; k < j; k++) {
                same[q].node = set[k].node;
                if (hash_file(same[q].node->path, ~0ull, same[q].hash, h->stamp)) q++;
            }
            qsort(same, q, sizeof *same, by_hash);
            for (size_t x = 0, y; x < q && h->stamp == twin_wanted; x = y) {
                for (y = x + 1; y < q && !memcmp(same[x].hash, same[y].hash, 32); y++) {}
                if (y - x < 2) continue;
                uint64_t first = file_id(same[x].node->path);
                size_t others = 0;
                for (size_t k = x + 1; k < y; k++) if (file_id(same[k].node->path) != first) others++;
                if (!others) continue;
                group++;
                add_twin(same[x].node->path, same[x].node->size, group, h->stamp);
                for (size_t k = x + 1; k < y; k++)
                    if (file_id(same[k].node->path) != first) add_twin(same[k].node->path, same[k].node->size, group, h->stamp);
            }
            free(same);
        }
        free(set);
    }
    drop(&all);
    if (h->stamp == twin_wanted) twin_busy = 0;
    free(h->dir);
    free(h);
    return 0;
}

void blood_bf_twin_start(const uint8_t *dir, size_t len) {
    AcquireSRWLockExclusive(&twin_lock);
    LONG stamp = InterlockedIncrement(&twin_wanted);
    for (size_t k = 0; k < twin_count; k++) free(twins[k].path);
    twin_count = 0;
    twin_busy = 0;
    ReleaseSRWLockExclusive(&twin_lock);
    if (!len) return;
    Hunt *h = calloc(1, sizeof *h);
    if (!h || !(h->dir = wide(dir, len))) { free(h); return; }
    h->stamp = stamp;
    twin_busy = 1;
    HANDLE t = CreateThread(NULL, 0, hunt, h, 0, NULL);
    if (t) CloseHandle(t); else { twin_busy = 0; free(h->dir); free(h); }
}
uint32_t blood_bf_twin_busy(void) { return (uint32_t)twin_busy; }
uint32_t blood_bf_twin_count(void) {
    AcquireSRWLockShared(&twin_lock);
    uint32_t n = (uint32_t)twin_count;
    ReleaseSRWLockShared(&twin_lock);
    return n;
}
#define TWIN(i, what) AcquireSRWLockShared(&twin_lock); if ((i) < twin_count) { what; } ReleaseSRWLockShared(&twin_lock)
uint32_t blood_bf_twin_group(uint32_t i) { uint32_t r = 0; TWIN(i, r = twins[i].group); return r; }
uint64_t blood_bf_twin_size(uint32_t i) { uint64_t r = 0; TWIN(i, r = twins[i].size); return r; }
uint32_t blood_bf_twin_len(uint32_t i) { uint32_t r = 0; TWIN(i, r = (uint32_t)strlen(twins[i].path)); return r; }
uint32_t blood_bf_twin_byte(uint32_t i, uint32_t k) { uint32_t r = 0; TWIN(i, r = k < strlen(twins[i].path) ? (uint8_t)twins[i].path[k] : 0); return r; }
