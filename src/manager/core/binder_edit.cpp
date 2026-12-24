#include "manager/core/binder_edit.h"

#include <algorithm>
#include <cstring>

namespace mdl {

namespace {

constexpr size_t k_head = 0x40, k_entry = 36;
constexpr size_t k_tpf_head = 16, k_tpf_entry = 20;
constexpr int32_t k_max_files = 100000;
constexpr uint64_t k_max_size = 0x7fffffff;

template <class T> void put(uint8_t* p, T v)
{
    std::memcpy(p, &v, sizeof(T));
}

template <class T> void add(Bytes& out, T v)
{
    const auto* p = (const uint8_t*)&v;
    out.insert(out.end(), p, p + sizeof(T));
}

template <class T> T at(View in, size_t off) // off was checked
{
    T v;
    std::memcpy(&v, in.data() + off, sizeof(T));
    return v;
}

// A UTF-16 name; nullopt when it runs out of the file.
std::optional<std::wstring> name_at(View in, size_t off)
{
    std::wstring out;
    for (; off + 2 <= in.size(); off += 2) {
        const auto c = at<uint16_t>(in, off);
        if (!c) {
            return out;
        }
        out += (wchar_t)c;
    }
    return std::nullopt;
}

std::optional<Pack> open_binder(View d)
{
    const auto count = at<int32_t>(d, 0x0c);
    // ids, names, both sizes and 32-bit places: what 36 bytes hold
    if (d[0x09] || !d[0x30] || at<int64_t>(d, 0x20) != k_entry || (binder_format(d) & 0x3e) != 0x2e || count < 0 || count > k_max_files
        || k_head + count * k_entry > d.size()) {
        return std::nullopt;
    }
    Pack out { false, Bytes(d.begin(), d.begin() + k_head), {} };
    out.files.reserve(count);
    for (int32_t i = 0; i < count; ++i) {
        const size_t p = k_head + i * k_entry;
        const auto size = at<int64_t>(d, p + 8);
        const auto from = at<uint32_t>(d, p + 24);
        auto name = name_at(d, at<uint32_t>(d, p + 32));
        if (size < 0 || size != at<int64_t>(d, p + 16) || from > d.size() || (uint64_t)size > d.size() - from || !name) {
            return std::nullopt; // two sizes: packed once more inside, which the game's own never are
        }
        out.files.push_back({ std::move(*name), at<int32_t>(d, p + 28), { d[p], d[p + 1], d[p + 2], d[p + 3] }, d.subspan(from, (size_t)size) });
    }
    return out;
}

std::optional<Pack> open_textures(View d)
{
    const auto count = at<int32_t>(d, 8);
    if (d[12] || d[14] != 1 || count < 0 || count > k_max_files || k_tpf_head + count * k_tpf_entry > d.size()) { // platform 0: PC, names 1: UTF-16
        return std::nullopt;
    }
    Pack out { true, Bytes(d.begin(), d.begin() + k_tpf_head), {} };
    for (int32_t i = 0; i < count; ++i) {
        const size_t p = k_tpf_head + i * k_tpf_entry;
        const auto from = at<uint32_t>(d, p), size = at<uint32_t>(d, p + 4);
        auto name = name_at(d, at<uint32_t>(d, p + 12));
        if (from > d.size() || size > d.size() - from || !name || at<uint32_t>(d, p + 16)) { // nonzero: more fields follow
            return std::nullopt;
        }
        out.files.push_back({ std::move(*name), -1, { d[p + 8], d[p + 9], d[p + 10], d[p + 11] }, d.subspan(from, size) });
    }
    return out;
}

// The game looks a file up by the hash of its lower-case path with forward slashes, which starts with one.
uint32_t name_hash(const std::wstring& name)
{
    uint32_t h = name.starts_with(L'\\') || name.starts_with(L'/') ? 0 : L'/';
    for (const wchar_t c : name) {
        h = h * 37 + (c == L'\\' ? L'/' : c >= L'A' && c <= L'Z' ? c + 32 : c);
    }
    return h;
}

// The table behind the names: hash groups (a prime number of them, about seven names each), then every hash with its file.
void add_name_table(Bytes& out, const std::vector<Pack::File>& files)
{
    auto groups = (uint32_t)files.size() / 7;
    const auto prime = [](uint32_t n) {
        for (uint32_t i = 2; i * i <= n; ++i) {
            if (n % i == 0) {
                return false;
            }
        }
        return n > 1;
    };
    while (!prime(groups)) {
        ++groups;
    }
    std::vector<std::vector<std::pair<uint32_t, int32_t>>> table(groups);
    for (size_t i = 0; i < files.size(); ++i) {
        const uint32_t h = name_hash(files[i].name);
        table[h % groups].push_back({ h, (int32_t)i });
    }
    add(out, (int64_t)(out.size() + 16 + groups * 8));
    add(out, groups);
    out.insert(out.end(), { 0x10, 8, 8, 0 });
    int32_t first = 0;
    for (auto& group : table) {
        std::sort(group.begin(), group.end());
        add(out, (int32_t)group.size());
        add(out, first);
        first += (int32_t)group.size();
    }
    for (const auto& group : table) {
        for (const auto& [hash, file] : group) {
            add(out, hash);
            add(out, file);
        }
    }
}

// Everything before the files themselves. places: where each file goes; end: where the last one ends.
Bytes write_start(const Pack& pack, std::vector<uint64_t>& places, uint64_t& end)
{
    const size_t entry = pack.textures ? k_tpf_entry : k_entry;
    Bytes out = pack.head;
    out.resize(out.size() + pack.files.size() * entry);
    std::vector<uint32_t> names;
    for (const Pack::File& f : pack.files) {
        names.push_back((uint32_t)out.size());
        const auto* p = (const uint8_t*)f.name.c_str();
        out.insert(out.end(), p, p + (f.name.size() + 1) * 2);
    }
    if (!pack.textures) {
        out.resize((out.size() + 7) / 8 * 8);
        const size_t table = out.size();
        add_name_table(out, pack.files);
        put(out.data() + 0x0c, (int32_t)pack.files.size());
        put(out.data() + 0x28, (int64_t)out.size());
        put(out.data() + 0x38, (int64_t)table);
    }
    end = out.size();
    const uint64_t step = pack.textures ? 1 : 16;
    for (size_t i = 0; i < pack.files.size(); ++i) {
        const Pack::File& f = pack.files[i];
        if (!f.data.empty()) {
            end = (end + step - 1) / step * step;
        }
        places.push_back(end);
        uint8_t* p = out.data() + pack.head.size() + i * entry;
        if (pack.textures) {
            put(p, (uint32_t)end);
            put(p + 4, (uint32_t)f.data.size());
            put(p + 8, f.kind);
            put(p + 12, names[i]);
        } else {
            put(p, f.kind);
            put(p + 4, (int32_t)-1);
            put(p + 8, (int64_t)f.data.size());
            put(p + 16, (int64_t)f.data.size());
            put(p + 24, (uint32_t)end);
            put(p + 28, f.id);
            put(p + 32, names[i]);
        }
        end += f.data.size();
    }
    if (pack.textures) {
        put(out.data() + 4, (uint32_t)(end - out.size()));
        put(out.data() + 8, (int32_t)pack.files.size());
    }
    return out;
}

} // namespace

std::vector<BinderEntry> binder_entries(const Bytes& bnd)
{
    std::vector<BinderEntry> out;
    const auto files = read_bnd4(bnd); // bounds-checked
    int64_t header_size = 0;
    if (!files.empty()) {
        std::memcpy(&header_size, bnd.data() + 0x20, sizeof(header_size));
    }
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string& n = files[i].name;
        const size_t slash = n.find_last_of("\\/");
        int32_t id = -1;
        if (header_size == k_entry && k_head + (i + 1) * k_entry <= bnd.size()) {
            std::memcpy(&id, bnd.data() + k_head + i * k_entry + 28, sizeof(id));
        }
        out.push_back({ k_head + i * k_entry, (size_t)(files[i].data.data() - bnd.data()), files[i].data.size(), id,
            n.substr(slash == std::string::npos ? 0 : slash + 1) });
    }
    return out;
}

