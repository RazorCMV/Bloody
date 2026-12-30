#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <wincodec.h>
#include <wchar.h>
#include <stdio.h>
#include <windowsx.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <commoncontrols.h>
#include <commctrl.h>
#include <mfplay.h>
#include <propvarutil.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void *blood_bf_window(void);

static wchar_t *wide(const uint8_t *s, size_t len) {
    int n = len ? MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)len, NULL, 0) : 0;
    wchar_t *w = calloc((size_t)n + 1, sizeof *w);
    if (w && n) MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)len, w, n);
    return w;
}

typedef struct { uint32_t attr; uint64_t size; int64_t mtime; } Entry;
static Entry *entries;
static uint32_t entry_count, entry_cap;
static char *names;
static uint32_t names_len, names_cap;

static int64_t local_unix(FILETIME ft) {
    SYSTEMTIME utc, local;
    FILETIME out;
    if (!FileTimeToSystemTime(&ft, &utc) || !SystemTimeToTzSpecificLocalTime(NULL, &utc, &local) || !SystemTimeToFileTime(&local, &out)) return 0;
    int64_t ticks = ((int64_t)out.dwHighDateTime << 32) | out.dwLowDateTime;
    return ticks / 10000000 - 11644473600LL;
}

uint32_t blood_bf_list(const uint8_t *path, size_t len) {
    entry_count = 0;
    names_len = 0;
    wchar_t *dir = wide(path, len);
    if (!dir) return 0xFFFFFFFFu;
    size_t n = wcslen(dir);
    wchar_t *pattern = calloc(n + 8, sizeof *pattern);
    if (!pattern) { free(dir); return 0xFFFFFFFFu; }
    wcscpy(pattern, dir);
    if (n && pattern[n - 1] != L'\\') wcscat(pattern, L"\\");
    wcscat(pattern, L"*");
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileExW(pattern, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    free(pattern);
    free(dir);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : 0xFFFFFFFFu;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
        if (entry_count == entry_cap) {
            uint32_t cap = entry_cap ? entry_cap * 2 : 1024;
            Entry *more = realloc(entries, cap * sizeof *more);
            if (!more) break;
            entries = more;
            entry_cap = cap;
        }
        if (names_len + 1024 > names_cap) {
            uint32_t cap = names_cap ? names_cap * 2 : 65536;
            char *more = realloc(names, cap);
            if (!more) break;
            names = more;
            names_cap = cap;
        }
        if (names_len) names[names_len++] = '/';
        int got = WideCharToMultiByte(CP_UTF8, 0, f.cFileName, -1, names + names_len, (int)(names_cap - names_len), NULL, NULL);
        if (got <= 1) continue;
        names_len += (uint32_t)got - 1;
        Entry *e = &entries[entry_count++];
        e->attr = f.dwFileAttributes;
        e->size = ((uint64_t)f.nFileSizeHigh << 32) | f.nFileSizeLow;
        e->mtime = local_unix(f.ftLastWriteTime);
    } while (FindNextFileW(h, &f));
    FindClose(h);
    return entry_count;
}
uint32_t blood_bf_names_len(void) { return names_len; }

typedef struct { int64_t opened; wchar_t name[MAX_PATH]; } Link;
static int newer(const void *a, const void *b) {
    int64_t x = ((const Link *)a)->opened, y = ((const Link *)b)->opened;
    return x > y ? -1 : x < y;
}

