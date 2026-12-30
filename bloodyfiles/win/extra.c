#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

void *blood_bf_window(void);

// ---- themes ----------------------------------------------------------------------------------
// view.blood names its colours in the default theme; the others swap them one for one.

#define THEMES 5
static const uint32_t shades[][THEMES] = {
    // Ember      Crimson     Graphite    Midnight    Forest
    { 0x201B1C, 0x120809, 0x202020, 0x171B24, 0x171E1A },
    { 0x1A1718, 0x190B0D, 0x191919, 0x12151D, 0x121813 },
    { 0x312C2D, 0x35191D, 0x2E2E2E, 0x2A3040, 0x29352C },
    { 0x3F393A, 0x482228, 0x3D3D3D, 0x3A4256, 0x39493D },
    { 0x2B2627, 0x24121A, 0x2B2B2B, 0x202532, 0x202A23 },
    { 0x2E292A, 0x2E1519, 0x2D2D2D, 0x232939, 0x232D26 },
    { 0x302A2B, 0x27110F, 0x2F2F2F, 0x252C3C, 0x25302A },
    { 0x403537, 0x3A181D, 0x3D3D3D, 0x2F3A55, 0x304437 },
    { 0xF3F1F1, 0xF4E9E7, 0xF2F2F2, 0xECF0F8, 0xECF4EE },
    { 0xC4BEBF, 0xC3ABAA, 0xC0C0C0, 0xB4BDD0, 0xB3C4B8 },
    { 0x928B8C, 0x8C6E70, 0x8C8C8C, 0x7F89A0, 0x7D9184 },
    { 0x625C5D, 0x5C4244, 0x5E5E5E, 0x50586B, 0x4F5F54 },
    { 0xE0626B, 0xF0525B, 0xB0B0B0, 0x6B9BFF, 0x5CC98A },
    { 0xA83139, 0xB3121F, 0x6A6A6A, 0x2F62C8, 0x2C7D50 },
    { 0xD98489, 0xD32F39, 0xC9A45C, 0x6F93D6, 0x6FB58A },
    { 0xA85A60, 0x8E1620, 0x9A7C40, 0x4A68A8, 0x4B8463 },
    { 0x242021, 0x1B0D10, 0x252525, 0x1B1F2A, 0x1A231D },
    { 0x5A5254, 0x6A333B, 0x5A5A5A, 0x4C5878, 0x4A604F },
};
static volatile LONG theme;

void blood_bf_theme(uint32_t n) { theme = n < THEMES ? (LONG)n : 0; }
uint32_t blood_bf_tint(uint32_t rgb) {
    if (!theme) return rgb;
    for (size_t i = 0; i < sizeof shades / sizeof *shades; i++)
        if (shades[i][0] == rgb) return shades[i][theme];
    return rgb;
}

uint32_t blood_bf_folder_pixel(uint32_t r) {
    LONG n = theme;
    if (!n) return 0xFFFFFFFFu;
    uint32_t base = shades[14][n], out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        uint32_t c = ((base >> shift) & 0xFF) * r / 240;
        out |= (c > 255 ? 255 : c) << shift;
    }
    return out;
}

static wchar_t *wide(const uint8_t *s, size_t len) {
    if (len == 0 || len > 0x10000) return NULL;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)s, (int)len, NULL, 0);
    wchar_t *w = n > 0 ? calloc((size_t)n + 1, sizeof *w) : NULL;
    if (w) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)s, (int)len, w, n);
    return w;
}

// Looks for the program the way the Run box does, but never in the folder being shown: a file
// lying there must not be what "cmd" starts.
static int find_program(const wchar_t *name, wchar_t *out) {
    static const wchar_t *ends[] = { L".exe", L".com", L".cmd", L".bat" };
    wchar_t *path = calloc(32768 + 2 * MAX_PATH, sizeof *path);
    if (!path) return 0;
    GetSystemDirectoryW(path, MAX_PATH);
    wcscat(path, L";");
    GetWindowsDirectoryW(path + wcslen(path), MAX_PATH);
    wchar_t *all = calloc(32768, sizeof *all), *at = NULL;
    if (all && GetEnvironmentVariableW(L"PATH", all, 32768)) {
        for (wchar_t *d = wcstok(all, L";", &at); d; d = wcstok(NULL, L";", &at)) {
            if (PathIsRelativeW(d) || wcslen(path) + wcslen(d) + 2 > 32768) continue;
            wcscat(path, L";");
            wcscat(path, d);
        }
    }
    int found = 0;
    if (PathFindExtensionW(name)[0]) found = SearchPathW(path, name, NULL, MAX_PATH, out, NULL) > 0;
    for (int i = 0; !found && i < 4; i++) found = SearchPathW(path, name, ends[i], MAX_PATH, out, NULL) > 0;
    if (!found) {
        wchar_t key[MAX_PATH];
        DWORD size = MAX_PATH * sizeof(wchar_t);
        _snwprintf(key, MAX_PATH - 1, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\%ls%ls", name,
                   PathFindExtensionW(name)[0] ? L"" : L".exe");
        key[MAX_PATH - 1] = 0;
        found = RegGetValueW(HKEY_CURRENT_USER, key, NULL, RRF_RT_REG_SZ, NULL, out, &size) == ERROR_SUCCESS ||
                (size = MAX_PATH * sizeof(wchar_t), RegGetValueW(HKEY_LOCAL_MACHINE, key, NULL, RRF_RT_REG_SZ, NULL, out, &size) == ERROR_SUCCESS);
        if (found) PathUnquoteSpacesW(out);
    }
    free(all);
    free(path);
    return found;
}