bool binder_rebuildable(const Bytes& bnd, const std::vector<BinderEntry>& entries)
{
    int64_t header_size = 0;
    if (entries.empty() || bnd.size() < k_head) {
        return false;
    }
    std::memcpy(&header_size, bnd.data() + 0x20, sizeof(header_size));
    if (header_size != k_entry || k_head + entries.size() * k_entry > entries.front().offset) {
        return false;
    }
    for (size_t i = 1; i < entries.size(); ++i) {
        if (entries[i].offset < entries[i - 1].offset + entries[i - 1].size) {
            return false;
        }
    }
    return true;
}

Bytes rebuild_binder(const Bytes& bnd, const std::vector<BinderEntry>& entries, const std::map<size_t, Bytes>& changed)
{
    Bytes out(bnd.begin(), bnd.begin() + entries.front().offset);
    for (size_t i = 0; i < entries.size(); ++i) {
        const BinderEntry& e = entries[i];
        out.resize((out.size() + 15) / 16 * 16);
        const auto it = changed.find(i);
        const View data = it != changed.end() ? View(it->second) : View(bnd).subspan(e.offset, e.size);
        put(out.data() + e.header + 8, (int64_t)data.size());
        put(out.data() + e.header + 16, (int64_t)data.size());
        put(out.data() + e.header + 24, (uint32_t)out.size());
        out.insert(out.end(), data.begin(), data.end());
    }
    return out;
}

std::optional<Pack> open_pack(View data)
{
    if (data.size() >= k_head && std::memcmp(data.data(), "BND4", 4) == 0) {
        return open_binder(data);
    }
    if (data.size() >= k_tpf_head && std::memcmp(data.data(), "TPF\0", 4) == 0) {
        return open_textures(data);
    }
    return std::nullopt;
}

std::optional<Bytes> write_pack(const Pack& pack)
{
    std::vector<uint64_t> places;
    uint64_t end = 0;
    Bytes out = write_start(pack, places, end);
    if (end > k_max_size || pack.files.size() > k_max_files) {
        return std::nullopt;
    }
    out.resize((size_t)end);
    for (size_t i = 0; i < pack.files.size(); ++i) {
        if (const View& data = pack.files[i].data; !data.empty()) {
            std::memcpy(out.data() + places[i], data.data(), data.size());
        }
    }
    return out;
}

bool same_layout(const Pack& pack, View original)
{
    std::vector<uint64_t> places;
    uint64_t end = 0;
    const Bytes start = write_start(pack, places, end);
    return end == original.size() && start.size() <= original.size() && std::equal(start.begin(), start.end(), original.begin());
}

} // namespace mdl
