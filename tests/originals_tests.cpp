// Mods made for another version of the game, and the store of the game's original data files that moving them needs.
#include "manager/core/coop_update.h"
#include "manager/core/merged_mod.h"
#include "manager/core/originals.h"
#include "manager/core/update_risk.h"
#include "check.h"

#include <bcrypt.h>

#include <cstring>

namespace {

using Row = std::pair<int32_t, mdl::Bytes>; // id, data
struct TableOf {
    std::string name, type;
    std::vector<Row> rows;
};

template <class T> void put(mdl::Bytes& b, size_t off, T v)
{
    if (b.size() < off + sizeof(v)) {
        b.resize(off + sizeof(v));
    }
    std::memcpy(b.data() + off, &v, sizeof(v));
}

mdl::Bytes make_table(const TableOf& t)
{
    const size_t size = t.rows[0].second.size(), data = 0x40 + t.rows.size() * 24, type_at = data + t.rows.size() * size;
    mdl::Bytes b(type_at);
    b.insert(b.end(), t.type.begin(), t.type.end());
    b.push_back(0);
    put(b, 0, (uint32_t)type_at);
    put(b, 0x0a, (uint16_t)t.rows.size());
    put(b, 0x10, (uint64_t)type_at);
    b[0x2d] = 0x85;
    b[0x2e] = 7;
    put(b, 0x30, (uint64_t)data);
    for (size_t i = 0; i < t.rows.size(); ++i) {
        put(b, 0x40 + i * 24, t.rows[i].first);
        put(b, 0x40 + i * 24 + 8, (uint64_t)(data + i * size));
        std::copy(t.rows[i].second.begin(), t.rows[i].second.end(), b.begin() + data + i * size);
    }
    return b;
}

Regulation make_reg(const std::vector<TableOf>& tables, const char* version)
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
    mdl::Bytes& b = r.bnd;
    b.assign(0x40 + tables.size() * 36, 0);
    std::memcpy(b.data(), "BND4", 4);
    b[0x0a] = 1;
    put(b, 0x0c, (int32_t)tables.size());
    std::memcpy(b.data() + 0x18, version, 8);
    put(b, 0x20, (int64_t)36);
    b[0x30] = 1;
    b[0x31] = 0x74;
    for (size_t i = 0; i < tables.size(); ++i) {
        const size_t e = 0x40 + i * 36, name = b.size();
        for (const char c : "N:\\x\\" + tables[i].name + ".param") {
            b.push_back((uint8_t)c);
            b.push_back(0);
        }
        b.resize((b.size() + 2 + 15) / 16 * 16);
        const mdl::Bytes data = make_table(tables[i]);
        put(b, e + 8, (int64_t)data.size());
        put(b, e + 16, (int64_t)data.size());
        put(b, e + 24, (uint32_t)b.size());
        put(b, e + 32, (uint32_t)name);
        b.insert(b.end(), data.begin(), data.end());
        b.resize((b.size() + 15) / 16 * 16);
    }
    return r;
}

void write_reg(const fs::path& file, const std::vector<TableOf>& tables, const char* version)
{
    fs::create_directories(file.parent_path());
    CHECK(write_regulation(file, make_reg(tables, version)).empty());
}

// As mods from before the DLC have it: zlib instead of zstd. Ours never writes one, so it is made here.
void write_old_style(const fs::path& file, const std::vector<TableOf>& tables, const char* version)
{
    constexpr uint8_t key[32] = { 0x99, 0xBF, 0xFC, 0x36, 0x6A, 0x6B, 0xC8, 0xC6, 0xF5, 0x82, 0x7D, 0x09, 0x36, 0x02, 0xD6, 0x76,
        0xC4, 0x28, 0x92, 0xA0, 0x1C, 0x20, 0x7F, 0xB0, 0x24, 0xD3, 0xAF, 0x4E, 0x49, 0x3F, 0xEF, 0x99 };
    const Regulation r = make_reg(tables, version);
    mdl::Bytes plain = r.dcx_header;
    std::memcpy(plain.data() + 0x28, "DFLT", 4);
    plain.push_back(0x78);
    plain.push_back(0x01);
    for (size_t at = 0; at < r.bnd.size();) { // stored blocks
        const size_t n = std::min<size_t>(r.bnd.size() - at, 0xffff);
        plain.push_back(at + n == r.bnd.size());
        put(plain, plain.size(), (uint16_t)n);
        put(plain, plain.size(), (uint16_t)~n);
        plain.insert(plain.end(), r.bnd.begin() + at, r.bnd.begin() + at + n);
        at += n;
    }
    const uint32_t raw = _byteswap_ulong((uint32_t)r.bnd.size()), packed = _byteswap_ulong((uint32_t)(plain.size() - 0x4c));
    std::memcpy(plain.data() + 0x1c, &raw, 4);
    std::memcpy(plain.data() + 0x20, &packed, 4);
    plain.resize((plain.size() + 15) / 16 * 16);
    mdl::Bytes out(16 + plain.size(), 7), iv(16, 7);
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE k = nullptr;
    ULONG done = 0;
    CHECK(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0
        && BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CBC, sizeof(BCRYPT_CHAIN_MODE_CBC), 0) >= 0
        && BCryptGenerateSymmetricKey(alg, &k, nullptr, 0, (PUCHAR)key, sizeof(key), 0) >= 0
        && BCryptEncrypt(k, plain.data(), (ULONG)plain.size(), nullptr, iv.data(), 16, out.data() + 16, (ULONG)plain.size(), &done, 0) >= 0);
    BCryptDestroyKey(k);
    BCryptCloseAlgorithmProvider(alg, 0);
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary).write((const char*)out.data(), out.size());
}