int32_t blood_bf_run(const uint8_t *text, size_t text_len, const uint8_t *dir, size_t dir_len) {
    wchar_t *line = wide(text, text_len), *where = wide(dir, dir_len);
    int32_t bad = 1;
    if (line) {
        wchar_t *name = line, *rest;
        if (*name == L'"') { name++; rest = wcschr(name, L'"'); }
        else rest = wcschr(name, L' ');
        if (rest) *rest++ = 0;
        while (rest && *rest == L' ') rest++;
        wchar_t program[MAX_PATH];
        if (*name && !wcschr(name, L'\\') && !wcschr(name, L'/') && find_program(name, program))
            bad = (INT_PTR)ShellExecuteW(NULL, NULL, program, rest && *rest ? rest : NULL, where, SW_SHOWNORMAL) <= 32;
    }
    free(line);
    free(where);
    return bad;
}

static wchar_t pasted[MAX_PATH * 2];
static char pasted_utf8[MAX_PATH * 6];

static HANDLE fresh(const wchar_t *dir, const wchar_t *stem, const wchar_t *ext) {
    for (int n = 1; n < 1000; n++) {
        const wchar_t *slash = dir[wcslen(dir) - 1] == L'\\' ? L"" : L"\\";
        if (n == 1) _snwprintf(pasted, MAX_PATH * 2 - 1, L"%ls%ls%ls%ls", dir, slash, stem, ext);
        else _snwprintf(pasted, MAX_PATH * 2 - 1, L"%ls%ls%ls (%d)%ls", dir, slash, stem, n, ext);
        pasted[MAX_PATH * 2 - 1] = 0;
        HANDLE f = CreateFileW(pasted, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) return f;
        if (GetLastError() != ERROR_FILE_EXISTS) break;
    }
    return INVALID_HANDLE_VALUE;
}

static int save_png(HBITMAP bitmap, const wchar_t *path) {
    IWICImagingFactory *factory = NULL;
    IWICBitmap *image = NULL;
    IWICStream *stream = NULL;
    IWICBitmapEncoder *encoder = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    CoInitialize(NULL);
    int ok = SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&factory)) &&
        SUCCEEDED(IWICImagingFactory_CreateBitmapFromHBITMAP(factory, bitmap, NULL, WICBitmapIgnoreAlpha, &image)) &&
        SUCCEEDED(IWICImagingFactory_CreateStream(factory, &stream)) &&
        SUCCEEDED(IWICStream_InitializeFromFilename(stream, path, GENERIC_WRITE)) &&
        SUCCEEDED(IWICImagingFactory_CreateEncoder(factory, &GUID_ContainerFormatPng, NULL, &encoder)) &&
        SUCCEEDED(IWICBitmapEncoder_Initialize(encoder, (IStream *)stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(encoder, &frame, NULL)) &&
        SUCCEEDED(IWICBitmapFrameEncode_Initialize(frame, NULL)) &&
        SUCCEEDED(IWICBitmapFrameEncode_WriteSource(frame, (IWICBitmapSource *)image, NULL)) &&
        SUCCEEDED(IWICBitmapFrameEncode_Commit(frame)) &&
        SUCCEEDED(IWICBitmapEncoder_Commit(encoder));
    if (frame) IWICBitmapFrameEncode_Release(frame);
    if (encoder) IWICBitmapEncoder_Release(encoder);
    if (stream) IWICStream_Release(stream);
    if (image) IWICBitmap_Release(image);
    if (factory) IWICImagingFactory_Release(factory);
    return ok;
}

uint32_t blood_bf_clip_other(void) { return IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_BITMAP); }

