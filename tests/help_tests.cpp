// What the app tells the user when something is missing or unknown (load_help.cpp, disk.cpp, a package that is no mod), and
// the mods it finds in the Downloads folder (downloads.cpp). Nothing here goes online.
#include "check.h"
#include "manager/lang.h"
#include "manager/core/disk.h"
#include "manager/core/downloads.h"
#include "manager/core/load_help.h"

using namespace mgr;

static bool says(const std::string& text, const char* part)
{
    return text.find(part) != std::string::npos;
}

static void test_imports()
{
    const fs::path mods = fresh_dir(L"needs") / L"mods", needs = mods / L"fx_needs.dll";
    fs::create_directories(mods);
    fs::copy_file(exe_dir() / L"fx_needs.dll", needs);
    const auto names = dll_imports(needs);
    CHECK(std::count(names.begin(), names.end(), "fx_gone.dll") == 1);

    const auto places = dll_places(mods.parent_path());
    CHECK(places.size() >= 3 && places[0] == mods.parent_path());
    CHECK(missing_dlls(needs, places) == std::vector<std::string> { "fx_gone.dll" }); // KERNEL32 and the like are found
    fs::copy_file(exe_dir() / L"fx_gone.dll", mods.parent_path() / L"fx_gone.dll");
    CHECK(missing_dlls(needs, places).empty()); // in the game folder
    fs::remove(mods.parent_path() / L"fx_gone.dll");
    std::ifstream in(needs, std::ios::binary);
    const std::string good((std::istreambuf_iterator<char>(in)), {});
    touch(mods / L"fx_gone.dll", "");
    std::ofstream(mods / L"fx_gone.dll", std::ios::binary) << good; // asks for a DLL with its own name: no endless loop
    CHECK(missing_dlls(needs, places).empty());
    std::string other = good;
    for (size_t at = 0; (at = other.find("fx_gone.dll", at)) != std::string::npos;) {
        other.replace(at, 11, "fx_lost.dll");
    }
    std::ofstream(mods / L"fx_gone.dll", std::ios::binary | std::ios::trunc) << other; // there now, but it needs one that is not
    CHECK(missing_dlls(needs, places) == std::vector<std::string> { "fx_lost.dll" });

    touch(mods / L"text.dll", "MZ is not enough");
    std::ofstream(mods / L"cut.dll", std::ios::binary) << std::string(64, 'M');
    CHECK(dll_imports(mods / L"text.dll").empty() && dll_imports(mods / L"cut.dll").empty() && dll_imports(mods / L"none.dll").empty());
    // Any byte of the headers or the table broken: an answer, never a crash.
    for (size_t at = 0; at < 1024 && at < good.size(); at += 3) {
        std::string bad = good;
        bad[at] = (char)~bad[at];
        std::ofstream(mods / L"bad.dll", std::ios::binary | std::ios::trunc) << bad;
        CHECK(dll_imports(mods / L"bad.dll").size() < 1000);
    }
}

static void test_words()
{
    lang::english = true;
    LoadHelp h = load_help("126", { "fx_gone.dll" });
    CHECK(says(h.what, "fx_gone.dll") && says(h.todo, "Requirements") && !h.runtime);
    h = load_help("126", { "VCRUNTIME140_1.dll", "MSVCP140.dll" });
    CHECK(h.runtime && says(h.what, "VCRUNTIME140_1.dll, MSVCP140.dll") && says(h.what, "Visual C++"));
    CHECK(!load_help("126", { "VCRUNTIME140_1.dll", "other.dll" }).runtime); // Microsoft's package alone would not help
    for (const char* test_build : { "VCRUNTIME140D.dll", "VCRUNTIME140_1D.dll", "ucrtbased.dll", "mfc140ud.dll", "msvcp140d_atomic_wait.dll" }) {
        h = load_help("126", { test_build });
        CHECK(!h.runtime && says(h.what, "test build"));
    }
    for (const char* shipped : { "vcruntime140_threads.dll", "msvcp140_codecvt_ids.dll", "msvcr120.dll", "mfc140u.dll", "vcomp140.dll" }) {
        CHECK(load_help("126", { shipped }).runtime);
    }
    CHECK(says(load_help("126", {}).todo, "start the game once more"));
    CHECK(says(load_help("193", {}).what, "64-bit") && says(load_help("1114", {}).todo, "newer version"));
    CHECK(load_help("87", {}).what.empty() && !load_help("87", {}).todo.empty()); // a code with no words of ours
    for (const char* code : { "2", "3", "5", "32", "126", "127", "193", "225", "226", "577", "998", "1114", "1157", "1260", "4551", "14001" }) {
        lang::english = true;
        const LoadHelp en = load_help(code, {});
        lang::english = false;
        const LoadHelp tr = load_help(code, {});
        CHECK(!en.what.empty() && !en.todo.empty() && !tr.what.empty() && en.what != tr.what && en.todo != tr.todo);
    }
    lang::english = false;

    // The whole way, from a mod in the list.
    const fs::path game = fresh_dir(L"needs2");
    fs::create_directories(game / L"mods\\Pack\\dll");
    fs::copy_file(exe_dir() / L"fx_needs.dll", game / L"mods\\Pack\\dll\\fx_needs.dll");
    const ModEntry pack { "Pack", ModKind::Files, game / L"mods\\Pack", true, 0, 1, LastSession::Failed, "126" };
    CHECK(says(load_help(pack, game).what, "fx_gone.dll"));
}

