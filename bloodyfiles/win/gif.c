#define COBJMACROS
#include <windows.h>
#include <wincodec.h>
#include <propvarutil.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define GIF_SIDE 360
#define GIF_BYTES (96u << 20)

typedef struct Gif { wchar_t *path; uint32_t w, h, count, *pixels, *delays; LONG stamp; } Gif;
static Gif *ready;
static Gif *volatile arrived;
static volatile LONG wanted;

static uint32_t meta(IWICMetadataQueryReader *q, const wchar_t *name, uint32_t other) {
    PROPVARIANT v;
    PropVariantInit(&v);
    uint32_t out = other;
    if (q && SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(q, name, &v))) {
        if (v.vt == VT_UI1) out = v.bVal;
        else if (v.vt == VT_UI2) out = v.uiVal;
        PropVariantClear(&v);
    }
    return out;
}

static void decode(Gif *g) {
    IWICImagingFactory *factory = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICMetadataQueryReader *whole = NULL;
    uint32_t *canvas = NULL, *before = NULL;
    UINT n = 0;
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&factory))) return;
    if (FAILED(IWICImagingFactory_CreateDecoderFromFilename(factory, g->path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) goto out;
    IWICBitmapDecoder_GetFrameCount(dec, &n);
    if (n < 2) goto out;
    IWICBitmapDecoder_GetMetadataQueryReader(dec, &whole);
    uint32_t cw = meta(whole, L"/logscrdesc/Width", 0), ch = meta(whole, L"/logscrdesc/Height", 0);
    if (!cw || !ch || cw > 4096 || ch > 4096) goto out;
    uint32_t side = cw > ch ? cw : ch;
    g->w = side > GIF_SIDE ? cw * GIF_SIDE / side : cw;
    g->h = side > GIF_SIDE ? ch * GIF_SIDE / side : ch;
    if (!g->w) g->w = 1;
    if (!g->h) g->h = 1;
    size_t frame = (size_t)g->w * g->h;
    if (n > GIF_BYTES / (frame * 4)) n = (UINT)(GIF_BYTES / (frame * 4));
    canvas = calloc((size_t)cw * ch, 4);
    before = malloc((size_t)cw * ch * 4);
    g->pixels = malloc(frame * 4 * n);
    g->delays = malloc(n * sizeof *g->delays);
    if (!canvas || !before || !g->pixels || !g->delays) goto out;
    for (UINT i = 0; i < n && g->stamp == wanted; i++) {
        IWICBitmapFrameDecode *f = NULL;
        IWICFormatConverter *conv = NULL;
        IWICMetadataQueryReader *q = NULL;
        if (FAILED(IWICBitmapDecoder_GetFrame(dec, i, &f))) break;
        IWICBitmapFrameDecode_GetMetadataQueryReader(f, &q);
        uint32_t left = meta(q, L"/imgdesc/Left", 0), top = meta(q, L"/imgdesc/Top", 0);
        uint32_t delay = meta(q, L"/grctlext/Delay", 10) * 10, disposal = meta(q, L"/grctlext/Disposal", 0);
        UINT fw = 0, fh = 0;
        IWICBitmapFrameDecode_GetSize(f, &fw, &fh);
        uint32_t *src = NULL;
        if (fw && fh && fw <= 4096 && fh <= 4096 && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &conv))
            && SUCCEEDED(IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)f, &GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom))
            && (src = malloc((size_t)fw * fh * 4))
            && SUCCEEDED(IWICFormatConverter_CopyPixels(conv, NULL, fw * 4, fw * fh * 4, (BYTE *)src))) {
            if (disposal == 3) memcpy(before, canvas, (size_t)cw * ch * 4);
            for (UINT y = 0; y < fh && top + y < ch; y++)
                for (UINT x = 0; x < fw && left + x < cw; x++)
                    if (src[y * fw + x] >> 24) canvas[(size_t)(top + y) * cw + left + x] = src[y * fw + x];
            uint32_t *to = g->pixels + frame * i;
            for (uint32_t y = 0; y < g->h; y++)
                for (uint32_t x = 0; x < g->w; x++)
                    to[y * g->w + x] = canvas[(size_t)(y * ch / g->h) * cw + x * cw / g->w];
            g->delays[i] = delay < 20 ? 100 : delay;   // what browsers do with "as fast as you can"
            g->count = i + 1;
            if (disposal == 2)
                for (UINT y = 0; y < fh && top + y < ch; y++)
                    for (UINT x = 0; x < fw && left + x < cw; x++) canvas[(size_t)(top + y) * cw + left + x] = 0;
            else if (disposal == 3) memcpy(canvas, before, (size_t)cw * ch * 4);
        }
        free(src);
        if (conv) IWICFormatConverter_Release(conv);
        if (q) IWICMetadataQueryReader_Release(q);
        IWICBitmapFrameDecode_Release(f);
    }
out:
    free(canvas);
    free(before);
    if (whole) IWICMetadataQueryReader_Release(whole);
    if (dec) IWICBitmapDecoder_Release(dec);
    IWICImagingFactory_Release(factory);
}

static void drop(Gif *g) {
    if (!g) return;
    free(g->path); free(g->pixels); free(g->delays); free(g);
}

static DWORD WINAPI work(void *arg) {
    Gif *g = arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    decode(g);
    if (g->stamp == wanted && g->count > 1) drop(InterlockedExchangePointer((void *volatile *)&arrived, g));
    else drop(g);
    CoUninitialize();
    return 0;
}

void blood_bf_gif_open(const uint8_t *path, size_t len) {
    LONG stamp = InterlockedIncrement(&wanted);
    drop(ready);
    ready = NULL;
    drop(InterlockedExchangePointer((void *volatile *)&arrived, NULL));
    if (!len) return;
    Gif *g = calloc(1, sizeof *g);
    if (!g) return;
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)path, (int)len, NULL, 0);
    g->path = calloc((size_t)n + 1, sizeof(wchar_t));
    if (!g->path) { free(g); return; }
    MultiByteToWideChar(CP_UTF8, 0, (const char *)path, (int)len, g->path, n);
    g->stamp = stamp;
    HANDLE t = CreateThread(NULL, 0, work, g, 0, NULL);
    if (t) CloseHandle(t); else drop(g);
}

static Gif *now_shown(void) {
    if (!ready) {
        Gif *g = InterlockedExchangePointer((void *volatile *)&arrived, NULL);
        if (g && g->stamp == wanted) ready = g; else drop(g);
    }
    return ready;
}
uint32_t blood_bf_gif_frames(void) { Gif *g = now_shown(); return g ? g->count : 0; }
uint32_t blood_bf_gif_w(void) { return ready ? ready->w : 0; }
uint32_t blood_bf_gif_h(void) { return ready ? ready->h : 0; }
uint32_t blood_bf_gif_delay(uint32_t i) { return ready && i < ready->count ? ready->delays[i] : 100; }
uint32_t blood_bf_gif_word(uint32_t frame, uint32_t i) {
    if (!ready || frame >= ready->count || i >= ready->w * ready->h) return 0;
    return ready->pixels[(size_t)frame * ready->w * ready->h + i];
}
