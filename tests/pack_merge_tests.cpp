// Merging containers of many small files (animations, menu pictures, effects) on made-up ones.
#include "manager/core/binder_edit.h"
#include "manager/core/dcx_write.h"
#include "manager/core/merged_mod.h"
#include "manager/core/pack_merge.h"
#include "manager/core/tae_merge.h"
#include "check.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>

namespace {

struct Item {
    int32_t id;
    std::string name, data;
};
using Items = std::vector<Item>;
using Shown = std::map<std::string, std::string>; // name -> contents

template <class T> void add(mdl::Bytes& b, T v)
{
    const auto* p = (const uint8_t*)&v;
    b.insert(b.end(), p, p + sizeof(v));
}

template <class T> void put(mdl::Bytes& b, size_t off, T v) { std::memcpy(b.data() + off, &v, sizeof(v)); }

void add_name(mdl::Bytes& b, const std::string& name)
{
    for (const char c : name) {
        add(b, (uint16_t)(uint8_t)c);
    }
    add(b, (uint16_t)0);
}

mdl::Bytes pack(const mdl::Bytes& data)
{
    mdl::Bytes header(0x4c);
    std::memcpy(header.data(), "DCX\0", 4);
    std::memcpy(header.data() + 0x18, "DCS\0", 4);
    std::memcpy(header.data() + 0x28, "ZSTD", 4);
    return mdl::dcx_compress(header, data, {}).value_or(mdl::Bytes {});
}

// A binder the way the game's are: up to 13 files, whose names all hash into two groups.
mdl::Bytes binder(const Items& items)
{
    mdl::Bytes b(0x40 + items.size() * 36);
    std::memcpy(b.data(), "BND4", 4);
    b[0x0a] = 1;
    put(b, 0x0c, (int32_t)items.size());
    put(b, 0x10, (int64_t)0x40);
    std::memcpy(b.data() + 0x18, "07D7R6", 6);
    put(b, 0x20, (int64_t)36);
    b[0x30] = 1;
    b[0x31] = 0x74;
    b[0x32] = 4;
    std::vector<std::pair<uint32_t, int32_t>> groups[2];
    for (size_t i = 0; i < items.size(); ++i) {
        put(b, 0x40 + i * 36 + 32, (uint32_t)b.size());
        add_name(b, items[i].name);
        uint32_t h = '/';
        for (const char c : items[i].name) {
            h = h * 37 + (uint8_t)(c == '\\' ? '/' : tolower(c));
        }
        groups[h % 2].push_back({ h, (int32_t)i });
    }
    b.resize((b.size() + 7) / 8 * 8);
    put(b, 0x38, (int64_t)b.size());
    add(b, (int64_t)(b.size() + 32));
    add(b, (uint32_t)2);
    add(b, (uint32_t)0x00080810);
    for (int g = 0; g < 2; ++g) {
        std::sort(groups[g].begin(), groups[g].end());
        add(b, (int32_t)groups[g].size());
        add(b, (int32_t)(g ? groups[0].size() : 0));
    }
    for (const auto& group : groups) {
        for (const auto& [h, i] : group) {
            add(b, h);
            add(b, i);
        }
    }
    put(b, 0x28, (int64_t)b.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const size_t p = 0x40 + i * 36;
        if (!items[i].data.empty()) {
            b.resize((b.size() + 15) / 16 * 16);
        }
        b[p] = 0x40;
        put(b, p + 4, (int32_t)-1);
        put(b, p + 8, (int64_t)items[i].data.size());
        put(b, p + 16, (int64_t)items[i].data.size());
        put(b, p + 24, (uint32_t)b.size());
        put(b, p + 28, items[i].id);
        b.insert(b.end(), items[i].data.begin(), items[i].data.end());
    }
    return b;
}

// A texture pack; an item's id is its format.
mdl::Bytes textures(const Items& items)
{
    mdl::Bytes b(16 + items.size() * 20);
    std::memcpy(b.data(), "TPF\0", 4);
    put(b, 8, (int32_t)items.size());
    b[13] = 3;
    b[14] = 1;
    for (size_t i = 0; i < items.size(); ++i) {
        put(b, 16 + i * 20 + 12, (uint32_t)b.size());
        add_name(b, items[i].name);
    }
    const size_t start = b.size();
    for (size_t i = 0; i < items.size(); ++i) {
        put(b, 16 + i * 20, (uint32_t)b.size());
        put(b, 16 + i * 20 + 4, (int32_t)items[i].data.size());
        b[16 + i * 20 + 8] = (uint8_t)items[i].id;
        b.insert(b.end(), items[i].data.begin(), items[i].data.end());
    }
    put(b, 4, (int32_t)(b.size() - start));
    return b;
}

std::string text(mdl::View v) { return std::string(v.begin(), v.end()); }

// Read back with the viewer's readers, not with the code under test. "name#id" for a binder.
Shown contents(const mdl::Bytes& dcx)
{
    Shown out;
    const auto data = mdl::dcx_decompress(dcx, {});
    if (!data) {
        return out;
    }
    const auto entries = mdl::binder_entries(*data);
    const auto files = mdl::read_bnd4(*data);
    for (size_t i = 0; i < files.size(); ++i) {
        out[files[i].name + "#" + std::to_string(entries[i].id)] = text(files[i].data);
    }
    for (const auto& t : mdl::read_tpf(*data)) {
        out[t.name] = text(t.dds);
    }
    return out;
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

const Items k_moves { { 5, "N:\\GR\\chr\\c0000\\tae\\a01.tae", "one" }, { 7, "N:\\GR\\chr\\c0000\\tae\\a02.tae", "two" }, { 9, "N:\\GR\\chr\\c0000\\hkx\\a02.hkx", "" } };

void test_containers()
{
    // Written again: the same bytes. The two builders above are written from the format, not from the code.
    for (const mdl::Bytes& data : { binder(k_moves), textures({ { 1, "SB_A", "odd" }, { 102, "SB_B", "picture" } }), binder({}) }) {
        auto p = mdl::open_pack(data);
        CHECK(p && mdl::same_layout(*p, data) && mdl::write_pack(*p) == data);
    }
    // One byte more than the file says: not a layout to write again.
    mdl::Bytes longer = binder(k_moves);
    longer.push_back(0);
    CHECK(mdl::open_pack(longer) && !mdl::same_layout(*mdl::open_pack(longer), longer));
    // Every single damaged byte is either read or refused, never a crash.
    for (mdl::Bytes data : { binder(k_moves), textures({ { 1, "SB_A", "odd" } }) }) {
        for (size_t i = 0; i < data.size(); ++i) {
            const uint8_t was = data[i];
            for (const uint8_t v : { (uint8_t)0xff, (uint8_t)0x7f, (uint8_t)0 }) {
                data[i] = v;
                if (const auto p = mdl::open_pack(data)) {
                    mdl::write_pack(*p);
                }
            }
            data[i] = was;
        }
    }
    CHECK(!mdl::open_pack({}) && !mdl::open_pack(mdl::Bytes(200, 'x')));
}

void test_merge(const fs::path& dir)
{
    const fs::path a = dir / L"a", b = dir / L"b";
    // A changes a01 and adds a file; it was made before a02.hkx existed.
    write_bytes(a, pack(binder({ { 5, "N:\\GR\\chr\\c0000\\tae\\a01.tae", "one A" }, { 7, "N:\\GR\\chr\\c0000\\tae\\a02.tae", "two" }, { 8, "N:\\GR\\chr\\c0000\\tae\\a03.tae", "new A" } })));
    // B was packed from another folder, in another order; it changes a01 too, fills a02.hkx, and its new file has A's number.
    write_bytes(b, pack(binder({ { 9, "mod\\chr\\c0000\\hkx\\A02.hkx", "moves B" }, { 5, "mod\\chr\\c0000\\tae\\a01.tae", "one B" }, { 7, "mod\\chr\\c0000\\tae\\a02.tae", "two" },
        { 8, "N:\\GR\\chr\\c0000\\tae\\a04.tae", "new B" } })));
    const auto merge = [&](std::vector<PackSource> sources, MergeResult& r, std::string& error) {
        r = {};
        r.changes.assign(2, 0);
        error.clear();
        return merge_packs({ { "c0000.anibnd", pack(binder(k_moves)) } }, sources, { "First", "Second" }, {}, r, error);
    };
    MergeResult r;
    std::string error;
    auto out = merge({ { 0, { a } }, { 1, { b } } }, r, error);
    CHECK(out && out->size() == 1 && error.empty());
    if (out) {
        CHECK((contents((*out)[0]) == Shown { { "N:\\GR\\chr\\c0000\\tae\\a01.tae#5", "one A" }, { "N:\\GR\\chr\\c0000\\tae\\a02.tae#7", "two" }, { "N:\\GR\\chr\\c0000\\hkx\\a02.hkx#9", "moves B" },
            { "N:\\GR\\chr\\c0000\\tae\\a03.tae#8", "new A" }, { "N:\\GR\\chr\\c0000\\tae\\a04.tae#10", "new B" } })); // 8 and 9 are taken
        const auto data = mdl::dcx_decompress((*out)[0], {});
        CHECK(data && mdl::same_layout(*mdl::open_pack(*data), *data)); // new names are in the table, files in the order of their numbers
        const auto files = mdl::open_pack(*data)->files;
        CHECK(std::is_sorted(files.begin(), files.end(), [](const auto& x, const auto& y) { return x.id < y.id; }));
    }
    CHECK((r.changes == std::vector<size_t> { 2, 3 }) && r.clash_count == 1 && r.clashes.size() == 1);
    if (r.clashes.size() == 1) {
        CHECK(r.clashes[0].table == "c0000.anibnd" && r.clashes[0].row == k_no_row && r.clashes[0].field == "a01.tae" && r.clashes[0].winner == "First" && r.clashes[0].loser == "Second");
    }
    // The order decides; the same change in both is no clash.
    out = merge({ { 1, { b } }, { 0, { a } } }, r, error);
    CHECK(out && contents((*out)[0]).at("N:\\GR\\chr\\c0000\\tae\\a01.tae#5") == "one B");
    out = merge({ { 0, { a } }, { 1, { a } } }, r, error);
    CHECK(out && r.clash_count == 0 && (r.changes == std::vector<size_t> { 2, 2 }));
    // A copy of the game's file changes nothing.
    write_bytes(b, pack(binder(k_moves)));
    out = merge({ { 0, { b } }, { 1, { b } } }, r, error);
    CHECK(out && mdl::dcx_decompress((*out)[0], {}) == binder(k_moves) && (r.changes == std::vector<size_t> { 0, 0 }));
    // A damaged or missing file: refused with the mod's name, nothing counted.
    mdl::Bytes cut = read_bytes(a);
    cut.resize(cut.size() / 2);
    write_bytes(b, cut);
    CHECK(!merge({ { 0, { a } }, { 1, { b } } }, r, error) && error.find("Second") != std::string::npos && r.changes[0] == 0);
    CHECK(!merge({ { 0, { dir / L"none" } }, { 1, { a } } }, r, error) && error.find("First") != std::string::npos);
}

struct Event {
    float from, to;
    int64_t kind;
    std::string what;
};
struct Move {
    int64_t id;
    std::string file; // "": it uses another move's
    std::vector<Event> events;
};
using Moves = std::vector<Move>; // ids ascending

// A table of moves the way the game's are, one block per move. gap: what tools other than the game's leave between two events.
mdl::Bytes table(const Moves& moves, size_t gap = 16)
{
    mdl::Bytes b(0xb0);
    const auto align = [&](size_t to = 16) { b.resize((b.size() + to - 1) / to * to); };
    std::memcpy(b.data(), "TAE \0\0\0\xff\x0d\0\1\0", 12);
    put(b, 0x54, (int32_t)moves.size());
    put(b, 0x58, (int64_t)b.size());
    b.resize(b.size() + moves.size() * 16);
    put(b, 0x60, (int64_t)b.size());
    size_t runs = 0;
    for (size_t i = 0; i < moves.size(); ++i) {
        runs += !i || moves[i].id != moves[i - 1].id + 1;
    }
    add(b, (int64_t)runs);
    add(b, (int64_t)(b.size() + 8));
    for (size_t i = 0, last = 0; i < moves.size(); i = last + 1) {
        for (last = i; last + 1 < moves.size() && moves[last + 1].id == moves[last].id + 1; ++last) { }
        add(b, (int32_t)moves[i].id);
        add(b, (int32_t)moves[last].id);
        add(b, (int64_t)(0xb0 + i * 16));
    }
    const size_t heads = b.size();
    put(b, 0x70, (int64_t)moves.size());
    put(b, 0x78, (int64_t)heads);
    b.resize(heads + moves.size() * 48);
    for (size_t i = 0; i < moves.size(); ++i) {
        const Move& m = moves[i];
        put(b, 0xb0 + i * 16, m.id);
        put(b, 0xb0 + i * 16 + 8, (int64_t)(heads + i * 48));
        const size_t head = heads + i * 48, file = b.size();
        for (const int64_t v : { (int64_t)m.file.empty(), (int64_t)(file + 16), (int64_t)(file + 48), (int64_t)7, (int64_t)0, (int64_t)0 }) {
            add(b, v);
        }
        if (!m.file.empty()) {
            add_name(b, m.file);
            align();
        }
        put(b, head + 24, (int64_t)file);
        if (m.events.empty()) {
            continue;
        }
        std::set<float> times;
        for (const Event& e : m.events) {
            times.insert({ e.from, e.to });
        }
        const size_t time = b.size();
        for (const float t : times) {
            add(b, t);
        }
        align();
        const size_t events = b.size();
        b.resize(events + m.events.size() * 24);
        align();
        for (size_t k = 0; k < m.events.size(); ++k) {
            const Event& e = m.events[k];
            put(b, events + k * 24, (int64_t)(time + 4 * std::distance(times.begin(), times.find(e.from))));
            put(b, events + k * 24 + 8, (int64_t)(time + 4 * std::distance(times.begin(), times.find(e.to))));
            put(b, events + k * 24 + 16, (int64_t)b.size());
            add(b, e.kind);
            add(b, (int64_t)(b.size() + 8));
            b.insert(b.end(), e.what.begin(), e.what.end());
            align(gap);
        }
        const size_t group = b.size(); // one with all events
        add(b, (int64_t)m.events.size());
        add(b, (int64_t)(group + 48));
        add(b, (int64_t)(group + 32));
        add(b, (int64_t)0);
        add(b, (int64_t)128);
        add(b, (int64_t)0);
        for (size_t k = 0; k < m.events.size(); ++k) {
            add(b, (int32_t)(events + k * 24));
        }
        align();
        put(b, head, (int64_t)events);
        put(b, head + 8, (int64_t)group);
        put(b, head + 16, (int64_t)time);
        put(b, head + 32, (int32_t)m.events.size());
        put(b, head + 36, (int32_t)1);
        put(b, head + 40, (int32_t)times.size());
    }
    put(b, 0x0c, (int32_t)b.size());
    return b;
}

const Move k_walk { 0, "a000_000000.hkt", { { 0, 1.5f, 1, "step" } } }, k_run { 1, "a000_000001.hkt", { { 0, 1, 1, "step" }, { 0.5f, 1, 128, "sound" } } }, k_dodge { 27000, "a000_027000.hkt", { { 0, 0.4f, 0, "safe" } } },
    k_guard { 27001, "", {} }, k_wait { 27002, "a000_027002.hkt", {} };
const Moves k_table { k_walk, k_run, k_dodge, k_guard, k_wait };

Move with(Move m, float to, const std::string& what)
{
    m.events.push_back({ 0.25f, to, 603, what });
    return m;
}

void test_moves(const fs::path& dir)
{
    const mdl::Bytes game = table(k_table);
    CHECK(is_tae(game) && rewrite_tae(game) == game && !is_tae(mdl::Bytes(300, 'x')) && !is_tae({}));
    // A: another dodge, its own guard and a new move. B, written with other gaps, made before the last move existed: another walk, dodge and guard, the
    // same new move, and two more, one of them before all others.
    const Move dodge_a = with(k_dodge, 0.7f, "roll"), dodge_b = with(k_dodge, 0.9f, "roll"), guard { 27001, "a000_027001.hkt", { { 0, 1, 5, "" } } }, walk_b = with(k_walk, 3, "fast");
    const Move new_ab { 30000, "a000_030000.hkt", { { 0, 2, 1, "new" } } }, new_b { 27003, "a000_027003.hkt", { { 0, 2, 1, "B" } } }, first_b { -7, "", { { 1, 2, 3, "B" } } };
    const mdl::Bytes a = table({ k_walk, k_run, dodge_a, guard, k_wait, new_ab }), b = table({ first_b, walk_b, k_run, dodge_b, guard, new_b, new_ab }, 64);
    auto m = merge_tae(game, a, b);
    CHECK(m && (m->taken == std::vector<int64_t> { -7, 0, 27003 }) && (m->clashes == std::vector<int64_t> { 27000 }));
    const Moves want { first_b, walk_b, k_run, dodge_a, guard, k_wait, new_b, new_ab };
    if (m) { // means the same as the table one would write by hand
        CHECK(m->data.size() % 16 == 0 && rewrite_tae(m->data) == m->data);
        const auto again = merge_tae(game, m->data, table(want)), other = merge_tae(game, table(want), m->data);
        CHECK(again && again->taken.empty() && again->clashes.empty() && other && other->taken.empty() && other->clashes.empty());
    }
    // With the game's gaps it is that table, byte for byte.
    m = merge_tae(game, a, table({ first_b, walk_b, k_run, dodge_b, guard, new_b, new_ab }));
    CHECK(m && m->data == table(want));
    // Nothing to take: ours as it was. The other way round B's dodge stays, and the move it lacks comes from nobody: the game's is no change.
    m = merge_tae(game, a, game);
    CHECK(m && m->data == a && m->taken.empty() && m->clashes.empty());
    m = merge_tae(game, table({ first_b, walk_b, k_run, dodge_b, guard, new_b, new_ab }), a);
    CHECK(m && m->data == table({ first_b, walk_b, k_run, dodge_b, guard, new_b, new_ab }) && m->clashes.size() == 1);
    // Two events that share what they do: their one place is moved once.
    mdl::Bytes shared = table({ k_walk, with(with(k_run, 3, "same"), 4, "same"), k_dodge, k_guard, k_wait });
    int64_t head = 0, events = 0, what = 0;
    std::memcpy(&head, shared.data() + 0xb0 + 16 + 8, 8);
    std::memcpy(&events, shared.data() + head, 8);
    std::memcpy(&what, shared.data() + events + 2 * 24 + 16, 8);
    put(shared, events + 3 * 24 + 16, what);
    m = merge_tae(game, table({ first_b, k_walk, k_run, k_dodge, k_guard, k_wait }), shared);
    CHECK(m && (m->taken == std::vector<int64_t> { 1 }) && rewrite_tae(m->data) == m->data);
    const auto again = m ? merge_tae(game, m->data, shared) : std::nullopt;
    CHECK(again && again->taken.empty() && again->clashes.empty());
    // Every damaged byte, in any of the three, is merged or refused, never a crash.
    for (size_t i = 0; i < a.size(); ++i) {
        for (const uint8_t v : { (uint8_t)0xff, (uint8_t)0x7f, (uint8_t)0x10 }) {
            mdl::Bytes bad = a;
            bad[i] = v;
            merge_tae(game, bad, b);
            merge_tae(game, b, bad);
        }
    }
    for (size_t size = 0; size < a.size(); size += 7) {
        CHECK(!merge_tae(game, mdl::Bytes(a.begin(), a.begin() + size), b));
    }

    // In a container, with a third mod: a clash names the move, and the mod the present one came from.
    const auto text_of = [](const mdl::Bytes& t) { return std::string(t.begin(), t.end()); };
    const auto chr = [&](const mdl::Bytes& t) { return pack(binder({ { 5, "N:\\GR\\chr\\c0000\\tae\\a00.tae", text_of(t) } })); };
    const fs::path files[] = { dir / L"t1", dir / L"t2", dir / L"t3" };
    write_bytes(files[0], chr(table({ k_walk, k_run, dodge_a, k_guard, k_wait })));
    write_bytes(files[1], chr(table({ walk_b, k_run, dodge_b, k_guard, k_wait })));
    write_bytes(files[2], chr(table({ with(k_walk, 5, "third"), k_run, k_dodge, guard, k_wait })));
    MergeResult r;
    r.changes.assign(3, 0);
    std::string error;
    auto out = merge_packs({ { "c0000.anibnd", chr(game) } }, { { 0, { files[0] } }, { 1, { files[1] } }, { 2, { files[2] } } }, { "First", "Second", "Third" }, {}, r, error);
    CHECK(out && contents((*out)[0]).begin()->second == text_of(table({ walk_b, k_run, dodge_a, guard, k_wait })));
    CHECK((r.changes == std::vector<size_t> { 1, 1, 1 }) && r.clash_count == 2 && r.clashes.size() == 2);
    if (r.clashes.size() == 2) {
        CHECK(r.clashes[0].row == 27000 && r.clashes[0].field == "a00.tae" && r.clashes[0].winner == "First" && r.clashes[0].loser == "Second");
        CHECK(r.clashes[1].row == 0 && r.clashes[1].winner == "Second" && r.clashes[1].loser == "Third");
    }
    // A table of another game's version: only whole.
    mdl::Bytes other = table({ walk_b, k_run, dodge_b, k_guard, k_wait });
    other[8] = 0x0c;
    write_bytes(files[1], chr(other));
    r = {};
    r.changes.assign(3, 0);
    out = merge_packs({ { "c0000.anibnd", chr(game) } }, { { 1, { files[1] } }, { 0, { files[0] } } }, { "First", "Second", "Third" }, {}, r, error);
    CHECK(out && contents((*out)[0]).begin()->second == text_of(other) && r.clashes.size() == 1 && r.clashes[0].row == k_no_row);
}

// A menu picture and its layout come from the same mod, whichever of the two files it brings.
void test_menu_pictures(const fs::path& dir)
{
    const auto layout = [](const std::string& name, const std::string& data, int32_t id) { return Item { id, "N:\\GR\\Menu\\01_Common\\" + name + ".layout", data }; };
    const mdl::Bytes pictures = pack(textures({ { 1, "SB_A", "pic A" }, { 1, "SB_B", "pic B" }, { 1, "SB_C", "pic C" } }));
    const mdl::Bytes layouts = pack(binder({ layout("SB_A", "map A", 0), layout("SB_B", "map B", 1), layout("SB_C", "map C", 2) }));
    // First: only pictures, a new A in another format. Second: both files, new A and D. Third: only layouts, new A and C.
    const fs::path one = dir / L"1.tpf", two = dir / L"2.tpf", two_layout = dir / L"2.sblytbnd", three_layout = dir / L"3.sblytbnd";
    write_bytes(one, pack(textures({ { 102, "sb_a", "pic A1" }, { 1, "SB_B", "pic B" }, { 1, "SB_C", "pic C" } })));
    write_bytes(two, pack(textures({ { 1, "SB_A", "pic A2" }, { 1, "SB_B", "pic B" }, { 1, "SB_C", "pic C" }, { 1, "SB_D", "pic D2" } })));
    write_bytes(two_layout, pack(binder({ layout("SB_A", "map A2", 0), layout("SB_B", "map B", 1), layout("SB_C", "map C", 2), layout("SB_D", "map D2", 3) })));
    write_bytes(three_layout, pack(binder({ layout("SB_A", "map A3", 0), layout("SB_B", "map B", 1), layout("SB_C", "map C3", 2) })));
    MergeResult r;
    r.changes.assign(3, 0);
    std::string error;
    const auto out = merge_packs({ { "01_common.sblytbnd (hi)", layouts }, { "01_common.tpf (hi)", pictures } }, { { 0, { {}, one } }, { 1, { two_layout, two } }, { 2, { three_layout, {} } } },
        { "First", "Second", "Third" }, {}, r, error);
    CHECK(out && out->size() == 2);
    if (out) {
        CHECK((contents((*out)[1]) == Shown { { "SB_A", "pic A1" }, { "SB_B", "pic B" }, { "SB_C", "pic C" }, { "SB_D", "pic D2" } }));
        CHECK((contents((*out)[0]) == Shown { { "N:\\GR\\Menu\\01_Common\\SB_A.layout#0", "map A" }, { "N:\\GR\\Menu\\01_Common\\SB_B.layout#1", "map B" },
            { "N:\\GR\\Menu\\01_Common\\SB_C.layout#2", "map C3" }, { "N:\\GR\\Menu\\01_Common\\SB_D.layout#3", "map D2" } }));
        const auto data = mdl::dcx_decompress((*out)[1], {});
        CHECK(data && mdl::open_pack(*data)->files[0].kind[0] == 102); // the format goes with the picture
    }
    CHECK((r.changes == std::vector<size_t> { 1, 2, 2 }) && r.clash_count == 2);
    CHECK(r.clashes.size() == 2 && r.clashes[0].field == "SB_A" && r.clashes[0].winner == "First" && r.clashes[0].loser == "Second" && r.clashes[1].loser == "Third");
}

// The merged mod with containers, in a made-up game folder.
void test_merged_mod_containers(const fs::path& dir)
{
    const fs::path game = dir / L"game", mods = game / L"mods", moves = L"chr\\c0000.anibnd.dcx", fx = L"sfx\\sfxbnd_commoneffects.ffxbnd.dcx";
    const auto with = [](const char* one, const char* two) { return pack(binder({ { 5, "N:\\GR\\chr\\c0000\\tae\\a01.tae", one }, { 7, "N:\\GR\\chr\\c0000\\tae\\a02.tae", two } })); };
    write_bytes(mods / L"A" / moves, with("one A", "two"));
    write_bytes(mods / L"B" / moves, with("one", "two B"));
    write_bytes(mods / L"C" / fx, with("one", "two")); // the only one with effects: it needs no merge
    write_bytes(mods / L"C" / L"chr\\c0000.chrbnd.dcx", with("one", "two"));
    touch(game / L"mod_loader_config.ini", "[files]\nA = mods\\A\nB = mods\\B\nC = mods\\C\n");
    std::vector<std::string> asked;
    const mgr::GameFileReader reader = [&](const std::string& path, std::string&) -> std::optional<mdl::Bytes> {
        asked.push_back(path);
        return with("one", "two");
    };
    const auto scan = [&] { return mgr::scan_mods(game, read_ini(game / L"mod_loader_config.ini"), mgr::SessionLog {}); };
    CHECK(mgr::can_combine(L"chr\\c0000.anibnd.dcx") && mgr::can_combine(L"menu\\hi\\01_common.tpf.dcx") && mgr::can_combine(L"script\\talk\\m00_00_00_00.talkesdbnd.dcx"));
    CHECK(!mgr::can_combine(L"chr\\c0000.chrbnd.dcx") && !mgr::can_combine(L"parts\\bd_m_1000.partsbnd.dcx") && !mgr::can_combine(L"chr\\x\\c0000.anibnd.dcx") && !mgr::can_combine(L"action\\script\\c0000.hks"));
    CHECK(mgr::merge_sources(scan()).size() == 2 && mgr::merge_candidates(scan()).size() == 2);
    mgr::Conflicts c = mgr::find_conflicts(scan());
    CHECK(c.size() == 1 && c.count(moves.native()));
    // C given as well, as the window does when its switch is on: it is no part of the merge.
    auto sources = mgr::merge_sources(scan());
    sources.push_back({ "C", mods / L"C" / L"regulation.bin" });
    MergeResult r = mgr::build_merged_mod(game, sources, {}, reader);
    CHECK(r.error.empty() && r.file_error.empty() && r.pack_files == 1 && r.clash_count == 0 && !fs::exists(game / L"emm_merge.tmp"));
    CHECK(asked == std::vector<std::string> { "/chr/c0000.anibnd.dcx" });
    const fs::path merged = mods / mgr::k_merged_name;
    CHECK((contents(read_bytes(merged / moves)) == Shown { { "N:\\GR\\chr\\c0000\\tae\\a01.tae#5", "one A" }, { "N:\\GR\\chr\\c0000\\tae\\a02.tae#7", "two B" } }) && !fs::exists(merged / L"sfx"));
    CHECK(mgr::activate_merged_mod(game) && mgr::merged_state(game, scan()) == mgr::MergedState::Current);
    CHECK(mgr::read_merged_info(game)->sources.size() == 2 && mgr::read_merged_info(game)->pack_files == 1);
    // While it is current, the file the mods share is no conflict.
    c = mgr::find_conflicts(scan());
    CHECK((mgr::take_combined(game, scan(), c) == std::set<std::string> { "A", "B", mgr::k_merged_name }) && c.empty());
    // Moving C, changing C: not our business. Its effects in A as well: now it is.
    auto list = scan();
    CHECK(mgr::move_mod(game, *std::find_if(list.begin(), list.end(), [](const auto& m) { return m.name == "C"; }), -3) && scan()[0].name == "C" && mgr::merged_state(game, scan()) == mgr::MergedState::Current);
    write_bytes(mods / L"A" / fx, with("one", "two A"));
    CHECK(mgr::merge_sources(scan()).size() == 3 && mgr::merged_state(game, scan()) == mgr::MergedState::Stale);
    // The game cannot give one of them: the rest is merged, and it is said.
    const mgr::GameFileReader no_moves = [&](const std::string& path, std::string& error) -> std::optional<mdl::Bytes> {
        if (path.starts_with("/chr/")) {
            error = "not there";
            return std::nullopt;
        }
        return with("one", "two");
    };
    r = mgr::build_merged_mod(game, mgr::merge_sources(scan()), {}, no_moves);
    CHECK(r.error.empty() && r.pack_files == 1 && r.file_error == "c0000.anibnd.dcx: not there" && !fs::exists(merged / L"chr") && fs::exists(merged / fx));
    CHECK(mgr::activate_merged_mod(game) && mgr::merged_state(game, scan()) == mgr::MergedState::Current && mgr::read_merged_info(game)->file_error == r.file_error);
    c = mgr::find_conflicts(scan());
    mgr::take_combined(game, scan(), c);
    CHECK(c.size() == 1 && c.count(moves.native())); // still a conflict
    // The game was updated.
    touch(game / L"Data3.bhd", "new");
    CHECK(mgr::merged_state(game, scan()) == mgr::MergedState::Stale);
}

} // namespace

void run_pack_merge_tests()
{
    const fs::path dir = fresh_dir(L"pack_merge");
    test_containers();
    test_merge(dir);
    test_moves(dir);
    test_menu_pictures(dir);
    test_merged_mod_containers(dir);
}