static fs::path zip_of(const fs::path& to, const std::vector<const wchar_t*>& files)
{
    const fs::path d = fresh_dir(L"zip_of");
    std::vector<std::wstring> top;
    for (const wchar_t* f : files) {
        touch(d / f);
        const std::wstring first = fs::path(f).begin()->native();
        if (std::find(top.begin(), top.end(), first) == top.end()) {
            top.push_back(first);
        }
    }
    CHECK(pack_zip(d, top, to));
    return to;
}

static void test_unknown()
{
    lang::english = true;
    const fs::path game = fresh_dir(L"unknown"), dir = fresh_dir(L"unknown_in");
    const auto plan = [&](const std::vector<const wchar_t*>& files) { return plan_install(game, zip_of(dir / L"Pack 77 1.0 2026-12-12T13-08Z Ab1.zip", files)); };

    InstallPlan p = plan({ L"Pack\\deep\\er\\z.tpf", L"Pack\\read me.txt", L"Pack\\deep\\a.tpf" });
    CHECK(p.unknown && !p.error.empty() && p.temp.empty() && p.copies.empty() && p.nexus_mod == 77 && p.looks_like.empty());
    CHECK(p.content_count == 3 && p.contents == std::vector<std::string>({ "read me.txt", "deep\\a.tpf", "deep\\er\\z.tpf" })); // what lies on top first
    CHECK(p.notes == "read me.txt" && plan({ L"a.tpf", L"docs\\How to INSTALL.pdf" }).notes == "docs\\How to INSTALL.pdf" && plan({ L"installer.cfg", L"notes.txt" }).notes.empty());
    CHECK(says(plan({ L"readme.txt", L"The mod.7z" }).looks_like, "another archive"));
    CHECK(says(plan({ L"dinput8.dll", L"mod_loader_config.ini" }).looks_like, "This is another mod loader"));
    CHECK(says(plan({ L"dinput8.dll", L"extra\\dxgi.dll" }).looks_like, "brings its own mod loader"));
    p = plan({ L"dinput8.dll", L"mods\\Camera.dll" }); // the mod in it is wanted, its loader is not
    CHECK(p.error.empty() && !p.unknown && p.name == "Camera" && p.copies.size() == 1);
    discard_install(p);
    CHECK(says(plan({ L"ER0000.sl2" }).looks_like, "save file") && says(plan({ L"x\\All.CT" }).looks_like, "Cheat Engine"));
    CHECK(!plan({ L"parts\\a.partsbnd.dcx" }).unknown && !plan({ L"Camera.dll" }).unknown);

    fs::create_directories(dir / L"Empty\\one");
    p = plan_install(game, dir / L"Empty");
    CHECK(p.unknown && p.content_count == 0 && says(p.looks_like, "empty") && fs::exists(dir / L"Empty\\one")); // the user's own folder stays
    p = plan_install(game, dir / L"none.txt");
    CHECK(!p.unknown && !p.error.empty());
    lang::english = false;
}

// A zip whose table of contents promises files of almost 4 GB each, as many as asked.
static std::string bragging_zip(size_t files)
{
    std::string out, list;
    const auto num = [](std::string& to, uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            to += (char)(v >> 8 * i);
        }
    };
    const auto head = [&](std::string& to, const std::string& name) { // what both headers share
        for (const uint32_t v : { 20u, 0u, 8u, 0u, 0x21u }) { // version, flags, deflate, time, date
            num(to, v, 2);
        }
        for (const uint32_t v : { 0u, 2u, 0xFFFFFFF0u }) { // checksum, packed size, unpacked size
            num(to, v, 4);
        }
        num(to, (uint32_t)name.size(), 2);
        num(to, 0, 2);
    };
    for (size_t i = 0; i < files; ++i) {
        const std::string name = "parts/" + std::to_string(i) + ".dcx";
        const uint32_t at = (uint32_t)out.size();
        num(out, 0x04034B50, 4);
        head(out, name);
        out += name;
        num(out, 3, 2); // an empty deflate block
        num(list, 0x02014B50, 4);
        num(list, 20, 2);
        head(list, name);
        num(list, 0, 2);
        num(list, 0, 4);
        num(list, 0x20, 4);
        num(list, at, 4);
        list += name;
    }
    const uint32_t at = (uint32_t)out.size();
    out += list;
    num(out, 0x06054B50, 4);
    num(out, 0, 4);
    num(out, (uint32_t)files, 2);
    num(out, (uint32_t)files, 2);
    num(out, (uint32_t)list.size(), 4);
    num(out, at, 4);
    num(out, 0, 2);
    return out;
}

