// Takes back file operations. A journal is lines of "kind <tab> from <tab> to":
//   M  `to` was moved or renamed from `from`: move it back.
//   C  `to` was created: send it to the Recycle Bin.
//   D  `from` was deleted to the Recycle Bin: put it back.
//   F  the empty folder `from` was removed: make it again.
// Lines are undone from the last to the first. Nothing is ever overwritten.
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

extern volatile LONG blood_bf_pending_jobs;
static volatile LONG undo_failed;
uint32_t blood_bf_undo_failed(void) { return (uint32_t)undo_failed; }

typedef struct { wchar_t kind; wchar_t *from, *to; } Line;
typedef struct { wchar_t *text; Line *lines; int count, again; } Journal;

static int there(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

typedef struct { wchar_t *original, *info; uint64_t when; int used; } Binned;
static Binned *bin;
static int bin_count, bin_room;
static DWORD bin_drives;

static void read_info(const wchar_t *path) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    static uint8_t data[70000];
    DWORD got = 0;
    if (ReadFile(h, data, sizeof data - 2, &got, NULL) && got > 28) {
        uint64_t version, when;
        memcpy(&version, data, 8);
        memcpy(&when, data + 16, 8);
        size_t at = 24, units = 0;
        if (version == 2) {
            uint32_t n;
            memcpy(&n, data + 24, 4);
            at = 28;
            units = n;
        } else units = 260;
        if (units > (got - at) / 2) units = (got - at) / 2;
        if (bin_count == bin_room) {
            int room = bin_room ? bin_room * 2 : 256;
            Binned *more = realloc(bin, (size_t)room * sizeof *bin);
            if (!more) { CloseHandle(h); return; }
            bin = more;
            bin_room = room;
        }
        Binned *b = &bin[bin_count];
        b->original = calloc(units + 1, sizeof(wchar_t));
        b->info = _wcsdup(path);
        b->when = when;
        b->used = 0;
        if (b->original && b->info) {
            memcpy(b->original, data + at, units * 2);
            bin_count++;
        }
    }
    CloseHandle(h);
}

static void read_bin(wchar_t letter) {
    wchar_t root[64], pattern[MAX_PATH * 2];
    _snwprintf(root, 63, L"%lc:\\$Recycle.Bin\\", letter);
    _snwprintf(pattern, MAX_PATH * 2 - 1, L"%ls*", root);
    WIN32_FIND_DATAW user;
    HANDLE u = FindFirstFileW(pattern, &user);
    if (u == INVALID_HANDLE_VALUE) return;
    do {
        if (!(user.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || user.cFileName[0] == L'.') continue;
        _snwprintf(pattern, MAX_PATH * 2 - 1, L"%ls%ls\\$I*", root, user.cFileName);
        WIN32_FIND_DATAW item;
        HANDLE i = FindFirstFileW(pattern, &item);
        if (i == INVALID_HANDLE_VALUE) continue;
        do {
            wchar_t path[MAX_PATH * 2];
            _snwprintf(path, MAX_PATH * 2 - 1, L"%ls%ls\\%ls", root, user.cFileName, item.cFileName);
            path[MAX_PATH * 2 - 1] = 0;
            read_info(path);
        } while (FindNextFileW(i, &item));
        FindClose(i);
    } while (FindNextFileW(u, &user));
    FindClose(u);
}

static int restore(const wchar_t *original) {
    if (there(original) || !original[0] || original[1] != L':') return 0;
    wchar_t letter = (wchar_t)towupper(original[0]);
    if (letter < L'A' || letter > L'Z') return 0;
    DWORD bit = 1u << (letter - L'A');
    if (!(bin_drives & bit)) { bin_drives |= bit; read_bin(letter); }
    Binned *best = NULL;
    for (int k = 0; k < bin_count; k++)
        if (!bin[k].used && !_wcsicmp(bin[k].original, original) && (!best || bin[k].when > best->when)) best = &bin[k];
    if (!best) return 0;
    wchar_t *held = _wcsdup(best->info);
    if (!held) return 0;
    wchar_t *name = wcsrchr(held, L'\\');
    int ok = 0;
    if (name && name[1] == L'$' && name[2] == L'I') {
        name[2] = L'R';
        ok = MoveFileExW(held, original, MOVEFILE_COPY_ALLOWED);
        if (ok) {
            best->used = 1;
            DeleteFileW(best->info);
            SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW, original, NULL);
        }
    }
    free(held);
    return ok;
}

static int same_name(const wchar_t *a, const wchar_t *b) { return !_wcsicmp(a, b); }

