#include "manager/core/regulation_merge.h"

#include "manager/core/binder_edit.h"
#include "manager/lang.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <emmintrin.h>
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

// The field may lie elsewhere in the second row: versions of the game lay their tables out differently. Its width is the same.
bool same_bits(const uint8_t* a, const Field& f, const uint8_t* b, const Field& g)
{
    if (!((f.bit | g.bit | f.width) % 8)) {
        return std::memcmp(a + f.bit / 8, b + g.bit / 8, f.width / 8) == 0;
    }
    for (uint32_t i = 0; i < f.width; ++i) {
        const uint32_t x = f.bit + i, y = g.bit + i;
        if (((a[x / 8] >> (x % 8)) ^ (b[y / 8] >> (y % 8))) & 1) {
            return false;
        }
    }
    return true;
}

bool same_bits(const uint8_t* a, const uint8_t* b, const Field& f) { return same_bits(a, f, b, f); }

void copy_bits(uint8_t* to, const Field& f, const uint8_t* from, const Field& g)
{
    if (!((f.bit | g.bit | f.width) % 8)) {
        std::memcpy(to + f.bit / 8, from + g.bit / 8, f.width / 8);
        return;
    }
    for (uint32_t i = 0; i < f.width; ++i) {
        const uint32_t x = f.bit + i, y = g.bit + i;
        to[x / 8] = (uint8_t)((to[x / 8] & ~(1 << (x % 8))) | (((from[y / 8] >> (y % 8)) & 1) << (x % 8)));
    }
}

// Room for later values: nobody misses what was written there.
bool is_padding(std::string name)
{
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return name.find("pad") != std::string::npos || name.find("reserve") != std::string::npos || name.find("dummy") != std::string::npos;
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

// A regulation.bin others are compared with: the game's, or the original an older mod was made from.
struct Base {
    Regulation reg;
    std::vector<mdl::BinderEntry> entries;
    std::map<std::string, size_t> by_name;
    uint32_t version = 0;

    mdl::View table(size_t i) const { return mdl::View(reg.bnd).subspan(entries[i].offset, entries[i].size); }
};

std::optional<Base> read_base(const fs::path& file, std::string& error)
{
    auto reg = read_regulation(file, error);
    if (!reg) {
        return std::nullopt;
    }
    Base b;
    b.reg = std::move(*reg);
    b.entries = mdl::binder_entries(b.reg.bnd);
    b.version = (uint32_t)std::strtoul(b.reg.version.c_str(), nullptr, 10);
    for (size_t i = 0; i < b.entries.size(); ++i) {
        b.by_name[b.entries[i].name] = i;
    }
    return b;
}

std::vector<int> places_of(const std::vector<Field>& from, const std::vector<Field>& to) // -1: there is no such field there
{
    std::unordered_map<std::string_view, int> at;
    for (size_t i = 0; i < to.size(); ++i) {
        at[to[i].name] = (int)i;
    }
    std::vector<int> out;
    for (const Field& f : from) {
        const auto it = at.find(f.name);
        out.push_back(it != at.end() && to[it->second].width == f.width ? it->second : -1);
    }
    return out;
}

// Of a row's n bytes. Sixteen at a time: an overhaul's thousands of new rows are each held against a whole table.
size_t equal_bytes(const uint8_t* a, const uint8_t* b, size_t n)
{
    const __m128i one = _mm_set1_epi8(1), zero = _mm_setzero_si128();
    __m128i sum = zero;
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        const __m128i equal = _mm_cmpeq_epi8(_mm_loadu_si128((const __m128i*)(a + i)), _mm_loadu_si128((const __m128i*)(b + i)));
        sum = _mm_add_epi64(sum, _mm_sad_epu8(_mm_and_si128(equal, one), zero));
    }
    size_t same = (size_t)_mm_cvtsi128_si64(sum) + (size_t)_mm_cvtsi128_si64(_mm_unpackhi_epi64(sum, sum));
    for (; i < n; ++i) {
        same += a[i] == b[i];
    }
    return same;
}

// What a new row of an older mod has in the values its version of the game did not know: whoever makes one copies a row
// that is there and changes a few values. So: what the game has now for the row of the original that is most like it.
struct NewValues {
    const Table* original = nullptr;
    std::vector<Key> keys;                 // of original's rows
    const OutTable* game = nullptr;
    std::vector<uint32_t> fields;          // of the game's, that the older layout has not
    mdl::Bytes usual;                      // a row with the commonest value in each of them
    bool vary = false;                     // else they are the same in every row