static void test_disk()
{
    lang::english = true;
    CHECK(size_text(820 * 1024) == "820 KB" && size_text(14889779) == "14.2 MB" && size_text(1342177280) == "1.25 GB");
    CHECK(on_disk(0) == 0 && on_disk(1) == 4096 && on_disk(4096) == 4096 && on_disk(4097) == 8192);
    const fs::path d = fresh_dir(L"disk");
    touch(d / L"a\\b.txt", "12345");
    touch(d / L"c.bin", std::string(5000, 'x').c_str());
    CHECK(size_on_disk(d) == 4096 + 8192 && size_on_disk(d / L"c.bin") == 8192 && size_on_disk(d / L"none") == 0);

    const auto free = free_space(d / L"not\\there\\yet");
    CHECK(free && *free > 0 && same_drive(d, d / L"not\\there") && !same_drive(d, L""));
    CHECK(space_error(d, 0).empty() && space_error(d, 1).empty());
    const std::string full = space_error(d / L"new", *free + (1ull << 40));
    CHECK(says(full, "too little free space") && full[1] == ':' && says(full, "GB, free: "));
    // A drive Windows says nothing about never stops an install.
    wchar_t gone[] = L"Z:\\";
    while (gone[0] > L'C' && GetDriveTypeW(gone) != DRIVE_NO_ROOT_DIR) {
        --gone[0];
    }
    CHECK(!free_space(fs::path(gone) / L"x") && space_error(fs::path(gone) / L"x", 1ull << 60).empty());

    bool sure = true;
    CHECK(download_space_error(d, d, 1, 0, sure).empty() && !sure);
    CHECK(!download_space_error(d, d, *free, 0, sure).empty() && sure); // the archive and as much again unpacked
    CHECK(!download_space_error(d, d, *free / 5 * 2, 0, sure).empty() && !sure); // those would fit, the installed copy would not
    CHECK(download_space_error(d, d, *free / 5, 0, sure).empty());
    CHECK(download_space_error(d, d, *free / 5 * 2, *free / 5 * 2, sure).empty()); // the archive is here already

    // What an archive will take is known before it is unpacked.
    CHECK(unpacked_size(zip_of(d / L"small.zip", { L"parts\\a.dcx", L"b.txt" })) == 2 * 4096);
    std::vector<std::wstring> names;
    CHECK(list_archive(d / L"small.zip", [&](const std::wstring& n, uint64_t size, bool folder) {
        CHECK(folder || size == 1);
        if (!folder) {
            names.push_back(n);
        }
        return true;
    }));
    CHECK(names == std::vector<std::wstring>({ L"parts/a.dcx", L"b.txt" }));
    CHECK(run_tar(L"-a -c -f \"" + (d / L"small.7z").native() + L"\" -C \"" + d.native() + L"\" a c.bin") && unpacked_size(d / L"small.7z") == 4096 + 8192);
    touch(d / L"text.zip", "no archive");
    CHECK(unpacked_size(d / L"text.zip") == 0 && unpacked_size(d / L"none.zip") == 0 && unpacked_size(exe_dir() / L"fx_needs.dll") == 0);

    const fs::path game = fresh_dir(L"disk_game"), brag = d / L"Huge.zip";
    const std::string bytes = bragging_zip((size_t)(*free >> 32) + 2);
    std::ofstream(brag, std::ios::binary) << bytes;
    CHECK(unpacked_size(brag) > *free);
    const auto count = [] {
        std::error_code ec;
        return std::distance(fs::directory_iterator(install_temp_root(), ec), fs::directory_iterator());
    };
    const auto before = count();
    const InstallPlan p = plan_install(game, brag);
    CHECK(says(p.error, "too little free space") && !p.unknown && p.temp.empty() && count() == before);
    lang::english = false;
}