// Explorer keeps a shortcut for each opened file, so a shortcut's own time is when it was opened.
// Network targets are skipped: asking after a dead share stalls the window.
uint32_t blood_bf_recent(void) {
    entry_count = 0;
    names_len = 0;
    wchar_t dir[MAX_PATH], path[MAX_PATH * 2], target[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_RECENT, NULL, 0, dir))) return 0;
    _snwprintf(path, MAX_PATH * 2 - 1, L"%ls\\*.lnk", dir);
    path[MAX_PATH * 2 - 1] = 0;
    Link *all = malloc(2048 * sizeof *all);
    WIN32_FIND_DATAW f;
    HANDLE h = all ? FindFirstFileExW(path, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH) : INVALID_HANDLE_VALUE;
    if (h == INVALID_HANDLE_VALUE) { free(all); return 0; }
    size_t count = 0;
    do {
        all[count].opened = local_unix(f.ftLastWriteTime);
        wcscpy(all[count++].name, f.cFileName);
    } while (count < 2048 && FindNextFileW(h, &f));
    FindClose(h);
    qsort(all, count, sizeof *all, newer);

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link)) &&
        SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&file))) {
        if (!entry_cap && (entries = malloc(1024 * sizeof *entries))) entry_cap = 1024;
        if (!names_cap && (names = malloc(65536))) names_cap = 65536;
        for (size_t i = 0; i < count && i < 250 && entry_count < 60 && entry_count < entry_cap && names_len + 1024 < names_cap; i++) {
            _snwprintf(path, MAX_PATH * 2 - 1, L"%ls\\%ls", dir, all[i].name);
            if (FAILED(IPersistFile_Load(file, path, STGM_READ)) || IShellLinkW_GetPath(link, target, MAX_PATH, NULL, SLGP_RAWPATH) != S_OK) continue;
            if (!target[0] || target[1] != L':') continue;
            wchar_t root[] = { target[0], L':', L'\\', 0 };
            WIN32_FILE_ATTRIBUTE_DATA a;
            if (GetDriveTypeW(root) == DRIVE_REMOTE || !GetFileAttributesExW(target, GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (names_len) names[names_len++] = '/';
            int got = WideCharToMultiByte(CP_UTF8, 0, target, -1, names + names_len, (int)(names_cap - names_len), NULL, NULL);
            if (got <= 1) continue;
            names_len += (uint32_t)got - 1;
            Entry *e = &entries[entry_count++];
            e->attr = a.dwFileAttributes;
            e->size = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
            e->mtime = all[i].opened;
        }
    }
    if (file) IPersistFile_Release(file);
    if (link) IShellLinkW_Release(link);
    free(all);
    return entry_count;
}
uint32_t blood_bf_names_byte(uint32_t i) { return i < names_len ? (uint8_t)names[i] : 0; }
uint32_t blood_bf_entry_attr(uint32_t i) { return i < entry_count ? entries[i].attr : 0; }
uint64_t blood_bf_entry_size(uint32_t i) { return i < entry_count ? entries[i].size : 0; }

uint32_t blood_bf_drive_remote(uint32_t letter) {
    wchar_t root[] = { (wchar_t)letter, L':', L'\\', 0 };
    return GetDriveTypeW(root) == DRIVE_REMOTE;
}

// Network and optical drives are left out: asking a dead one stalls the window.
uint64_t blood_bf_drive_space(uint32_t letter, uint32_t free) {
    wchar_t root[] = { (wchar_t)letter, L':', L'\\', 0 };
    UINT kind = GetDriveTypeW(root);
    ULARGE_INTEGER mine, total, left;
    if ((kind != DRIVE_FIXED && kind != DRIVE_REMOVABLE && kind != DRIVE_RAMDISK) || !GetDiskFreeSpaceExW(root, &mine, &total, &left)) return 0;
    return free ? mine.QuadPart : total.QuadPart;
}
int64_t blood_bf_entry_time(uint32_t i) { return i < entry_count ? entries[i].mtime : 0; }

#define PIC_MAX 512

typedef struct Job {
    uint32_t id, mode, px;
    wchar_t *path;
    uint32_t w, h, *pixels;
    struct Job *next;
} Job;

static CRITICAL_SECTION lock;
static HANDLE wake;
static Job *todo, *done, *current;
static int started;

static const GUID image_list_id = { 0x46EB5926, 0x582E, 0x4017, { 0x9F, 0xDF, 0xE8, 0x99, 0x8D, 0xAA, 0x09, 0x50 } };

uint32_t blood_bf_folder_pixel(uint32_t r);

static uint32_t pixel(uint32_t p, int premultiplied, int folder) {
    uint32_t a = p >> 24, r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
    if (premultiplied && a && a < 255) {
        r = r * 255 / a; g = g * 255 / a; b = b * 255 / a;
        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;
    }
    if (folder && r > 110 && g > 70 && b < g) {
        uint32_t themed = blood_bf_folder_pixel(r);
        if (themed == 0xFFFFFFFFu) { r = r * 222 / 255; g = g * 138 / 255; b = g; }
        else { r = themed >> 16 & 0xFF; g = themed >> 8 & 0xFF; b = themed & 0xFF; }
    }
    return (a << 24) | (b << 16) | (g << 8) | r;
}

static int take_bitmap(HBITMAP bmp, uint32_t *w, uint32_t *h, uint32_t **out, int premultiplied, int folder) {
    BITMAP bm = { 0 };
    if (!GetObjectW(bmp, sizeof bm, &bm)) return 0;
    int bw = bm.bmWidth, bh = bm.bmHeight < 0 ? -bm.bmHeight : bm.bmHeight;
    if (bw < 1 || bh < 1 || bw > PIC_MAX || bh > PIC_MAX) return 0;
    uint32_t *px = malloc((size_t)bw * bh * 4);
    if (!px) return 0;
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = bw;
    bi.bmiHeader.biHeight = -bh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC dc = GetDC(NULL);
    int ok = GetDIBits(dc, bmp, 0, bh, px, &bi, DIB_RGB_COLORS) == bh;
    ReleaseDC(NULL, dc);
    if (!ok) { free(px); return 0; }
    uint32_t alpha = 0;
    for (int i = 0; i < bw * bh; i++) alpha |= px[i] >> 24;
    for (int i = 0; i < bw * bh; i++) {
        if (!alpha) px[i] |= 0xFF000000u;
        px[i] = pixel(px[i], premultiplied, folder);
    }
    *w = bw; *h = bh; *out = px;
    return 1;
}

static IWICImagingFactory *imaging(void);

// Not the shell: its thumbnail cache can fill transparency with black.
static int own_picture(Job *j) {
    const wchar_t *dot = wcsrchr(j->path, L'.');
    if (!dot || (_wcsicmp(dot, L".png") && _wcsicmp(dot, L".webp") && _wcsicmp(dot, L".tif") && _wcsicmp(dot, L".tiff"))) return 0;
    IWICImagingFactory *wic = imaging();
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *conv = NULL;
    IWICBitmapScaler *scale = NULL;
    UINT w = 0, h = 0;
    uint32_t *px = NULL;
    int ok = wic && SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(wic, j->path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
             SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &frame)) &&
             SUCCEEDED(IWICImagingFactory_CreateFormatConverter(wic, &conv)) &&
             SUCCEEDED(IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)frame, &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom)) &&
             SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &w, &h)) && w && h;
    if (ok) {
        UINT most = w > h ? w : h, fit = j->px < PIC_MAX ? j->px : PIC_MAX;
        if (most > fit) {
            w = (UINT)((uint64_t)w * fit / most); h = (UINT)((uint64_t)h * fit / most);
            if (!w) w = 1;
            if (!h) h = 1;
        }
        ok = SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(wic, &scale)) &&
             SUCCEEDED(IWICBitmapScaler_Initialize(scale, (IWICBitmapSource *)conv, w, h, WICBitmapInterpolationModeFant)) &&
             (px = malloc((size_t)w * h * 4)) && SUCCEEDED(IWICBitmapScaler_CopyPixels(scale, NULL, w * 4, w * h * 4, (BYTE *)px));
    }
    if (ok) {
        for (size_t i = 0; i < (size_t)w * h; i++) px[i] = pixel(px[i], 1, 0);
        j->w = w; j->h = h; j->pixels = px;
    } else free(px);
    if (scale) IWICBitmapScaler_Release(scale);
    if (conv) IWICFormatConverter_Release(conv);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (dec) IWICBitmapDecoder_Release(dec);
    if (wic) IWICImagingFactory_Release(wic);
    return ok;
}

