// Merging msgbnd text files on made-up ones. `manager_tests texts <game folder> <out folder>` runs it on the real game,
// which is only read.
#include "manager/core/binder_edit.h"
#include "manager/core/dcx_write.h"
#include "manager/core/game_archive.h"
#include "manager/core/merged_mod.h"
#include "manager/core/text_merge.h"
#include "check.h"

#include <cstring>
#include <map>
#include <tuple>

namespace {

using Texts = std::map<int32_t, const char*>; // nullptr: the id is there without a text

template <class T> void put(mdl::Bytes& b, size_t off, T v) { std::memcpy(b.data() + off, &v, sizeof(v)); }

mdl::Bytes make_fmg(const Texts& texts) // one group per id: the reader must not count on the writer's grouping
{
    const size_t offsets = 0x28 + texts.size() * 16;
    mdl::Bytes b(offsets + texts.size() * 8);
    b[2] = 2;
    b[8] = 1;
    put(b, 0x0c, (int32_t)texts.size());
    put(b, 0x10, (int32_t)texts.size());
    put(b, 0x14, (int32_t)0xff);
    put(b, 0x18, (int64_t)offsets);
    int32_t i = 0;
    for (const auto& [id, text] : texts) {
        put(b, 0x28 + i * 16, i);
        put(b, 0x28 + i * 16 + 4, id);
        put(b, 0x28 + i * 16 + 8, id);
        if (text) {
            put(b, offsets + i * 8, (int64_t)b.size());
            for (const char* c = text;; ++c) {
                b.push_back((uint8_t)*c);
                b.push_back(0);
                if (!*c) {
                    break;
                }
            }
        }
        ++i;
    }
    put(b, 4, (int32_t)b.size());
    return b;
}

mdl::Bytes make_msgbnd(const std::vector<std::pair<int32_t, Texts>>& tables)
{
    mdl::Bytes b(0x40 + tables.size() * 36);
    std::memcpy(b.data(), "BND4", 4);
    b[0x0a] = 1;
    put(b, 0x0c, (int32_t)tables.size());
    put(b, 0x20, (int64_t)36);
    b[0x30] = 1;
    b[0x31] = 0x74;
    for (size_t i = 0; i < tables.size(); ++i) {
        put(b, 0x40 + i * 36 + 28, tables[i].first);
        put(b, 0x40 + i * 36 + 32, (uint32_t)b.size());
        for (const char c : "N:\\msg\\T" + std::to_string(tables[i].first) + ".fmg") {
            b.push_back((uint8_t)c);
            b.push_back(0);
        }
        b.resize(b.size() + 2);
    }
    for (size_t i = 0; i < tables.size(); ++i) {
        const mdl::Bytes t = make_fmg(tables[i].second);
        b.resize((b.size() + 15) / 16 * 16);
        put(b, 0x40 + i * 36 + 8, (int64_t)t.size());
        put(b, 0x40 + i * 36 + 16, (int64_t)t.size());
        put(b, 0x40 + i * 36 + 24, (uint32_t)b.size());
        b.insert(b.end(), t.begin(), t.end());
    }
    mdl::Bytes header(0x4c);
    std::memcpy(header.data(), "DCX\0", 4);
    std::memcpy(header.data() + 0x18, "DCS\0", 4);
    std::memcpy(header.data() + 0x28, "ZSTD", 4);
    return mdl::dcx_compress(header, b, {}).value_or(mdl::Bytes {});
}

void write_bytes(const fs::path& file, const mdl::Bytes& data)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary).write((const char*)data.data(), data.size());
}

mdl::Bytes read_bytes(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return mdl::Bytes((std::istreambuf_iterator<char>(in)), {});
}

