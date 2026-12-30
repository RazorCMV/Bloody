#include <windows.h>
#include <shlobj.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS 2
#define KEPT (128u << 10)

typedef struct Tool { wchar_t *line, *dir; char *out; uint32_t len; volatile LONG state; LONG stamp; } Tool;
static Tool *current[SLOTS];
static volatile LONG stamps[SLOTS];

static wchar_t *wide(const uint8_t *s, size_t len) {
    int n = len ? MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)len, NULL, 0) : 0;
    wchar_t *w = calloc((size_t)n + 1, sizeof *w);
    if (w && n) MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)len, w, n);
    return w;
}

static void drop(Tool *t) {
    if (!t) return;
    free(t->line); free(t->dir); free(t->out); free(t);
}

static DWORD WINAPI run(void *arg) {
    Tool *t = arg;
    SECURITY_ATTRIBUTES inherit = { sizeof inherit, NULL, TRUE };
    HANDLE read = NULL, write = NULL;
    LONG result = 3;
    if (CreatePipe(&read, &write, &inherit, 1 << 16)) {
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si = { sizeof si };
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = write;
        si.hStdError = write;
        PROCESS_INFORMATION pi = { 0 };
        BOOL made = CreateProcessW(NULL, t->line, NULL, NULL, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                                   NULL, t->dir[0] ? t->dir : NULL, &si, &pi);
        CloseHandle(write);
        if (made) {
            char chunk[8192];
            DWORD got;
            while (ReadFile(read, chunk, sizeof chunk, &got, NULL) && got) {
                uint32_t room = KEPT - t->len;
                if (got < room) room = got;
                memcpy(t->out + t->len, chunk, room);
                t->len += room;
            }
            DWORD code = 1;
            WaitForSingleObject(pi.hProcess, INFINITE);
            GetExitCodeProcess(pi.hProcess, &code);
            if (!code) result = 2;
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        CloseHandle(read);
    }
    InterlockedExchange(&t->state, result);
    return 0;
}

int32_t blood_bf_tool_start(uint32_t slot, const uint8_t *line, size_t len, const uint8_t *dir, size_t dlen) {
    if (slot >= SLOTS) return 1;
    if (current[slot] && current[slot]->state == 1) {
        if (slot == 0) return 1;
        current[slot] = NULL;
    }
    drop(current[slot]);
    current[slot] = NULL;
    Tool *t = calloc(1, sizeof *t);
    if (!t) return 1;
    wchar_t *given = wide(line, len);
    t->dir = wide(dir, dlen);
    t->out = malloc(KEPT);
    if (given && !wcsncmp(given, L"tar ", 4)) {
        wchar_t system[MAX_PATH];
        GetSystemDirectoryW(system, MAX_PATH);
        t->line = calloc(wcslen(given) + MAX_PATH + 16, sizeof(wchar_t));
        if (t->line) wsprintfW(t->line, L"\"%ls\\tar.exe\"", system), wcscat(t->line, given + 3);
        free(given);
    } else t->line = given;
    if (!t->line || !t->dir || !t->out) { drop(t); return 1; }
    if (t->dir[0]) SHCreateDirectoryExW(NULL, t->dir, NULL);
    t->state = 1;
    HANDLE h = CreateThread(NULL, 0, run, t, 0, NULL);
    if (!h) { drop(t); return 1; }
    CloseHandle(h);
    current[slot] = t;
    return 0;
}

uint32_t blood_bf_tool_state(uint32_t slot) { return slot < SLOTS && current[slot] ? (uint32_t)current[slot]->state : 0; }
uint32_t blood_bf_tool_len(uint32_t slot) { return slot < SLOTS && current[slot] && current[slot]->state > 1 ? current[slot]->len : 0; }
uint32_t blood_bf_tool_byte(uint32_t slot, uint32_t i) {
    return i < blood_bf_tool_len(slot) ? (uint8_t)current[slot]->out[i] : 0;
}
