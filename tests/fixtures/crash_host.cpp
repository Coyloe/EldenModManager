// Stand-in for eldenring.exe in the crash detector test: imports dinput8.dll (ours, from its own folder) so the loader
// runs at the entry point, and installs its own crash filter the way a game does.
#include <windows.h>

extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);

static LONG WINAPI host_filter(EXCEPTION_POINTERS*)
{
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    lstrcpyW(path + n - lstrlenW(L"crash_host.exe"), L"host_filter_ran.txt");
    CloseHandle(CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
    return EXCEPTION_EXECUTE_HANDLER; // ends the process quietly, no Windows error dialog
}

int main()
{
    volatile auto keep = &DirectInput8Create; // keeps the dinput8.dll import
    (void)keep;
    SetUnhandledExceptionFilter(host_filter);
    Sleep(20000); // the mod crashes long before this
    return 0;
}