    NewValues(const Table& was, const OutTable& now, const std::vector<int>& places)
        : original(&was), game(&now), usual(now.game.row_size)
    {
        std::vector<bool> known(now.fields.size());
        for (const int p : places) {
            if (p >= 0) {
                known[p] = true;
            }
        }
        for (uint32_t f = 0; f < now.fields.size(); ++f) {
            if (known[f]) {
                continue;
            }
            fields.push_back(f);
            const Field& field = now.fields[f];
            const Field whole { "", 0, field.width };
            std::map<mdl::Bytes, size_t> seen;
            for (const Row& r : now.game.rows) {
                mdl::Bytes v((field.width + 7) / 8);
                copy_bits(v.data(), whole, r.data, field);
                ++seen[v];
            }
            const auto most = std::max_element(seen.begin(), seen.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
            copy_bits(usual.data(), field, most->first.data(), whole);
            vary = vary || seen.size() > 1;
        }
        if (vary) {
            keys = keys_of(was.rows);
        }
    }

    mdl::Bytes row_like(const Row& row) const
    {
        if (!vary) {
            return usual;
        }
        size_t best = 0, most = 0;
        int64_t apart = 0; // of equally similar rows the nearest: a copy is put close to what it was made from
        for (size_t i = 0; i < original->rows.size(); ++i) {
            const size_t same = equal_bytes(row.data, original->rows[i].data, original->row_size);
            const int64_t away = std::abs((int64_t)original->rows[i].id - row.id);
            if (same > most || (same == most && away < apart)) {
                most = same;
                best = i;
                apart = away;
            }
        }
        const auto now = game->at.find(keys[best]);
        if (now == game->at.end() || !game->rows[now->second].vanilla) {
            return usual;
        }
        mdl::Bytes out(usual.size());
        for (const uint32_t f : fields) {
            copy_bits(out.data(), game->fields[f], game->rows[now->second].row.data, game->fields[f]);
        }
        return out;
    }
};

} // namespace

