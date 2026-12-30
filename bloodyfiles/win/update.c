#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "update_key.h"

int blood_bf_unzip(const wchar_t *zip, const wchar_t *dir);

static volatile LONG state;
static char found[32];

static const wchar_t *const files[] = { L"bloodyfiles.exe", L"bloodynotes.exe", L"vcruntime140.dll", L"README.txt",
    L"uninstall.ps1", L"licenses\\Bloodyfiles.txt", L"licenses\\Hugeicons.txt" };
#define FILES (int)(sizeof files / sizeof *files)

static int allowed(const URL_COMPONENTS *u, const wchar_t *host) {
    return u->nScheme == INTERNET_SCHEME_HTTPS || !wcscmp(host, L"127.0.0.1") || !wcscmp(host, L"localhost");
}

static uint8_t *fetch(const char *base, const char *name, size_t most, size_t *len) {
    wchar_t url[2048], host[256], path[1800];
    char joined[2000];
    snprintf(joined, sizeof joined, "%s%s%s", base, base[strlen(base) - 1] == '/' ? "" : "/", name);
    if (!MultiByteToWideChar(CP_UTF8, 0, joined, -1, url, 2048)) return NULL;
    URL_COMPONENTS u = { sizeof u };
    u.lpszHostName = host;
    u.dwHostNameLength = 255;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 1799;
    if (!WinHttpCrackUrl(url, 0, 0, &u) || !allowed(&u, host)) return NULL;
    HINTERNET session = WinHttpOpen(L"Bloodyfiles-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
    HINTERNET link = session ? WinHttpConnect(session, host, u.nPort, 0) : NULL;
    HINTERNET ask = link ? WinHttpOpenRequest(link, L"GET", path, NULL, NULL, NULL,
        u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : NULL;
    uint8_t *out = NULL;
    size_t n = 0, room = 0;
    DWORD status = 0, size = sizeof status;
    if (ask && WinHttpSendRequest(ask, NULL, 0, NULL, 0, 0, 0) && WinHttpReceiveResponse(ask, NULL) &&
        WinHttpQueryHeaders(ask, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &size, NULL) && status == 200) {
        int ok = 1;
        for (;;) {
            if (n + 65536 > room) {
                room = (n + 65536) * 2;
                uint8_t *more = realloc(out, room + 1);
                if (!more) { ok = 0; break; }
                out = more;
            }
            DWORD got = 0;
            if (!WinHttpReadData(ask, out + n, 65536, &got)) { ok = 0; break; }
            if (!got) break;
            n += got;
            if (n > most) { ok = 0; break; }
        }
        if (ok && out) { out[n] = 0; *len = n; }
        else { free(out); out = NULL; }
    }
    if (ask) WinHttpCloseHandle(ask);
    if (link) WinHttpCloseHandle(link);
    if (session) WinHttpCloseHandle(session);
    return out;
}

static int sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
    BCRYPT_ALG_HANDLE alg = NULL;
    int ok = !BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) &&
             !BCryptHash(alg, NULL, 0, (PUCHAR)data, (ULONG)len, out, 32);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

static int signed_by_us(const uint8_t *data, size_t len, const uint8_t *sig, size_t sig_len) {
    uint8_t hash[32];
    if (!BF_KEY_N_LEN || !sha256(data, len, hash)) return 0;
    size_t size = sizeof(BCRYPT_RSAKEY_BLOB) + BF_KEY_E_LEN + BF_KEY_N_LEN;
    uint8_t *blob = calloc(1, size);
    if (!blob) return 0;
    BCRYPT_RSAKEY_BLOB *head = (BCRYPT_RSAKEY_BLOB *)blob;
    head->Magic = BCRYPT_RSAPUBLIC_MAGIC;
    head->BitLength = BF_KEY_N_LEN * 8;
    head->cbPublicExp = BF_KEY_E_LEN;
    head->cbModulus = BF_KEY_N_LEN;
    memcpy(blob + sizeof *head, BF_KEY_E, BF_KEY_E_LEN);
    memcpy(blob + sizeof *head + BF_KEY_E_LEN, BF_KEY_N, BF_KEY_N_LEN);
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    BCRYPT_PKCS1_PADDING_INFO how = { BCRYPT_SHA256_ALGORITHM };
    int ok = !BCryptOpenAlgorithmProvider(&alg, BCRYPT_RSA_ALGORITHM, NULL, 0) &&
             !BCryptImportKeyPair(alg, NULL, BCRYPT_RSAPUBLIC_BLOB, &key, blob, (ULONG)size, 0) &&
             !BCryptVerifySignature(key, &how, hash, 32, (PUCHAR)sig, (ULONG)sig_len, BCRYPT_PAD_PKCS1);
    if (key) BCryptDestroyKey(key);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    free(blob);
    return ok;
}

static int field(const char *text, const char *name, char *out, size_t room) {
    size_t n = strlen(name);
    for (const char *p = text; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        if (strncmp(p, name, n) || p[n] != '=') continue;
        size_t k = 0;
        for (p += n + 1; *p && *p != '\r' && *p != '\n' && k + 1 < room; p++) out[k++] = *p;
        out[k] = 0;
        return k > 0;
    }
    return 0;
}

static int newer(const char *a, const char *b) {
    int x[3] = { 0 }, y[3] = { 0 };
    if (sscanf(a, "%d.%d.%d", &x[0], &x[1], &x[2]) != 3 || sscanf(b, "%d.%d.%d", &y[0], &y[1], &y[2]) != 3) return 0;
    for (int k = 0; k < 3; k++) if (x[k] != y[k]) return x[k] > y[k];
    return 0;
}

// Puts the files of `from` over those of `to`. A running program cannot be written to but can be
// renamed, so each old file steps aside first; if anything fails, all of them step back.
static int swap(const wchar_t *from, const wchar_t *to) {
    int done[FILES] = { 0 };
    int ok = 1;
    wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2], old[MAX_PATH * 2];
    for (int k = 0; ok && k < FILES; k++) {
        _snwprintf(a, MAX_PATH * 2 - 1, L"%ls\\%ls", from, files[k]);
        _snwprintf(b, MAX_PATH * 2 - 1, L"%ls\\%ls", to, files[k]);
        _snwprintf(old, MAX_PATH * 2 - 1, L"%ls.old", b);
        if (GetFileAttributesW(a) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(b) == INVALID_FILE_ATTRIBUTES) continue;
        DeleteFileW(old);
        if (!MoveFileW(b, old)) { ok = 0; break; }
        done[k] = 1;
        ok = CopyFileW(a, b, TRUE);
    }
    for (int k = 0; !ok && k < FILES; k++) {
        if (!done[k]) continue;
        _snwprintf(b, MAX_PATH * 2 - 1, L"%ls\\%ls", to, files[k]);
        _snwprintf(old, MAX_PATH * 2 - 1, L"%ls.old", b);
        DeleteFileW(b);
        MoveFileW(old, b);
    }
    return ok;
}