// table id -> text id -> text ("<none>" for an id without one)
std::map<int32_t, std::map<int32_t, std::string>> texts_of(const mdl::Bytes& dcx, const fs::path& oodle = {})
{
    std::map<int32_t, std::map<int32_t, std::string>> out;
    const auto bnd = mdl::dcx_decompress(dcx, oodle);
    if (!bnd) {
        return out;
    }
    for (const auto& e : mdl::binder_entries(*bnd)) {
        const uint8_t* d = bnd->data() + e.offset;
        const auto at = [&](size_t off, auto v) { std::memcpy(&v, d + off, sizeof(v)); return v; };
        const int64_t offsets = at(0x18, int64_t {});
        for (int32_t g = 0; g < at(0x0c, int32_t {}); ++g) {
            const int32_t index = at(0x28 + g * 16, int32_t {}), first = at(0x2c + g * 16, int32_t {}), last = at(0x30 + g * 16, int32_t {});
            for (int32_t i = 0; i <= last - first; ++i) {
                int64_t p = at((size_t)offsets + (index + i) * 8, int64_t {});
                std::wstring text;
                for (; p; p += 2) {
                    const wchar_t c = at((size_t)p, wchar_t {});
                    if (!c) {
                        break;
                    }
                    text += c;
                }
                out[e.id][first + i] = p ? u8(text) : "<none>";
            }
        }
    }
    return out;
}

void test_merge_texts(const fs::path& dir)
{
    const mdl::Bytes game = make_msgbnd({ { 11, { { 1, "Sword" }, { 2, "Axe" }, { 3, nullptr }, { 9, "Bow" } } }, { 12, { { 5, "Hat" } } } });
    const fs::path a = dir / L"a.msgbnd.dcx", b = dir / L"b.msgbnd.dcx";
    // A renames 1 and adds 100; it was made before 9 existed. B renames 1 and 2, fills 3, changes the other table.
    write_bytes(a, make_msgbnd({ { 11, { { 1, "Blade A" }, { 2, "Axe" }, { 3, nullptr }, { 100, "New A" } } }, { 12, { { 5, "Hat" } } } }));
    write_bytes(b, make_msgbnd({ { 11, { { 1, "Blade B" }, { 2, "Hatchet" }, { 3, "Filled" }, { 9, nullptr } } }, { 12, { { 5, "Cap" } } } }));
    const auto merge = [&](const fs::path& first, const fs::path& second, MergeResult& r, std::string& error) {
        r.changes.assign(2, 0);
        return merge_texts(game, { { 0, first }, { 1, second } }, { "First", "Second" }, "engus", {}, r, error);
    };
    MergeResult r;
    std::string error;
    const auto ab = merge(a, b, r, error);
    CHECK(ab && error.empty());
    if (ab) {
        auto t = texts_of(*ab);
        CHECK((t[11] == std::map<int32_t, std::string> { { 1, "Blade A" }, { 2, "Hatchet" }, { 3, "Filled" }, { 9, "Bow" }, { 100, "New A" } }));
        CHECK(t[12][5] == "Cap");
    }
    CHECK(r.changes == (std::vector<size_t> { 2, 4 }) && r.clash_count == 1 && r.clashes.size() == 1);
    if (r.clashes.size() == 1) {
        CHECK(r.clashes[0].table == "T11 (engus)" && r.clashes[0].row == 1 && r.clashes[0].winner == "First" && r.clashes[0].loser == "Second");
    }
    r = {};
    const auto ba = merge(b, a, r, error);
    CHECK(ba && texts_of(*ba)[11][1] == "Blade B" && texts_of(*ba)[11][100] == "New A");

    // Copies of the game's file change nothing: the binder comes out byte for byte.
    write_bytes(a, game);
    r = {};
    const auto same = merge(a, a, r, error);
    CHECK(same && mdl::dcx_decompress(*same, {}) == mdl::dcx_decompress(game, {}) && r.clash_count == 0);

    // Refused with the mod's name and nothing counted: a table the game lacks, a damaged file, a missing one.
    write_bytes(a, make_msgbnd({ { 77, { { 1, "?" } } } }));
    r = {};
    CHECK(!merge(a, b, r, error) && error.find("First") != std::string::npos && r.clash_count == 0 && r.changes[1] == 0);
    mdl::Bytes cut = read_bytes(b);
    cut.resize(cut.size() / 2);
    write_bytes(a, cut);
    CHECK(!merge(a, b, r, error) && !merge(dir / L"none", b, r, error));
    // Every single damaged byte of an unpacked file is either read or refused, never a crash.
    mdl::Bytes plain = *mdl::dcx_decompress(read_bytes(b), {});
    const mdl::Bytes header(game.begin(), game.begin() + 0x4c);
    for (size_t i = 0; i < plain.size(); ++i) {
        const uint8_t was = plain[i];
        for (const uint8_t v : { (uint8_t)0xff, (uint8_t)0x7f, (uint8_t)0 }) {
            plain[i] = v;
            write_bytes(a, *mdl::dcx_compress(header, plain, {}));
            r = {};
            merge(a, b, r, error);
        }
        plain[i] = was;
    }
}