static void test_downloads()
{
    CHECK(is_mod_package({ L"Mod/regulation.bin" }, false) && is_mod_package({ L"a.txt", L"Mod\\Parts\\BD_M_1.partsbnd.DCX" }, false) && is_mod_package({ L"x/y.me3" }, false));
    CHECK(is_mod_package({ L"Mod/Camera.dll" }, true) && !is_mod_package({ L"Mod/Camera.dll" }, false)); // a driver, a plugin of another program
    CHECK(!is_mod_package({ L"a/b/c/d/deep.dll" }, true) && !is_mod_package({ L"dinput8.dll" }, true) && !is_mod_package({ L"Data/SKSE/Plugins/x.dll" }, true));
    CHECK(!is_mod_package({}, true) && !is_mod_package({ L"photo.jpg", L"parts/list.txt" }, true));

    const fs::path d = fresh_dir(L"downloads");
    int age = 0;
    const auto add = [&](const wchar_t* name, const std::vector<const wchar_t*>& files) { // each a day older than the one before
        zip_of(d / name, files);
        fs::last_write_time(d / name, fs::file_time_type::clock::now() - std::chrono::hours(24 * age++));
    };
    add(L"photos.zip", { L"a.jpg" });
    add(L"Cape 1836 1.1.2 2026-12-12T13-08Z QXvudX1eC.zip", { L"Cape\\parts\\a.partsbnd.dcx" });
    add(L"Cape 1836 1.1.1 2026-11-12T13-08Z QXvudX1eD.zip", { L"Cape\\parts\\a.partsbnd.dcx" }); // an older version of the same
    add(L"driver.zip", { L"x.dll" });
    add(L"Camera-77-1-0-1700000000.zip", { L"x.dll" });
    add(L"Rules (1).zip", { L"regulation.bin" });
    add(L"Rules.zip", { L"regulation.bin" }); // downloaded twice
    add(L"SkyThing-3863-5-2-1700000000.zip", { L"SKSE\\Plugins\\x.dll" });
    add(L"Cape Black 1836 1.1.2 2026-12-12T13-08Z QXvudX1eE.zip", { L"parts\\a.partsbnd.dcx" }); // another file of the same page
    touch(d / L"broken.zip", "no archive");
    touch(d / L"notes.txt");
    fs::create_directories(d / L"folder.zip");

    std::atomic<bool> stop { false };
    const auto names = [&](size_t most, const std::vector<NexusName>& have) {
        std::vector<std::string> out;
        for (const auto& f : find_downloads(d, most, have, stop)) {
            CHECK(f.size > 0 && fs::exists(f.file));
            out.push_back(f.name.name);
        }
        return out;
    };
    const std::vector<std::string> all = { "Cape", "Camera", "Rules (1)", "Cape Black" };
    CHECK(names(5, {}) == all && names(5, {}) == all); // the second time from memory
    CHECK(names(2, {}) == std::vector<std::string>({ "Cape", "Camera" }));
    // What is installed is not offered again.
    const std::vector<std::string> no_camera = { "Cape", "Rules (1)", "Cape Black" };
    CHECK(names(5, { { "FreeCam", 77, "1.0" } }) == no_camera && names(5, { { "FreeCam", 77, "v1.2" } }) == no_camera); // under its own name, or newer
    CHECK(names(5, { { "FreeCam", 77, "0.9" } }) == all && names(5, { { "FreeCam", 77, "" } }) == all && names(5, { { "Camera", 0, "" } }) == all);
    CHECK(names(5, { { "cape_black", 1836, "1.1.2" } }) == std::vector<std::string>({ "Cape", "Camera", "Rules (1)" })); // the page's other file stays
    CHECK(names(5, { { "Other name", 1836, "1.1.2" } }) == all); // which of the two it is, nobody can tell
    const std::vector<std::string> no_rules = { "Cape", "Camera", "Cape Black" };
    CHECK(names(5, { { "Rules (1)", 0, "" } }) == no_rules && names(5, { { "Rules", 0, "" } }) == no_rules); // both are the same download
    const fs::path v = fresh_dir(L"downloads_variant");
    zip_of(v / L"Arena 5645 Progression-3.7.2 2026-12-09T14-32Z ocIwU3qXU.zip", { L"regulation.bin" });
    CHECK(find_downloads(v, 5, { { "Arena S", 5645, "Sandbox-3.10.2" } }, stop).size() == 1); // the mod's other variant is no newer version of this one
    CHECK(find_downloads(v, 5, { { "Arena P", 5645, "Progression-3.7.2" } }, stop).empty());
    stop = true;
    CHECK(names(5, {}).empty());
    stop = false;
    CHECK(find_downloads(d / L"none", 5, {}, stop).empty());
}

void run_help_tests()
{
    test_imports();
    test_words();
    test_unknown();
    test_disk();
    test_downloads();
}
