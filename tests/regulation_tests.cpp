// regulation.bin reading and writing on a made-up binder. `manager_tests reg <in> <out>` runs it on a real file.
#include "manager/core/merged_mod.h"
#include "check.h"

#include <cstring>

namespace {

// Two entries in the layout of the game's binder: 36-byte file headers, format 0x74, UTF-16 names.
mdl::Bytes make_bnd()
{
    mdl::Bytes b(0x40 + 2 * 36);
    const auto put = [&](size_t off, auto v) { std::memcpy(b.data() + off, &v, sizeof(v)); };
    std::memcpy(b.data(), "BND4", 4);
    b[0x0a] = 1;
    put(0x0c, (int32_t)2);
    std::memcpy(b.data() + 0x18, "11730034", 8);
    put(0x20, (int64_t)36);
    b[0x30] = 1;
    b[0x31] = 0x74;
    for (int i = 0; i < 2; ++i) {
        const size_t e = 0x40 + i * 36, name = b.size();
        for (const wchar_t c : std::wstring(i ? L"B.param" : L"A.param")) {
            b.push_back((uint8_t)c);
            b.push_back(0);
        }
        b.push_back(0);
        b.push_back(0);
        const size_t data = b.size();
        b.insert(b.end(), 5000, (uint8_t)('a' + i)); // compressible, over one AES block
        put(e + 8, (int64_t)5000);
        put(e + 16, (int64_t)5000);
        put(e + 24, (uint32_t)data);
        put(e + 32, (uint32_t)name);
    }
    return b;
}

Regulation make_regulation()
{
    Regulation r;
    r.iv.assign(16, 7);
    r.dcx_header.assign(0x4c, 0);
    const auto at = [&](size_t off, const char* s) { std::memcpy(r.dcx_header.data() + off, s, 4); };
    at(0, "DCX\0");
    at(0x18, "DCS\0");
    at(0x24, "DCP\0");
    at(0x28, "ZSTD");
    at(0x44, "DCA\0");
    r.bnd = make_bnd();
    return r;
}

// Merging: a made-up game file with one table of a real type (4-byte rows of four fields or fewer), and mods of it.
using Rows = std::vector<std::pair<int32_t, uint32_t>>; // id, the 4 data bytes

mdl::Bytes make_table(const Rows& rows)
{
    const char type[] = "SFX_BLOCK_RES_SHARE_PARAM";
    const size_t data = 0x40 + rows.size() * 24, type_at = data + rows.size() * 4;
    mdl::Bytes t(type_at);
    t.insert(t.end(), type, type + sizeof(type));
    const auto put = [&](size_t off, auto v) { std::memcpy(t.data() + off, &v, sizeof(v)); };
    put(0, (uint32_t)type_at);
    put(0x0a, (uint16_t)rows.size());
    put(0x10, (uint64_t)type_at);
    t[0x2d] = 0x85;
    t[0x2e] = 7;
    put(0x30, (uint64_t)data);
    for (size_t i = 0; i < rows.size(); ++i) {
        put(0x40 + i * 24, rows[i].first);
        put(0x40 + i * 24 + 8, (uint64_t)(data + i * 4));
        put(data + i * 4, rows[i].second);
    }
    return t;
}

void write_mod(const fs::path& file, const Rows& rows, const char* version = "11730034")
{
    Regulation r = make_regulation();
    const mdl::Bytes table = make_table(rows);
    r.bnd.resize(0x40 + 36);
    const auto put = [&](size_t off, auto v) { std::memcpy(r.bnd.data() + off, &v, sizeof(v)); };
    put(0x0c, (int32_t)1);
    std::memcpy(r.bnd.data() + 0x18, version, 8);
    const size_t name = r.bnd.size();
    for (const char c : std::string("N:\\x\\Share.param")) {
        r.bnd.push_back((uint8_t)c);
        r.bnd.push_back(0);
    }
    r.bnd.resize((r.bnd.size() + 2 + 15) / 16 * 16);
    put(0x40 + 8, (int64_t)table.size());
    put(0x40 + 16, (int64_t)table.size());
    put(0x40 + 24, (uint32_t)r.bnd.size());
    put(0x40 + 32, (uint32_t)name);
    r.bnd.insert(r.bnd.end(), table.begin(), table.end());
    CHECK(write_regulation(file, r).empty());
}

Rows rows_of(const fs::path& file)
{
    std::string error;
    const auto reg = read_regulation(file, error);
    Rows rows;
    if (!reg) {
        return rows;
    }
    const auto files = mdl::read_bnd4(reg->bnd);
    const mdl::View t = files.at(0).data;
    uint16_t n = 0;
    std::memcpy(&n, t.data() + 0x0a, 2);
    for (size_t i = 0; i < n; ++i) {
        int32_t id = 0;
        uint64_t off = 0;
        uint32_t value = 0;
        std::memcpy(&id, t.data() + 0x40 + i * 24, 4);
        std::memcpy(&off, t.data() + 0x40 + i * 24 + 8, 8);
        std::memcpy(&value, t.data() + off, 4);
        rows.push_back({ id, value });
    }
    return rows;
}

void test_merge(const fs::path& dir)
{
    const fs::path game = dir / L"game.bin", a = dir / L"a.mod", b = dir / L"b.mod", out = dir / L"merged.bin";
    write_mod(game, { { 10, 0x11111111 }, { 20, 0x22222222 }, { 30, 0x33333333 } });
    write_mod(a, { { 10, 0x111111AA }, { 20, 0x22222222 }, { 25, 5 }, { 30, 0x33333333 } }); // edits 10, adds 25
    write_mod(b, { { 10, 0x111111BB }, { 20, 0x22222299 }, { 40, 4 } });                     // edits 10, 20; removes 30; adds 40
    MergeResult r = merge_regulations(game, { { "A", a }, { "B", b } }, out);
    CHECK(r.error.empty());
    CHECK((rows_of(out) == Rows { { 10, 0x111111AA }, { 20, 0x22222299 }, { 25, 5 }, { 40, 4 } }));
    CHECK(r.clash_count == 1 && r.clashes.size() == 1);
    if (r.clashes.size() == 1) {
        const MergeClash& c = r.clashes[0];
        CHECK(c.winner == "A" && c.loser == "B" && c.row == 10 && c.table == "Share" && !c.field.empty());
    }
    // The other order: B wins the clash, the rest is the same.
    r = merge_regulations(game, { { "B", b }, { "A", a } }, out);
    CHECK((rows_of(out) == Rows { { 10, 0x111111BB }, { 20, 0x22222299 }, { 25, 5 }, { 40, 4 } }));
    // An edit against a removal of the same row: the earlier mod wins either way.
    write_mod(a, { { 10, 0x11111111 }, { 20, 0x22222222 }, { 30, 0x333333CC } });
    r = merge_regulations(game, { { "A", a }, { "B", b } }, out);
    CHECK(r.clash_count == 1 && rows_of(out).size() == 4);
    r = merge_regulations(game, { { "B", b }, { "A", a } }, out);
    CHECK(r.clash_count == 1 && rows_of(out).size() == 3);
    // No mods: the game's tables come out byte for byte.
    std::string error;
    CHECK(merge_regulations(game, {}, out).error.empty());
    const auto same = read_regulation(out, error), original = read_regulation(game, error);
    CHECK(same && original && same->bnd == original->bnd);
    // Refused, and nothing written: another version, an unreadable mod, writing over a source.
    fs::remove(out);
    write_mod(a, { { 10, 1 } }, "11610000");
    r = merge_regulations(game, { { "Old", a } }, out);
    CHECK(r.error.find("Old") != std::string::npos && r.error.find("11610000") != std::string::npos && !fs::exists(out));
    CHECK(!merge_regulations(game, { { "Gone", dir / L"none" } }, out).error.empty() && !fs::exists(out));
    CHECK(!merge_regulations(game, { { "B", b } }, b).error.empty() && rows_of(b).size() == 3);
}

// A bare regulation.bin, or a folder holding one, added as a mod.
void test_add_bin(const fs::path& dir)
{
    const fs::path game = dir / L"addgame", from = dir / L"Easy mode";
    fs::create_directories(game);
    fs::create_directories(from);
    write_mod(from / L"regulation.bin", { { 10, 7 } });
    for (const fs::path& input : { from / L"regulation.bin", from }) {
        const mgr::InstallPlan plan = mgr::plan_install(game, input);
        CHECK(plan.error.empty() && plan.name == "Easy mode" && plan.own_regulation);
        CHECK(mgr::run_install(game, plan, {}));
        CHECK(fs::exists(game / L"mods" / L"Easy mode" / L"regulation.bin"));
        fs::remove_all(game / L"mods");
    }
    touch(from / L"other.bin", "some other program's binary file, long enough to get past the size checks of the reader........");
    // A shared merged file must not take the app's own folder name.
    const fs::path shared = dir / L"Merged regulation";
    fs::create_directories(shared);
    write_mod(shared / L"regulation.bin", { { 10, 7 } });
    for (const fs::path& input : { shared / L"regulation.bin", shared }) {
        const mgr::InstallPlan plan = mgr::plan_install(game, input);
        CHECK(plan.error.empty() && plan.name == "Merged regulation (2)");
        mgr::discard_install(plan);
    }
    const mgr::InstallPlan bad = mgr::plan_install(game, from / L"other.bin");
    CHECK(!bad.error.empty() && bad.copies.empty());
}

// The "Merged regulation" mod in a made-up game folder.
void test_merged_mod(const fs::path& dir)
{
    const fs::path game = dir / L"game";
    fs::create_directories(game / L"mods" / L"A");
    fs::create_directories(game / L"mods" / L"B");
    write_mod(game / L"regulation.bin", { { 10, 1 }, { 20, 2 } });
    write_mod(game / L"mods" / L"A" / L"regulation.bin", { { 10, 7 }, { 20, 2 } });
    write_mod(game / L"mods" / L"B" / L"regulation.bin", { { 10, 8 }, { 20, 9 } });
    const auto scan = [&] { return mgr::scan_mods(game, read_ini(game / L"mod_loader_config.ini"), mgr::SessionLog {}); };
    const auto named = [&](const std::vector<mgr::ModEntry>& mods, const char* name) {
        for (const auto& m : mods) {
            if (m.name == name) {
                return m;
            }
        }
        return mgr::ModEntry {};
    };
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::None && !mgr::read_merged_info(game));
    CHECK(!mgr::build_merged_mod(game, { mgr::merge_sources(scan())[0] }).error.empty()); // one mod is not enough
    CHECK(!fs::exists(game / L"mods" / mgr::k_merged_name));

