// Built-in EAC switch (spec/SPEC-delta-v3.md §1) on fake game folders. Never touches the real game.
#include "check.h"

using namespace mgr;

namespace {

void sized(const fs::path& p, size_t bytes, char fill)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << std::string(bytes, fill);
}

std::string content(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

// Every file in the folder (top level) with its bytes: equal snapshots = nothing changed.
std::map<std::wstring, std::string> snapshot(const fs::path& dir)
{
    std::map<std::wstring, std::string> out;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.is_regular_file()) {
            out[e.path().filename().native()] = content(e.path());
        }
    }
    return out;
}

fs::path stub()
{
    return exe_dir() / L"eac_off_stub.exe";
}

// EAC on, as a fresh Steam install with our loader and the Anti-cheat Toggler's files lying around.
fs::path eac_on_game(const wchar_t* name)
{
    fs::path game = fresh_dir(name) / L"game";
    touch(game / L"eldenring.exe");
    sized(game / L"start_protected_game.exe", 1'200'000, 'E'); // the real EAC launcher is ~4 MB
    fs::copy_file(exe_dir() / L"dinput8.dll", game / L"dinput8.dll");
    touch(game / L"_steam_appid.txt", "1245620");
    touch(game / L"_winhttp.dll", "toggler proxy, no version info");
    return game;
}

// Holds a file open without delete sharing, so renaming it fails.
struct Lock {
    HANDLE h;
    explicit Lock(const fs::path& p)
        : h(CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) { }
    ~Lock() { CloseHandle(h); }
};

