// Test-only DLL mod that crashes on purpose (spec/SPEC-delta-v4.md §3, Success Criteria 9). Never shipped.
#include <windows.h>

static DWORD WINAPI boom(LPVOID)
{
    Sleep(300);
    *(volatile int*)nullptr = 1; // access violation inside this DLL's code
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        CloseHandle(CreateThread(nullptr, 0, boom, nullptr, 0, nullptr));
    }
    return TRUE;
}
