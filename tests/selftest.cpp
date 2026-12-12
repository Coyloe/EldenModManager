// Usage: selftest [path\to\eldenring.exe]
// Without an argument only the pure helpers are checked.
#include "loader.h"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>

#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

int main(int argc, char** argv)
{
    CHECK(normalize_rel(L".//////Map/M10_00\\x.DCX") == L"map\\m10_00\\x.dcx");
    CHECK(normalize_rel(L"\\\\?\\C:\\Game\\.\\regulation.bin") == L"?\\c:\\game\\regulation.bin");
    CHECK(normalize_rel(L"") == L"");

    CHECK(archive_prefix_len(L"data0:/map/x.dcx") == 7);
    CHECK(archive_prefix_len(L"DLC01:/map/x.dcx") == 7);
    CHECK(archive_prefix_len(L"sd:/123.wem") == 0);
    CHECK(archive_prefix_len(L"c:/game/x") == 0);
    CHECK(archive_prefix_len(L"data:/x") == 0);
    CHECK(archive_prefix_len(L"map/x") == 0);

    uint8_t buf[] = { 0x00, 0xE8, 0x11, 0x22, 0x33, 0x44, 0x48, 0x83, 0xE8, 0x00, 0x00, 0x00, 0x00, 0x48, 0x84 };
    CHECK(find_pattern(buf, sizeof(buf), "e8 ?? ?? ?? ?? 48 84") == buf + 8);
    CHECK(find_pattern(buf, sizeof(buf), "e8 ?? ?? ?? ?? 48 83") == buf + 1);
    CHECK(find_pattern(buf, sizeof(buf), "?? e8 11") == buf);
    CHECK(find_pattern(buf, sizeof(buf), "48 85") == nullptr);
    CHECK(find_pattern(buf, 3, "e8 11 22 33") == nullptr);

    // --- crash culprit (spec/SPEC-delta-v4.md §3) ---
    const ModRange ranges[] = { { "A", 0x1000, 0x2000 }, { "B", 0x5000, 0x6000 } };
    const uintptr_t through_b[] = { 0x9000, 0x5500, 0x1500 };
    CHECK(culprit(0x1800, through_b, 3, ranges, 2) == 0);   // the crash address is inside A
    CHECK(culprit(0x9100, through_b, 3, ranges, 2) == 1);   // game code crashed, B is the first mod on the stack
    CHECK(culprit(0x9100, through_b, 1, ranges, 2) == -1);  // no mod anywhere
    CHECK(culprit(0x2000, nullptr, 0, ranges, 2) == -1);    // end is exclusive
    CHECK(culprit(0x1000, nullptr, 0, ranges, 2) == 0);
    CHECK(culprit(0x1000, nullptr, 0, nullptr, 0) == -1);

    // --- [disabled] and file mod roots ---
    const fs::path tmp = fs::temp_directory_path() / L"elden_selftest";
    fs::remove_all(tmp);
    fs::create_directories(tmp / L"mods" / L"b");
    fs::create_directories(tmp / L"mods" / L"a");
    fs::create_directories(tmp / L"mods" / L"c");
    std::ofstream(tmp / L"mods" / L"x.dll") << "not a dir";

    std::ofstream(tmp / L"cfg.ini") << "[disabled]\nB\n; comment\n";
    Ini ini = read_ini(tmp / L"cfg.ini");
    CHECK(ini_get(ini, "disabled", "B") != nullptr);
    CHECK(is_disabled(ini, "b"));
    CHECK(!is_disabled(ini, "a"));

    auto roots = select_file_roots(tmp, tmp / L"mods", ini);
    CHECK(roots.size() == 2);
    CHECK(roots[0].name == "a" && roots[0].path == tmp / L"mods" / L"a");
    CHECK(roots[1].name == "c");

    std::ofstream(tmp / L"cfg.ini") << "[files]\nX = mods\\c\nY = mods\\a\n[disabled]\ny\n";
    ini = read_ini(tmp / L"cfg.ini");
    roots = select_file_roots(tmp, tmp / L"mods", ini);
    CHECK(roots.size() == 1);
    CHECK(roots[0].name == "X" && roots[0].path == tmp / L"mods\\c");

    // --- DLL mod order (techiew's rules) ---
    fs::remove_all(tmp);
    fs::create_directories(tmp / L"mods" / L"A");
    std::ofstream(tmp / L"mods" / L"A.dll") << "x";
    std::ofstream(tmp / L"mods" / L"A" / L"load.txt") << "2";
    std::ofstream(tmp / L"mods" / L"B.dll") << "x";
    std::ofstream(tmp / L"mods" / L"C.dll") << "x";
    std::ofstream(tmp / L"mods" / L"D.dll") << "x";
    std::ofstream(tmp / L"cfg.ini") << "[loadorder]\nB.dll = 0\n[disabled]\nD\n";
    ini = read_ini(tmp / L"cfg.ini");
    auto dlls = list_dll_mods(tmp / L"mods", ini);
    CHECK(dlls.size() == 4);
    CHECK(dlls[0].name == "B" && dlls[0].order == 0 && !dlls[0].disabled);
    CHECK(dlls[1].name == "A" && dlls[1].order == 2);
    CHECK(dlls[2].name == "C" && dlls[2].order == 3); // unordered: after the highest
    CHECK(dlls[3].name == "D" && dlls[3].disabled);
    fs::remove_all(tmp);

    // --- separate save file ---
    CHECK(is_save_name("ER0000.cnv"));
    CHECK(!is_save_name("") && !is_save_name(".cnv") && !is_save_name("..\\x.sl2") && !is_save_name("a/b") && !is_save_name("a..b"));
    CHECK(!is_save_name("C:x") && !is_save_name(std::string(33, 'a')));
    const std::wstring dir = L"C:\\Users\\U\\AppData\\Roaming\\EldenRing\\76561198000000000\\";
    CHECK(redirect_save(dir + L"ER0000.sl2", L"ER0000.cnv") == dir + L"ER0000.cnv");
    CHECK(redirect_save(dir + L"er0000.SL2.bak", L"ER0000.cnv") == dir + L"ER0000.cnv.bak");
    CHECK(redirect_save(dir + L"ER0000.co2", L"ER0000.cnv").empty());          // Seamless Coop keeps its own file
    CHECK(redirect_save(dir + L"ER0000.sl2", L"").empty());
    CHECK(redirect_save(L"C:\\Game\\x\\ER0000.sl2", L"ER0000.cnv").empty());   // not the save folder
    std::ofstream(tmp.parent_path() / L"elden_selftest_save.ini") << "[savefile]\nB = bad\\path\nC = ER0000.cnv\nA = ER0000.aaa\n";
    ini = read_ini(tmp.parent_path() / L"elden_selftest_save.ini");
    fs::remove(tmp.parent_path() / L"elden_selftest_save.ini");
    CHECK(mod_save_name({ { "B", {} }, { "C", {} }, { "A", {} } }, ini) == L"ER0000.cnv"); // first valid, in priority order
    CHECK(mod_save_name({ { "D", {} } }, ini).empty());

    // A Convergence save the game never wrote (no regulation in USER_DATA011) is moved aside so the game makes a new one.
    {
        constexpr size_t size = 0x1BA03D0, regulation = 0x19603B0;
        const fs::path save = tmp.parent_path() / L"elden_selftest_ER0000.cnv", blank = fs::path(save).concat(L".blank");
        std::vector<uint8_t> b(size);
        memcpy(b.data(), "BND4", 4);
        b[0x19003A0 + 0x14] = 1; // a Steam ID alone doesn't make it a real save
        std::ofstream(save, std::ios::binary).write((const char*)b.data(), size);
        CHECK(retire_blank_save(save));
        CHECK(!fs::exists(save) && fs::file_size(blank) == size);
        std::ofstream(save, std::ios::binary).write((const char*)b.data(), size);
        CHECK(retire_blank_save(save)); // a .blank is already kept: the earlier original stays
        CHECK(!fs::exists(save) && fs::exists(blank));
        b[regulation + 16 + 5] = 9;
        std::ofstream(save, std::ios::binary).write((const char*)b.data(), size);
        CHECK(!retire_blank_save(save) && fs::exists(save)); // a save the game wrote is never touched
        std::ofstream(save, std::ios::binary | std::ios::trunc) << "BND4";
        CHECK(!retire_blank_save(save) && fs::exists(save)); // not a save
        fs::remove(save);
        fs::remove(blank);
    }

    if (argc > 1) {
        std::ifstream f(argv[1], std::ios::binary);
        std::vector<uint8_t> exe((std::istreambuf_iterator<char>(f)), {});
        CHECK(!exe.empty());
        // On disk the code section maps linearly, so file offsets work for the call math too.
        uint8_t* v2a = find_pattern(exe.data(), exe.size(), VIRTUAL_TO_ARCHIVE_AOB);
        uint8_t* ak = find_pattern(exe.data(), exe.size(), AK_OPEN_AOB);
        CHECK(v2a != nullptr);
        CHECK(ak != nullptr);
        uint8_t* give = find_pattern(exe.data(), exe.size(), ITEM_GIVE_AOB);
        CHECK(give != nullptr && (give - ITEM_GIVE_OFFSET)[0] == 0x40 && (give - ITEM_GIVE_OFFSET)[1] == 0x55);
        CHECK(find_pattern(exe.data(), exe.size(), MAP_ITEM_MAN_AOB) != nullptr);
        CHECK(ak[AK_OPEN_CALL_OFFSET] == 0xE8);        printf("virtual_to_archive_path call at file offset 0x%zx\n", (size_t)(v2a - exe.data()));
        printf("ak_file_location_resolver_open call at file offset 0x%zx\n", (size_t)(ak + AK_OPEN_CALL_OFFSET - exe.data()));    }

    printf("OK\n");
    return 0;
}
