#define COBJMACROS
#include <windows.h>
#include <wincodec.h>
#include <propidl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wchar.h>

static volatile LONG busy, made, failed;

static const wchar_t *const endings[] = { L"png", L"jpg", L"bmp", L"tif", L"mp3", L"m4a", L"wav", L"flac", L"wma", L"mp4",
                                         L"txt", L"md", L"html", L"docx", L"pdf" };
int blood_bf_to_media(const wchar_t *from, const wchar_t *to, uint32_t format);
int blood_bf_to_document(const wchar_t *from, const wchar_t *to, uint32_t format);

static WICBitmapTransformOptions turned(IWICBitmapFrameDecode *frame) {
    IWICMetadataQueryReader *reader = NULL;
    PROPVARIANT v;
    PropVariantInit(&v);
    WICBitmapTransformOptions t = WICBitmapTransformRotate0;
    if (SUCCEEDED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &reader)) &&
        SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(reader, L"/app1/ifd/{ushort=274}", &v)) && v.vt == VT_UI2) {
        if (v.uiVal == 2) t = WICBitmapTransformFlipHorizontal;
        else if (v.uiVal == 3) t = WICBitmapTransformRotate180;
        else if (v.uiVal == 4) t = WICBitmapTransformFlipVertical;
        else if (v.uiVal == 5) t = WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal;
        else if (v.uiVal == 6) t = WICBitmapTransformRotate90;
        else if (v.uiVal == 7) t = WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal;
        else if (v.uiVal == 8) t = WICBitmapTransformRotate270;
    }
    PropVariantClear(&v);
    if (reader) IWICMetadataQueryReader_Release(reader);
    return t;
}

static int free_name(const wchar_t *from, uint32_t format, wchar_t to[2200]) {
    const wchar_t *dot = wcsrchr(from, L'.');
    int stem = dot && !wcschr(dot, L'\\') ? (int)(dot - from) : (int)wcslen(from);
    for (int n = 1; n < 1000; n++) {
        if (n == 1) _snwprintf(to, 2199, L"%.*ls.%ls", stem, from, endings[format]);
        else _snwprintf(to, 2199, L"%.*ls (%d).%ls", stem, from, n, endings[format]);
        to[2199] = 0;
        if (GetFileAttributesW(to) == INVALID_FILE_ATTRIBUTES) break;
    }
    return GetFileAttributesW(to) == INVALID_FILE_ATTRIBUTES;
}

