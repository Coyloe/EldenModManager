// Settings files of installed mods, edited inside the manager.
#include "manager/lang.h"
#include "manager/core/manager_core.h"

#include <algorithm>
#include <fstream>

namespace mgr {

namespace {

constexpr size_t k_max_config = 256u << 10;

bool is_config(const fs::path& p)
{
    const std::wstring ext = normalize_rel(p.extension().native()); // lowercases
    return ext == L".ini" || ext == L".toml";
}

std::optional<std::string> read_raw(const fs::path& file)
{
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || size > k_max_config || !in) {
        return std::nullopt;
    }
    std::string s((std::istreambuf_iterator<char>(in)), {});
    if (s.find('\0') != std::string::npos) { // UTF-16 or binary: a text box would cut it short
        return std::nullopt;
    }
    return s;
}

} // namespace

std::vector<fs::path> mod_config_files(const ModEntry& mod)
{
    std::vector<fs::path> out;
    std::error_code ec;
    fs::path folder = mod.path;
    if (mod.kind == ModKind::Dll) {
        for (const wchar_t* ext : { L".ini", L".toml" }) {
            fs::path beside = mod.path;
            if (fs::is_regular_file(beside.replace_extension(ext), ec)) {
                out.push_back(beside);
            }
        }
        folder.replace_extension(); // the DLL's own folder
    }
    const size_t first = out.size();
    std::vector<fs::path> folders { folder };
    if (mod.kind == ModKind::Dll) {
        const fs::path game = mod.path.parent_path().parent_path();
        for (const auto& part : mod_parts(game, read_ini(game / L"mod_loader_config.ini"), mod)) {
            if (fs::is_directory(part, ec)) {
                folders.push_back(part);
            } else if (is_config(part)) {
                out.push_back(part);
            }
        }
    }
    for (const auto& dir : folders) {
        std::error_code e2;
        for (fs::recursive_directory_iterator it(dir, e2), end; !e2 && it != end && out.size() < 12; it.increment(e2)) {
            if (it->is_regular_file(ec) && is_config(it->path())) {
                out.push_back(it->path());
            }
        }
    }
    std::sort(out.begin() + first, out.end());
    return out;
}

std::optional<std::string> read_config_text(const fs::path& file)
{
    auto s = read_raw(file);
    if (s) {
        std::erase(*s, '\r');
    }
    return s;
}

std::string write_config_text(const fs::path& file, const std::string& text)
{
    const auto failed = [] {
        return std::string(tx("Ayar dosyası kaydedilemedi (kilitli veya yazma izni yok).", "Could not save the settings file (locked or no write permission)."));
    };
    const auto old = read_raw(file);
    if (!old) {
        return failed();
    }
    std::string body;
    const bool crlf = old->find("\r\n") != std::string::npos;
    for (const char c : text) {
        if (c == '\r') {
            continue;
        }
        if (c == '\n' && crlf) {
            body += '\r';
        }
        body += c;
    }
    std::error_code ec;
    fs::path backup = file, temp = file;
    backup += L".bak";
    temp += L".tmp";
    if (!fs::exists(backup, ec)) {
        fs::copy_file(file, backup, ec);
        if (ec) {
            return failed();
        }
    }
    {
        std::ofstream o(temp, std::ios::binary | std::ios::trunc);
        o.write(body.data(), (std::streamsize)body.size());
        if (!o.flush()) {
            o.close();
            fs::remove(temp, ec);
            return failed();
        }
    }
    fs::rename(temp, file, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        return failed();
    }
    return "";
}

} // namespace mgr