// A summoning pool, before and after 1.12.1 gave it a place on the map: 32 and 48 bytes.
Row old_pool(int32_t id, int32_t area, uint8_t mark) // mark: fills the padding, which tells rows apart
{
    mdl::Bytes b(32, mark);
    put(b, 0, (uint32_t)0);
    put(b, 4, area);
    return { id, b };
}
Row pool(int32_t id, int32_t area, int32_t sub)
{
    mdl::Bytes b(48);
    put(b, 4, area);
    put(b, 32, sub);
    return { id, b };
}
TableOf pools(std::vector<Row> rows) { return { "SignPuddleParam", "SIGN_PUDDLE_PARAM_ST", std::move(rows) }; }

// An ash of war: 1.07 made one number of two.
Row art(int32_t id, uint8_t shield_icon, uint16_t icon)
{
    mdl::Bytes b(32);
    b[24] = shield_icon;
    put(b, 26, icon);
    return { id, b };
}
TableOf arts(std::vector<Row> rows) { return { "SwordArtsParam", "SWORD_ARTS_PARAM_ST", std::move(rows) }; }

std::vector<Row> rows_in(const fs::path& file, const std::string& table)
{
    std::vector<Row> out;
    std::string error;
    const auto reg = read_regulation(file, error);
    for (const auto& f : reg ? mdl::read_bnd4(reg->bnd) : std::vector<mdl::BinderFile> {}) {
        if (f.name.find(table) == std::string::npos) {
            continue;
        }
        uint16_t n = 0;
        uint64_t end = 0;
        std::memcpy(&n, f.data.data() + 0x0a, 2);
        std::memcpy(&end, f.data.data() + 0x10, 8);
        for (size_t i = 0; i < n; ++i) {
            int32_t id = 0;
            uint64_t off = 0;
            std::memcpy(&id, f.data.data() + 0x40 + i * 24, 4);
            std::memcpy(&off, f.data.data() + 0x40 + i * 24 + 8, 8);
            const size_t size = (size_t)(end - 0x40 - n * 24) / n;
            out.push_back({ id, mdl::Bytes(f.data.begin() + off, f.data.begin() + off + size) });
        }
    }
    return out;
}

constexpr char k_now[] = "11730034", k_then[] = "11001000";

void test_versions(const fs::path& dir)
{
    CHECK(data_version_name("11730034") == "1.17.3" && data_version_name("11001000") == "1.10" && data_version_name("10210038") == "1.02.1");
    CHECK(data_version_name("1173003") == "?" && data_version_name("..\\..\\a.") == "?" && data_version_name("") == "?");
    const std::vector<Row> many(3000, pool(1, 2, 3)); // more than one block
    write_reg(dir / L"new.bin", { pools(many) }, k_now);
    write_old_style(dir / L"old.bin", { pools(many) }, k_then);
    CHECK(regulation_version(dir / L"new.bin") == k_now && regulation_version(dir / L"old.bin") == k_then);
    std::string error;
    const auto old = read_regulation(dir / L"old.bin", error);
    CHECK(old && old->version == k_then && rows_in(dir / L"old.bin", "SignPuddle").size() == 3000);
    touch(dir / L"text.bin", "not a regulation file, only some text of a length that is long enough to get past the size checks of the reader, twice over");
    CHECK(regulation_version(dir / L"text.bin").empty() && regulation_version(dir / L"none.bin").empty());
    CHECK(mgr::data_version(dir / L"new.bin") == k_now && mgr::data_version(dir / L"none.bin").empty());
    write_reg(dir / L"new.bin", { pools({ pool(1, 2, 3) }) }, "11800012"); // the answer is not kept for a changed file
    CHECK(mgr::data_version(dir / L"new.bin") == "11800012");
}

