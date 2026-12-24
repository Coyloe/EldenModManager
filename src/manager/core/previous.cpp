#include "manager/core/previous.h"

#include "manager/lang.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace mgr {

namespace {

struct Info {
    std::string version, when;
    int swapping = 0;                // while swap_previous moves files: 1 the installed ones out, 2 the kept ones in
    std::vector<std::wstring> names; // entries of the mods folder this mod is made of, also those only one of the versions has
};

fs::path root(const fs::path& game_dir) { return game_dir / L"emm_previous"; }

fs::path store(const fs::path& game_dir, ModKind kind, const std::string& name)
{
    return root(game_dir) / ((kind == ModKind::Dll ? L"dll_" : L"files_") + wide(name));
}

constexpr wchar_t k_pending[] = L"new_"; // before the store's own "dll_" / "files_": no mod's name can look like it
fs::path pending(const fs::path& dir) { return dir.parent_path() / (k_pending + dir.filename().native()); }

bool plain_name(const std::wstring& n) // the record is only text: a changed one must not reach outside the mods folder
{
    return !n.empty() && n.find_first_of(L"\\/:") == std::wstring::npos && n.find_first_not_of(L". ") != std::wstring::npos;
}

std::optional<Info> read(const fs::path& dir)
{
    std::ifstream in(dir / L"info.txt", std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    Info i;
    for (std::string line; std::getline(in, line);) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "version") {
            i.version = value;
        } else if (key == "when") {
            i.when = value;
        } else if (key == "swapping") {
            i.swapping = atoi(value.c_str());
        } else if (key == "name" && plain_name(wide(value))) {
            i.names.push_back(wide(value));
        }
    }
    return i.names.empty() ? std::nullopt : std::optional(i);
}

bool write(const fs::path& dir, const Info& i)
{
    std::string version = i.version;
    std::erase_if(version, [](char c) { return (unsigned char)c < 32; });
    std::ostringstream o;
    o << "version=" << version << "\nwhen=" << i.when << "\nswapping=" << i.swapping << "\n";
    for (const auto& n : i.names) {
        o << "name=" << u8(n) << "\n";
    }
    return write_text(dir / L"info.txt", o.str());
}

std::string now_text()
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    return buf;
}

bool move(const fs::path& from, const fs::path& to)
{
    return MoveFileExW(from.c_str(), to.c_str(), 0) != 0; // same drive, never over something
}

bool same_file(const fs::path& a, const fs::path& b)
{
    std::error_code ec, e2;
    if (fs::file_size(a, ec) != fs::file_size(b, e2) || ec || e2) {
        return false;
    }
    std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
    std::vector<char> p(1u << 18), q(1u << 18);
    while (x && y) {
        x.read(p.data(), (std::streamsize)p.size());
        y.read(q.data(), (std::streamsize)q.size());
        if (x.gcount() != y.gcount() || !std::equal(p.begin(), p.begin() + x.gcount(), q.begin())) {
            return false;
        }
    }
    return x.eof() && y.eof();
}

// The files below p with their sizes; p itself when it is a file.
std::vector<std::pair<std::wstring, uintmax_t>> listing(const fs::path& p)
{
    std::vector<std::pair<std::wstring, uintmax_t>> out;
    std::error_code ec;
    if (!fs::is_directory(p, ec)) {
        out.push_back({ L"", fs::file_size(p, ec) });
        return out;
    }
    for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2)) {
            out.push_back({ it->path().lexically_relative(p).native(), it->file_size(e2) });
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool same_tree(const fs::path& a, const fs::path& b)
{
    const auto x = listing(a), y = listing(b);
    return x == y && std::all_of(x.begin(), x.end(), [&](const auto& f) { return f.first.empty() ? same_file(a, b) : same_file(a / f.first, b / f.first); });
}

} // namespace

std::optional<PreviousVersion> previous_version(const fs::path& game_dir, ModKind kind, const std::string& name)
{
    const fs::path dir = store(game_dir, kind, name);
    const auto info = read(dir);
    if (!info) {
        return std::nullopt;
    }
    PreviousVersion p { info->version, info->when, 0 };
    for (const auto& f : listing(dir / L"files")) {
        p.bytes += f.second;
    }
    return p;
}

void keep_previous(const fs::path& game_dir, ModKind kind, const std::string& name, const std::vector<Replaced>& files)
{
    const auto old_of = [](const fs::path& dst) { return fs::path(dst.native() + L".emm-old"); };
    const bool any = std::any_of(files.begin(), files.end(), [](const Replaced& f) { return f.had; });
    if (!any || std::all_of(files.begin(), files.end(), [&](const Replaced& f) { return f.had && same_tree(old_of(f.dst), f.dst); })) {
        return;
    }
    const fs::path dir = store(game_dir, kind, name), fresh = pending(dir);
    std::error_code ec;
    fs::remove_all(fresh, ec);
    fs::create_directories(fresh / L"files", ec);
    Info info { "", now_text(), 0, {} };
    for (const auto& f : files) {
        info.names.push_back(f.dst.filename().native());
    }
    bool ok = !ec && write(fresh, info);
    for (const auto& f : files) {
        ok = ok && (!f.had || move(old_of(f.dst), fresh / L"files" / f.dst.filename()));
    }
    if (!ok) { // the update itself is fine; only half of an old version is worth nothing
        fs::remove_all(fresh, ec);
        return;
    }
    fs::remove_all(dir, ec);
    move(fresh, dir);
}