static void own_folder(wchar_t out[MAX_PATH]) {
    DWORD n = GetModuleFileNameW(NULL, out, MAX_PATH);
    while (n && out[n - 1] != L'\\') n--;
    out[n ? n - 1 : 0] = 0;
}

static int look(const char *base, const char *current, const wchar_t *folder) {
    size_t text_len = 0, sig_len = 0, zip_len = 0;
    uint8_t *text = fetch(base, "manifest.txt", 4096, &text_len);
    uint8_t *sig = text ? fetch(base, "manifest.sig", 1024, &sig_len) : NULL;
    uint8_t *zip = NULL;
    int result = 4;
    if (!sig || !signed_by_us(text, text_len, sig, sig_len)) goto done;
    char version[32], file[200], hex[80];
    if (!field((char *)text, "version", version, sizeof version) || !field((char *)text, "file", file, sizeof file) ||
        !field((char *)text, "sha256", hex, sizeof hex) || strchr(file, '/') || strchr(file, '\\') || strlen(hex) != 64) goto done;
    if (!newer(version, current)) { result = 2; goto done; }
    zip = fetch(base, file, 200u << 20, &zip_len);
    uint8_t hash[32];
    if (!zip || !sha256(zip, zip_len, hash)) goto done;
    char got[65];
    for (int k = 0; k < 32; k++) snprintf(got + k * 2, 3, "%02x", hash[k]);
    if (_stricmp(got, hex)) goto done;
    wchar_t temp[MAX_PATH], work[MAX_PATH + 64], packed[MAX_PATH + 80], open[MAX_PATH + 80];
    if (!GetTempPathW(MAX_PATH, temp)) goto done;
    _snwprintf(work, MAX_PATH + 63, L"%lsBloodyfiles\\update-%llu", temp, (unsigned long long)GetTickCount64());
    if (SHCreateDirectoryExW(NULL, work, NULL)) goto done;
    _snwprintf(packed, MAX_PATH + 79, L"%ls\\release.zip", work);
    _snwprintf(open, MAX_PATH + 79, L"%ls\\files", work);
    HANDLE f = CreateFileW(packed, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    DWORD put = 0;
    int wrote = f != INVALID_HANDLE_VALUE && WriteFile(f, zip, (DWORD)zip_len, &put, NULL) && put == zip_len;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (wrote && blood_bf_unzip(packed, open) && swap(open, folder)) {
        result = 3;
        memcpy(found, version, sizeof found);
        wchar_t at[MAX_PATH] = L"", wide_version[32];
        DWORD size = sizeof at;
        const wchar_t *key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Bloodyfiles";
        if (!RegGetValueW(HKEY_CURRENT_USER, key, L"InstallLocation", RRF_RT_REG_SZ, NULL, at, &size) && !_wcsicmp(at, folder) &&
            MultiByteToWideChar(CP_UTF8, 0, version, -1, wide_version, 32))
            RegSetKeyValueW(HKEY_CURRENT_USER, key, L"DisplayVersion", REG_SZ, wide_version, (DWORD)(wcslen(wide_version) + 1) * 2);
    }
done:
    free(text);
    free(sig);
    free(zip);
    return result;
}

static DWORD WINAPI run(void *arg) {
    (void)arg;
    wchar_t folder[MAX_PATH];
    own_folder(folder);
    InterlockedExchange(&state, look(BF_UPDATE_URL, BF_VERSION, folder));
    return 0;
}

void blood_bf_update_start(void) {
    if (state == 1 || state == 3) return;
    if (!BF_UPDATE_URL[0] || !BF_KEY_N_LEN) { state = 5; return; }
    state = 1;
    HANDLE t = CreateThread(NULL, 0, run, NULL, 0, NULL);
    if (t) CloseHandle(t); else state = 4;
}
uint32_t blood_bf_update_state(void) { return (uint32_t)state; }
uint32_t blood_bf_update_byte(uint32_t i) { return i < sizeof found ? (uint8_t)found[i] : 0; }

void blood_bf_update_clean(void) {
    wchar_t folder[MAX_PATH], old[MAX_PATH * 2];
    own_folder(folder);
    for (int k = 0; k < FILES; k++) {
        _snwprintf(old, MAX_PATH * 2 - 1, L"%ls\\%ls.old", folder, files[k]);
        DeleteFileW(old);
    }
}
