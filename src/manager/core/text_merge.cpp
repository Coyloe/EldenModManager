#include "manager/core/text_merge.h"

#include "manager/lang.h"
#include "manager/core/binder_edit.h"
#include "manager/core/dcx_write.h"

#include <cstring>
#include <fstream>
#include <map>

namespace {

constexpr size_t k_head = 0x28, k_group = 16;
constexpr uintmax_t k_max_file = 64u << 20;   // the game's largest is under 1 MB
constexpr uint32_t k_max_unpacked = 256u << 20;
constexpr int64_t k_max_texts = 2000000;

template <class T> bool get(mdl::View in, uint64_t off, T& out)
{
    if (off > in.size() || in.size() - off < sizeof(T)) {
        return false;
    }
    std::memcpy(&out, in.data() + off, sizeof(T));
    return true;
}

template <class T> void put(mdl::Bytes& b, size_t off, T v)
{
    std::memcpy(b.data() + off, &v, sizeof(v));
}

using Text = std::optional<std::u16string>; // nullopt: the id is there without a text
using Texts = std::map<int32_t, Text>;

// An .fmg table: a 0x28 header, groups of consecutive ids, one 64-bit offset per id (0: no text), UTF-16 texts.
std::optional<Texts> read_fmg(mdl::View d)
{
    int32_t groups = 0, count = 0;
    int64_t offsets = 0;
    if (d.size() < k_head || d[1] || d[2] != 2 || d[8] != 1 || !get(d, 0x0c, groups) || !get(d, 0x10, count) || !get(d, 0x18, offsets) ||
        groups < 0 || count < 0 || count > k_max_texts || offsets < 0) {
        return std::nullopt;
    }
    Texts out;
    for (int32_t g = 0; g < groups; ++g) {
        const uint64_t p = k_head + (uint64_t)g * k_group;
        int32_t index = 0, first = 0, last = 0;
        if (!get(d, p, index) || !get(d, p + 4, first) || !get(d, p + 8, last) || index < 0 || last < first || (int64_t)last - first >= count ||
            (int64_t)index + last - first >= count) {
            return std::nullopt;
        }
        for (int64_t i = 0; i <= (int64_t)last - first; ++i) {
            int64_t at = 0;
            if (!get(d, (uint64_t)offsets + (uint64_t)(index + i) * 8, at) || at < 0) {
                return std::nullopt;
            }
            Text text;
            if (at) {
                text.emplace();
                for (char16_t c = 0;; at += 2) {
                    if (!get(d, (uint64_t)at, c)) {
                        return std::nullopt;
                    }
                    if (!c) {
                        break;
                    }
                    *text += c;
                }
            }
            out.emplace((int32_t)(first + i), std::move(text)); // a repeated id: the first one counts, as in the game
        }
    }
    return out;
}

mdl::Bytes write_fmg(mdl::View original, const Texts& texts)
{
    struct Group {
        int32_t index, first, last;
    };
    std::vector<Group> groups;
    int32_t n = 0;
    for (const auto& [id, text] : texts) {
        if (groups.empty() || (int64_t)groups.back().last + 1 != id) {
            groups.push_back({ n, id, id });
        }
        groups.back().last = id;
        ++n;
    }
    mdl::Bytes out(original.begin(), original.begin() + k_head);
    const size_t offsets = k_head + groups.size() * k_group;
    out.resize(offsets + texts.size() * 8);
    for (size_t g = 0; g < groups.size(); ++g) {
        put(out, k_head + g * k_group, groups[g]);
    }
    size_t i = 0;
    for (const auto& [id, text] : texts) {
        if (text) {
            put(out, offsets + i * 8, (int64_t)out.size());
            const auto* p = (const uint8_t*)text->c_str();
            out.insert(out.end(), p, p + (text->size() + 1) * 2);
        }
        ++i;
    }
    out.resize((out.size() + 3) / 4 * 4);
    put(out, 0x04, (int32_t)out.size());
    put(out, 0x0c, (int32_t)groups.size());
    put(out, 0x10, (int32_t)texts.size());
    put(out, 0x18, (int64_t)offsets);
    return out;
}

// The size the file claims is allocated before unpacking: a damaged one must not ask for gigabytes.
std::optional<mdl::Bytes> unpack(const mdl::Bytes& raw, const fs::path& oodle_dll)
{
    uint32_t claimed = 0;
    if (!get(raw, 0x1c, claimed) || _byteswap_ulong(claimed) > k_max_unpacked) {
        return std::nullopt;
    }
    return mdl::dcx_decompress(raw, oodle_dll);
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

struct Table {
    Texts game, out;
    std::map<int32_t, size_t> set_by; // id -> mod
};

} // namespace

std::optional<mdl::Bytes> merge_texts(const mdl::Bytes& game, const std::vector<TextSource>& sources, const std::vector<std::string>& names,
    const std::string& language, const fs::path& oodle_dll, MergeResult& result, std::string& error)
{
    const auto bnd = unpack(game, oodle_dll);
    const auto entries = bnd ? mdl::binder_entries(*bnd) : std::vector<mdl::BinderEntry> {};
    if (!bnd || !mdl::binder_rebuildable(*bnd, entries)) {
        error = tx("Oyunun yazı dosyasının düzeni tanınmıyor.", "The layout of the game's text file is not recognised.");
        return std::nullopt;
    }
    std::map<int32_t, size_t> by_id;
    for (size_t i = 0; i < entries.size(); ++i) {
        by_id[entries[i].id] = i;
    }
    std::map<size_t, Table> tables; // only those some mod changes
    std::vector<size_t> changes(names.size(), 0);
    std::vector<MergeClash> clashes;
    size_t clash_count = 0;
    // Lowest priority first, so a later write is the one that wins.
    for (auto source = sources.rbegin(); source != sources.rend(); ++source) {
        const size_t m = source->mod;
        const auto raw = read_whole(source->file);
        const auto modded = raw ? unpack(*raw, oodle_dll) : std::nullopt;
        const auto theirs = modded ? mdl::binder_entries(*modded) : std::vector<mdl::BinderEntry> {};
        if (theirs.empty()) {
            error = names[m] + tx(": yazı dosyası okunamadı.", ": its text file could not be read.");
            return std::nullopt;
        }
        for (const mdl::BinderEntry& e : theirs) {
            const auto found = by_id.find(e.id);
            const mdl::View view = mdl::View(*modded).subspan(e.offset, e.size);
            const mdl::View ours = found == by_id.end() ? mdl::View {} : mdl::View(*bnd).subspan(entries[found->second].offset, entries[found->second].size);
            if (found != by_id.end() && std::equal(view.begin(), view.end(), ours.begin(), ours.end())) {
                continue;
            }
            const auto texts = read_fmg(view);
            auto t = tables.end();
            if (texts && found != by_id.end()) {
                t = tables.find(found->second);
                if (t == tables.end()) {
                    if (auto parsed = read_fmg(ours)) {
                        t = tables.emplace(found->second, Table { *parsed, *parsed, {} }).first;
                    }
                }
            }
            if (t == tables.end()) {
                error = names[m] + ": " + e.name + tx(" tablosunun düzeni tanınmıyor.", " has a layout this version does not know.");
                return std::nullopt;
            }
            for (const auto& [id, text] : *texts) {
                const auto vanilla = t->second.game.find(id);
                if (!text || (vanilla != t->second.game.end() && vanilla->second == text)) {
                    continue;
                }
                Text& now = t->second.out[id];
                const auto by = t->second.set_by.find(id);
                if (by != t->second.set_by.end() && now != text) {
                    ++clash_count;
                    const std::string& file = entries[t->first].name;
                    clashes.push_back({ file.substr(0, file.rfind('.')) + " (" + language + ")", id, k_text_field, names[m], names[by->second] });
                }
                now = text;
                t->second.set_by[id] = m;
                ++changes[m];
            }
        }
    }
    std::map<size_t, mdl::Bytes> changed;
    for (const auto& [index, t] : tables) {
        if (!t.set_by.empty()) {
            changed[index] = write_fmg(mdl::View(*bnd).subspan(entries[index].offset, entries[index].size), t.out);
        }
    }
    auto out = mdl::dcx_compress(game, mdl::rebuild_binder(*bnd, entries, changed), oodle_dll);
    if (!out) {
        error = tx("Birleştirilen yazılar paketlenemedi.", "The combined texts could not be packed.");
        return std::nullopt;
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
