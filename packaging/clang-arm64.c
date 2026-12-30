// Stands in for clang in ARM64 builds. Blood passes -fno-gnu-inline-asm to every C file, and clang's
// own intrin.h needs inline assembly on ARM64, so the window library cannot compile with it.
#include <stdlib.h>
#include <wchar.h>
#include <windows.h>

int wmain(void) {
    wchar_t clang[MAX_PATH];
    if (!GetEnvironmentVariableW(L"BF_CLANG", clang, MAX_PATH)) return 127;

    wchar_t *rest = GetCommandLineW();
    for (int quoted = 0; *rest && (quoted || *rest != L' '); rest++)
        if (*rest == L'"') quoted = !quoted;

    size_t room = wcslen(clang) + wcslen(rest) + 3;
    wchar_t *line = malloc(room * sizeof *line);
    if (!line) return 127;
    swprintf(line, room, L"\"%ls\"%ls", clang, rest);
    for (wchar_t *at; (at = wcsstr(line, L"-fno-gnu-inline-asm"));) wmemset(at, L' ', wcslen(L"-fno-gnu-inline-asm"));

    STARTUPINFOW start = { sizeof start };
    PROCESS_INFORMATION made;
    if (!CreateProcessW(NULL, line, NULL, NULL, TRUE, 0, NULL, NULL, &start, &made)) return 127;
    WaitForSingleObject(made.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(made.hProcess, &code);
    return (int)code;
}