static int move_back(const wchar_t *from, const wchar_t *to) {
    if (!there(to)) return 0;
    if (there(from) && !same_name(from, to)) return 0;
    wchar_t *parent = _wcsdup(from);
    if (parent) {
        wchar_t *cut = wcsrchr(parent, L'\\');
        if (cut && cut - parent > 2) { *cut = 0; if (!there(parent)) SHCreateDirectoryExW(NULL, parent, NULL); }
        free(parent);
    }
    if (MoveFileW(to, from)) return 1;
    size_t a = wcslen(to), b = wcslen(from);
    wchar_t *src = calloc(a + 2, sizeof *src), *dst = calloc(b + 2, sizeof *dst);
    int ok = 0;
    if (src && dst) {
        memcpy(src, to, a * sizeof *src);
        memcpy(dst, from, b * sizeof *dst);
        SHFILEOPSTRUCTW op = { 0 };
        op.wFunc = FO_MOVE;
        op.pFrom = src;
        op.pTo = dst;
        op.fFlags = FOF_MULTIDESTFILES | FOF_NOCONFIRMATION | FOF_NOCONFIRMMKDIR | FOF_SILENT | FOF_NOERRORUI;
        ok = !SHFileOperationW(&op) && !op.fAnyOperationsAborted;
    }
    free(src);
    free(dst);
    return ok;
}

typedef struct { wchar_t *text; size_t len, room; } Doomed;

static void doom(Doomed *d, const wchar_t *path) {
    size_t n = wcslen(path);
    if (d->len + n + 2 > d->room) {
        size_t room = (d->len + n + 2) * 2 + 1024;
        wchar_t *more = realloc(d->text, room * sizeof *more);
        if (!more) { InterlockedIncrement(&undo_failed); return; }
        d->text = more;
        d->room = room;
    }
    memcpy(d->text + d->len, path, (n + 1) * sizeof *path);
    d->len += n + 1;
    d->text[d->len] = 0;
}

static void bin_doomed(Doomed *d) {
    if (!d->len) return;
    SHFILEOPSTRUCTW op = { 0 };
    op.wFunc = FO_DELETE;
    op.pFrom = d->text;
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_SILENT;
    if (SHFileOperationW(&op) || op.fAnyOperationsAborted) InterlockedIncrement(&undo_failed);
    d->len = 0;
}

static DWORD WINAPI run(void *arg) {
    Journal *j = arg;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    Doomed doomed = { 0 };
    bin_count = 0;
    bin_drives = 0;
    for (int k = 0; j->again && k < j->count; k++) {
        Line *l = &j->lines[k];
        if (l->kind == L'D') {
            if (there(l->from)) doom(&doomed, l->from);
            continue;
        }
        bin_doomed(&doomed);
        if (l->kind == L'M' && !move_back(l->to, l->from)) InterlockedIncrement(&undo_failed);
        if (l->kind == L'C' && !restore(l->to)) InterlockedIncrement(&undo_failed);
        if (l->kind == L'F') RemoveDirectoryW(l->from);
    }
    for (int k = j->again ? -1 : j->count - 1; k >= 0; k--) {
        Line *l = &j->lines[k];
        if (l->kind == L'C') {
            if (there(l->to)) doom(&doomed, l->to);
            continue;
        }
        bin_doomed(&doomed);
        if (l->kind == L'F') CreateDirectoryW(l->from, NULL);
        if (l->kind == L'M' && !move_back(l->from, l->to)) InterlockedIncrement(&undo_failed);
        if (l->kind == L'D' && !restore(l->from)) InterlockedIncrement(&undo_failed);
    }
    bin_doomed(&doomed);
    free(doomed.text);
    for (int k = 0; k < bin_count; k++) { free(bin[k].original); free(bin[k].info); }
    bin_count = 0;
    if (SUCCEEDED(com)) CoUninitialize();
    free(j->lines);
    free(j->text);
    free(j);
    InterlockedDecrement(&blood_bf_pending_jobs);
    return 0;
}

int32_t blood_bf_undo(const uint8_t *text, size_t len, uint32_t again) {
    if (!len || len > (64u << 20)) return 1;
    Journal *j = calloc(1, sizeof *j);
    if (!j) return 1;
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)text, (int)len, NULL, 0);
    j->text = calloc((size_t)n + 1, sizeof *j->text);
    int most = 1;
    for (size_t k = 0; k < len; k++) if (text[k] == '\n') most++;
    j->lines = calloc((size_t)most, sizeof *j->lines);
    if (!j->text || !j->lines) { free(j->text); free(j->lines); free(j); return 1; }
    MultiByteToWideChar(CP_UTF8, 0, (const char *)text, (int)len, j->text, n);
    wchar_t *p = j->text;
    while (*p && j->count < most) {
        wchar_t *end = wcschr(p, L'\n');
        if (end) *end = 0;
        wchar_t *a = wcschr(p, L'\t'), *b = a ? wcschr(a + 1, L'\t') : NULL;
        if (a == p + 1 && b) {
            *b = 0;
            j->lines[j->count++] = (Line){ p[0], a + 1, b + 1 };
        }
        if (!end) break;
        p = end + 1;
    }
    j->again = again != 0;
    undo_failed = 0;
    InterlockedIncrement(&blood_bf_pending_jobs);
    HANDLE t = CreateThread(NULL, 0, run, j, 0, NULL);
    if (!t) {
        InterlockedDecrement(&blood_bf_pending_jobs);
        free(j->lines);
        free(j->text);
        free(j);
        return 1;
    }
    CloseHandle(t);
    return 0;
}
