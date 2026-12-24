#include "manager/core/downloads.h"

#include "manager/core/manager_core.h"
#include "manager/core/updates.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>

namespace mgr {

static bool is_one_of(const std::wstring& name, std::initializer_list<const wchar_t*> list)
{
    return std::any_of(list.begin(), list.end(), [&](const wchar_t* x) { return name == x; });
}

// "Mod\\Parts/x.dcx" -> "mod", "parts", "x.dcx"
static std::vector<std::wstring> path_parts(const std::wstring& path)
{
    std::vector<std::wstring> out;
    for (const auto& part : fs::path(normalize_rel(path))) {
        if (!part.empty() && part != L"." && part != L"\\") {
            out.push_back(part.native());
        }
    }
    return out;
}

bool is_mod_package(const std::vector<std::wstring>& names, bool from_nexus)
{
    bool dll = false, other_game = false;
    for (const std::wstring& name : names) {
        const auto parts = path_parts(name);
        if (parts.empty()) {
            continue;
        }
        const std::wstring& file = parts.back();
        if (is_one_of(file, { L"regulation.bin", L"config_eldenring.toml" }) || file.ends_with(L".dcx") || file.ends_with(L".me3")) {
            return true;
        }
        dll = dll || (file.ends_with(L".dll") && file != L"dinput8.dll" && parts.size() <= 3);
        other_game = other_game || std::any_of(parts.begin(), parts.end(), [](const std::wstring& p) {
            return is_one_of(p, { L"skse", L"f4se", L"nvse", L"obse", L"sfse", L"bepinex", L"melonloader", L"red4ext", L"cyber_engine_tweaks", L"reframework", L"natives", L"ue4ss", L"binaries" });
        });
    }
    return dll && from_nexus && !other_game;
}

static bool holds_mod(const fs::path& file, bool from_nexus)
{
    const auto start = std::chrono::steady_clock::now();
    std::vector<std::wstring> names;
    const bool read = list_archive(file, [&](const std::wstring& name, uint64_t, bool folder) {
        if (!folder) {
            names.push_back(name);
        }
        return names.size() < 5000 && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(1500);
    });
    return read && is_mod_package(names, from_nexus);
}

// "Mod.zip" and "Mod (1).zip", or two versions of one file on Nexus: the newest is enough.
static bool same_download(const Downloaded& a, const Downloaded& b)
{
    const auto plain = [](const Downloaded& d) {
        std::string name = d.name.name;
        if (const size_t at = name.rfind(" ("); !d.name.mod && at != std::string::npos && name.back() == ')'
            && name.find_first_not_of("0123456789", at + 2) == name.size() - 1) {
            name.resize(at);
        }
        return name;
    };
    return a.name.mod == b.name.mod && (a.name.mod || a.size == b.size) && _stricmp(plain(a).c_str(), plain(b).c_str()) == 0;
}

static bool is_installed(const Downloaded& d, const std::vector<Downloaded>& all, const std::vector<NexusName>& have)
{
    bool other_name = false;
    for (const NexusName& h : have) {
        const bool name = same_mod_name(h.name, d.name.name)
            || (!d.name.mod && std::any_of(all.begin(), all.end(), [&](const Downloaded& o) { return same_download(o, d) && same_mod_name(h.name, o.name.name); }));
        const std::string a = version_variant(h.version), b = version_variant(d.name.version);
        const bool comparable = !h.version.empty() && (a.empty() || b.empty() || a == b); // not two variants of a mod
        if (!d.name.mod ? name : h.mod == d.name.mod && comparable && (same_version(h.version, d.name.version) || tag_is_newer(h.version, d.name.version))) {
            if (name) {
                return true;
            }
            other_name = true; // a mod is often named otherwise than its download
        }
    }
    // Then it is this file, unless its page has more of that version here: "Cape" and "Cape Black".
    return other_name && std::none_of(all.begin(), all.end(), [&](const Downloaded& o) {
        return o.name.mod == d.name.mod && same_version(o.name.version, d.name.version) && !same_download(o, d);
    });
}

std::vector<Downloaded> find_downloads(const fs::path& folder, size_t most, const std::vector<NexusName>& have, const std::atomic<bool>& stop)
{
    std::vector<Downloaded> files, out;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        const std::wstring ext = normalize_rel(it->path().extension().native());
        const DWORD attributes = is_one_of(ext, { L".zip", L".7z", L".rar" }) ? GetFileAttributesW(it->path().c_str()) : INVALID_FILE_ATTRIBUTES;
        // A file that is only in the cloud (OneDrive) would be downloaded by opening it.
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN))) {
            continue;
        }
        Downloaded d { it->path(), parse_nexus_name(u8(it->path().stem().native())), it->file_size(e2), it->last_write_time(e2) };
        if (!e2 && d.size) {
            files.push_back(std::move(d));
        }
    }
    std::sort(files.begin(), files.end(), [](const Downloaded& a, const Downloaded& b) { return a.when > b.when; });

    static std::mutex lock;
    static std::map<std::tuple<std::wstring, uint64_t, fs::file_time_type>, bool> known;
    std::lock_guard<std::mutex> hold(lock);
    for (size_t i = 0; i < files.size() && i < 60 && out.size() < most && !stop; ++i) {
        const Downloaded& d = files[i];
        if (is_installed(d, files, have) || std::any_of(out.begin(), out.end(), [&](const Downloaded& newer) { return same_download(newer, d); })) {
            continue;
        }
        const auto key = std::make_tuple(d.file.native(), d.size, d.when);
        auto it = known.find(key);
        if (it == known.end()) {
            it = known.emplace(key, holds_mod(d.file, d.name.mod != 0)).first;
        }
        if (it->second) {
            out.push_back(d);
        }
    }
    return out;
}

} // namespace mgr