// The merged mod with texts, in a made-up game folder.
void test_merged_mod_texts(const fs::path& dir)
{
    const fs::path game = dir / L"game", mods = game / L"mods", item = L"msg\\engus\\item.msgbnd.dcx", menu = L"msg\\engus\\menu.msgbnd.dcx";
    const mdl::Bytes vanilla = make_msgbnd({ { 11, { { 1, "Sword" }, { 2, "Axe" } } } });
    write_bytes(mods / L"A" / item, make_msgbnd({ { 11, { { 1, "Sword A" }, { 2, "Axe" } } } }));
    write_bytes(mods / L"B" / item, make_msgbnd({ { 11, { { 1, "Sword" }, { 2, "Axe B" } } } }));
    write_bytes(mods / L"B" / menu, vanilla);
    touch(mods / L"C" / L"parts" / L"x.partsbnd.dcx");
    std::vector<std::string> asked;
    const mgr::GameFileReader reader = [&](const std::string& path, std::string&) -> std::optional<mdl::Bytes> {
        asked.push_back(path);
        return vanilla;
    };
    const auto scan = [&] { return mgr::scan_mods(game, read_ini(game / L"mod_loader_config.ini"), mgr::SessionLog {}); };
    CHECK(mgr::merge_sources(scan()).size() == 2); // C has nothing to merge
    MergeResult r = mgr::build_merged_mod(game, mgr::merge_sources(scan()), {}, reader);
    CHECK(r.error.empty() && r.file_error.empty() && r.text_files == 1 && !fs::exists(game / L"emm_merge.tmp"));
    CHECK(asked == std::vector<std::string> { "/msg/engus/item.msgbnd.dcx" }); // the menu file is only B's
    const fs::path merged = mods / mgr::k_merged_name;
    CHECK(!fs::exists(merged / L"regulation.bin") && !fs::exists(merged / menu));
    CHECK((texts_of(read_bytes(merged / item))[11] == std::map<int32_t, std::string> { { 1, "Sword A" }, { 2, "Axe B" } }));
    CHECK(mgr::activate_merged_mod(game));
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Current);
    CHECK(mgr::read_merged_info(game) && mgr::read_merged_info(game)->text_files == 1);

    write_bytes(mods / L"A" / item, make_msgbnd({ { 11, { { 1, "Sword A, updated" }, { 2, "Axe" } } } }));
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Stale);
    // A failure keeps the old merged texts.
    const mdl::Bytes before = read_bytes(merged / item);
    const mgr::GameFileReader broken = [](const std::string&, std::string& error) -> std::optional<mdl::Bytes> {
        error = "no data";
        return std::nullopt;
    };
    r = mgr::build_merged_mod(game, mgr::merge_sources(scan()), {}, broken);
    CHECK(r.error.find("no data") != std::string::npos && read_bytes(merged / item) == before && !fs::exists(game / L"emm_merge.tmp"));
    r = mgr::build_merged_mod(game, mgr::merge_sources(scan()), {}, reader);
    CHECK(r.error.empty() && mgr::merged_state(game, scan()) == mgr::MergedState::Current);
    CHECK(texts_of(read_bytes(merged / item))[11][1] == "Sword A, updated");
    // The game was updated.
    touch(game / L"Data0.bhd", "new");
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Stale);
    // Nothing in common any more: said so, not an empty mod.
    fs::remove(mods / L"A" / item);
    write_bytes(mods / L"A" / L"msg\\fraFR\\item.msgbnd.dcx", vanilla);
    r = mgr::build_merged_mod(game, mgr::merge_sources(scan()), {}, reader);
    CHECK(!r.error.empty() && fs::exists(merged / item));
}

