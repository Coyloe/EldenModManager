// Mod settings files: which ones a mod has, and saving them without losing anything.
#include "check.h"

using namespace mgr;

static std::string bytes(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return { std::istreambuf_iterator<char>(in), {} };
}

static void test_mod_config_files()
{
    const fs::path mods = fresh_dir(L"cfg_find") / L"mods";
    touch(mods / L"Cam.dll");
    touch(mods / L"Cam.ini");
    touch(mods / L"Cam\\extra.toml");
    touch(mods / L"Cam\\readme.txt");
    touch(mods / L"Other.ini");
    ModEntry dll {};
    dll.kind = ModKind::Dll;
    dll.path = mods / L"Cam.dll";
    const auto found = mod_config_files(dll);
    CHECK(found.size() == 2 && found[0] == mods / L"Cam.ini" && found[1] == mods / L"Cam\\extra.toml");

    ModEntry pack {};
    pack.kind = ModKind::Files;
    pack.path = mods / L"Cam";
    CHECK(mod_config_files(pack).size() == 1);
}

static void test_mod_config_save()
{
    const fs::path ini = fresh_dir(L"cfg_save") / L"a.ini";
    touch(ini, "; note\r\nkey = 1\r\n");
    const auto text = read_config_text(ini);
    CHECK(text && *text == "; note\nkey = 1\n");
    CHECK(write_config_text(ini, "; note\nkey = 2\n").empty());
    CHECK(bytes(ini) == "; note\r\nkey = 2\r\n");
    CHECK(write_config_text(ini, "key = 3\n").empty());
    CHECK(bytes(fs::path(ini) += L".bak") == "; note\r\nkey = 1\r\n"); // the first contents stay
    CHECK(!fs::exists(fs::path(ini) += L".tmp"));

    std::ofstream(ini, std::ios::binary).write("\xff\xfe" "k\0", 4); // UTF-16: not edited here
    CHECK(!read_config_text(ini));
    CHECK(!write_config_text(ini, "x").empty());
    CHECK(!read_config_text(ini.parent_path() / L"missing.ini"));
}

void run_mod_config_tests()
{
    test_mod_config_files();
    test_mod_config_save();
}