static int convert_one(IWICImagingFactory *f, const wchar_t *from, uint32_t format) {
    wchar_t to[2200];
    if (!free_name(from, format, to)) return 0;
    if (format >= 10) return blood_bf_to_document(from, to, format);
    if (format >= 4) return blood_bf_to_media(from, to, format);
    if (!f) return 0;

    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *conv = NULL;
    IWICBitmapFlipRotator *turn = NULL;
    IWICStream *stream = NULL;
    IWICBitmapEncoder *enc = NULL;
    IWICBitmapFrameEncode *out = NULL;
    BYTE *pixels = NULL;
    UINT w = 0, h = 0;
    int ok = 0, opened = 0;
    int flat = format == 1 || format == 2;
    const GUID *kind = format == 0 ? &GUID_ContainerFormatPng : format == 1 ? &GUID_ContainerFormatJpeg
                     : format == 2 ? &GUID_ContainerFormatBmp : &GUID_ContainerFormatTiff;
    WICPixelFormatGUID want = flat ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA;
    if (FAILED(IWICImagingFactory_CreateDecoderFromFilename(f, from, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) goto done;
    if (FAILED(IWICBitmapDecoder_GetFrame(dec, 0, &frame))) goto done;
    if (FAILED(IWICImagingFactory_CreateFormatConverter(f, &conv))) goto done;
    if (FAILED(IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)frame, &GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom))) goto done;
    if (FAILED(IWICImagingFactory_CreateBitmapFlipRotator(f, &turn))) goto done;
    if (FAILED(IWICBitmapFlipRotator_Initialize(turn, (IWICBitmapSource *)conv, turned(frame)))) goto done;
    if (FAILED(IWICBitmapFlipRotator_GetSize(turn, &w, &h)) || !w || !h || (uint64_t)w * h > 120000000ull) goto done;
    pixels = malloc((size_t)w * h * 4);
    if (!pixels || FAILED(IWICBitmapFlipRotator_CopyPixels(turn, NULL, w * 4, w * h * 4, pixels))) goto done;
    UINT stride = w * 4;
    if (flat) {
        stride = (w * 3 + 3) & ~3u;
        for (UINT y = 0; y < h; y++) {
            BYTE *in = pixels + (size_t)y * w * 4, *at = pixels + (size_t)y * stride;
            for (UINT x = 0; x < w; x++, in += 4, at += 3) {
                unsigned a = in[3];
                BYTE b = (BYTE)((in[0] * a + 255u * (255 - a)) / 255), g = (BYTE)((in[1] * a + 255u * (255 - a)) / 255),
                     r = (BYTE)((in[2] * a + 255u * (255 - a)) / 255);
                at[0] = b; at[1] = g; at[2] = r;
            }
        }
    }
    if (FAILED(IWICImagingFactory_CreateStream(f, &stream)) || FAILED(IWICStream_InitializeFromFilename(stream, to, GENERIC_WRITE))) goto done;
    opened = 1;
    if (FAILED(IWICImagingFactory_CreateEncoder(f, kind, NULL, &enc))) goto done;
    if (FAILED(IWICBitmapEncoder_Initialize(enc, (IStream *)stream, WICBitmapEncoderNoCache))) goto done;
    if (FAILED(IWICBitmapEncoder_CreateNewFrame(enc, &out, NULL)) || FAILED(IWICBitmapFrameEncode_Initialize(out, NULL))) goto done;
    WICPixelFormatGUID got = want;
    if (FAILED(IWICBitmapFrameEncode_SetSize(out, w, h)) || FAILED(IWICBitmapFrameEncode_SetPixelFormat(out, &got)) || !IsEqualGUID(&got, &want)) goto done;
    if (FAILED(IWICBitmapFrameEncode_WritePixels(out, h, stride, stride * h, pixels))) goto done;
    ok = SUCCEEDED(IWICBitmapFrameEncode_Commit(out)) && SUCCEEDED(IWICBitmapEncoder_Commit(enc));
done:
    if (out) IWICBitmapFrameEncode_Release(out);
    if (enc) IWICBitmapEncoder_Release(enc);
    if (stream) IWICStream_Release(stream);
    if (turn) IWICBitmapFlipRotator_Release(turn);
    if (conv) IWICFormatConverter_Release(conv);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (dec) IWICBitmapDecoder_Release(dec);
    free(pixels);
    if (!ok && opened) DeleteFileW(to);
    return ok;
}

typedef struct { wchar_t *paths; uint32_t format; } Ask;

static DWORD WINAPI run(void *arg) {
    Ask *a = arg;
    HRESULT started = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IWICImagingFactory *f = NULL;
    CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&f);
    for (wchar_t *at = a->paths; *at;) {
        wchar_t *end = wcschr(at, L'\n');
        if (end) *end = 0;
        if (convert_one(f, at, a->format)) InterlockedIncrement(&made);
        else InterlockedIncrement(&failed);
        if (!end) break;
        at = end + 1;
    }
    if (f) IWICImagingFactory_Release(f);
    if (SUCCEEDED(started)) CoUninitialize();
    free(a->paths);
    free(a);
    InterlockedExchange(&busy, 0);
    return 0;
}

uint32_t blood_bf_convert_start(const uint8_t *paths, size_t len, uint32_t format) {
    if (format > 14 || !len || InterlockedCompareExchange(&busy, 1, 0)) return 1;
    made = failed = 0;
    Ask *a = calloc(1, sizeof *a);
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)paths, (int)len, NULL, 0);
    if (a) a->paths = calloc((size_t)n + 1, sizeof(wchar_t));
    if (!a || !a->paths) { free(a); busy = 0; return 1; }
    MultiByteToWideChar(CP_UTF8, 0, (const char *)paths, (int)len, a->paths, n);
    a->format = format;
    HANDLE t = CreateThread(NULL, 0, run, a, 0, NULL);
    if (!t) { free(a->paths); free(a); busy = 0; return 1; }
    CloseHandle(t);
    return 0;
}
uint32_t blood_bf_convert_busy(void) { return (uint32_t)busy; }
uint32_t blood_bf_convert_made(void) { return (uint32_t)made; }
uint32_t blood_bf_convert_failed(void) { return (uint32_t)failed; }

uint32_t blood_bf_spawn(const uint8_t *line, size_t len, const uint8_t *dir, size_t dlen) {
    wchar_t cmd[8192], where[2048];
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)line, (int)len, cmd, 8191);
    int m = MultiByteToWideChar(CP_UTF8, 0, (const char *)dir, (int)dlen, where, 2047);
    cmd[n > 0 ? n : 0] = 0;
    where[m > 0 ? m : 0] = 0;
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi = { 0 };
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, where[0] ? where : NULL, &si, &pi)) return 1;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
