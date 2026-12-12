// Crash detector end to end: crash_host.exe (a fake game) loads our dinput8.dll, which loads mods\fx_crash.dll,
// which crashes. The loader must log CRASH with that mod and still run the host's own crash filter.
#include "check.h"
#include "contract.h"

using namespace mgr;

static fs::path crash_game(const wchar_t* name, const char* config)
{
    const fs::path dir = fresh_dir(name);
    fs::copy_file(exe_dir() / L"crash_host.exe", dir / L"crash_host.exe");
    fs::copy_file(exe_dir() / L"dinput8.dll", dir / L"dinput8.dll");
    fs::create_directories(dir / L"mods");
    fs::copy_file(exe_dir() / L"fx_crash.dll", dir / L"mods\\fx_crash.dll");
    std::ofstream(dir / L"mod_loader_config.ini") << config;
    return dir;
}

static DWORD run_host(const fs::path& dir)
{
    std::wstring cmd = L"\"" + (dir / L"crash_host.exe").native() + L"\"";
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) {
        return 0;
    }
    DWORD code = 0;
    if (WaitForSingleObject(pi.hProcess, 15000) == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
    }
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

static void test_crash_in_dll_mod_is_logged_and_game_filter_still_runs()
{
    const fs::path dir = crash_game(L"crash_on", "[loadorder]\nfx_crash = 0\n");
    CHECK(run_host(dir) == 0xC0000005);
    const SessionLog log = read_session_log(dir);
    CHECK(log.loaded.count("fx_crash") == 1);
    CHECK(log.crash && log.crash->mod == "fx_crash" && log.crash->module == "fx_crash.dll" && log.crash->code == "0xC0000005");
    CHECK(fs::exists(dir / L"host_filter_ran.txt")); // the game's own filter was chained, not replaced
}

static void test_session_line_carries_the_game_file_version()
{
    const fs::path dir = crash_game(L"crash_version", "[loadorder]\nfx_crash = 0\n");
    run_host(dir);
    const SessionLog log = read_session_log(dir);
    CHECK(log.present && log.version == LOADER_VERSION_STR && log.game_version == "3.2.1.0"); // crash_host.rc says 3,2,1,0
    CHECK(log.hook_failed.empty());                                                // no file mods here, so no file hooks to fail
}

static void test_dll_that_fails_to_load_is_logged_without_a_popup()
{
    const fs::path dir = crash_game(L"crash_badload", "[loadorder]\nBroken = 0\nfx_crash = 0\n");
    std::ofstream(dir / L"mods\\Broken.dll") << "not a dll";
    CHECK(run_host(dir) == 0xC0000005); // a modal box would have frozen the host until run_host killed it (exit code 1)
    const SessionLog log = read_session_log(dir);
    CHECK(log.failed.count("Broken") == 1 && log.loaded.count("fx_crash") == 1);
}

static void test_game_patterns_not_found_are_logged_as_hook_failures()
{
    // A file mod makes the loader install its file hooks; the fake game has neither game function the two patterns look for.
    const fs::path dir = crash_game(L"crash_nohooks", "[loadorder]\nfx_crash = 0\n");
    fs::create_directories(dir / L"mods\\FileMod\\parts");
    std::ofstream(dir / L"mods\\FileMod\\parts\\a.dcx") << "x";
    CHECK(run_host(dir) == 0xC0000005);
    const SessionLog log = read_session_log(dir);
    CHECK(log.hook_failed.count("virtual_to_archive_path") == 1 && log.hook_failed.count("ak_file_location_resolver_open") == 1);
    CHECK(log.hook_failed.size() == 2 && log.hook_failed.at("virtual_to_archive_path") == "pattern not found");
    CHECK(log.files.count("FileMod") == 1);
}

static void test_crash_detector_can_be_turned_off()
{
    const fs::path dir = crash_game(L"crash_off", "[modloader]\ncrash_detector = 0\n[loadorder]\nfx_crash = 0\n");
    CHECK(run_host(dir) == 0xC0000005);
    CHECK(!read_session_log(dir).crash);
    CHECK(fs::exists(dir / L"host_filter_ran.txt"));
}

void run_crash_tests()
{
    test_crash_in_dll_mod_is_logged_and_game_filter_still_runs();
    test_crash_detector_can_be_turned_off();
    test_session_line_carries_the_game_file_version();
    test_dll_that_fails_to_load_is_logged_without_a_popup();
    test_game_patterns_not_found_are_logged_as_hook_failures();
}
