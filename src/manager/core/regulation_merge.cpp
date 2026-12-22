#include "manager/core/regulation_merge.h"

#include "lang.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_map>

namespace {

struct FieldDef {
    const char* name;
    uint32_t bytes; // of the field; of its storage unit for a bit field
    uint8_t bits;   // 0: not a bit field
    uint8_t unit;   // bit fields share a storage unit only within one group
    uint32_t first, removed; // versions, 0: always
};
struct TableDef {
    const char* type;
    uint32_t begin, count;
};
#include "manager/core/param_fields.inc"

struct Field {
    const char* name;
    uint32_t bit, width;
};

// The fields of a table at one version; empty when the layout is unknown or does not add up to the row size.
std::vector<Field> fields_of(const std::string& type, uint32_t version, size_t row_size)
{
    const auto table = std::lower_bound(std::begin(k_tables), std::end(k_tables), type,
        [](const TableDef& t, const std::string& s) { return t.type < s; });
    if (table == std::end(k_tables) || table->type != type) {
        return {};
    }
    std::vector<Field> out;
    uint32_t end = 0, unit_at = 0, unit_bits = 0, used = 0;
    int unit = -1;
    for (const FieldDef& f : std::span(k_fields + table->begin, table->count)) {
        if ((f.first && version < f.first) || (f.removed && version >= f.removed)) {
            continue;
        }
        if (f.bits) {
            if (unit != f.unit || used + f.bits > unit_bits) {
                unit = f.unit;
                unit_at = end;
                unit_bits = f.bytes * 8;
                end += unit_bits;
                used = 0;
            }
            out.push_back({ f.name, unit_at + used, f.bits });
            used += f.bits;
        } else {
            out.push_back({ f.name, end, f.bytes * 8 });
            end += f.bytes * 8;
            unit = -1;
        }
    }
    return end == row_size * 8 ? out : std::vector<Field> {};
}

bool same_bits(const uint8_t* a, const uint8_t* b, const Field& f)
{
    if (!(f.bit % 8) && !(f.width % 8)) {
        return std::memcmp(a + f.bit / 8, b + f.bit / 8, f.width / 8) == 0;
    }
    for (uint32_t i = f.bit; i < f.bit + f.width; ++i) {
        if (((a[i / 8] ^ b[i / 8]) >> (i % 8)) & 1) {
            return false;
        }
    }
    return true;
}

void copy_bits(uint8_t* to, const uint8_t* from, const Field& f)
{
    if (!(f.bit % 8) && !(f.width % 8)) {
        std::memcpy(to + f.bit / 8, from + f.bit / 8, f.width / 8);
        return;
    }
    for (uint32_t i = f.bit; i < f.bit + f.width; ++i) {
        to[i / 8] = (uint8_t)((to[i / 8] & ~(1 << (i % 8))) | (from[i / 8] & (1 << (i % 8))));
    }
}

template <class T> T get(const uint8_t* p)
{
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}

template <class T> void put(uint8_t* p, T v)
{
    std::memcpy(p, &v, sizeof(T));
}

// One .param table: a 0x40 header, 24-byte row entries {id, pad, data offset, name offset}, the rows back to back,
// then the type and row names. Adding or removing rows only moves offsets, so the rest stays as it was.
constexpr size_t k_head = 0x40, k_entry = 24;

struct Row {
    int32_t id;
    uint32_t pad;
    uint64_t name;
    const uint8_t* data;
};

struct Table {
    std::string type;
    mdl::View whole, tail;
    size_t row_size = 0;
    std::vector<Row> rows;
};

std::optional<Table> parse_table(mdl::View d)
{
    if (d.size() < k_head || d[0x2c] != 0 || (d[0x2d] & 0x84) != 0x84) { // little endian, 64-bit offsets, type by offset
        return std::nullopt;
    }
    const size_t count = get<uint16_t>(d.data() + 0x0a);
    const uint64_t type_at = get<uint64_t>(d.data() + 0x10);
    const size_t data_at = k_head + count * k_entry;
    if (!count || data_at > type_at || type_at >= d.size() || (type_at - data_at) % count || get<uint64_t>(d.data() + 0x30) != data_at) {
        return std::nullopt;
    }
    Table t;
    t.whole = d;
    t.tail = d.subspan((size_t)type_at);
    t.row_size = (size_t)(type_at - data_at) / count;
    const auto nul = std::find(t.tail.begin(), t.tail.end(), (uint8_t)0);
    if (!t.row_size || nul == t.tail.end()) {
        return std::nullopt;
    }
    t.type.assign(t.tail.begin(), nul);
    t.rows.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* e = d.data() + k_head + i * k_entry;
        if (get<uint64_t>(e + 8) != data_at + i * t.row_size) {
            return std::nullopt;
        }
        t.rows.push_back({ get<int32_t>(e), get<uint32_t>(e + 4), get<uint64_t>(e + 16), d.data() + data_at + i * t.row_size });
    }
    return t;
}