void set_previous_version(const fs::path& game_dir, ModKind kind, const std::string& name, const std::string& version)
{
    const fs::path dir = store(game_dir, kind, name);
    if (auto info = read(dir)) {
        info->version = version;
        write(dir, *info);
    }
}

std::string swap_previous(const fs::path& game_dir, ModKind kind, const std::string& name, const std::string& now)
{
    const fs::path dir = store(game_dir, kind, name), fresh = pending(dir), mods = game_dir / L"mods";
    const auto info = read(dir);
    if (!info) {
        return tx("Bu modun saklanan bir önceki sürümü yok.", "No previous version of this mod is kept.");
    }
    std::error_code ec;
    fs::remove_all(fresh, ec);
    fs::create_directories(fresh / L"files", ec);
    bool ok = !ec && write(fresh, { now, now_text(), 1, info->names });
    std::vector<std::pair<fs::path, fs::path>> done;
    const auto step = [&](const fs::path& from, const fs::path& to) {
        std::error_code e;
        if (ok && fs::exists(from, e)) {
            ok = move(from, to);
            if (ok) {
                done.push_back({ from, to });
            }
        }
    };
    for (const auto& n : info->names) {
        step(mods / n, fresh / L"files" / n);
    }
    ok = ok && write(fresh, { now, now_text(), 2, info->names });
    for (const auto& n : info->names) {
        step(dir / L"files" / n, mods / n);
    }
    if (!ok) {
        bool undone = true;
        for (auto it = done.rbegin(); it != done.rend(); ++it) {
            undone = move(it->second, it->first) && undone;
        }
        if (undone) { // else recover_previous finishes the undo at the next start
            fs::remove_all(fresh, ec);
        }
        return tx("Önceki sürüme dönülemedi: bir dosya kullanımda ya da yazma izni yok. Hiçbir şey değişmedi.",
            "Could not go back to the previous version: a file is in use or there is no write permission. Nothing changed.");
    }
    write(fresh, { now, now_text(), 0, info->names });
    fs::remove_all(dir, ec);
    move(fresh, dir);
    return {};
}

bool drop_previous(const fs::path& game_dir, ModKind kind, const std::string& name, bool to_recycle_bin)
{
    std::error_code ec;
    const fs::path dir = store(game_dir, kind, name);
    if (!fs::exists(dir, ec)) {
        return true;
    }
    const bool ok = delete_paths({ dir }, to_recycle_bin);
    fs::remove(root(game_dir), ec); // only when it is empty
    return ok;
}

void rename_previous(const fs::path& game_dir, ModKind kind, const std::string& from, const std::string& to)
{
    const fs::path a = store(game_dir, kind, from), b = store(game_dir, kind, to);
    auto info = read(a);
    if (!info) {
        return;
    }
    // "Old", "Old.dll", "Old.ini" and "Old files" all start with the mod's name.
    const std::wstring old_w = wide(from), new_w = wide(to);
    std::error_code ec;
    for (auto& n : info->names) {
        if (_wcsnicmp(n.c_str(), old_w.c_str(), old_w.size()) == 0 && (n.size() == old_w.size() || n[old_w.size()] == L'.')) {
            const std::wstring renamed = new_w + n.substr(old_w.size());
            if (!fs::exists(a / L"files" / n, ec) || move(a / L"files" / n, a / L"files" / renamed)) {
                n = renamed;
            }
        }
    }
    write(a, *info);
    if (_wcsicmp(a.c_str(), b.c_str()) != 0) {
        fs::remove_all(b, ec); // of an earlier mod with that name
    }
    move(a, b);
}

void recover_previous(const fs::path& game_dir)
{
    std::error_code ec;
    std::vector<fs::path> cut;
    for (fs::directory_iterator it(root(game_dir), ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().filename().native().starts_with(k_pending)) {
            cut.push_back(it->path());
        }
    }
    const fs::path mods = game_dir / L"mods";
    for (const fs::path& fresh : cut) {
        const fs::path dir = fresh.parent_path() / fresh.filename().native().substr(std::size(k_pending) - 1);
        const auto info = read(fresh);
        if (!info) {
            fs::remove_all(fresh, ec);
            continue;
        }
        if (info->swapping) { // back to how it was: what was installed goes home, what came out goes back to the store
            bool ok = true;
            for (const auto& n : info->names) {
                const fs::path held = fresh / L"files" / n;
                if (fs::exists(held, ec)) {
                    ok = ok && (!fs::exists(mods / n, ec) || move(mods / n, dir / L"files" / n)) && move(held, mods / n);
                } else if (info->swapping == 2 && fs::exists(mods / n, ec)) { // only the kept version has it
                    ok = ok && move(mods / n, dir / L"files" / n);
                }
            }
            if (ok) {
                fs::remove_all(fresh, ec);
            }
            continue;
        }
        fs::remove_all(dir, ec);
        move(fresh, dir);
    }
}

} // namespace mgr
