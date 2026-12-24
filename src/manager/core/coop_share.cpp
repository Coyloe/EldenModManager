#include "coop_share.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>

namespace mgr {

namespace {

constexpr std::string_view k_prefix = "EMM1-";
constexpr std::string_view k_digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr size_t k_max_code = 64 * 1024;

const char* const k_switches[] = { "allow_invaders", "death_debuffs", "allow_summons", "always_spectate_on_death" };
const char* const k_scaling[] = { "enemy_health_scaling", "enemy_damage_scaling", "enemy_posture_scaling",
    "boss_health_scaling", "boss_damage_scaling", "boss_posture_scaling" };

// FNV-1a: tells two friends' files apart; not a defence against someone faking one.
struct Fnv {
    uint64_t h = 1469598103934665603ull;
    void add(const void* data, size_t n)
    {
        for (size_t i = 0; i < n; ++i) {
            h = (h ^ ((const unsigned char*)data)[i]) * 1099511628211ull;
        }
    }
    void add_file(const fs::path& file)
    {
        std::ifstream f(file, std::ios::binary);
        char buf[64 * 1024];
        while (f.read(buf, sizeof buf) || f.gcount()) {
            add(buf, (size_t)f.gcount());
        }
    }
    std::string hex() const
    {
        char out[17];
        snprintf(out, sizeof out, "%016llx", (unsigned long long)h);
        return out;
    }
};

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

std::string file_print(const fs::path& file)
{
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        return "";
    }
    Fnv f;
    f.add_file(file);
    return f.hex();
}

// Per-user files (settings, logs, backups, switched-off files) do not count.
bool personal(const fs::path& file)
{
    const std::string e = lower(u8(file.extension().native()));
    return e == ".ini" || e == ".toml" || e == ".me3" || e == ".log" || e == ".bak" || e == ".disabled" || e == ".txt";
}

std::string mod_print(const ModEntry& mod)
{
    if (mod.kind == ModKind::Dll) {
        return file_print(mod.path);
    }
    std::vector<std::pair<std::string, fs::path>> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(mod.path, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && !personal(it->path())) {
            files.emplace_back(lower(u8(it->path().lexically_relative(mod.path).generic_wstring())), it->path());
        }
    }
    std::sort(files.begin(), files.end());
    Fnv f;
    for (const auto& [rel, path] : files) {
        std::error_code e2;
        const uint64_t size = fs::file_size(path, e2);
        f.add(rel.c_str(), rel.size() + 1);
        f.add(&size, sizeof size);
        const std::string ext = lower(u8(path.extension().native()));
        if (ext == ".dll" || ext == ".bin") {
            f.add_file(path);
        }
    }
    return f.hex();
}

std::string base64(std::string_view in)
{
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (unsigned char c : in) {
        acc = (acc << 8) | c;
        for (bits += 8; bits >= 6; bits -= 6) {
            out += k_digits[(acc >> (bits - 6)) & 63];
        }
    }
    if (bits) {
        out += k_digits[(acc << (6 - bits)) & 63];
    }
    return out;
}

} // namespace

CoopValues safe_coop_settings(const CoopValues& values)
{
    CoopValues out;
    for (const char* key : k_switches) {
        if (const auto it = values.find(key); it != values.end() && (it->second == "0" || it->second == "1")) {
            out.insert(*it);
        }
    }
    for (const char* key : k_scaling) {
        if (const auto it = values.find(key); it != values.end() && !it->second.empty() && it->second.size() <= 4
            && std::all_of(it->second.begin(), it->second.end(), [](unsigned char c) { return std::isdigit(c); })) {
            out.insert(*it);
        }
    }
    if (const auto it = values.find("cooppassword"); it != values.end() && !it->second.empty() && it->second.size() <= 120
        && std::none_of(it->second.begin(), it->second.end(), [](unsigned char c) { return c < 32 || c == 127; })) {
        out.insert(*it);
    }
    return out;
}