    const MergeResult r = mgr::build_merged_mod(game, mgr::merge_sources(scan()));
    CHECK(r.error.empty() && r.clash_count == 1 && !fs::exists(game / L"emm_merge.tmp"));
    CHECK(mgr::activate_merged_mod(game));
    auto mods = scan();
    CHECK(mods.size() == 3 && mods[0].name == mgr::k_merged_name && mods[0].enabled);
    CHECK(mgr::merge_sources(mods).size() == 2); // never its own source
    CHECK(mgr::merged_state(game, mods) == mgr::MergedState::Current);
    CHECK((rows_of(game / L"mods" / mgr::k_merged_name / L"regulation.bin") == Rows { { 10, 7 }, { 20, 9 } }));
    const auto info = mgr::read_merged_info(game);
    CHECK(info && info->sources.size() == 2 && info->sources[0].first == "A" && info->sources[0].second == 1 && info->sources[1].second == 2 &&
        info->clash_count == 1 && info->clashes.size() == 1 && info->clashes[0].winner == "A" && info->clashes[0].row == 10);

    CHECK(mgr::set_enabled(game, named(scan(), mgr::k_merged_name), false));
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Off);
    CHECK(mgr::set_enabled(game, named(scan(), mgr::k_merged_name), true));
    CHECK(mgr::move_mod(game, named(scan(), "B"), -1)); // B above A: another order
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Stale);
    CHECK(mgr::move_mod(game, named(scan(), "B"), 1));
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Current);
    CHECK(mgr::set_enabled(game, named(scan(), "B"), false));
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Stale);
    CHECK(mgr::set_enabled(game, named(scan(), "B"), true));
    write_mod(game / L"mods" / L"B" / L"regulation.bin", { { 10, 8 }, { 20, 9 }, { 30, 3 } }); // the mod was updated
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Stale);

    // The record cannot be written: the merged mod stays as it was.
    const fs::path merged = game / L"mods" / mgr::k_merged_name;
    fs::create_directories(merged / L"merge_info.txt.new");
    CHECK(!mgr::build_merged_mod(game, mgr::merge_sources(scan())).error.empty());
    CHECK((rows_of(merged / L"regulation.bin") == Rows { { 10, 7 }, { 20, 9 } }));
    fs::remove(merged / L"merge_info.txt.new");

    // A merge that was cut off after the file, before its record: the next one repairs it.
    fs::rename(merged / L"merge_info.txt", merged / L"merge_info.txt.new");
    CHECK(mgr::build_merged_mod(game, mgr::merge_sources(scan())).error.empty());
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Current && !fs::exists(merged / L"merge_info.txt.new"));

    // The window offers mods that are off too, and its choice switches them.
    CHECK(mgr::set_enabled(game, named(scan(), "B"), false));
    CHECK(mgr::merge_candidates(scan()).size() == 2 && mgr::merge_sources(scan()).size() == 1);
    CHECK(mgr::apply_merge_choice(game, { "B" }));
    CHECK(!named(scan(), "A").enabled && named(scan(), "B").enabled);
    CHECK(mgr::apply_merge_choice(game, { "A", "B" }));
    CHECK(mgr::merge_sources(scan()).size() == 2);

    // A folder of that name that is someone's own mod is left alone.
    fs::remove(game / L"mods" / mgr::k_merged_name / L"merge_info.txt");
    CHECK(!mgr::build_merged_mod(game, mgr::merge_sources(scan())).error.empty());
    CHECK(fs::exists(game / L"mods" / mgr::k_merged_name / L"regulation.bin"));
}

} // namespace