void test_moving(const fs::path& dir)
{
    const fs::path game = dir / L"game.bin", was = dir / L"was.bin", old = dir / L"old.mod", fresh = dir / L"fresh.mod", out = dir / L"out.bin";
    write_reg(game, { pools({ pool(10, 1, 100), pool(20, 2, 200), pool(30, 3, 300), pool(50, 5, 500) }) }, k_now);
    write_reg(was, { pools({ old_pool(10, 1, 0xA1), old_pool(20, 2, 0xA2), old_pool(30, 3, 0xA3), old_pool(40, 4, 0xA4) }) }, k_then);
    // Edits 10, adds 25 as a copy of 20, removes 30, edits 40 (which the game has dropped), adds 50 as a copy of 30 (the game has one now).
    write_old_style(old, { pools({ old_pool(10, 11, 0xA1), old_pool(20, 2, 0xA2), old_pool(25, 22, 0xA2), old_pool(40, 44, 0xA4), old_pool(50, 55, 0xA3) }) }, k_then);
    const FindOriginal find = [&](const std::string& version) { return version == k_then ? was : fs::path(); };

    MergeResult r = merge_regulations(game, { { "Old", old } }, out);
    CHECK(r.needs == k_then && r.error.find("Old") != std::string::npos && r.error.find("1.10") != std::string::npos && r.error.find("1.17.3") != std::string::npos && !fs::exists(out));
    r = merge_regulations(game, { { "Old", old } }, out, [&](const std::string&) { return game; }); // that is another version's
    CHECK(r.needs == k_then && !fs::exists(out));

    r = merge_regulations(game, { { "Old", old } }, out, find);
    CHECK(r.error.empty() && r.needs.empty() && r.moved_from == std::vector<std::string> { k_then });
    CHECK((rows_in(out, "SignPuddle") == std::vector<Row> { pool(10, 11, 100), pool(20, 2, 200), pool(25, 22, 200), pool(50, 55, 300) }));
    CHECK(regulation_version(out) == k_now); // it is the game's file with changes, never the old one
    CHECK(r.clash_count == 2 && r.lost == 1 && r.clashes.size() == 2);
    for (const MergeClash& c : r.clashes) {
        CHECK(c.row == 40 ? c.winner.empty() && c.loser == "Old" : c.row == 50 && c.winner == "Old" && c.loser.empty());
    }

    // Together with a mod made for the game as it is now.
    write_reg(fresh, { pools({ pool(10, 12, 100), pool(20, 2, 999), pool(30, 3, 300), pool(50, 5, 500) }) }, k_now);
    r = merge_regulations(game, { { "Fresh", fresh }, { "Old", old } }, out, find);
    CHECK(r.error.empty() && r.moved_from == std::vector<std::string>({ "", k_then }));
    CHECK((rows_in(out, "SignPuddle") == std::vector<Row> { pool(10, 12, 100), pool(20, 2, 999), pool(25, 22, 200), pool(50, 55, 300) }));
    r = merge_regulations(game, { { "Old", old }, { "Fresh", fresh } }, out, find);
    CHECK((rows_in(out, "SignPuddle") == std::vector<Row> { pool(10, 11, 100), pool(20, 2, 999), pool(25, 22, 200), pool(50, 55, 300) }));

    // The other way round: the player has not updated the game yet.
    r = merge_regulations(was, { { "Fresh", fresh } }, out, [&](const std::string&) { return game; });
    CHECK(r.error.empty() && r.lost == 1); // where the pool is on the map: the older game does not know that
    CHECK((rows_in(out, "SignPuddle") == std::vector<Row> { old_pool(10, 12, 0xA1), old_pool(20, 2, 0xA2), old_pool(30, 3, 0xA3), old_pool(40, 4, 0xA4) }));

    // A value the game has given up is told about, padding is not.
    write_reg(game, { arts({ art(1, 0, 5), art(2, 0, 6) }) }, k_now);
    write_reg(was, { arts({ art(1, 7, 5), art(2, 7, 6) }) }, "10601000");
    write_reg(old, { arts({ art(1, 9, 50), art(2, 7, 6) }) }, "10601000");
    r = merge_regulations(game, { { "Old", old } }, out, [&](const std::string&) { return was; });
    CHECK(r.error.empty() && (rows_in(out, "SwordArts") == std::vector<Row> { art(1, 0, 50), art(2, 0, 6) }));
    CHECK(r.lost == 1 && r.clashes.size() == 1 && r.clashes[0].field == "shieldIconType" && r.clashes[0].row == 1);

    // A table that is gone, and one that is new.
    write_reg(game, { pools({ pool(10, 1, 100) }) }, k_now);
    r = merge_regulations(game, { { "Old", old } }, out, [&](const std::string&) { return was; });
    CHECK(r.error.empty() && r.lost == 1 && r.clashes.size() == 1 && r.clashes[0].table == "SwordArtsParam" && rows_in(out, "SignPuddle").size() == 1);
}