void test_archive_refuses(const fs::path& dir)
{
    std::string error;
    CHECK(!GameArchive(dir / L"nothing").read("/msg/engus/item.msgbnd.dcx", error) && !error.empty());
    const fs::path game = dir / L"fake";
    touch(game / L"eldenring.exe", "-----BEGIN RSA PUBLIC KEY-----\nMIIBCw==\n-----END RSA PUBLIC KEY-----");
    touch(game / L"Data0.bhd", "not an index");
    error.clear();
    CHECK(!GameArchive(game).read("/msg/engus/item.msgbnd.dcx", error) && !error.empty());
}

} // namespace

void run_text_merge_tests()
{
    const fs::path dir = fresh_dir(L"text_merge");
    test_merge_texts(dir);
    test_merged_mod_texts(dir);
    test_archive_refuses(dir);
}

// Reads the real English texts, writes them to out, packs them again and merges two edits of the item names.
void dump_texts(const fs::path& game, const fs::path& out)
{
    const fs::path oodle = game / L"oo2core_6_win64.dll";
    GameArchive archive(game);
    for (const char* name : { "item", "item_dlc02", "menu", "menu_dlc02" }) {
        std::string error;
        const auto start = GetTickCount64();
        const auto raw = archive.read("/msg/engus/" + std::string(name) + ".msgbnd.dcx", error);
        if (!raw) {
            printf("%s: %s\n", name, error.c_str());
            continue;
        }
        write_bytes(out / (std::string(name) + ".msgbnd.dcx"), *raw);
        const auto bnd = mdl::dcx_decompress(*raw, oodle);
        const auto packed = bnd ? mdl::dcx_compress(*raw, *bnd, oodle) : std::nullopt;
        const auto entries = bnd ? mdl::binder_entries(*bnd) : std::vector<mdl::BinderEntry> {};
        const bool rebuilt = bnd && mdl::binder_rebuildable(*bnd, entries) && mdl::rebuild_binder(*bnd, entries, {}) == *bnd;
        printf("%s: %zu bytes, %zu tables, rebuilt %s, repacked %s (%zu), unpacks %s, %llu ms\n", name, raw->size(), entries.size(),
            rebuilt ? "identical" : "DIFFERENT", packed == raw ? "identical" : "different", packed ? packed->size() : 0,
            packed && mdl::dcx_decompress(*packed, oodle) == bnd ? "the same" : "DIFFERENT", GetTickCount64() - start);
        // Two mods of it, each with its own names (same length, so they can be written in place).
        for (const auto& [mod, from, to] : { std::tuple { L"Mod A", std::u16string(u"Uchigatana"), std::u16string(u"Alphablade") },
                 std::tuple { L"Mod B", std::u16string(u"Greatsword"), std::u16string(u"Betablades") }, std::tuple { L"Mod B", std::u16string(u"Uchigatana"), std::u16string(u"Betakatana") } }) {
            const fs::path file = out / mod / L"msg\\engus" / (std::string(name) + ".msgbnd.dcx");
            auto edited = fs::exists(file) ? mdl::dcx_decompress(read_bytes(file), oodle) : bnd;
            const std::string_view needle((const char*)from.data(), from.size() * 2);
            for (size_t at = 0; edited && (at = std::string_view((const char*)edited->data(), edited->size()).find(needle, at)) != std::string_view::npos; ++at) {
                std::memcpy(edited->data() + at, to.data(), needle.size());
            }
            if (edited && edited != bnd) {
                write_bytes(file, *mdl::dcx_compress(*raw, *edited, oodle));
            }
        }
    }
}

// Every text of a packed file that is not as in the game: "table id: text".
void dump_text_changes(const fs::path& game, const fs::path& file)
{
    std::string error;
    const fs::path oodle = game / L"oo2core_6_win64.dll";
    const auto raw = GameArchive(game).read("/msg/engus/" + u8(file.filename().native()), error);
    if (!raw) {
        printf("%s\n", error.c_str());
        return;
    }
    const auto was = texts_of(*raw, oodle), now = texts_of(read_bytes(file), oodle);
    size_t total = 0, changed = 0;
    for (const auto& [table, texts] : now) {
        for (const auto& [id, text] : texts) {
            const auto t = was.find(table);
            const bool same = t != was.end() && t->second.count(id) && t->second.at(id) == text;
            ++total;
            if (!same && ++changed <= 400) {
                printf("%d %d: %.60s\n", table, id, text.c_str());
            }
        }
    }
    printf("%zu tables, %zu texts, %zu changed\n", now.size(), total, changed);
}