void run_regulation_tests()
{
    const fs::path dir = fresh_dir(L"regulation");
    const Regulation made = make_regulation();
    CHECK(write_regulation(dir / L"a.bin", made).empty());
    CHECK(!fs::exists(dir / L"a.bin.new"));
    std::string error;
    const auto back = read_regulation(dir / L"a.bin", error);
    CHECK(back && error.empty());
    if (back) {
        CHECK(back->bnd == made.bnd && back->version == "11730034" && back->iv == made.iv);
        // Real files are tens of MB: whatever their size, blocks stay at 64 KiB (bigger ones crash the game).
        Regulation large = *back;
        large.bnd.resize(large.bnd.size() + 1000000);
        CHECK(write_regulation(dir / L"large.bin", large).empty());
        const auto big = read_regulation(dir / L"large.bin", error);
        CHECK(big && big->window_log == 16 && big->bnd == large.bnd);
        const auto files = mdl::read_bnd4(back->bnd);
        CHECK(files.size() == 2 && files[0].name == "A.param" && files[1].data.size() == 5000 && files[1].data[0] == 'b');
        // Writing what was read gives the same bytes again.
        CHECK(write_regulation(dir / L"b.bin", *back).empty());
        CHECK(fs::file_size(dir / L"a.bin") == fs::file_size(dir / L"b.bin"));
    }
    touch(dir / L"text.bin", "not a regulation file, only some text of a length that is long enough to get past the size checks..");
    CHECK(!read_regulation(dir / L"text.bin", error) && !error.empty());
    CHECK(!read_regulation(dir / L"missing.bin", error));
    fs::resize_file(dir / L"a.bin", fs::file_size(dir / L"a.bin") - 16); // cut off
    CHECK(!read_regulation(dir / L"a.bin", error));
    CHECK(!write_regulation(dir / L"c.bin", Regulation {}).empty() && !fs::exists(dir / L"c.bin"));
    test_merge(dir);
    test_merged_mod(dir);
    test_add_bin(dir);
}