void test_eac_state_reads_on_off_and_broken()
{
    fs::path game = eac_on_game(L"eac_state");
    CHECK(eac_state(game).state == EacState::On);

    // The Anti-cheat Toggler's own exe as the stub (442 KB) plus the backup: off.
    fs::rename(game / L"start_protected_game.exe", game / L"start_protected_game.exe.original");
    sized(game / L"start_protected_game.exe", 442'368, 'T');
    CHECK(eac_state(game).state == EacState::Off);

    fs::remove(game / L"start_protected_game.exe.original");
    EacStatus s = eac_state(game);
    CHECK(s.state == EacState::Broken && !s.detail.empty()); // stub without backup

    fs::remove(game / L"start_protected_game.exe");
    CHECK(eac_state(game).state == EacState::Broken);
}

void test_eac_off_then_on_round_trip()
{
    fs::path game = eac_on_game(L"eac_roundtrip");
    const auto before = snapshot(game);
    CHECK(fs::file_size(stub()) < 1'000'000);

    CHECK(set_eac(game, false, stub()).empty());
    CHECK(eac_state(game).state == EacState::Off);
    CHECK(content(game / L"start_protected_game.exe") == content(stub()));
    CHECK(fs::file_size(game / L"start_protected_game.exe.original") == 1'200'000);
    CHECK(fs::exists(game / L"steam_appid.txt") && !fs::exists(game / L"_steam_appid.txt"));
    CHECK(fs::exists(game / L"winhttp.dll") && !fs::exists(game / L"_winhttp.dll"));
    CHECK(fs::exists(game / L"dinput8.dll")); // loader was on and stays on

    CHECK(set_eac(game, true, stub()).empty());
    CHECK(eac_state(game).state == EacState::On);
    CHECK(fs::exists(game / L"dinput8.dll.disabled") && !fs::exists(game / L"dinput8.dll")); // no mods under EAC
    CHECK(fs::exists(game / L"_steam_appid.txt") && fs::exists(game / L"_winhttp.dll"));
    CHECK(!fs::exists(game / L"start_protected_game.exe.original"));

    CHECK(set_eac(game, false, stub()).empty());
    CHECK(fs::exists(game / L"dinput8.dll") && !fs::exists(game / L"dinput8.dll.disabled")); // loader back
    CHECK(set_eac(game, true, stub()).empty());
    fs::rename(game / L"dinput8.dll.disabled", game / L"dinput8.dll");
    CHECK(snapshot(game) == before);
}

void test_eac_off_keeps_a_stale_backup_until_it_succeeds()
{
    // A game update / Steam verify put the real launcher back; an older .original is still there.
    fs::path game = eac_on_game(L"eac_stale");
    touch(game / L"start_protected_game.exe.original", "old launcher");
    {
        Lock busy(game / L"_winhttp.dll"); // a late step fails
        const auto before = snapshot(game);
        CHECK(!set_eac(game, false, stub()).empty());
        CHECK(snapshot(game) == before); // stale backup restored too
    }
    CHECK(set_eac(game, false, stub()).empty());
    CHECK(fs::file_size(game / L"start_protected_game.exe.original") == 1'200'000); // the newer launcher is kept
    CHECK(!fs::exists(game / L"start_protected_game.exe.original.emm-old"));
}

void test_eac_on_failure_rolls_everything_back()
{
    fs::path game = eac_on_game(L"eac_rollback");
    CHECK(set_eac(game, false, stub()).empty());
    Lock busy(game / L"start_protected_game.exe.original"); // the very last step fails
    const auto before = snapshot(game);
    CHECK(!set_eac(game, true, stub()).empty());
    CHECK(snapshot(game) == before);
    CHECK(eac_state(game).state == EacState::Off);
}

void test_eac_leaves_foreign_files_alone()
{
    fs::path game = eac_on_game(L"eac_foreign");
    fs::remove(game / L"_winhttp.dll");
    fs::copy_file(exe_dir() / L"fx_ReShade.dll", game / L"winhttp.dll"); // has version info: not the Toggler's
    fs::remove(game / L"dinput8.dll");
    fs::copy_file(exe_dir() / L"fx_OptiScaler.dll", game / L"dinput8.dll"); // another mod's dinput8
    touch(game / L"_dxgi.dll"); // the Toggler's own renamed mod: not ours
    CHECK(set_eac(game, false, stub()).empty());
    CHECK(set_eac(game, true, stub()).empty());
    CHECK(fs::exists(game / L"winhttp.dll") && !fs::exists(game / L"_winhttp.dll"));
    CHECK(fs::exists(game / L"dinput8.dll") && !fs::exists(game / L"dinput8.dll.disabled"));
    CHECK(fs::exists(game / L"_dxgi.dll"));
}

void test_eac_refuses_wrong_or_broken_state()
{
    fs::path game = eac_on_game(L"eac_refuse");
    CHECK(!set_eac(game, true, stub()).empty()); // already on
    fs::remove(game / L"start_protected_game.exe");
    const auto before = snapshot(game);
    CHECK(!set_eac(game, false, stub()).empty()); // broken
    CHECK(!set_eac(game, false, game / L"missing_stub.exe").empty());
    CHECK(snapshot(game) == before);
}

void test_stub_starts_the_game_next_to_itself()
{
    // Run from a folder without eldenring.exe while the working directory has one: the stub must not use it.
    fs::path root = fresh_dir(L"eac_stub");
    fs::copy_file(stub(), root / L"start_protected_game.exe");
    touch(root / L"cwd\\eldenring.exe");
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    std::wstring cmd = L"\"" + (root / L"start_protected_game.exe").native() + L"\"";
    CHECK(CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, (root / L"cwd").c_str(), &si, &pi));
    WaitForSingleObject(pi.hProcess, 10000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CHECK(code == 3); // 3 = no eldenring.exe beside the stub
}

void test_launch_goes_through_eac_only_when_it_is_on()
{
    fs::path game = eac_on_game(L"eac_launch");
    CHECK(launch_target(game) == game / L"start_protected_game.exe"); // EAC on: the real launcher, online works
    CHECK(set_eac(game, false, stub()).empty());
    CHECK(launch_target(game) == game / L"eldenring.exe"); // EAC off: straight to the game, mods load
}

} // namespace

void run_eac_tests()
{
    test_launch_goes_through_eac_only_when_it_is_on();
    test_eac_state_reads_on_off_and_broken();
    test_eac_off_then_on_round_trip();
    test_eac_off_keeps_a_stale_backup_until_it_succeeds();
    test_eac_on_failure_rolls_everything_back();
    test_eac_leaves_foreign_files_alone();
    test_eac_refuses_wrong_or_broken_state();
    test_stub_starts_the_game_next_to_itself();
}