uint32_t blood_bf_paste_file(const uint8_t *dir, size_t len) {
    wchar_t *w = wide(dir, len);
    if (!w) return 0;
    uint32_t done = 0;
    if (OpenClipboard(blood_bf_window())) {
        HBITMAP picture = (HBITMAP)GetClipboardData(CF_BITMAP);
        HANDLE text = picture ? NULL : GetClipboardData(CF_UNICODETEXT);
        if (picture) {
            HANDLE f = fresh(w, L"Pasted picture", L".png");
            if (f != INVALID_HANDLE_VALUE) {
                CloseHandle(f);
                done = save_png(picture, pasted);
                if (!done) DeleteFileW(pasted);
            }
        } else if (text) {
            const wchar_t *s = GlobalLock(text);
            int n = s ? WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL) : 0;
            char *out = n > 1 ? malloc((size_t)n) : NULL;
            if (out) {
                WideCharToMultiByte(CP_UTF8, 0, s, -1, out, n, NULL, NULL);
                HANDLE f = fresh(w, L"Pasted text", L".txt");
                if (f != INVALID_HANDLE_VALUE) {
                    DWORD wrote = 0;
                    done = WriteFile(f, out, (DWORD)n - 1, &wrote, NULL) && wrote == (DWORD)n - 1;
                    CloseHandle(f);
                    if (!done) DeleteFileW(pasted);
                }
                free(out);
            }
            if (s) GlobalUnlock(text);
        }
        CloseClipboard();
    }
    free(w);
    if (done) WideCharToMultiByte(CP_UTF8, 0, pasted, -1, pasted_utf8, sizeof pasted_utf8, NULL, NULL);
    return done;
}
uint32_t blood_bf_pasted_len(void) { return (uint32_t)strlen(pasted_utf8); }
uint32_t blood_bf_pasted_byte(uint32_t i) { return i < sizeof pasted_utf8 ? (uint8_t)pasted_utf8[i] : 0; }

#define SLOTS 8
static struct { wchar_t path[MAX_PATH]; uint8_t *data; size_t len; int dirty; } slots[SLOTS];
static CRITICAL_SECTION save_lock;
static HANDLE save_event;
static volatile LONG saving;

static void write_now(const wchar_t *path, const uint8_t *data, size_t len) {
    wchar_t tmp[MAX_PATH + 8];
    _snwprintf(tmp, MAX_PATH + 7, L"%ls.tmp", path);
    tmp[MAX_PATH + 7] = 0;
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    int ok = WriteFile(f, data, (DWORD)len, &wrote, NULL) && wrote == (DWORD)len;
    CloseHandle(f);
    if (ok) MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING);
    else DeleteFileW(tmp);
}

static DWORD WINAPI save_worker(void *unused) {
    (void)unused;
    for (;;) {
        WaitForSingleObject(save_event, INFINITE);
        for (int i = 0; i < SLOTS; i++) {
            EnterCriticalSection(&save_lock);
            uint8_t *data = slots[i].dirty ? slots[i].data : NULL;
            size_t len = slots[i].len;
            if (data) { slots[i].data = NULL; slots[i].dirty = 0; saving = 1; }
            LeaveCriticalSection(&save_lock);
            if (data) { write_now(slots[i].path, data, len); free(data); saving = 0; }
        }
    }
}

void blood_bf_save_wait(void) {
    if (!save_event) return;
    for (;;) {
        int left = saving;
        EnterCriticalSection(&save_lock);
        for (int i = 0; i < SLOTS; i++) left |= slots[i].dirty;
        LeaveCriticalSection(&save_lock);
        if (!left) return;
        SetEvent(save_event);
        Sleep(1);
    }
}

static void save_flush_at_exit(void) { blood_bf_save_wait(); }

void blood_bf_save(const uint8_t *path, size_t path_len, const uint8_t *data, size_t len) {
    wchar_t *w = wide(path, path_len);
    if (!w || wcslen(w) >= MAX_PATH) { free(w); return; }
    if (!save_event) {
        InitializeCriticalSection(&save_lock);
        save_event = CreateEventW(NULL, FALSE, FALSE, NULL);
        CloseHandle(CreateThread(NULL, 0, save_worker, NULL, 0, NULL));
        atexit(save_flush_at_exit);
    }
    uint8_t *copy = malloc(len ? len : 1);
    if (copy) {
        memcpy(copy, data, len);
        int at = -1;
        EnterCriticalSection(&save_lock);
        for (int i = 0; i < SLOTS && at < 0; i++) if (!_wcsicmp(slots[i].path, w)) at = i;
        for (int i = 0; i < SLOTS && at < 0; i++) if (!slots[i].path[0]) at = i;
        if (at >= 0) {
            wcscpy(slots[at].path, w);
            free(slots[at].data);
            slots[at].data = copy;
            slots[at].len = len;
            slots[at].dirty = 1;
        }
        LeaveCriticalSection(&save_lock);
        if (at >= 0) SetEvent(save_event);
        else { write_now(w, copy, len); free(copy); }
    }
    free(w);
}
