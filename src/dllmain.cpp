#include "contract.h"
#include "loader.h"

#include <MinHook.h>
#include <guiddef.h>
#include <fstream>

// Forward every dinput8 export to the real system DLL so the game's input keeps working.
// The real DLL is found through GetSystemDirectoryW on the first call, so a Windows folder that is not C:\Windows works.
// Not loaded in DllMain on purpose: LoadLibrary there runs under the loader lock.
static HMODULE real_dinput8()
{
    static const HMODULE module = [] {
        wchar_t dir[MAX_PATH];
        const UINT n = GetSystemDirectoryW(dir, (UINT)std::size(dir));
        if (n == 0 || n >= std::size(dir)) {
            return HMODULE(nullptr);
        }
        return LoadLibraryW((std::wstring(dir, n) + L"\\dinput8.dll").c_str());
    }();
    return module;
}

template <typename Fn>
static Fn real_proc(const char* name)
{
    HMODULE m = real_dinput8();
    return m ? reinterpret_cast<Fn>(GetProcAddress(m, name)) : nullptr;
}

// COM entry points must be exported PRIVATE (no import library entry), as the original forwarders were.
#pragma comment(linker, "/export:DllCanUnloadNow,PRIVATE")
#pragma comment(linker, "/export:DllGetClassObject,PRIVATE")
#pragma comment(linker, "/export:DllRegisterServer,PRIVATE")
#pragma comment(linker, "/export:DllUnregisterServer,PRIVATE")
extern "C" {
__declspec(dllexport) HRESULT WINAPI DirectInput8Create(HINSTANCE inst, DWORD version, REFIID riid, LPVOID* out, void* outer)
{
    static const auto fn = real_proc<HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, void*)>("DirectInput8Create");
    return fn ? fn(inst, version, riid, out, outer) : E_FAIL;
}
HRESULT WINAPI DllCanUnloadNow()
{
    static const auto fn = real_proc<HRESULT(WINAPI*)()>("DllCanUnloadNow");
    return fn ? fn() : S_FALSE;
}
HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* out)
{
    static const auto fn = real_proc<HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*)>("DllGetClassObject");
    return fn ? fn(clsid, riid, out) : E_FAIL;
}
HRESULT WINAPI DllRegisterServer()
{
    static const auto fn = real_proc<HRESULT(WINAPI*)()>("DllRegisterServer");
    return fn ? fn() : E_FAIL;
}
HRESULT WINAPI DllUnregisterServer()
{
    static const auto fn = real_proc<HRESULT(WINAPI*)()>("DllUnregisterServer");
    return fn ? fn() : E_FAIL;
}
__declspec(dllexport) const void* WINAPI GetdfDIJoystick()
{
    static const auto fn = real_proc<const void*(WINAPI*)()>("GetdfDIJoystick");
    return fn ? fn() : nullptr;
}
}

static const char* const DEFAULT_CONFIG = R"(; Elden Mod Loader
[modloader]
; Milliseconds to wait before loading DLL mods whose load order is above 0.
load_delay = 5000
; 0 turns off the crash detector (a CRASH line in the log naming the DLL mod that likely crashed the game).
crash_detector = 1
; 1 skips the start-up logos and goes straight to the title screen. The window is black, not white, until the first frame.
skip_logos = 0

[loadorder]
; Lower loads first. 0 loads immediately, before the game starts running.
; MyMod.dll = 1

[load_after]
; A mod that must load after others (DLL names, comma separated). Loads later than them whatever its number above.
; MyMod = OtherMod, AnotherMod

[load_before]
; A mod that must load before others.
; MyMod = OtherMod

[required]
; One DLL mod name per line. If a listed mod fails to load, the game is closed with a message instead of starting.

[files]
; Folders with game files laid out like the game data (e.g. parts\, regulation.bin).
; If this section has entries, only these folders are used and the first one wins a conflict.
; Otherwise every folder inside "mods" is used, in alphabetical order.
; mymod = mods\mymod

[disabled]
; One mod name per line (DLL name without .dll, or file mod folder name). Listed mods are not loaded.
)";

static void* g_entry;