// A few tables repeat an id: the n-th row with an id matches the n-th in the other file.
using Key = std::pair<int32_t, uint32_t>;

std::vector<Key> keys_of(const std::vector<Row>& rows)
{
    std::unordered_map<int32_t, uint32_t> seen;
    std::vector<Key> keys;
    keys.reserve(rows.size());
    for (const Row& r : rows) {
        keys.push_back({ r.id, seen[r.id]++ });
    }
    return keys;
}

struct OutRow {
    Key key;
    Row row; // as in the game's file, or as the mod that added it had it
    mdl::Bytes data;
    bool vanilla = false, removed = false;
    int owner = -1;                 // the mod that added or removed it
    std::map<uint32_t, int> set_by; // field index -> mod
};

struct OutTable {
    Table game;
    std::vector<Field> fields;
    std::vector<OutRow> rows;
    std::map<Key, size_t> at;
};

void reindex(OutTable& t)
{
    t.at.clear();
    for (size_t i = 0; i < t.rows.size(); ++i) {
        t.at[t.rows[i].key] = i;
    }
}

// Each new row goes after the last row whose id is not above its own. All of a mod's rows at once: placing them one
// by one, with the index rebuilt each time, takes a minute for an overhaul that adds thousands.
void insert_rows(OutTable& t, std::vector<OutRow> added)
{
    if (added.empty()) {
        return;
    }
    std::stable_sort(added.begin(), added.end(), [](const OutRow& a, const OutRow& b) { return a.key < b.key; });
    std::vector<Key> smallest_from(t.rows.size()); // the smallest id from this row to the end
    for (size_t i = t.rows.size(); i-- > 0;) {
        smallest_from[i] = i + 1 < t.rows.size() ? std::min(t.rows[i].key, smallest_from[i + 1]) : t.rows[i].key;
    }
    std::vector<OutRow> rows;
    rows.reserve(t.rows.size() + added.size());
    size_t next = 0;
    for (size_t i = 0; i < t.rows.size(); ++i) {
        while (next < added.size() && added[next].key < smallest_from[i]) {
            rows.push_back(std::move(added[next++]));
        }
        rows.push_back(std::move(t.rows[i]));
    }
    while (next < added.size()) {
        rows.push_back(std::move(added[next++]));
    }
    t.rows = std::move(rows);
    reindex(t);
}

size_t live_rows(const OutTable& t)
{
    return (size_t)std::count_if(t.rows.begin(), t.rows.end(), [](const OutRow& r) { return !r.removed; });
}

mdl::Bytes build_table(const OutTable& t)
{
    const Table& g = t.game;
    const size_t count = live_rows(t);
    const size_t data_at = k_head + count * k_entry;
    const size_t type_at = data_at + count * g.row_size;
    const int64_t shift = (int64_t)type_at - (int64_t)(g.whole.size() - g.tail.size());
    mdl::Bytes d(g.whole.begin(), g.whole.begin() + k_head);
    d.resize(type_at);
    d.insert(d.end(), g.tail.begin(), g.tail.end());
    put(d.data(), (uint32_t)(get<uint32_t>(g.whole.data()) + shift));
    put(d.data() + 0x0a, (uint16_t)count);
    put(d.data() + 0x10, (uint64_t)type_at);
    put(d.data() + 0x30, (uint64_t)data_at);
    size_t i = 0;
    for (const OutRow& r : t.rows) {
        if (r.removed) {
            continue;
        }
        uint8_t* e = d.data() + k_head + i * k_entry;
        put(e, r.row.id);
        put(e + 4, r.row.pad);
        put(e + 8, (uint64_t)(data_at + i * g.row_size));
        // Names are only for editors; an added row gets none rather than an offset into another file.
        put(e + 16, (uint64_t)(r.vanilla && r.row.name ? r.row.name + shift : 0));
        std::memcpy(d.data() + data_at + i * g.row_size, r.data.data(), g.row_size);
        ++i;
    }
    return d;
}

struct Entry {
    size_t header, offset, size;
    std::string name;
};