// The combined mod with a single old mod in it, through a game update.
void test_old_mod(const fs::path& dir)
{
    const fs::path game = dir / L"game", store = dir / L"store", mod = game / L"mods" / L"Pools";
    const auto now = std::vector<TableOf> { pools({ pool(10, 1, 100), pool(20, 2, 200) }) };
    const auto then = std::vector<TableOf> { pools({ old_pool(10, 1, 0xA1), old_pool(20, 2, 0xA2) }) };
    write_reg(game / L"regulation.bin", now, k_now);
    write_reg(mod / L"regulation.bin", { pools({ old_pool(10, 9, 0xA1), old_pool(20, 2, 0xA2) }) }, k_then);
    const auto scan = [&] { return mgr::scan_mods(game, read_ini(game / L"mod_loader_config.ini"), mgr::SessionLog {}); };
    const fs::path merged = game / L"mods" / mgr::k_merged_name;
    CHECK(mgr::made_for_another(game, mod / L"regulation.bin") && !mgr::made_for_another(game, game / L"regulation.bin"));

    MergeResult r = mgr::build_merged_mod(game, mgr::merge_sources(scan()), store);
    CHECK(r.needs == k_then && !r.error.empty() && !fs::exists(merged));
    write_reg(store / L"11001000.bin", then, k_then);
    r = mgr::build_merged_mod(game, mgr::merge_sources(scan()), store);
    CHECK(r.error.empty() && mgr::activate_merged_mod(game) && mgr::merged_state(game, scan()) == mgr::MergedState::Current);
    CHECK((rows_in(merged / L"regulation.bin", "SignPuddle") == std::vector<Row> { pool(10, 9, 100), pool(20, 2, 200) }));
    CHECK((rows_in(mod / L"regulation.bin", "SignPuddle") == std::vector<Row> { old_pool(10, 9, 0xA1), old_pool(20, 2, 0xA2) })); // never touched
    auto info = mgr::read_merged_info(game);
    CHECK(info && info->sources.size() == 1 && info->moved.count("Pools") && info->moved["Pools"] == k_then && info->lost == 0);

    // The game is updated: the mod is carried over again before the next start, without anyone asking.
    write_reg(game / L"regulation.bin", { pools({ pool(10, 1, 101), pool(20, 2, 200), pool(30, 3, 300) }) }, "11800012");
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Stale);
    const auto risk = mgr::update_risk(game, scan(), "2.6.1.0", "2.7.0.0", store);
    CHECK(!risk); // nothing to ask: it will be carried over
    CHECK(mgr::prepare_merged_for_launch(game, store).what == mgr::LaunchMerge::Rebuilt);
    CHECK((rows_in(merged / L"regulation.bin", "SignPuddle") == std::vector<Row> { pool(10, 9, 101), pool(20, 2, 200), pool(30, 3, 300) }));

    // Without the original it cannot be: the outdated combined mod is switched off, and the question before the start says why.
    write_reg(game / L"regulation.bin", now, k_now);
    fs::remove_all(store);
    const auto asked = mgr::update_risk(game, scan(), "2.6.1.0", "2.7.0.0", store);
    CHECK(asked && asked->regulations.size() == 1 && asked->regulations[0].first == "Pools" && asked->regulations[0].second == k_then);
    const mgr::LaunchMerge done = mgr::prepare_merged_for_launch(game, store);
    CHECK(done.what == mgr::LaunchMerge::SwitchedOff && done.why.find("1.10") != std::string::npos);
}

