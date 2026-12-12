// Installer file work (src/setup/setup_core.cpp) in temp folders. Never touches the real install, shortcuts or registry.
#include "check.h"
#include "setup/setup_core.h"

#include <objbase.h>

using namespace setup;

namespace {

std::string read_text(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return { std::istreambuf_iterator<char>(f), {} };
}

std::vector<File> payload(const char* tag)
{
    static std::string a, b;
    a = std::string("exe ") + tag;
    b = std::string("dll ") + tag;
    return { { L"EldenModManager.exe", a.data(), a.size() }, { L"dinput8.dll", b.data(), b.size() } };
}

bool any_temp(const fs::path& dir)
{
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() == L".new") {
            return true;
        }
    }
    return false;
}

void test_install_writes_files_and_update_keeps_settings()
{
    const fs::path dir = fresh_dir(L"setup_install") / L"Elden Mod Manager";
    CHECK(install_files(dir, payload("v1")).empty());
    CHECK(read_text(dir / L"EldenModManager.exe") == "exe v1" && read_text(dir / L"dinput8.dll") == "dll v1");
    touch(dir / L"manager.ini", "[manager]\ngame_dir=C:\\Game\n");

    CHECK(install_files(dir, payload("v2")).empty());
    CHECK(read_text(dir / L"EldenModManager.exe") == "exe v2" && read_text(dir / L"dinput8.dll") == "dll v2");
    CHECK(read_text(dir / L"manager.ini") == "[manager]\ngame_dir=C:\\Game\n");
    CHECK(!any_temp(dir));
}

void test_install_refuses_when_a_file_is_in_use_and_changes_nothing()
{
    const fs::path dir = fresh_dir(L"setup_locked");
    CHECK(install_files(dir, payload("v1")).empty());
    // Held like a running exe: no one else may write or delete it. The second file, so the first must not be swapped yet.
    HANDLE h = CreateFileW((dir / L"dinput8.dll").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!install_files(dir, payload("v2")).empty());
    CloseHandle(h);
    CHECK(read_text(dir / L"EldenModManager.exe") == "exe v1" && read_text(dir / L"dinput8.dll") == "dll v1");
    CHECK(!any_temp(dir));
}

void test_remove_deletes_only_our_files()
{
    const fs::path root = fresh_dir(L"setup_remove"), dir = root / L"app";
    CHECK(install_files(dir, payload("v1")).empty());
    touch(dir / L"manager.ini");
    touch(dir / L"notes.txt"); // not ours
    HANDLE h = CreateFileW((dir / L"dinput8.dll").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(!remove_files(dir, { L"EldenModManager.exe", L"dinput8.dll" }).empty()); // manager running: delete nothing
    CloseHandle(h);
    CHECK(fs::exists(dir / L"EldenModManager.exe") && fs::exists(dir / L"manager.ini"));
    CHECK(remove_files(dir, { L"EldenModManager.exe", L"dinput8.dll", L"uninstall.exe" }).empty());
    CHECK(!fs::exists(dir / L"EldenModManager.exe") && !fs::exists(dir / L"dinput8.dll") && !fs::exists(dir / L"manager.ini"));
    CHECK(fs::exists(dir / L"notes.txt"));

    fs::remove(dir / L"notes.txt");
    CHECK(install_files(dir, payload("v1")).empty());
    CHECK(remove_files(dir, { L"EldenModManager.exe", L"dinput8.dll" }).empty());
    CHECK(!fs::exists(dir) && fs::exists(root));
}

void test_shortcut_is_created()
{
    const fs::path dir = fresh_dir(L"setup_lnk");
    touch(dir / L"target.exe");
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CHECK(create_shortcut(dir / L"App.lnk", dir / L"target.exe"));
    CoUninitialize();
    CHECK(fs::exists(dir / L"App.lnk") && fs::file_size(dir / L"App.lnk") > 0);
}

} // namespace

void run_setup_tests()
{
    test_install_writes_files_and_update_keeps_settings();
    test_install_refuses_when_a_file_is_in_use_and_changes_nothing();
    test_remove_deletes_only_our_files();
    test_shortcut_is_created();
}