MergeResult merge_regulations(const fs::path& game_file, const std::vector<MergeMod>& mods, const fs::path& out, const FindOriginal& original)
{
    MergeResult result;
    result.changes.assign(mods.size(), 0);
    result.moved_from.assign(mods.size(), "");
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
    const auto game = read_base(game_file, error);
    if (!game) {
        return fail(error);
    }
    if (!mdl::binder_rebuildable(game->reg.bnd, game->entries)) {
        return fail(tx("Oyunun regulation.bin dosyasının düzeni tanınmıyor.", "The layout of the game's regulation.bin is not recognised."));
    }
    std::map<std::string, Base> originals; // of other versions, by version

    std::map<size_t, OutTable> tables; // only those some mod changes
    const auto note = [&](const std::string& table, int32_t row, const char* field, const std::string& winner, const std::string& loser) {
        result.lost += winner.empty();
        if (++result.clash_count <= k_max_listed_clashes) {
            result.clashes.push_back({ table.substr(0, table.rfind('.')), row, field, winner, loser });
        }
    };
    const auto clash = [&](const std::string& table, int32_t row, const char* field, int winner, int loser) { note(table, row, field, mods[winner].name, mods[loser].name); };

    // Lowest priority first, so a later write is the one that wins.
    for (int m = (int)mods.size() - 1; m >= 0; --m) {
        const std::string& name = mods[m].name;
        const auto mod = read_regulation(mods[m].file, error);
        if (!mod) {
            return fail(name + ": " + error);
        }
        const bool other = mod->version != game->reg.version; // made for another version of the game
        const Base* was = &*game;                             // what it was made from
        if (other) {
            result.moved_from[m] = mod->version;
            auto it = originals.find(mod->version);
            if (it == originals.end()) {
                const fs::path file = original ? original(mod->version) : fs::path();
                auto base = file.empty() ? std::nullopt : read_base(file, error);
                if (!base || base->reg.version != mod->version) {
                    result.needs = mod->version;
                    return fail(name + tx(": oyun verisinin başka bir sürümü için yapılmış (", ": made for another version of the game data (") + data_version_name(mod->version) +
                        tx("; oyundaki ", "; the game has ") + data_version_name(game->reg.version) +
                        tx("). Güncellemek için o sürümün orijinal dosyası gerekiyor.", "). To bring it up to date, the original file of that version is needed."));
                }
                it = originals.emplace(mod->version, std::move(*base)).first;
            }
            was = &it->second;
        }
        for (const mdl::BinderEntry& e : mdl::binder_entries(mod->bnd)) {
            const auto unknown = [&] {
                return fail(name + ": " + e.name + tx(" tablosunun düzeni tanınmıyor.", " has a layout this version does not know."));
            };
            const auto found = game->by_name.find(e.name), before = was->by_name.find(e.name);
            if (before == was->by_name.end()) {
                return unknown();
            }
            const mdl::View theirs = mdl::View(mod->bnd).subspan(e.offset, e.size), origin = was->table(before->second);
            if (std::equal(theirs.begin(), theirs.end(), origin.begin(), origin.end())) {
                continue;
            }
            if (found == game->by_name.end()) { // a table the game no longer has
                note(e.name, 0, "", "", name);
                continue;
            }
            const size_t index = found->second;
            const auto modded = parse_table(theirs), made_from = parse_table(origin);
            auto it = tables.find(index);
            if (it == tables.end()) {
                auto parsed = parse_table(game->table(index));
                if (!parsed) {
                    return unknown();
                }
                OutTable t;
                t.fields = fields_of(parsed->type, game->version, parsed->row_size);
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
            if (!modded || !made_from || t.fields.empty() || modded->type != t.game.type || made_from->type != t.game.type || modded->row_size != made_from->row_size) {
                return unknown();
            }
            const std::vector<Field> fields = other ? fields_of(modded->type, was->version, modded->row_size) : t.fields;
            if (fields.empty() || (!other && modded->row_size != t.game.row_size)) {
                return unknown();
            }
            const std::vector<int> places = places_of(fields, t.fields);
            std::optional<NewValues> new_values;
            const auto as_now = [&](const Row& row) { // a whole row of the mod's, laid out as the game's are now
                if (!other) {
                    return mdl::Bytes(row.data, row.data + modded->row_size);
                }
                if (!new_values) {
                    new_values.emplace(*made_from, t, places);
                }
                mdl::Bytes d = new_values->row_like(row);
                for (size_t i = 0; i < fields.size(); ++i) {
                    if (places[i] >= 0) {
                        copy_bits(d.data(), t.fields[places[i]], row.data, fields[i]);
                    }
                }
                return d;
            };
            const size_t size = t.game.row_size;
            const std::vector<Key> mod_keys = keys_of(modded->rows), old_keys = keys_of(made_from->rows);
            std::map<Key, size_t> in_mod, in_old;
            for (size_t i = 0; i < mod_keys.size(); ++i) {
                in_mod[mod_keys[i]] = i;
            }
            for (size_t i = 0; i < old_keys.size(); ++i) {
                in_old[old_keys[i]] = i;
            }

            // Rows the mod removed.
            for (const Key& key : old_keys) {
                const auto at = t.at.find(key);
                if (in_mod.count(key) || at == t.at.end() || !t.rows[at->second].vanilla) { // the game may have dropped it itself
                    continue;
                }
                OutRow& r = t.rows[at->second];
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
                const auto old_row = in_old.find(key);
                const uint8_t* const old = old_row == in_old.end() ? nullptr : made_from->rows[old_row->second].data;
                if (old && std::memcmp(row.data, old, modded->row_size) == 0) {
                    continue;
                }
                const auto found_row = t.at.find(key);
                OutRow* r = found_row == t.at.end() ? nullptr : &t.rows[found_row->second];
                if (!r && old) { // the game has dropped the row since
                    note(e.name, key.first, "", "", name);
                    continue;
                }
                if (!r) { // a row neither the game nor a lower mod has
                    OutRow fresh;
                    fresh.key = key;
                    fresh.row = row;
                    fresh.data = as_now(row);
                    fresh.owner = m;
                    added.push_back(std::move(fresh));
                    ++result.changes[m];
                    continue;
                }
                if (!r->vanilla) { // a lower mod added the same row: the whole row is this one's
                    mdl::Bytes d = as_now(row);
                    if (r->data != d) {
                        clash(e.name, key.first, "", m, r->owner);
                    }
                    r->data = std::move(d);
                    r->owner = m;
                    ++result.changes[m];
                    continue;
                }
                const uint8_t* const vanilla = r->row.data;
                mdl::Bytes whole;
                if (!old) { // the mod's own row, and the game has used its number for something else since
                    whole = as_now(row);
                    note(e.name, key.first, "", name, "");
                }
                if (r->removed) { // a lower mod removed what this one edits: this one wins, the row is back
                    clash(e.name, key.first, "", m, r->owner);
                    r->removed = false;
                    r->data.assign(vanilla, vanilla + size);
                    r->set_by.clear();
                }
                // The mod's row beside the one it changes, both in the same layout.
                const uint8_t* const to = old ? row.data : whole.data();
                const uint8_t* const from = old ? old : vanilla;
                const std::vector<Field>& laid_out = old ? fields : t.fields;
                for (uint32_t f = 0; f < laid_out.size(); ++f) {
                    const Field& field = laid_out[f];
                    if (same_bits(to, from, field)) {
                        continue;
                    }
                    const int place = old ? places[f] : (int)f;
                    if (place < 0) {
                        if (!is_padding(field.name)) {
                            note(e.name, key.first, field.name, "", name);
                        }
                        continue;
                    }
                    const Field& own = t.fields[place];
                    const auto by = r->set_by.find(place);
                    if (by != r->set_by.end() && !same_bits(r->data.data(), own, to, field)) {
                        clash(e.name, key.first, field.name, m, by->second);
                    }
                    copy_bits(r->data.data(), own, to, field);
                    r->set_by[place] = m;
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
    Regulation merged = game->reg;
    merged.bnd = mdl::rebuild_binder(game->reg.bnd, game->entries, changed);
    error = write_regulation(out, merged);
    if (!error.empty()) {
        return fail(error);
    }
    return result;
}
