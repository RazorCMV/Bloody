#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shobjidl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static char text[16384];
static size_t len;

static void put(const char *s, size_t n) {
    if (len + n >= sizeof text) n = sizeof text - 1 - len;
    memcpy(text + len, s, n);
    len += n;
    text[len] = 0;
}

static void put_wide(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = n > 0 ? malloc((size_t)n) : NULL;
    if (!s) return;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    put(s, (size_t)n - 1);
    free(s);
}

static void tag(IPropertyStore *store, const PROPERTYKEY *key) {
    PROPVARIANT v;
    PropVariantInit(&v);
    wchar_t *s = NULL;
    if (SUCCEEDED(IPropertyStore_GetValue(store, key, &v)) && v.vt != VT_EMPTY &&
        SUCCEEDED(PropVariantToStringAlloc(&v, &s))) {
        put_wide(s);
        CoTaskMemFree(s);
    }
    PropVariantClear(&v);
    put("\n", 1);
}

static int lrc(const wchar_t *song) {
    wchar_t path[2048];
    wcsncpy(path, song, 2040);
    path[2040] = 0;
    wchar_t *dot = wcsrchr(path, L'.');
    if (!dot) return 0;
    wcscpy(dot, L".lrc");
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    static char raw[12000];
    DWORD got = 0;
    ReadFile(h, raw, sizeof raw - 1, &got, NULL);
    CloseHandle(h);
    raw[got] = 0;
    for (char *p = raw; *p;) {
        char *end = strchr(p, '\n');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        char *q = p;
        while (n && *q == '[') {
            char *shut = memchr(q, ']', n);
            if (!shut) break;
            n -= (size_t)(shut + 1 - q);
            q = shut + 1;
        }
        if (n && q[n - 1] == '\r') n--;
        if (n) { put(q, n); put("\n", 1); }
        if (!end) break;
        p = end + 1;
    }
    return got > 0;
}

uint32_t blood_bf_song(const uint8_t *path, size_t plen) {
    len = 0;
    text[0] = 0;
    wchar_t w[2048];
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)path, (int)plen, w, 2047);
    if (n <= 0) return 0;
    w[n] = 0;
    HRESULT started = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IPropertyStore *store = NULL;
    size_t lyrics_at = 0;
    if (SUCCEEDED(SHGetPropertyStoreFromParsingName(w, NULL, GPS_BESTEFFORT, &IID_IPropertyStore, (void **)&store))) {
        tag(store, &PKEY_Title);
        tag(store, &PKEY_Music_DisplayArtist);
        tag(store, &PKEY_Music_AlbumTitle);
        lyrics_at = len;
        tag(store, &PKEY_Music_Lyrics);
        IPropertyStore_Release(store);
    } else put("\n\n\n\n", 4);
    if (len <= lyrics_at + 1 && lrc(w) == 0 && len <= 4) len = 0;
    if (SUCCEEDED(started)) CoUninitialize();
    return (uint32_t)len;
}
uint32_t blood_bf_song_byte(uint32_t i) { return i < len ? (uint8_t)text[i] : 0; }
