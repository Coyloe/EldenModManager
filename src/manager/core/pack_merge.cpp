#include "manager/core/pack_merge.h"

#include "manager/lang.h"
#include "manager/core/binder_edit.h"
#include "manager/core/dcx_write.h"
#include "manager/core/tae_merge.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <set>

namespace {

constexpr uintmax_t k_max_file = 1u << 30; // the game's largest is under 100 MB

struct Opened {
    mdl::Bytes data;
    mdl::Pack pack; // its files point into data, which keeps its place when moved
};

std::optional<Opened> open(const mdl::Bytes& raw, const fs::path& oodle_dll)
{
    auto data = mdl::dcx_decompress(raw, oodle_dll);
    auto pack = data ? mdl::open_pack(*data) : std::nullopt;
    if (!pack) {
        return std::nullopt;
    }
    return Opened { std::move(*data), std::move(*pack) };
}

std::optional<mdl::Bytes> read_whole(const fs::path& file)
{
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || !in || size > k_max_file) {
        return std::nullopt;
    }
    mdl::Bytes data((size_t)size);
    if (!in.read((char*)data.data(), data.size())) {
        return std::nullopt;
    }
    return data;
}

// What an inner file is known by: the last folders of its path and its name, since the paths start at some folder of whoever
// packed them. depth 0: the name without its ending, which "SB_Icon_00" the texture and the layout have in common.
std::wstring key_of(const std::wstring& name, int depth)
{
    std::wstring key = normalize_rel(name);
    size_t from = key.size();
    for (int i = 0; i < std::max(depth, 1) && from != std::wstring::npos && from; ++i) {
        from = key.find_last_of(L'\\', from - 1);
    }
    key.erase(0, from == std::wstring::npos ? 0 : from + 1);
    if (const size_t dot = key.rfind(L'.'); !depth && dot != std::wstring::npos) {
        key.resize(dot);
    }
    return key;
}

// For the clash list, as it was typed: "a25.tae", "SB_Icon_00".
std::string shown_name(const std::wstring& name, bool alone)
{
    std::wstring out = name.substr(name.find_last_of(L"\\/") + 1); // npos + 1: all of it
    if (const size_t dot = out.rfind(L'.'); alone && dot != std::wstring::npos) {
        out.resize(dot);
    }
    return u8(out);
}

using Keys = std::map<std::wstring, size_t>; // key -> index into files

// false when two files share a key.
bool keys_of(const mdl::Pack& pack, int depth, Keys& out)
{
    out.clear();
    for (size_t i = 0; i < pack.files.size(); ++i) {
        out.emplace(key_of(pack.files[i].name, depth), i);
    }
    return out.size() == pack.files.size();
}

bool same(mdl::View a, mdl::View b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
}

struct Piece {
    bool theirs = false; // else the game's, if it has one
    mdl::Pack::File file;
    mdl::Bytes data;
};
struct Taken {
    size_t mod = 0; // the one that changed it
    std::vector<Piece> pieces; // one per part
    std::map<int64_t, size_t> moves; // of a table of moves: those that come from another mod
};

} // namespace

