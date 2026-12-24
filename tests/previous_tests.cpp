// The version an update replaced (previous.cpp), kept by run_install, and going back to it.
#include "check.h"
#include "manager/core/previous.h"

using namespace mgr;

static std::string text_of(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

static fs::path package(const fs::path& root, const wchar_t* name, const char* text, bool extra = false)
{
    fs::remove_all(root / name);
    touch(root / name / L"parts" / L"bd_m_1010.partsbnd.dcx", text);
    if (extra) {
        touch(root / name / L"parts" / L"hd_m_1010.partsbnd.dcx", text);
    }
    return root / name;
}

static bool install(const fs::path& game, const fs::path& input)
{
    return run_install(game, plan_install(game, input));
}

static void test_update_and_back()
{
    const fs::path game = fresh_dir(L"previous_game"), in = fresh_dir(L"previous_in");
    const fs::path file = game / L"mods" / L"Cape" / L"parts" / L"bd_m_1010.partsbnd.dcx";
    CHECK(install(game, package(in, L"Cape", "one", true)));
    CHECK(!previous_version(game, ModKind::Files, "Cape")); // a first install replaces nothing
    CHECK(install(game, package(in, L"Cape", "two")));
    CHECK(text_of(file) == "two");
    auto kept = previous_version(game, ModKind::Files, "Cape");
    CHECK(kept && kept->version.empty() && kept->bytes == 6 && kept->when.size() == 16);
    set_previous_version(game, ModKind::Files, "Cape", "1.0\nname=..");
    kept = previous_version(game, ModKind::Files, "Cape");
    CHECK(kept && kept->version == "1.0name=.."); // no line of its own
    set_previous_version(game, ModKind::Files, "Cape", "1.0");

    CHECK(install(game, package(in, L"Cape", "two"))); // the same files again: "one" stays kept
    kept = previous_version(game, ModKind::Files, "Cape");
    CHECK(kept && kept->version == "1.0" && kept->bytes == 6);

    CHECK(swap_previous(game, ModKind::Files, "Cape", "2.0").empty());
    CHECK(text_of(file) == "one" && fs::exists(file.parent_path() / L"hd_m_1010.partsbnd.dcx"));
    kept = previous_version(game, ModKind::Files, "Cape");
    CHECK(kept && kept->version == "2.0" && kept->bytes == 3);
    CHECK(swap_previous(game, ModKind::Files, "Cape", "1.0").empty());
    CHECK(text_of(file) == "two" && !fs::exists(file.parent_path() / L"hd_m_1010.partsbnd.dcx"));

    // A file of it is held open: nothing changes.
    HANDLE held = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(!swap_previous(game, ModKind::Files, "Cape", "2.0").empty());
    CloseHandle(held);
    CHECK(text_of(file) == "two");
    kept = previous_version(game, ModKind::Files, "Cape");
    CHECK(kept && kept->version == "1.0");

    rename_previous(game, ModKind::Files, "Cape", "Cloak");
    CHECK(!previous_version(game, ModKind::Files, "Cape"));
    fs::rename(game / L"mods" / L"Cape", game / L"mods" / L"Cloak");
    CHECK(swap_previous(game, ModKind::Files, "Cloak", "2.0").empty());
    CHECK(text_of(game / L"mods" / L"Cloak" / L"parts" / L"bd_m_1010.partsbnd.dcx") == "one");
    CHECK(!fs::exists(game / L"mods" / L"Cape"));

    CHECK(drop_previous(game, ModKind::Files, "Cloak", false));
    CHECK(!previous_version(game, ModKind::Files, "Cloak") && !fs::exists(game / L"emm_previous"));
    CHECK(!swap_previous(game, ModKind::Files, "Cloak", "").empty());
}

static void test_dll_with_settings()
{
    const fs::path game = fresh_dir(L"previous_dll"), mods = game / L"mods", store = game / L"emm_previous";
    touch(mods / L"Cam.dll", "new"), touch(mods / L"Cam.dll.emm-old", "old");
    touch(mods / L"Cam.ini", "same"), touch(mods / L"Cam.ini.emm-old", "mine");
    keep_previous(game, ModKind::Dll, "Cam", { { mods / L"Cam.dll", true }, { mods / L"Cam.ini", true }, { mods / L"Cam", false } });
    CHECK(!fs::exists(mods / L"Cam.dll.emm-old"));
    CHECK(swap_previous(game, ModKind::Dll, "Cam", "").empty());
    CHECK(text_of(mods / L"Cam.dll") == "old" && text_of(mods / L"Cam.ini") == "mine");
    rename_previous(game, ModKind::Dll, "Cam", "Lens");
    CHECK(fs::exists(store / L"dll_Lens" / L"files" / L"Lens.dll") && fs::exists(store / L"dll_Lens" / L"files" / L"Lens.ini"));
}

// The power goes in the middle of a swap: the next start puts everything back.
static void test_cut_swap()
{
    const fs::path game = fresh_dir(L"previous_cut"), mods = game / L"mods", store = game / L"emm_previous";
    const auto lay = [&](bool came_in) {
        fs::remove_all(game);
        touch(store / L"dll_A" / L"info.txt", "version=1\nwhen=x\nswapping=0\nname=A.dll\n");
        touch(came_in ? mods / L"A.dll" : store / L"dll_A" / L"files" / L"A.dll", "old");
        fs::create_directories(store / L"dll_A" / L"files");
        fs::create_directories(mods);
        touch(store / L"new_dll_A" / L"info.txt", "version=2\nwhen=y\nswapping=1\nname=A.dll\n");
        touch(store / L"new_dll_A" / L"files" / L"A.dll", "new");
    };
    for (const bool came_in : { false, true }) {
        lay(came_in);
        recover_previous(game);
        CHECK(text_of(mods / L"A.dll") == "new" && text_of(store / L"dll_A" / L"files" / L"A.dll") == "old");
        CHECK(!fs::exists(store / L"new_dll_A"));
        const auto kept = previous_version(game, ModKind::Dll, "A");
        CHECK(kept && kept->version == "1");
    }
    // A record someone changed cannot reach outside the mods folder.
    touch(game / L"eldenring.exe", "game");
    touch(store / L"dll_B" / L"info.txt", "version=1\nname=..\\eldenring.exe\nname=C:x\nname=..\n");
    CHECK(!previous_version(game, ModKind::Dll, "B") && !swap_previous(game, ModKind::Dll, "B", "").empty());
    CHECK(text_of(game / L"eldenring.exe") == "game");
}

static void test_temp_cleanup()
{
    const fs::path mine = new_install_temp(), other = install_temp_root() / L"4294967290-1-1";
    touch(mine / L"a.txt"), touch(other / L"a.txt");
    CHECK(mine != new_install_temp());
    clean_install_temp();
    CHECK(fs::exists(mine / L"a.txt")); // of a program that is running
    CHECK(!fs::exists(other));
    fs::remove_all(mine);
}

void run_previous_tests()
{
    test_update_and_back();
    test_dll_with_settings();
    test_cut_swap();
    test_temp_cleanup();
}
