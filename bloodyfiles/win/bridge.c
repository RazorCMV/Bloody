#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <stdint.h>
#include <stdlib.h>

volatile LONG blood_bf_pending_jobs = 0;
static volatile LONG failed = 0;

static wchar_t *wide_list(const uint8_t *s, size_t len) {
    if (len == 0 || len > 0x100000) return NULL;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)s, (int)len, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = calloc((size_t)n + 2, sizeof *w);
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)s, (int)len, w, n);
    for (int i = 0; i < n; i++) {
        if (w[i] == L'\n') w[i] = 0;
    }
    return w;
}

uint64_t blood_bf_dir_stamp(const uint8_t *path, size_t len) {
    wchar_t *w = wide_list(path, len);
    WIN32_FILE_ATTRIBUTE_DATA d;
    uint64_t t = 0;
    if (w && GetFileAttributesExW(w, GetFileExInfoStandard, &d))
        t = ((uint64_t)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime;
    free(w);
    return t;
}

uint32_t blood_bf_drives(void) { return GetLogicalDrives(); }

int64_t blood_bf_local(int64_t unix_s) {
    ULARGE_INTEGER u;
    u.QuadPart = (uint64_t)(unix_s + 11644473600LL) * 10000000ULL;
    FILETIME ft = { u.LowPart, u.HighPart };
    SYSTEMTIME utc, local;
    FILETIME out;
    if (!FileTimeToSystemTime(&ft, &utc) || !SystemTimeToTzSpecificLocalTime(NULL, &utc, &local) ||
        !SystemTimeToFileTime(&local, &out)) return unix_s;
    u.LowPart = out.dwLowDateTime;
    u.HighPart = out.dwHighDateTime;
    return (int64_t)(u.QuadPart / 10000000ULL) - 11644473600LL;
}

typedef struct { UINT func; FILEOP_FLAGS flags; wchar_t *from; wchar_t *to; } Job;

static DWORD WINAPI run_job(void *p) {
    Job *job = p;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    SHFILEOPSTRUCTW op = { 0 };
    op.wFunc = job->func;
    op.pFrom = job->from;
    op.pTo = job->to;
    op.fFlags = job->flags;
    if (SHFileOperationW(&op) != 0) InterlockedIncrement(&failed);
    if (SUCCEEDED(com)) CoUninitialize();
    free(job->from);
    free(job->to);
    free(job);
    InterlockedDecrement(&blood_bf_pending_jobs);
    return 0;
}

int blood_bf_copy_start(wchar_t *sources, wchar_t *dest, int move);

int32_t blood_bf_transfer(uint32_t kind, const uint8_t *from, size_t from_len,
                          const uint8_t *to, size_t to_len) {
    if (kind != 3) {
        wchar_t *sources = wide_list(from, from_len), *dest = wide_list(to, to_len);
        if (!sources || !dest) { free(sources); free(dest); return 1; }
        return blood_bf_copy_start(sources, dest, kind == 2);
    }
    Job *job = calloc(1, sizeof *job);
    if (!job) return 1;
    job->from = wide_list(from, from_len);
    if (!job->from) goto fail;
    job->func = FO_DELETE;
    job->flags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
    InterlockedIncrement(&blood_bf_pending_jobs);
    HANDLE t = CreateThread(NULL, 0, run_job, job, 0, NULL);
    if (!t) {
        InterlockedDecrement(&blood_bf_pending_jobs);
        goto fail;
    }
    CloseHandle(t);
    return 0;
fail:
    free(job->from);
    free(job);
    return 1;
}

uint32_t blood_bf_pending(void) { return (uint32_t)blood_bf_pending_jobs; }
uint32_t blood_bf_failed(void) { return (uint32_t)failed; }

int32_t blood_bf_rename(const uint8_t *from, size_t from_len, const uint8_t *to, size_t to_len) {
    wchar_t *a = wide_list(from, from_len), *b = wide_list(to, to_len);
    int32_t ok = a && b && MoveFileW(a, b) ? 0 : 1;
    free(a);
    free(b);
    return ok;
}

int32_t blood_bf_open(const uint8_t *path, size_t len) {
    wchar_t *w = wide_list(path, len);
    if (!w) return 1;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    INT_PTR r = (INT_PTR)ShellExecuteW(NULL, NULL, w, NULL, NULL, SW_SHOWNORMAL);
    free(w);
    return r > 32 ? 0 : 1;
}

int32_t blood_bf_notes(const uint8_t *path, size_t len) {
    wchar_t exe[MAX_PATH], notes[MAX_PATH + 40];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    while (n && exe[n - 1] != L'\\') n--;
    if (!n) return 1;
    exe[n] = 0;
    _snwprintf(notes, MAX_PATH + 39, L"%lsbloodynotes.exe", exe);
    if (GetFileAttributesW(notes) == INVALID_FILE_ATTRIBUTES)
        _snwprintf(notes, MAX_PATH + 39, L"%ls..\\bloodynotes\\bloodynotes.exe", exe);
    wchar_t *w = wide_list(path, len);
    if (!w) return 1;
    /* Windows file names cannot hold a quote, so quoting is all it takes. */
    size_t room = wcslen(w) + 3;
    wchar_t *quoted = malloc(room * sizeof(wchar_t));
    int32_t result = 1;
    if (quoted) {
        _snwprintf(quoted, room, L"\"%ls\"", w);
        if ((INT_PTR)ShellExecuteW(NULL, NULL, notes, quoted, NULL, SW_SHOWNORMAL) > 32) result = 0;
    }
    free(quoted);
    free(w);
    return result;
}

uint32_t blood_bf_transparency(void) {
    DWORD on = 1, size = sizeof on;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"EnableTransparency", RRF_RT_REG_DWORD, NULL, &on, &size);
    return on != 0;
}

long long blood_bf_now(void) {
    SYSTEMTIME st;
    FILETIME ft;
    ULARGE_INTEGER u;
    GetLocalTime(&st);
    if (!SystemTimeToFileTime(&st, &ft)) return 0;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (long long)(u.QuadPart / 10000000ULL) - 11644473600LL;
}

void *blood_win_hwnd_for_host(uint64_t host);
uint32_t blood_win_set_titlebar(void *hwnd, float height_pt, uint32_t flags,
                                const float *client_rects_xywh, uint32_t rect_count);

/* Without this the whole title strip drags the window and its buttons never see a click.
   Marks the sidebar button, the `tabs` tabs and the plus button as ordinary content; the rest
   of the strip still moves the window. The numbers match title_bar in view.blood. */
void blood_bf_titlebar(uint64_t host, uint32_t tabs) {
    HWND hwnd = (HWND)blood_win_hwnd_for_host(host);
    RECT rc;
    UINT dpi;
    float width, tab, rect[4];
    if (!hwnd || !GetClientRect(hwnd, &rc)) return;
    if (tabs == 0) { blood_win_set_titlebar(hwnd, 0.0f, 0, NULL, 0); return; }
    dpi = GetDpiForWindow(hwnd);
    if (dpi < 48) dpi = 96;
    width = (float)(rc.right - rc.left) * 96.0f / (float)dpi;
    tab = (width - 240.0f) / (float)tabs - 6.0f;
    if (tab > 220.0f) tab = 220.0f;
    rect[0] = 8.0f;
    rect[1] = 5.0f;
    rect[2] = 42.0f + (float)tabs * (tab + 6.0f) + 30.0f;
    rect[3] = 34.0f;
    blood_win_set_titlebar(hwnd, 44.0f, 0, rect, 1);
}