static void load(Job *j) {
    if (j->mode == 3) {
        if (own_picture(j)) return;
        IShellItemImageFactory *factory = NULL;
        if (FAILED(SHCreateItemFromParsingName(j->path, NULL, &IID_IShellItemImageFactory, (void **)&factory))) return;
        SIZE size = { (LONG)j->px, (LONG)j->px };
        HBITMAP bmp = NULL;
        if (SUCCEEDED(IShellItemImageFactory_GetImage(factory, size, SIIGBF_THUMBNAILONLY | SIIGBF_RESIZETOFIT, &bmp)) && bmp) {
            take_bitmap(bmp, &j->w, &j->h, &j->pixels, 1, 0);
            DeleteObject(bmp);
        }
        IShellItemImageFactory_Release(factory);
        return;
    }
    SHFILEINFOW info = { 0 };
    UINT flags = SHGFI_SYSICONINDEX | (j->mode == 1 ? 0 : SHGFI_USEFILEATTRIBUTES);
    if (!SHGetFileInfoW(j->path, j->mode == 2 ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof info, flags)) return;
    IImageList *list = NULL;
    HICON handle = NULL;
    if (FAILED(SHGetImageList(j->px > 32 ? SHIL_EXTRALARGE : j->px > 16 ? SHIL_LARGE : SHIL_SMALL, &image_list_id, (void **)&list))) return;
    IImageList_GetIcon(list, info.iIcon, ILD_TRANSPARENT, &handle);
    IImageList_Release(list);
    if (!handle) return;
    ICONINFO parts = { 0 };
    if (GetIconInfo(handle, &parts)) {
        if (parts.hbmColor) take_bitmap(parts.hbmColor, &j->w, &j->h, &j->pixels, 0, j->mode == 2);
        if (parts.hbmColor) DeleteObject(parts.hbmColor);
        if (parts.hbmMask) DeleteObject(parts.hbmMask);
    }
    DestroyIcon(handle);
}

#define CACHE_LIMIT (500ull << 20)
#define CACHE_DROP (200ull << 20)
#define NAME_MAGIC 0x334E4642u
#define ART_MAGIC 0x32414642u

typedef struct { uint32_t magic; uint32_t art_lo, art_hi; } NameFile;
typedef struct { uint32_t magic, w, h, jpeg, len; } ArtHead;
typedef struct Saved { struct Saved *next; uint64_t key, source; uint32_t w, h; } Saved;

static SRWLOCK save_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE save_more = CONDITION_VARIABLE_INIT;
static Saved *saving;

// Pixels are kept as runs, small differences and recently seen colours. `out` holds 5 bytes a pixel.
static size_t qoi_pack(const uint32_t *px, size_t n, uint8_t *out) {
    uint32_t seen[64] = { 0 }, last = 0xFF000000u;
    size_t len = 0;
    int run = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t p = px[i];
        if (p == last) {
            if (++run == 62 || i == n - 1) { out[len++] = (uint8_t)(0xC0 | (run - 1)); run = 0; }
            continue;
        }
        if (run) { out[len++] = (uint8_t)(0xC0 | (run - 1)); run = 0; }
        uint8_t r = (uint8_t)p, g = (uint8_t)(p >> 8), b = (uint8_t)(p >> 16), a = (uint8_t)(p >> 24);
        int at = (r * 3 + g * 5 + b * 7 + a * 11) % 64;
        if (seen[at] == p) out[len++] = (uint8_t)at;
        else {
            seen[at] = p;
            if (a == (uint8_t)(last >> 24)) {
                int8_t dr = (int8_t)(r - (uint8_t)last), dg = (int8_t)(g - (uint8_t)(last >> 8)), db = (int8_t)(b - (uint8_t)(last >> 16));
                int8_t rg = (int8_t)(dr - dg), bg = (int8_t)(db - dg);
                if (dr > -3 && dr < 2 && dg > -3 && dg < 2 && db > -3 && db < 2)
                    out[len++] = (uint8_t)(0x40 | (dr + 2) << 4 | (dg + 2) << 2 | (db + 2));
                else if (rg > -9 && rg < 8 && dg > -33 && dg < 32 && bg > -9 && bg < 8) {
                    out[len++] = (uint8_t)(0x80 | (dg + 32));
                    out[len++] = (uint8_t)((rg + 8) << 4 | (bg + 8));
                } else { out[len++] = 0xFE; out[len++] = r; out[len++] = g; out[len++] = b; }
            } else { out[len++] = 0xFF; out[len++] = r; out[len++] = g; out[len++] = b; out[len++] = a; }
        }
        last = p;
    }
    return len;
}

static int qoi_unpack(const uint8_t *in, size_t len, uint32_t *px, size_t n) {
    uint32_t seen[64] = { 0 };
    uint8_t r = 0, g = 0, b = 0, a = 255;
    size_t at = 0, i = 0;
    while (i < n) {
        if (at >= len) return 0;
        uint8_t op = in[at++];
        int run = 1;
        if (op == 0xFE || op == 0xFF) {
            if (at + (op == 0xFF ? 4u : 3u) > len) return 0;
            r = in[at++]; g = in[at++]; b = in[at++];
            if (op == 0xFF) a = in[at++];
        } else if ((op >> 6) == 0) {
            uint32_t p = seen[op];
            r = (uint8_t)p; g = (uint8_t)(p >> 8); b = (uint8_t)(p >> 16); a = (uint8_t)(p >> 24);
        } else if ((op >> 6) == 1) {
            r = (uint8_t)(r + (op >> 4 & 3) - 2); g = (uint8_t)(g + (op >> 2 & 3) - 2); b = (uint8_t)(b + (op & 3) - 2);
        } else if ((op >> 6) == 2) {
            if (at >= len) return 0;
            uint8_t more = in[at++];
            int dg = (op & 63) - 32;
            r = (uint8_t)(r + dg - 8 + (more >> 4)); g = (uint8_t)(g + dg); b = (uint8_t)(b + dg - 8 + (more & 15));
        } else run = (op & 63) + 1;
        uint32_t p = (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)g << 8 | r;
        seen[(r * 3 + g * 5 + b * 7 + a * 11) % 64] = p;
        while (run-- && i < n) px[i++] = p;
    }
    return 1;
}

