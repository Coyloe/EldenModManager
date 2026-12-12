// Mod backups (mod_backup.cpp): zip the mods folder and config, list, restore.
#include "check.h"
#include "manager/core/mod_backup.h"
#include "manager/core/updates.h"

using namespace mgr;

void run_mod_backup_tests()
{
    const fs::path game = fresh_dir(L"modbackup_game"), dest = fresh_dir(L"modbackup_dest");
    CHECK(!make_mod_backup(game, dest).empty()); // nothing to back up

    touch(game / L"mods" / L"ModA" / L"regulation.bin", "aaa");
    touch(game / L"mods" / L"B.dll", "bbb");
    touch(game / L"mod_loader_config.ini", "[mods]\n");
    touch(game / L"eldenring.exe", "game");
    fs::path made;
    CHECK(make_mod_backup(game, dest, &made).empty());
    CHECK(fs::exists(made) && fs::file_size(made) > 0);
    {
        std::ifstream f(made, std::ios::binary);
        char magic[2] = {};
        f.read(magic, 2);
        CHECK(magic[0] == 'P' && magic[1] == 'K'); // a real zip, not a tar with a .zip name
    }
    const auto list = list_mod_backups(dest);
    CHECK(list.size() == 1 && list[0].file == made && list[0].when.size() == 19);
    CHECK(!make_mod_backup(game, dest).empty() || list_mod_backups(dest).size() == 2); // same second: its own name
    CHECK(list_mod_backups(dest).size() == 2);

    fs::remove_all(game / L"mods");
    fs::remove(game / L"mod_loader_config.ini");
    touch(game / L"mods" / L"Other" / L"x.txt", "keep");
    CHECK(restore_mod_backup(game, made).empty());
    CHECK(fs::exists(game / L"mods" / L"ModA" / L"regulation.bin") && fs::exists(game / L"mods" / L"B.dll"));
    CHECK(fs::exists(game / L"mod_loader_config.ini"));
    CHECK(fs::exists(game / L"mods" / L"Other" / L"x.txt")); // mods the backup does not hold stay
    CHECK(!restore_mod_backup(game, dest / L"missing.zip").empty());

    CHECK(tag_is_newer("v1.7.0", "1.6.0"));
    CHECK(tag_is_newer("1.10", "1.9.9"));
    CHECK(!tag_is_newer("v1.6.0", "1.6.0"));
    CHECK(!tag_is_newer("1.5.9", "1.6.0"));
    CHECK(!tag_is_newer("nightly", "1.6.0"));
}
