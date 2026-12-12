// Crash detector (spec/SPEC-delta-v4.md §3): on an unhandled exception, write one CRASH line naming the DLL mod that
// most likely caused it, then hand the exception to the game's own filter. Inside the handler: no heap, no CRT,
// only stack buffers, Win32 calls that do not allocate, and WriteFile.
#include "contract.h"
#include "loader.h"

#include <MinHook.h>

namespace {

ModRange g_ranges[64];
volatile LONG g_range_count;
HANDLE g_log = INVALID_HANDLE_VALUE; // own append handle to the log, opened up front
LPTOP_LEVEL_EXCEPTION_FILTER g_game_filter; // the filter the game (or anyone) asked for: always called after ours
volatile LONG g_entered;
decltype(&SetUnhandledExceptionFilter) g_real_set;

struct Line {
    char buf[512];
    size_t n = 0;
    void add(const char* s)
    {
        for (; *s && n < sizeof(buf) - 2; ++s) {
            buf[n++] = *s;
        }
    }
    void hex(unsigned long long v, int min_digits)
    {
        char tmp[16];
        int k = 0;
        do {
            tmp[k++] = "0123456789ABCDEF"[v & 15];
            v >>= 4;
        } while (v || k < min_digits);
        add("0x");
        while (k && n < sizeof(buf) - 2) {
            buf[n++] = tmp[--k];
        }
    }
};

// File name of the module holding address, as UTF-8, into out. "?" when it belongs to none.
void module_name(uintptr_t address, char* out, int size)
{
    HMODULE m = nullptr;
    wchar_t path[MAX_PATH];
    DWORD len = 0;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)address, &m)) {
        len = GetModuleFileNameW(m, path, MAX_PATH);
    }
    DWORD start = len;
    while (start && path[start - 1] != L'\\') {
        --start;
    }
    const int n = len ? WideCharToMultiByte(CP_UTF8, 0, path + start, (int)(len - start), out, size - 1, nullptr, nullptr) : 0;
    out[n > 0 ? n : 0] = 0;
    if (n <= 0) {
        out[0] = '?';
        out[1] = 0;
    }
}

void write_crash(EXCEPTION_POINTERS* ep)
{
    void* frames[32];
    const USHORT count = CaptureStackBackTrace(0, 32, frames, nullptr);
    const uintptr_t at = (uintptr_t)ep->ExceptionRecord->ExceptionAddress;
    const int hit = culprit(at, (const uintptr_t*)frames, count, g_ranges, (size_t)g_range_count);
    char module[128];
    module_name(at, module, (int)sizeof(module));

    Line l;
    l.add(LOG_CRASH "\t");
    l.add(hit >= 0 ? g_ranges[hit].name : "-");
    l.add("\t");
    l.add(module);
    l.add("\t");
    l.hex(ep->ExceptionRecord->ExceptionCode, 8);
    l.add("\t");
    l.hex(at, 1);
    l.buf[l.n++] = '\n';
    DWORD written = 0;
    WriteFile(g_log, l.buf, (DWORD)l.n, &written, nullptr);
    FlushFileBuffers(g_log);
}

LONG WINAPI on_crash(EXCEPTION_POINTERS* ep)
{
    if (InterlockedExchange(&g_entered, 1) == 0 && g_log != INVALID_HANDLE_VALUE) { // a crash inside here: skip to the chain
        write_crash(ep);
    }
    return g_game_filter ? g_game_filter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

// The game installs its own filter after us: remember it and stay first, so its crash screen still runs after ours.
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI hooked_set(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
    return (LPTOP_LEVEL_EXCEPTION_FILTER)InterlockedExchangePointer((void**)&g_game_filter, (void*)filter);
}

} // namespace

void install_crash_handler(const fs::path& log_file)
{
    g_log = CreateFileW(log_file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (g_log == INVALID_HANDLE_VALUE) {
        log_line("Crash detector off: log not writable (%lu)", GetLastError());
        return;
    }
    g_game_filter = SetUnhandledExceptionFilter(on_crash);
    void* target = nullptr;
    const MH_STATUS st = MH_CreateHookApiEx(L"kernel32", "SetUnhandledExceptionFilter", (void*)&hooked_set, (void**)&g_real_set, &target);
    const MH_STATUS on = st == MH_OK ? MH_EnableHook(target) : st;
    log_line("Crash detector on (filter hook: %s)", MH_StatusToString(on));
}

void crash_register(const char* name, HMODULE module)
{
    const LONG i = InterlockedIncrement(&g_range_count) - 1;
    if (i >= (LONG)std::size(g_ranges)) {
        InterlockedDecrement(&g_range_count);
        return;
    }
    auto* base = (uint8_t*)module;
    auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    ModRange& r = g_ranges[i];
    strncpy_s(r.name, name, _TRUNCATE);
    r.begin = (uintptr_t)base;
    MemoryBarrier(); // end last: a handler reading a half-written slot sees end 0 and no match
    r.end = r.begin + nt->OptionalHeader.SizeOfImage;
}