static IWICImagingFactory *imaging(void) {
    IWICImagingFactory *f = NULL;
    CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&f);
    return f;
}

static size_t jpeg_pack(IWICImagingFactory *wic, const uint32_t *px, uint32_t w, uint32_t h, uint8_t *out, size_t room) {
    uint8_t *bgr = malloc((size_t)w * h * 3);
    IStream *stream = NULL;
    IWICBitmapEncoder *enc = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    IPropertyBag2 *bag = NULL;
    size_t len = 0;
    if (bgr && wic && SUCCEEDED(CreateStreamOnHGlobal(NULL, TRUE, &stream)) &&
        SUCCEEDED(IWICImagingFactory_CreateEncoder(wic, &GUID_ContainerFormatJpeg, NULL, &enc)) &&
        SUCCEEDED(IWICBitmapEncoder_Initialize(enc, stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(enc, &frame, &bag))) {
        for (size_t i = 0; i < (size_t)w * h; i++) {
            bgr[i * 3] = (uint8_t)(px[i] >> 16); bgr[i * 3 + 1] = (uint8_t)(px[i] >> 8); bgr[i * 3 + 2] = (uint8_t)px[i];
        }
        PROPBAG2 option = { 0 };
        option.pstrName = L"ImageQuality";
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_R4;
        v.fltVal = 0.86f;
        IPropertyBag2_Write(bag, 1, &option, &v);
        WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
        LARGE_INTEGER start = { 0 };
        ULARGE_INTEGER end;
        ULONG got = 0;
        if (SUCCEEDED(IWICBitmapFrameEncode_Initialize(frame, bag)) &&
            SUCCEEDED(IWICBitmapFrameEncode_SetSize(frame, w, h)) &&
            SUCCEEDED(IWICBitmapFrameEncode_SetPixelFormat(frame, &format)) &&
            SUCCEEDED(IWICBitmapFrameEncode_WritePixels(frame, h, w * 3, w * h * 3, bgr)) &&
            SUCCEEDED(IWICBitmapFrameEncode_Commit(frame)) && SUCCEEDED(IWICBitmapEncoder_Commit(enc)) &&
            SUCCEEDED(IStream_Seek(stream, start, STREAM_SEEK_CUR, &end)) && end.QuadPart && end.QuadPart <= room &&
            SUCCEEDED(IStream_Seek(stream, start, STREAM_SEEK_SET, NULL)) &&
            SUCCEEDED(stream->lpVtbl->Read(stream, out, (ULONG)end.QuadPart, &got)) && got == end.QuadPart)
            len = got;
    }
    if (bag) IPropertyBag2_Release(bag);
    if (frame) IWICBitmapFrameEncode_Release(frame);
    if (enc) IWICBitmapEncoder_Release(enc);
    if (stream) IStream_Release(stream);
    free(bgr);
    return len;
}

static int jpeg_unpack(uint8_t *data, uint32_t len, uint32_t *px, uint32_t w, uint32_t h) {
    static __declspec(thread) IWICImagingFactory *wic;
    if (!wic) wic = imaging();
    IWICStream *stream = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *to = NULL;
    UINT fw = 0, fh = 0;
    int ok = wic && SUCCEEDED(IWICImagingFactory_CreateStream(wic, &stream)) &&
             SUCCEEDED(IWICStream_InitializeFromMemory(stream, data, len)) &&
             SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(wic, (IStream *)stream, NULL, WICDecodeMetadataCacheOnDemand, &dec)) &&
             SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &frame)) &&
             SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &fw, &fh)) && fw == w && fh == h &&
             SUCCEEDED(IWICImagingFactory_CreateFormatConverter(wic, &to)) &&
             SUCCEEDED(IWICFormatConverter_Initialize(to, (IWICBitmapSource *)frame, &GUID_WICPixelFormat32bppRGBA,
                                                      WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom)) &&
             SUCCEEDED(IWICFormatConverter_CopyPixels(to, NULL, w * 4, w * h * 4, (BYTE *)px));
    if (to) IWICFormatConverter_Release(to);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (dec) IWICBitmapDecoder_Release(dec);
    if (stream) IWICStream_Release(stream);
    return ok;
}

static const wchar_t *cache_dir(void) {
    static wchar_t dir[MAX_PATH + 40];
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    BOOL pending;
    InitOnceBeginInitialize(&once, 0, &pending, NULL);
    if (pending) {
        wchar_t temp[MAX_PATH];
        if (GetTempPathW(MAX_PATH, temp)) {
            _snwprintf(dir, MAX_PATH + 39, L"%lsBloodyfiles", temp);
            CreateDirectoryW(dir, NULL);
            wcscat(dir, L"\\thumbs");
            CreateDirectoryW(dir, NULL);
            wcscat(dir, L"\\");
        }
        InitOnceComplete(&once, 0, NULL);
    }
    return dir;
}

