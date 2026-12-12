// Copied over start_protected_game.exe while EAC is off (spec/SPEC-delta-v3.md §1): Steam's Play button then starts
// eldenring.exe from this exe's own folder, without the EAC launcher. Must stay under 1 MB (EAC state is read by size).
// Exit codes: 0 started, 2 could not start, 3 no eldenring.exe beside this exe.
#include <windows.h>

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    wchar_t self[MAX_PATH * 2];
    const DWORD len = GetModuleFileNameW(nullptr, self, (DWORD)(sizeof(self) / sizeof(self[0])));
    std::wstring dir(self, len);
    dir.resize(dir.find_last_of(L'\\'));
    std::wstring exe = dir + L"\\eldenring.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return 3;
    }
    SetEnvironmentVariableW(L"SteamAppId", L"1245620"); // without it the game restarts itself through Steam
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    if (!CreateProcessW(exe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        return 2;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