std::optional<std::vector<mdl::Bytes>> merge_packs(std::vector<PackPart> parts, const std::vector<PackSource>& sources, const std::vector<std::string>& names,
    const fs::path& oodle_dll, MergeResult& result, std::string& error)
{
    const bool pair = parts.size() > 1;
    std::vector<Opened> game;
    std::vector<Keys> keys(parts.size());
    std::vector<int> depth(parts.size(), pair ? 0 : 2); // a folder and the name; more where the game itself has two of those
    for (size_t p = 0; p < parts.size(); ++p) {
        auto opened = open(parts[p].game, oodle_dll);
        bool clear = opened && keys_of(opened->pack, depth[p], keys[p]);
        while (opened && !clear && !pair && depth[p] < 12) {
            clear = keys_of(opened->pack, ++depth[p], keys[p]);
        }
        // Only a file this version would write byte for byte the way the game has it is written at all.
        if (!clear || !mdl::same_layout(opened->pack, opened->data)) {
            error = tx("oyundaki düzeni tanınmıyor.", "its layout in the game is not recognised.");
            return std::nullopt;
        }
        game.push_back(std::move(*opened));
        parts[p].game.resize(0x4c); // the rest was only needed to unpack it
        parts[p].game.shrink_to_fit();
    }
    const auto original = [&](size_t part, const std::wstring& key) {
        const auto it = keys[part].find(key);
        return it == keys[part].end() ? nullptr : &game[part].pack.files[it->second];
    };
    std::map<std::wstring, Taken> taken;
    std::vector<size_t> changes(names.size(), 0);
    std::vector<MergeClash> clashes;
    size_t clash_count = 0;
    // One mod in memory at a time: the effects alone are 375 MB unpacked. Winner first, so only what is used gets copied.
    for (const PackSource& source : sources) {
        std::vector<std::optional<Opened>> theirs(parts.size());
        std::map<std::wstring, std::vector<const mdl::Pack::File*>> units;
        for (size_t p = 0; p < parts.size(); ++p) {
            if (source.files[p].empty()) {
                continue;
            }
            const auto raw = read_whole(source.files[p]);
            theirs[p] = raw ? open(*raw, oodle_dll) : std::nullopt;
            if (!theirs[p]) {
                error = names[source.mod] + tx(": dosya okunamadı.", ": the file could not be read.");
                return std::nullopt;
            }
            Keys own;
            keys_of(theirs[p]->pack, depth[p], own);
            for (const auto& [key, i] : own) {
                units.try_emplace(key, parts.size(), nullptr).first->second[p] = &theirs[p]->pack.files[i];
            }
        }
        for (const auto& [key, files] : units) {
            const auto differs = [&, &key = key, &files = files](size_t p) {
                const mdl::Pack::File* vanilla = original(p, key);
                return files[p] && (!vanilla || !same(files[p]->data, vanilla->data));
            };
            bool changed = false;
            for (size_t p = 0; p < parts.size(); ++p) {
                changed = changed || differs(p);
            }
            if (!changed) {
                continue;
            }
            ++changes[source.mod];
            const auto [it, first] = taken.try_emplace(key);
            Taken& t = it->second;
            if (first) {
                t.mod = source.mod;
                t.pieces.resize(parts.size());
                for (size_t p = 0; p < parts.size(); ++p) {
                    if (differs(p)) {
                        t.pieces[p] = { true, *files[p], mdl::Bytes(files[p]->data.begin(), files[p]->data.end()) };
                        t.pieces[p].file.data = {}; // points into this mod's file, which is gone after its turn
                    }
                }
                continue;
            }
            // A table of moves both have changed is merged move by move.
            const mdl::Pack::File* table = pair ? nullptr : original(0, key);
            if (auto both = table && is_tae(table->data) ? merge_tae(table->data, t.pieces[0].data, files[0]->data) : std::nullopt) {
                for (const int64_t move : both->clashes) {
                    const auto from = t.moves.find(move);
                    ++clash_count;
                    clashes.push_back({ parts[0].name, (int32_t)move, shown_name(files[0]->name, false), names[from == t.moves.end() ? t.mod : from->second], names[source.mod] });
                }
                for (const int64_t move : both->taken) {
                    t.moves[move] = source.mod;
                }
                if (!both->taken.empty()) {
                    t.pieces[0].data = std::move(both->data);
                }
                continue;
            }
            for (size_t p = 0; p < parts.size(); ++p) {
                const mdl::Pack::File* vanilla = original(p, key);
                const mdl::View game_data = vanilla ? vanilla->data : mdl::View {};
                if (!same(differs(p) ? files[p]->data : game_data, t.pieces[p].theirs ? mdl::View(t.pieces[p].data) : game_data)) {
                    const mdl::Pack::File& shown = **std::find_if(files.begin(), files.end(), [](const auto* f) { return f != nullptr; });
                    ++clash_count;
                    clashes.push_back({ parts[p].name, k_no_row, shown_name(shown.name, pair), names[t.mod], names[source.mod] });
                    break;
                }
            }
        }
    }
    std::vector<mdl::Bytes> out;
    for (size_t p = 0; p < parts.size(); ++p) {
        mdl::Pack& pack = game[p].pack;
        std::vector<mdl::Pack::File> added;
        for (auto& [key, t] : taken) {
            Piece& piece = t.pieces[p];
            if (!piece.theirs) {
                continue;
            }
            piece.file.data = piece.data;
            if (const auto it = keys[p].find(key); it != keys[p].end()) {
                mdl::Pack::File& f = pack.files[it->second];
                f.data = piece.data;
                if (pack.textures) {
                    f.kind = piece.file.kind; // a texture's format goes with its picture
                }
            } else {
                added.push_back(piece.file);
            }
        }
        if (!pack.textures && !added.empty() && !pack.files.empty()) {
            // Numbers stay unique: two mods that each add a file often give it the same next number.
            std::set<int32_t> used;
            for (const mdl::Pack::File& f : pack.files) {
                used.insert(f.id);
            }
            std::stable_sort(added.begin(), added.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
            int64_t next = INT32_MIN;
            for (mdl::Pack::File& f : added) {
                next = std::max<int64_t>(next, f.id);
                while (next <= INT32_MAX && used.count((int32_t)next)) {
                    ++next;
                }
                if (next > INT32_MAX) {
                    error = tx("içindeki dosyalara numara kalmadı.", "there are no numbers left for the files in it.");
                    return std::nullopt;
                }
                f.id = (int32_t)next;
                f.kind = pack.files.front().kind; // the flags' bit order is the binder's own
                used.insert(f.id);
            }
        }
        const bool sorted = !pack.textures && std::is_sorted(pack.files.begin(), pack.files.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
        pack.files.insert(pack.files.end(), added.begin(), added.end());
        if (sorted) {
            std::stable_sort(pack.files.begin(), pack.files.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
        }
        const auto whole = mdl::write_pack(pack);
        auto packed = whole ? mdl::dcx_compress(parts[p].game, *whole, oodle_dll) : std::nullopt;
        if (!packed) {
            error = tx("birleştirilen dosya paketlenemedi.", "the combined file could not be packed.");
            return std::nullopt;
        }
        out.push_back(std::move(*packed));
    }
    for (size_t i = 0; i < changes.size(); ++i) {
        result.changes[i] += changes[i];
    }
    result.clash_count += clash_count;
    for (MergeClash& c : clashes) {
        if (result.clashes.size() < k_max_listed_clashes) {
            result.clashes.push_back(std::move(c));
        }
    }
    return out;
}