void dump_regulation(const char* in, const char* out)
{
    std::string error;
    const auto reg = read_regulation(in, error);
    if (!reg) {
        printf("%s\n", error.c_str());
        return;
    }
    printf("version %s, %zu tables, %zu bytes unpacked, window 2^%d\n", reg->version.c_str(), mdl::read_bnd4(reg->bnd).size(), reg->bnd.size(), reg->window_log);
    error = write_regulation(out, *reg);
    const auto back = error.empty() ? read_regulation(out, error) : std::nullopt;
    printf("%s\n", back && back->bnd == reg->bnd ? "re-saved: unpacked content identical" : ("FAILED " + error).c_str());
}

void dump_merge(int count, char** files)
{
    std::vector<MergeMod> mods;
    for (int i = 2; i < count; ++i) {
        mods.push_back({ "mod" + std::to_string(i - 1), files[i] });
    }
    const MergeResult r = merge_regulations(files[0], mods, files[1]);
    if (!r.error.empty()) {
        printf("refused: %s\n", r.error.c_str());
        return;
    }
    for (size_t i = 0; i < mods.size(); ++i) {
        printf("%s: %zu changes\n", mods[i].name.c_str(), r.changes[i]);
    }
    printf("%zu clashes\n", r.clash_count);
    for (const MergeClash& c : r.clashes) {
        printf("  %s row %d %s: %s over %s\n", c.table.c_str(), c.row, c.field.empty() ? "(whole row)" : c.field.c_str(),
            c.winner.c_str(), c.loser.c_str());
    }
}