void test_store(const fs::path& dir)
{
    const fs::path store = dir / L"originals", archive = dir / L"ER Regulation Archive", game = dir / L"game", depots = dir / L"depots";
    const auto one = [&](const char* version, int32_t area) {
        const fs::path f = archive / wide(data_version_name(version) + " (" + version + ")") / L"regulation.bin";
        write_reg(f, { pools({ pool(1, area, 0) }) }, version);
        return f;
    };
    const fs::path a = one("99010001", 1), b = one("99020001", 2), c = one("99030001", 3);
    for (const fs::path& f : { a, b }) {
        mgr::originals_test_known(regulation_version(f), fs::file_size(f), mgr::sha256_file(f));
    }
    touch(archive / L"readme.txt");
    CHECK(mgr::originals_in(archive).empty()); // two known ones vouch for nothing
    const fs::path d = one("99040001", 4);
    mgr::originals_test_known("99040001", fs::file_size(d), mgr::sha256_file(d));
    CHECK(mgr::originals_in(archive).size() == 4); // now the unknown one is taken too
    fs::create_directories(game / L"mods");
    mgr::InstallPlan plan = mgr::plan_install(game, archive);
    CHECK(plan.originals.size() == 4 && !plan.error.empty() && plan.options.empty() && plan.copies.empty());
    CHECK(!mgr::run_install(game, plan) && fs::is_empty(game / L"mods"));
    const fs::path zip = dir / L"archive.zip";
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring cmd = L"\"\"" + std::wstring(sys) + L"\\tar.exe\" -a -cf \"" + zip.native() + L"\" -C \"" + dir.native() + L"\" \"ER Regulation Archive\"\"";
    CHECK(_wsystem(cmd.c_str()) == 0);
    plan = mgr::plan_install(game, zip);
    CHECK(plan.originals.size() == 4 && fs::exists(plan.originals[0]));
    mgr::OriginalsAdded added = mgr::add_originals(store, plan.originals);
    CHECK(added.added == 4 && added.known == 0 && added.error.empty());
    mgr::discard_install(plan);
    CHECK(!fs::exists(plan.temp) && regulation_version(mgr::find_original(store, "99030001")) == "99030001");
    CHECK(mgr::find_original(store, "99990000").empty() && mgr::find_original(store, "..\\99010001").empty() && mgr::find_original({}, "99010001").empty());
    added = mgr::add_originals(store, zip);
    CHECK(added.added == 0 && added.known == 4 && added.error.empty());
    added = mgr::add_originals(dir / L"other", a); // one file on its own
    CHECK(added.added == 1 && added.error.empty());
    CHECK(!mgr::add_originals(store, archive / L"readme.txt").error.empty());

    // Anything else in it: a mod, with its options.
    touch(archive / L"parts" / L"am_m_1000.partsbnd.dcx");
    CHECK(mgr::originals_in(archive).empty());
    fs::remove_all(archive / L"parts");
    // An unknown one that does not say its version in the folder's name is somebody's mod.
    fs::rename(c.parent_path(), archive / L"Easy mode");
    CHECK(mgr::originals_in(archive).empty());

    // The game's own file: known and untouched, known but changed, and new to this app.
    const fs::path own = dir / L"own.bin", kept = dir / L"kept";
    fs::copy_file(a, own);
    CHECK(mgr::keep_original(kept, own, depots) == mgr::GameData::Original && regulation_version(mgr::find_original(kept, "99010001")) == "99010001");
    write_reg(own, { pools({ pool(1, 77, 0) }) }, "99020001");
    CHECK(mgr::keep_original(kept, own, depots) == mgr::GameData::Changed && mgr::find_original(kept, "99020001").empty());
    write_reg(own, { pools({ pool(1, 78, 0) }) }, "99050001");
    CHECK(mgr::keep_original(kept, own, depots) == mgr::GameData::Unknown && mgr::find_original(kept, "99050001").empty());
    write_reg(own, { pools({ pool(1, 79, 0) }) }, "99050001");
    std::ifstream in(own, std::ios::binary);
    const std::string data((std::istreambuf_iterator<char>(in)), {});
    std::string sha(20, '\0');
    CHECK(BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), (PUCHAR)sha.data(), 20) >= 0);
    fs::create_directories(depots);
    std::ofstream(depots / L"1245621_1.manifest", std::ios::binary) << "names and hashes " << sha << " more";
    CHECK(mgr::keep_original(kept, own, depots) == mgr::GameData::Original && !mgr::find_original(kept, "99050001").empty());
    CHECK(mgr::keep_original(kept, dir / L"none.bin", depots) == mgr::GameData::Unknown);
}

} // namespace

void run_originals_tests()
{
    const fs::path dir = fresh_dir(L"originals");
    test_versions(dir / L"versions");
    test_moving(dir / L"moving");
    test_old_mod(dir / L"mod");
    test_store(dir / L"store");
}