// File version of eldenring.exe, read from its own version resource (no version.dll import). "?" when it has none.
static std::string game_file_version()
{
    HMODULE exe = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceA(exe, MAKEINTRESOURCEA(VS_VERSION_INFO), RT_VERSION);
    HGLOBAL mem = res ? LoadResource(exe, res) : nullptr;
    const auto* data = mem ? static_cast<const uint8_t*>(LockResource(mem)) : nullptr;
    if (data) {
        const DWORD size = SizeofResource(exe, res);
        for (DWORD i = 0; i + sizeof(VS_FIXEDFILEINFO) <= size; i += 4) { // the fixed block follows the 4-aligned header
            const auto* info = reinterpret_cast<const VS_FIXEDFILEINFO*>(data + i);
            if (info->dwSignature == 0xFEEF04BD) {
                char text[48];
                snprintf(text, sizeof text, "%u.%u.%u.%u", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
                    HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
                return text;
            }
        }
    }
    return "?";
}

static void init()
{
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
    const fs::path game_dir = fs::path(exe).parent_path();
    const fs::path mods_dir = game_dir / L"mods";
    const fs::path config = game_dir / L"mod_loader_config.ini";
    std::error_code ec;

    log_keep_history(game_dir / L"mod_loader_log.txt", game_dir / L"mod_loader_history.txt");
    log_open(game_dir / L"mod_loader_log.txt");
    SYSTEMTIME t;
    GetLocalTime(&t);
    log_line(LOG_SESSION "\t%04u-%02u-%02u %02u:%02u:%02u\t" LOADER_VERSION_STR "\t%s", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
        game_file_version().c_str());

    if (!fs::exists(config, ec)) {
        std::ofstream(config) << DEFAULT_CONFIG;
    }
    fs::create_directories(mods_dir, ec);
    Ini ini = read_ini(config);
    wchar_t flag[2];
    const bool coop = GetEnvironmentVariableW(L"EMM_COOP", flag, 2) == 1;
    if (coop) {
        ini = coop_ini(std::move(ini));
        log_line("Co-op mod list");
    }
    if (const auto* off = ini_get(ini, "modloader", "crash_detector"); !off || *off != "0") {
        install_crash_handler(game_dir / L"mod_loader_log.txt");
    }
    if (const auto* on = ini_get(ini, "modloader", "skip_logos"); on && *on == "1") {
        start_skip_logos();
    }
    if (auto it = ini.find("disabled"); it != ini.end()) {
        for (const auto& [name, _] : it->second) {
            log_line(LOG_DISABLED "\t%s", name.c_str());
        }
    }

    // No file mods means no file hooks: zero per-file-open cost.
    const auto roots = select_file_roots(game_dir, mods_dir, ini);
    // Co-op keeps Seamless Co-op's own save: a mod's separate save file does not apply there.
    set_save_name(coop ? std::wstring() : mod_save_name(roots, ini));
    if (build_file_index(game_dir, roots) > 0) {
        install_file_hooks();
    } else {
        log_line("No file mods found, file hooks not installed");
    }

    load_file_mod_dlls(roots);
    load_dll_mods(mods_dir, ini);
    start_item_give(game_dir);
}

static int WINAPI hooked_entry()
{
    // Put the original entry bytes back before anything else: Steam checks them.
    MH_RemoveHook(g_entry);
    try {
        init();
    } catch (...) { // a failed setup must never keep the game itself from starting
        log_line(LOG_HOOKFAIL "\tinit\tunexpected error, mods not loaded");
    }
    return reinterpret_cast<int(WINAPI*)()>(g_entry)();
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID)
{
    if (reason != DLL_PROCESS_ATTACH) {
        return TRUE;
    }
    DisableThreadLibraryCalls(module);

    // DINPUT8 is a static import of eldenring.exe, so we run before its entry point.
    // Real work waits for the entry point: no loader lock, and the game code is unpacked by then.
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    g_entry = base + nt->OptionalHeader.AddressOfEntryPoint;

    if (MH_Initialize() != MH_OK || MH_CreateHook(g_entry, &hooked_entry, nullptr) != MH_OK
        || MH_EnableHook(g_entry) != MH_OK) {
        MessageBoxW(nullptr, L"Could not hook the game entry point. No mods will load.", L"Elden Mod Loader", MB_OK | MB_ICONERROR);
    }
    return TRUE;
}