std::vector<Entry> entries_of(const mdl::Bytes& bnd)
{
    std::vector<Entry> out;
    const auto files = mdl::read_bnd4(bnd); // bounds-checked
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string& n = files[i].name;
        const size_t slash = n.find_last_of('\\');
        out.push_back({ k_head + i * 36, (size_t)(files[i].data.data() - bnd.data()), files[i].data.size(),
            n.substr(slash == std::string::npos ? 0 : slash + 1) });
    }
    return out;
}

// The layout build_bnd can write again: 36-byte file headers, the tables after them in header order.
bool rebuildable(const mdl::Bytes& bnd, const std::vector<Entry>& entries)
{
    if (entries.empty() || get<int64_t>(bnd.data() + 0x20) != 36 || k_head + entries.size() * 36 > entries.front().offset) {
        return false;
    }
    for (size_t i = 1; i < entries.size(); ++i) {
        if (entries[i].offset < entries[i - 1].offset + entries[i - 1].size) {
            return false;
        }
    }
    return true;
}

// The binder again with new table contents: everything before the first table stays, tables stay 16-byte aligned.
mdl::Bytes build_bnd(const mdl::Bytes& bnd, const std::vector<Entry>& entries, const std::map<size_t, mdl::Bytes>& changed)
{
    mdl::Bytes out(bnd.begin(), bnd.begin() + entries.front().offset);
    for (size_t i = 0; i < entries.size(); ++i) {
        const Entry& e = entries[i];
        out.resize((out.size() + 15) / 16 * 16);
        const auto it = changed.find(i);
        const mdl::View data = it != changed.end() ? mdl::View(it->second) : mdl::View(bnd).subspan(e.offset, e.size);
        put(out.data() + e.header + 8, (int64_t)data.size());
        put(out.data() + e.header + 16, (int64_t)data.size());
        put(out.data() + e.header + 24, (uint32_t)out.size());
        out.insert(out.end(), data.begin(), data.end());
    }
    return out;
}

} // namespace