CoopProfile local_coop_profile(const fs::path& game_dir, const std::vector<ModEntry>& coop_mods, const std::string& game_version)
{
    CoopProfile p;
    p.game = game_version;
    p.coop = file_print(game_dir / L"SeamlessCoop" / L"ersc.dll");
    p.settings = safe_coop_settings(read_coop_settings(game_dir));
    for (const auto& m : coop_mods) {
        if (!m.enabled) {
            continue;
        }
        p.mods.emplace_back(m.name, mod_print(m));
        if (p.regulation.empty() && m.kind == ModKind::Files) { // the list is in priority order: the first one wins
            p.regulation = file_print(m.path / L"regulation.bin");
        }
    }
    if (p.regulation.empty()) {
        p.regulation = file_print(game_dir / L"regulation.bin");
    }
    return p;
}

std::string encode_invite(const CoopProfile& profile)
{
    std::string text = "game=" + profile.game + "\ncoop=" + profile.coop + "\nreg=" + profile.regulation + "\n";
    for (const auto& [key, value] : profile.settings) {
        text += "s." + key + "=" + value + "\n";
    }
    for (const auto& [name, print] : profile.mods) {
        text += "m." + print + "=" + name + "\n";
    }
    return std::string(k_prefix) + base64(text);
}

std::optional<CoopProfile> decode_invite(std::string_view text)
{
    const size_t at = text.find(k_prefix);
    if (at == std::string_view::npos || text.size() > k_max_code) {
        return std::nullopt;
    }
    std::string plain;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : text.substr(at + k_prefix.size())) {
        if (std::isspace((unsigned char)c)) {
            continue;
        }
        const size_t v = k_digits.find(c);
        if (v == std::string_view::npos) {
            break;
        }
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            plain += (char)((acc >> bits) & 255);
        }
    }
    CoopProfile p;
    CoopValues settings;
    bool has_game = false;
    for (size_t from = 0; from < plain.size();) {
        size_t end = plain.find('\n', from);
        if (end == std::string::npos) {
            break; // a cut-off last line is not used
        }
        const std::string line = plain.substr(from, end - from);
        from = end + 1;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "game") {
            p.game = value;
            has_game = true;
        } else if (key == "coop") {
            p.coop = value;
        } else if (key == "reg") {
            p.regulation = value;
        } else if (key.rfind("s.", 0) == 0) {
            settings[key.substr(2)] = value;
        } else if (key.rfind("m.", 0) == 0 && !value.empty()) {
            p.mods.emplace_back(value, key.substr(2));
        }
    }
    if (!has_game) {
        return std::nullopt;
    }
    p.settings = safe_coop_settings(settings);
    return p;
}

std::vector<CoopDifference> compare_coop(const CoopProfile& mine, const CoopProfile& theirs)
{
    std::vector<CoopDifference> out;
    if (mine.game != theirs.game) {
        out.push_back({ CoopDifference::Game, "" });
    }
    if (mine.coop != theirs.coop) {
        out.push_back({ CoopDifference::Coop, "" });
    }
    if (mine.regulation != theirs.regulation) {
        out.push_back({ CoopDifference::Regulation, "" });
    }
    const auto find = [](const CoopProfile& p, const std::string& name) -> const std::string* {
        for (const auto& [n, print] : p.mods) {
            if (lower(n) == lower(name)) {
                return &print;
            }
        }
        return nullptr;
    };
    for (const auto& [name, print] : mine.mods) {
        const std::string* other = find(theirs, name);
        if (!other) {
            out.push_back({ CoopDifference::OnlyMine, name });
        } else if (*other != print) {
            out.push_back({ CoopDifference::ModDiffers, name });
        }
    }
    for (const auto& [name, print] : theirs.mods) {
        if (!find(mine, name)) {
            out.push_back({ CoopDifference::OnlyTheirs, name });
        }
    }
    return out;
}

} // namespace mgr