static uint64_t mix(uint64_t h, const void *data, size_t len) {
    const uint8_t *p = data;
    for (size_t i = 0; i < len; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static uint64_t cache_key(const Job *j, uint64_t *source) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    // A type's icon is shared by every file with that extension, so only the extension names it.
    if (j->mode == 0) {
        const wchar_t *name = wcsrchr(j->path, L'\\'), *dot = wcsrchr(name ? name : j->path, L'.');
        uint64_t h = 14695981039346656037ull;
        for (const wchar_t *c = dot ? dot : L"."; *c; c++) {
            wchar_t low = towlower(*c);
            h = mix(h, &low, sizeof low);
        }
        uint32_t more[2] = { j->mode, j->px };
        *source = ~0ull;
        h = mix(h, more, sizeof more);
        return h ? h : 1;
    }
    if (!GetFileAttributesExW(j->path, GetFileExInfoStandard, &a)) return 0;
    *source = (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow;
    uint64_t h = mix(14695981039346656037ull, j->path, wcslen(j->path) * 2);
    uint32_t more[6] = { j->mode, j->px, a.ftLastWriteTime.dwLowDateTime, a.ftLastWriteTime.dwHighDateTime, a.nFileSizeLow, a.nFileSizeHigh };
    h = mix(h, more, sizeof more);
    return h ? h : 1;
}

static void cache_name(const wchar_t *kind, uint64_t key, wchar_t *out, size_t room) {
    _snwprintf(out, room - 1, L"%ls%ls%016llx", cache_dir(), kind, (unsigned long long)key);
    out[room - 1] = 0;
}

static void cache_touch(HANDLE f) {
    FILETIME then, now;
    if (!GetFileTime(f, NULL, NULL, &then)) return;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a = { { then.dwLowDateTime, then.dwHighDateTime } }, b = { { now.dwLowDateTime, now.dwHighDateTime } };
    if (b.QuadPart > a.QuadPart + 36000000000ull) SetFileTime(f, NULL, NULL, &now);
}

static HANDLE cache_open(const wchar_t *name) {
    return CreateFileW(name, GENERIC_READ | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
}

static int cache_read(Job *j, uint64_t key) {
    wchar_t name[MAX_PATH + 80];
    cache_name(L"", key, name, MAX_PATH + 80);
    HANDLE f = cache_open(name);
    if (f == INVALID_HANDLE_VALUE) return 0;
    NameFile n;
    DWORD got = 0;
    int ok = ReadFile(f, &n, sizeof n, &got, NULL) && got == sizeof n && n.magic == NAME_MAGIC;
    if (ok) cache_touch(f);
    CloseHandle(f);
    if (!ok) return 0;
    cache_name(L"a", (uint64_t)n.art_hi << 32 | n.art_lo, name, MAX_PATH + 80);
    f = cache_open(name);
    if (f == INVALID_HANDLE_VALUE) return 0;
    ArtHead h;
    uint8_t *data = NULL;
    uint32_t *px = NULL;
    ok = ReadFile(f, &h, sizeof h, &got, NULL) && got == sizeof h && h.magic == ART_MAGIC &&
         h.w && h.h && h.w <= PIC_MAX && h.h <= PIC_MAX && h.len && h.len <= h.w * h.h * 5;
    ok = ok && (data = malloc(h.len)) && (px = malloc((size_t)h.w * h.h * 4)) && ReadFile(f, data, h.len, &got, NULL) && got == h.len;
    ok = ok && (h.jpeg ? jpeg_unpack(data, h.len, px, h.w, h.h) : qoi_unpack(data, h.len, px, (size_t)h.w * h.h));
    if (ok) cache_touch(f);
    CloseHandle(f);
    free(data);
    if (ok) { j->w = h.w; j->h = h.h; j->pixels = px; }
    else free(px);
    return ok;
}

typedef struct { uint64_t used, size; wchar_t name[24]; } Kept;
static int older(const void *a, const void *b) {
    uint64_t x = ((const Kept *)a)->used, y = ((const Kept *)b)->used;
    return x < y ? -1 : x > y;
}

static uint64_t cache_trim(uint64_t more) {
    wchar_t path[MAX_PATH + 80];
    _snwprintf(path, MAX_PATH + 79, L"%ls*", cache_dir());
    path[MAX_PATH + 79] = 0;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileExW(path, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return 0;
    Kept *all = NULL;
    size_t count = 0, room = 0;
    uint64_t total = 0;
    do {
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || wcslen(d.cFileName) >= 24) continue;
        if (count == room) {
            Kept *p = realloc(all, (room * 2 + 1024) * sizeof *p);
            if (!p) break;
            all = p;
            room = room * 2 + 1024;
        }
        all[count].used = (uint64_t)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
        all[count].size = (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow;
        wcscpy(all[count].name, d.cFileName);
        total += all[count++].size;
    } while (FindNextFileW(h, &d));
    FindClose(h);
    if (total + more > CACHE_LIMIT) {
        qsort(all, count, sizeof *all, older);
        for (size_t i = 0; i < count && total + more > CACHE_LIMIT - CACHE_DROP; i++) {
            _snwprintf(path, MAX_PATH + 79, L"%ls%ls", cache_dir(), all[i].name);
            path[MAX_PATH + 79] = 0;
            if (DeleteFileW(path)) total -= all[i].size;
        }
    }
    free(all);
    return total;
}

static int cache_put(const wchar_t *name, const void *head, DWORD head_len, const void *data, DWORD len) {
    wchar_t part[MAX_PATH + 100];
    _snwprintf(part, MAX_PATH + 99, L"%ls.%lu", name, GetCurrentProcessId());
    part[MAX_PATH + 99] = 0;
    HANDLE f = CreateFileW(part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD put = 0;
    int ok = WriteFile(f, head, head_len, &put, NULL) && put == head_len && (!len || (WriteFile(f, data, len, &put, NULL) && put == len));
    CloseHandle(f);
    if (ok && MoveFileExW(part, name, MOVEFILE_REPLACE_EXISTING)) return 1;
    DeleteFileW(part);
    return 0;
}

static DWORD WINAPI cache_writer(void *arg) {
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IWICImagingFactory *wic = imaging();
    uint64_t total = cache_trim(0), since = 0;
    for (;;) {
        AcquireSRWLockExclusive(&save_lock);
        while (!saving) SleepConditionVariableSRW(&save_more, &save_lock, INFINITE, 0);
        Saved *s = saving;
        saving = s->next;
        ReleaseSRWLockExclusive(&save_lock);
        const uint32_t *px = (const uint32_t *)(s + 1);
        size_t n = (size_t)s->w * s->h;
        uint8_t *packed = malloc(n * 5), *jpeg = NULL;
        if (!packed) { free(s); continue; }
        ArtHead h = { ART_MAGIC, s->w, s->h, 0, (uint32_t)qoi_pack(px, n, packed) };
        uint8_t *data = packed;
        if (h.len > n) {
            uint32_t alpha = 0xFF000000u;
            for (size_t i = 0; i < n; i++) alpha &= px[i];
            if (alpha == 0xFF000000u && (jpeg = malloc(h.len))) {
                size_t len = jpeg_pack(wic, px, s->w, s->h, jpeg, h.len);
                if (len) { data = jpeg; h.len = (uint32_t)len; h.jpeg = 1; }
            }
        }
        if (s->source > h.len + sizeof h) {
            uint64_t art = mix(mix(14695981039346656037ull, &h, sizeof h), data, h.len);
            uint64_t more = h.len + sizeof h + sizeof(NameFile);
            if (total + more > CACHE_LIMIT || since > (16ull << 20)) {
                total = cache_trim(more);
                since = 0;
            }
            wchar_t name[MAX_PATH + 80];
            cache_name(L"a", art, name, MAX_PATH + 80);
            int there = GetFileAttributesW(name) != INVALID_FILE_ATTRIBUTES;
            if (!there && cache_put(name, &h, sizeof h, data, h.len)) { there = 1; total += h.len + sizeof h; since += h.len + sizeof h; }
            if (there) {
                NameFile nf = { NAME_MAGIC, (uint32_t)art, (uint32_t)(art >> 32) };
                cache_name(L"", s->key, name, MAX_PATH + 80);
                if (cache_put(name, &nf, sizeof nf, NULL, 0)) total += sizeof nf;
            }
        }
        free(packed);
        free(jpeg);
        free(s);
    }
    return 0;
}

static void cache_write(const Job *j, uint64_t key, uint64_t source) {
    size_t bytes = (size_t)j->w * j->h * 4;
    Saved *s = malloc(sizeof *s + bytes);
    if (!s) return;
    s->key = key;
    s->source = source;
    s->w = j->w;
    s->h = j->h;
    memcpy(s + 1, j->pixels, bytes);
    AcquireSRWLockExclusive(&save_lock);
    s->next = saving;
    saving = s;
    ReleaseSRWLockExclusive(&save_lock);
    WakeConditionVariable(&save_more);
}

// Thumbnails and programs' own icons come from the cache when they can. Windows' icon calls are
// made one at a time, and tried again: asked by several threads at once they can come back empty.
static void load_kept(Job *j) {
    static SRWLOCK icons = SRWLOCK_INIT;
    uint64_t source = 0;
    uint64_t key = j->mode != 2 ? cache_key(j, &source) : 0;
    if (key && cache_read(j, key)) return;
    if (j->mode == 3) load(j);
    else {
        for (int tries = 0; tries < 3 && !j->pixels; tries++) {
            if (tries) Sleep(40);
            AcquireSRWLockExclusive(&icons);
            load(j);
            ReleaseSRWLockExclusive(&icons);
        }
    }
    if (key && j->pixels) cache_write(j, key, j->mode == 3 ? source : ~0ull);
}

static DWORD WINAPI worker(void *arg) {
    (void)arg;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    for (;;) {
        EnterCriticalSection(&lock);
        // Cheap icons first, so a slow thumbnail or program does not hold up the rest; among equals
        // the oldest, which is the one highest on screen.
        Job **best = NULL;
        int rank = 9;
        for (Job **at = &todo; *at; at = &(*at)->next) {
            int r = (*at)->mode == 3 ? 2 : (*at)->mode == 1;
            if (r <= rank) { rank = r; best = at; }
        }
        Job *j = best ? *best : NULL;
        if (j) *best = j->next;
        LeaveCriticalSection(&lock);
        if (!j) { WaitForSingleObject(wake, INFINITE); continue; }
        load_kept(j);
        EnterCriticalSection(&lock);
        j->next = done;
        done = j;
        LeaveCriticalSection(&lock);
    }
}

void blood_bf_pic_request(uint32_t id, const uint8_t *path, size_t len, uint32_t mode, uint32_t px) {
    if (!started) {
        InitializeCriticalSection(&lock);
        wake = CreateEventW(NULL, FALSE, FALSE, NULL);
        SYSTEM_INFO cpu;
        GetSystemInfo(&cpu);
        int loaders = (int)cpu.dwNumberOfProcessors / 2;
        if (loaders < 3) loaders = 3;
        if (loaders > 8) loaders = 8;
        for (int i = 0; i < loaders; i++) CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL));
        CloseHandle(CreateThread(NULL, 0, cache_writer, NULL, 0, NULL));
        started = 1;
    }
    Job *j = calloc(1, sizeof *j);
    if (!j) return;
    j->id = id; j->mode = mode; j->px = px > PIC_MAX ? PIC_MAX : px;
    j->path = wide(path, len);
    if (!j->path) { free(j); return; }
    EnterCriticalSection(&lock);
    j->next = todo;
    todo = j;
    LeaveCriticalSection(&lock);
    SetEvent(wake);
}

uint32_t blood_bf_pic_now(const uint8_t *path, size_t len, uint32_t mode, uint32_t px) {
    static int com;
    if (!com) { CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); com = 1; }
    Job *j = calloc(1, sizeof *j);
    if (!j) return 0;
    j->mode = mode;
    j->px = px > PIC_MAX ? PIC_MAX : px;
    j->path = wide(path, len);
    uint64_t source = 0, key = j->path ? cache_key(j, &source) : 0;
    // The two stand-in icons are fetched on the spot when the disk has no copy.
    int stock = j->path && (mode == 2 || !wcscmp(j->path, L"blank"));
    if (!key || !cache_read(j, key)) {
        if (stock) load_kept(j);
        if (!j->pixels) { free(j->path); free(j); return 0; }
    }
    if (current) { free(current->path); free(current->pixels); free(current); }
    current = j;
    return 1;
}

uint32_t blood_bf_pic_next(void) {
    if (!started) return 0;
    if (current) { free(current->path); free(current->pixels); free(current); current = NULL; }
    EnterCriticalSection(&lock);
    current = done;
    if (current) done = current->next;
    LeaveCriticalSection(&lock);
    return current ? current->id : 0;
}
uint32_t blood_bf_pic_w(void) { return current && current->pixels ? current->w : 0; }
uint32_t blood_bf_pic_h(void) { return current && current->pixels ? current->h : 0; }
uint32_t blood_bf_pic_word(uint32_t i) { return current && current->pixels && i < current->w * current->h ? current->pixels[i] : 0; }

static IMFPMediaPlayer *player;

// Dragging the bar asks for far more places than the decoder can reach. Only one seek is under
// way at a time; when it lands, the newest place asked for is next.
static int seeking;
static uint32_t wanted;
static int has_wanted;
static void seek_to(uint32_t ms);

static HRESULT STDMETHODCALLTYPE cb_query(IMFPMediaPlayerCallback *self, REFIID id, void **out) {
    if (IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IMFPMediaPlayerCallback)) { *out = self; return S_OK; }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE cb_ref(IMFPMediaPlayerCallback *self) { (void)self; return 1; }
static void STDMETHODCALLTYPE cb_event(IMFPMediaPlayerCallback *self, MFP_EVENT_HEADER *e) {
    (void)self;
    if (e->eEventType != MFP_EVENT_TYPE_POSITION_SET) return;
    seeking = 0;
    if (has_wanted) { has_wanted = 0; seek_to(wanted); }
}
static IMFPMediaPlayerCallbackVtbl cb_vtable = { cb_query, cb_ref, cb_ref, cb_event };
static IMFPMediaPlayerCallback callback = { &cb_vtable };
static HWND video, hooked;
static RECT place;
static int shown;

static void put_video(void) {
    if (!video) return;
    HWND owner = (HWND)blood_bf_window();
    if (!shown || !owner) { ShowWindow(video, SW_HIDE); return; }
    UINT dpi = GetDpiForWindow(owner);
    POINT at = { MulDiv(place.left, dpi, 96), MulDiv(place.top, dpi, 96) };
    ClientToScreen(owner, &at);
    SetWindowPos(video, NULL, at.x, at.y, MulDiv(place.right, dpi, 96), MulDiv(place.bottom, dpi, 96), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void blood_bf_media_toggle(void);

static LRESULT CALLBACK video_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        FillRect(dc, &ps.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
        EndPaint(h, &ps);
        if (player) IMFPMediaPlayer_UpdateVideo(player);
        return 0;
    }
    case WM_SIZE: if (player) IMFPMediaPlayer_UpdateVideo(player); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_LBUTTONUP: blood_bf_media_toggle(); return 0;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK follow(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    (void)id; (void)data;
    LRESULT r = DefSubclassProc(h, m, wp, lp);
    if (m == WM_WINDOWPOSCHANGED) put_video();
    return r;
}

void blood_bf_media_close(void) {
    if (player) {
        IMFPMediaPlayer_Shutdown(player);
        IMFPMediaPlayer_Release(player);
        player = NULL;
    }
    shown = 0;
    seeking = has_wanted = 0;
    if (video) { DestroyWindow(video); video = NULL; }
}

void blood_bf_media_open(const uint8_t *path, size_t len, uint32_t autoplay, uint32_t muted, uint32_t volume) {
    blood_bf_media_close();
    HWND owner = (HWND)blood_bf_window();
    if (!owner) return;
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = video_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_HAND);
    wc.lpszClassName = L"BloodyfilesVideo";
    RegisterClassW(&wc);
    if (hooked != owner && SetWindowSubclass(owner, follow, 1, 0)) hooked = owner;
    video = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, owner, NULL, wc.hInstance, NULL);
    wchar_t *w = wide(path, len);
    if (video && w && SUCCEEDED(MFPCreateMediaPlayer(w, FALSE, MFP_OPTION_NONE, &callback, video, &player)) && player) {
        IMFPMediaPlayer_SetMute(player, muted != 0);
        IMFPMediaPlayer_SetVolume(player, (float)volume / 100.0f);
        IMFPMediaPlayer_Play(player);
        if (!autoplay) IMFPMediaPlayer_Pause(player);
    }
    free(w);
}

void blood_bf_media_place(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t visible) {
    RECT r = { (LONG)x, (LONG)y, (LONG)w, (LONG)h };
    if (EqualRect(&r, &place) && shown == (int)visible && video && (!!IsWindowVisible(video)) == shown) return;
    place = r;
    shown = (int)visible;
    put_video();
}

uint32_t blood_bf_media_state(void) {
    MFP_MEDIAPLAYER_STATE s = MFP_MEDIAPLAYER_STATE_EMPTY;
    if (!player || FAILED(IMFPMediaPlayer_GetState(player, &s))) return 0;
    return s == MFP_MEDIAPLAYER_STATE_PLAYING ? 2 : 1;
}
void blood_bf_media_toggle(void) {
    if (!player) return;
    if (blood_bf_media_state() == 2) IMFPMediaPlayer_Pause(player); else IMFPMediaPlayer_Play(player);
}

static uint32_t millis(int duration) {
    PROPVARIANT v;
    PropVariantInit(&v);
    HRESULT hr = E_FAIL;
    if (player) hr = duration ? IMFPMediaPlayer_GetDuration(player, &MFP_POSITIONTYPE_100NS, &v)
                              : IMFPMediaPlayer_GetPosition(player, &MFP_POSITIONTYPE_100NS, &v);
    uint32_t out = SUCCEEDED(hr) && (v.vt == VT_I8 || v.vt == VT_UI8) ? (uint32_t)(v.hVal.QuadPart / 10000) : 0;
    PropVariantClear(&v);
    return out;
}
uint32_t blood_bf_media_pos(void) { return seeking ? wanted : millis(0); }
uint32_t blood_bf_media_len(void) { return millis(1); }
static void seek_to(uint32_t ms) {
    if (!player) return;
    PROPVARIANT v;
    PropVariantInit(&v);
    v.vt = VT_I8;
    v.hVal.QuadPart = (LONGLONG)ms * 10000;
    wanted = ms;
    if (SUCCEEDED(IMFPMediaPlayer_SetPosition(player, &MFP_POSITIONTYPE_100NS, &v))) seeking = 1;
}
void blood_bf_media_seek(uint32_t ms) {
    if (!player) return;
    if (seeking) { wanted = ms; has_wanted = 1; }
    else seek_to(ms);
}
void blood_bf_media_mute(uint32_t muted) { if (player) IMFPMediaPlayer_SetMute(player, muted != 0); }

#define ROWS 128

typedef struct { char text[256]; uint32_t len, flags, id, w, h, *pixels; HMENU sub; } Row;
static Row rows[ROWS];
static uint32_t row_count;
static IContextMenu *cm;
static IContextMenu2 *cm2;
static HMENU root;

static void clear_rows(void) {
    for (uint32_t i = 0; i < row_count; i++) free(rows[i].pixels);
    memset(rows, 0, sizeof rows);
    row_count = 0;
}

static void read_level(HMENU menu) {
    clear_rows();
    int n = GetMenuItemCount(menu);
    int last_rule = 1;
    for (int i = 0; i < n && row_count < ROWS; i++) {
        wchar_t text[200] = { 0 };
        MENUITEMINFOW mi = { sizeof mi };
        mi.fMask = MIIM_STRING | MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU | MIIM_STATE | MIIM_BITMAP;
        mi.dwTypeData = text;
        mi.cch = 199;
        if (!GetMenuItemInfoW(menu, i, TRUE, &mi)) continue;
        Row *r = &rows[row_count];
        if (mi.fType & MFT_SEPARATOR) {
            if (!last_rule) { r->flags = 1; row_count++; last_rule = 1; }
            continue;
        }
        if (!text[0]) continue;
        wchar_t clean[200];
        int k = 0;
        for (int c = 0; text[c] && text[c] != L'\t' && k < 199; c++) {
            if (text[c] == L'&') { if (text[c + 1] == L'&') c++; else continue; }
            clean[k++] = text[c];
        }
        clean[k] = 0;
        int got = WideCharToMultiByte(CP_UTF8, 0, clean, -1, r->text, sizeof r->text, NULL, NULL);
        if (got <= 1) continue;
        r->len = got - 1;
        r->id = mi.wID;
        r->sub = mi.hSubMenu;
        r->flags = (mi.hSubMenu ? 2 : 0) | ((mi.fState & MFS_DISABLED) ? 4 : 0) | ((mi.fState & MFS_DEFAULT) ? 8 : 0);
        // The small values are menu glyphs and the callback marker, not bitmaps.
        if ((INT_PTR)mi.hbmpItem > 11) take_bitmap(mi.hbmpItem, &r->w, &r->h, &r->pixels, 1, 0);
        row_count++;
        last_rule = 0;
    }
    if (row_count && rows[row_count - 1].flags == 1) row_count--;
}

void blood_bf_shell_close(void) {
    clear_rows();
    if (cm2) { IContextMenu2_Release(cm2); cm2 = NULL; }
    if (cm) { IContextMenu_Release(cm); cm = NULL; }
    if (root) { DestroyMenu(root); root = NULL; }
}

uint32_t blood_bf_shell_items(const uint8_t *path, size_t len) {
    blood_bf_shell_close();
    OleInitialize(NULL);
    HWND owner = (HWND)blood_bf_window();
    wchar_t *w = wide(path, len);
    if (!w) return 0;
    PIDLIST_ABSOLUTE id = ILCreateFromPathW(w);
    free(w);
    IShellFolder *folder = NULL;
    PCUITEMID_CHILD child = NULL;
    root = CreatePopupMenu();
    if (id && root &&
        SUCCEEDED(SHBindToParent(id, &IID_IShellFolder, (void **)&folder, &child)) &&
        SUCCEEDED(IShellFolder_GetUIObjectOf(folder, owner, 1, &child, &IID_IContextMenu, NULL, (void **)&cm)) &&
        SUCCEEDED(IContextMenu_QueryContextMenu(cm, root, 0, 1, 0x7FFF, CMF_NORMAL))) {
        IContextMenu_QueryInterface(cm, &IID_IContextMenu2, (void **)&cm2);
        if (cm2) IContextMenu2_HandleMenuMsg(cm2, WM_INITMENUPOPUP, (WPARAM)root, 0);
        read_level(root);
    }
    if (folder) IShellFolder_Release(folder);
    if (id) ILFree(id);
    return row_count;
}
uint32_t blood_bf_shell_sub(uint32_t i) {
    if (i >= row_count || !rows[i].sub) return row_count;
    HMENU sub = rows[i].sub;
    if (cm2) IContextMenu2_HandleMenuMsg(cm2, WM_INITMENUPOPUP, (WPARAM)sub, MAKELPARAM(i, 0));
    read_level(sub);
    return row_count;
}
uint32_t blood_bf_shell_top(void) { if (root) read_level(root); return row_count; }
uint32_t blood_bf_row_len(uint32_t i) { return i < row_count ? rows[i].len : 0; }
uint32_t blood_bf_row_byte(uint32_t i, uint32_t k) { return i < row_count && k < rows[i].len ? (uint8_t)rows[i].text[k] : 0; }
uint32_t blood_bf_row_flags(uint32_t i) { return i < row_count ? rows[i].flags : 0; }
uint32_t blood_bf_row_w(uint32_t i) { return i < row_count && rows[i].pixels ? rows[i].w : 0; }
uint32_t blood_bf_row_h(uint32_t i) { return i < row_count && rows[i].pixels ? rows[i].h : 0; }
uint32_t blood_bf_row_word(uint32_t i, uint32_t k) {
    return i < row_count && rows[i].pixels && k < rows[i].w * rows[i].h ? rows[i].pixels[k] : 0;
}
void blood_bf_shell_invoke(uint32_t i) {
    if (!cm || i >= row_count || rows[i].id < 1) return;
    CMINVOKECOMMANDINFO run = { sizeof run };
    run.hwnd = (HWND)blood_bf_window();
    run.lpVerb = MAKEINTRESOURCEA(rows[i].id - 1);
    run.nShow = SW_SHOWNORMAL;
    IContextMenu_InvokeCommand(cm, &run);
}

uint32_t blood_bf_confirm(const uint8_t *text, size_t len) {
    wchar_t *w = wide(text, len);
    if (!w) return 0;
    int r = MessageBoxW((HWND)blood_bf_window(), w, L"Bloodyfiles", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
    free(w);
    return r == IDYES;
}