MergeResult merge_regulations(const fs::path& game_file, const std::vector<MergeMod>& mods, const fs::path& out)
{
    MergeResult result;
    result.changes.assign(mods.size(), 0);
    const auto fail = [&](std::string why) {
        result.error = std::move(why);
        return result;
    };
    std::error_code ec;
    if (fs::equivalent(out, game_file, ec) ||
        std::any_of(mods.begin(), mods.end(), [&](const MergeMod& m) { return fs::equivalent(out, m.file, ec); })) {
        return fail(tx("Birleştirilen dosya, kaynak dosyalardan birinin üzerine yazılamaz.", "The combined file cannot overwrite one of its sources."));
    }
    std::string error;
    const auto game = read_regulation(game_file, error);
    if (!game) {
        return fail(error);
    }
    const std::vector<Entry> entries = entries_of(game->bnd);
    if (!rebuildable(game->bnd, entries)) {
        return fail(tx("Oyunun regulation.bin dosyasının düzeni tanınmıyor.", "The layout of the game's regulation.bin is not recognised."));
    }
    const uint32_t version = (uint32_t)std::strtoul(game->version.c_str(), nullptr, 10);
    std::map<std::string, size_t> by_name;
    for (size_t i = 0; i < entries.size(); ++i) {
        by_name[entries[i].name] = i;
    }

    std::map<size_t, OutTable> tables; // only those some mod changes
    const auto clash = [&](const std::string& table, int32_t row, const char* field, int winner, int loser) {
        if (++result.clash_count <= k_max_listed_clashes) {
            result.clashes.push_back({ table.substr(0, table.rfind('.')), row, field, mods[winner].name, mods[loser].name });
        }
    };

    // Lowest priority first, so a later write is the one that wins.
    for (int m = (int)mods.size() - 1; m >= 0; --m) {
        const std::string& name = mods[m].name;
        const auto mod = read_regulation(mods[m].file, error);
        if (!mod) {
            return fail(name + ": " + error);
        }
        if (mod->version != game->version) {
            return fail(name + tx(": oyunun başka bir sürümü için yapılmış (", ": made for another version of the game (") + mod->version +
                tx("; oyundaki ", "; the game has ") + game->version + tx("). Modun güncel sürümünü indir ya da modu kapat.", "). Get an updated version of the mod, or turn it off."));
        }
        for (const Entry& e : entries_of(mod->bnd)) {
            const auto unknown = [&] {
                return fail(name + ": " + e.name + tx(" tablosunun düzeni tanınmıyor.", " has a layout this version does not know."));
            };
            const auto found = by_name.find(e.name);
            if (found == by_name.end()) {
                return unknown();
            }
            const size_t index = found->second;
            const mdl::View theirs = mdl::View(mod->bnd).subspan(e.offset, e.size);
            const mdl::View ours = mdl::View(game->bnd).subspan(entries[index].offset, entries[index].size);
            if (std::equal(theirs.begin(), theirs.end(), ours.begin(), ours.end())) {
                continue;
            }
            const auto modded = parse_table(theirs);
            auto it = tables.find(index);
            if (it == tables.end()) {
                auto parsed = parse_table(ours);
                if (!parsed) {
                    return unknown();
                }
                OutTable t;
                t.fields = fields_of(parsed->type, version, parsed->row_size);
                t.game = std::move(*parsed);
                const std::vector<Key> keys = keys_of(t.game.rows);
                for (size_t i = 0; i < keys.size(); ++i) {
                    OutRow r;
                    r.key = keys[i];
                    r.row = t.game.rows[i];
                    r.data.assign(r.row.data, r.row.data + t.game.row_size);
                    r.vanilla = true;
                    t.rows.push_back(std::move(r));
                }
                reindex(t);
                it = tables.emplace(index, std::move(t)).first;
            }
            OutTable& t = it->second;
            if (!modded || t.fields.empty() || modded->type != t.game.type || modded->row_size != t.game.row_size) {
                return unknown();
            }
            const size_t size = t.game.row_size;
            const std::vector<Key> mod_keys = keys_of(modded->rows), game_keys = keys_of(t.game.rows);
            const std::map<Key, bool> in_mod = [&] {
                std::map<Key, bool> keys;
                for (const Key& k : mod_keys) {
                    keys[k] = true;
                }
                return keys;
            }();

            // Rows the mod removed.
            for (const Key& key : game_keys) {
                if (in_mod.count(key)) {
                    continue;
                }
                OutRow& r = t.rows[t.at.at(key)];
                if (!r.removed && !r.set_by.empty()) {
                    clash(e.name, key.first, "", m, r.set_by.begin()->second);
                }
                r.removed = true;
                r.owner = m;
                ++result.changes[m];
            }

            std::vector<OutRow> added;
            for (size_t i = 0; i < mod_keys.size(); ++i) {
                const Key& key = mod_keys[i];
                const Row& row = modded->rows[i];
                const auto found_row = t.at.find(key);
                OutRow* r = found_row == t.at.end() ? nullptr : &t.rows[found_row->second];
                if (!r) { // a row neither the game nor a lower mod has
                    OutRow fresh;
                    fresh.key = key;
                    fresh.row = row;
                    fresh.data.assign(row.data, row.data + size);
                    fresh.owner = m;
                    added.push_back(std::move(fresh));
                    ++result.changes[m];
                    continue;
                }
                if (!r->vanilla) { // a lower mod added the same row: the whole row is this one's
                    if (std::memcmp(r->data.data(), row.data, size) != 0) {
                        clash(e.name, key.first, "", m, r->owner);
                    }
                    r->data.assign(row.data, row.data + size);
                    r->owner = m;
                    ++result.changes[m];
                    continue;
                }
                const uint8_t* vanilla = r->row.data;
                if (std::memcmp(row.data, vanilla, size) == 0) {
                    continue;
                }
                if (r->removed) { // a lower mod removed what this one edits: this one wins, the row is back
                    clash(e.name, key.first, "", m, r->owner);
                    r->removed = false;
                    r->data.assign(vanilla, vanilla + size);
                    r->set_by.clear();
                }
                for (uint32_t f = 0; f < t.fields.size(); ++f) {
                    const Field& field = t.fields[f];
                    if (same_bits(row.data, vanilla, field)) {
                        continue;
                    }
                    const auto by = r->set_by.find(f);
                    if (by != r->set_by.end() && !same_bits(row.data, r->data.data(), field)) {
                        clash(e.name, key.first, field.name, m, by->second);
                    }
                    copy_bits(r->data.data(), row.data, field);
                    r->set_by[f] = m;
                    ++result.changes[m];
                }
            }
            insert_rows(t, std::move(added));
            if (live_rows(t) == 0 || live_rows(t) > 0xffff) {
                return unknown();
            }
        }
    }

    std::map<size_t, mdl::Bytes> changed;
    for (const auto& [index, t] : tables) {
        changed[index] = build_table(t);
    }
    Regulation merged = *game;
    merged.bnd = build_bnd(game->bnd, entries, changed);
    error = write_regulation(out, merged);
    if (!error.empty()) {
        return fail(error);
    }
    return result;
}
