#include "manager/lang.h"
#include "manager/core/regulation.h"
#include "manager/core/manager_core.h"
#include "manager/core/merged_mod.h"
#include "manager/core/coop.h"
#include "manager/core/coop_update.h"
#include "manager/core/disk.h"
#include "manager/core/nexus.h"
#include "manager/core/originals.h"
#include "manager/core/package.h"
#include "manager/core/previous.h"
#include "manager/core/randomizer.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <set>

namespace mgr {

// This app or its Setup, also as a second download ("EldenModManager (1).exe") or a renamed Setup.
static bool is_this_app(const fs::path& p)
{
    if (lower(p.extension()) != L".exe") {
        return false;
    }
    const auto v = read_file_version(p);
    return lower(p.filename()).starts_with(L"eldenmodmanager") || (v && v->product == L"Elden Mod Manager");
}

// tar.exe ships with Windows 10+ and reads zip, 7z and rar. Like any bsdtar it refuses absolute and ".." entry paths.
bool run_tar(const std::wstring& args)
{
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\tar.exe\" " + args;
    STARTUPINFOW si { sizeof(si) };
    PROCESS_INFORMATION pi {};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 10 * 60 * 1000) == WAIT_OBJECT_0) { // a hung or bomb archive must not freeze the app forever
        GetExitCodeProcess(pi.hProcess, &code);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

// Windows drops dots and spaces from the end of a folder's name: "Mod .zip" would then be looked for as "Mod ".
static std::string folder_name(std::string name)
{
    name.resize(name.find_last_not_of(". ") + 1);
    return name;
}

static bool extract_zip(const fs::path& zip, const fs::path& to)
{
    return extract_archive(zip, to);
}

// Copies the package root's entries beside eldenring.exe; they show up under "Harici Modlar". A package that would
// replace one of the game's own files (or our loader and its files) is refused whole.
static void plan_game_folder(const std::vector<fs::directory_entry>& list, const std::string& name, const fs::path& game_dir, InstallPlan& p)
{
    p.game_folder = true;
    p.name = name;
    if (std::any_of(list.begin(), list.end(), [](const auto& e) { return e.is_regular_file() && is_this_app(e.path()); })) {
        p.error = tx("Bu, Elden Mod Manager'ın kendisi; mod değil.", "This is Elden Mod Manager itself, not a mod.");
        return;
    }
    for (const auto& e : list) {
        if (e.is_regular_file() && is_note(e.path())) {
            continue;
        }
        const fs::path dst = game_dir / e.path().filename();
        const std::wstring n = lower(dst.filename());
        if (is_game_file(game_dir, dst) || is_loader_dll(dst) || n.starts_with(L"start_protected_game") || n.starts_with(L"mod_loader_")) {
            p.error = tx("Paket oyunun kendi dosyasını değiştirmek istiyor (", "The package wants to replace the game's own file (") + u8(e.path().filename().native()) + tx("); kurulmadı.", "); it was not installed.");
            p.copies.clear();
            return;
        }
        p.copies.push_back({ e.path(), dst });
    }
    if (p.copies.empty()) {
        p.error = tx("Pakette kurulacak dosya yok.", "The package has no file to install.");
    }
}

fs::path install_temp_root()
{
    return fs::temp_directory_path() / L"elden_mod_install";
}

fs::path new_install_temp()
{
    static std::atomic<unsigned> count { 0 }; // two in the same tick
    return install_temp_root() / (std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++count));
}

static fs::path new_temp()
{
    return new_install_temp();
}

// The program a process id belongs to, "" when there is none.
static std::wstring program_of(DWORD pid)
{
    std::wstring out;
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH * 2];
        DWORD n = (DWORD)std::size(path), code = 0;
        if (GetExitCodeProcess(h, &code) && code == STILL_ACTIVE && QueryFullProcessImageNameW(h, 0, path, &n)) {
            out = lower(fs::path(std::wstring(path, n)).filename());
        }
        CloseHandle(h);
    }
    return out;
}

void clean_install_temp()
{
    std::error_code ec;
    const fs::path root = install_temp_root();
    if (GetFileAttributesW(root.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) { // missing, or a link to somewhere else
        return;
    }
    const std::wstring self = program_of(GetCurrentProcessId());
    const auto day_ago = fs::file_time_type::clock::now() - std::chrono::hours(24);
    for (const auto& e : entries(root)) {
        const std::wstring name = e.path().filename().native();
        const size_t dash = name.find(L'-');
        // Version 1.3 named them after the clock alone: those go once they are a day old.
        const bool live = dash == std::wstring::npos ? e.last_write_time(ec) > day_ago : program_of(wcstoul(name.c_str(), nullptr, 10)) == self;
        if (!live) {
            fs::remove_all(e.path(), ec);
        }
    }
}

// The user's to edit, so an update keeps theirs. A .json is often data: only one named as settings, or as its DLL.
static bool is_settings_file(const fs::path& f, bool named_as_dll)
{
    const std::wstring ext = lower(f.extension()), stem = lower(f.stem());
    if (stem == L"config_eldenring" || stem == L"desktop") { // ModEngine2's and Windows' own
        return false;
    }
    return ext == L".ini" || ext == L".toml" || ext == L".cfg" || (ext == L".json" && (named_as_dll || stem == L"config" || stem == L"settings"));
}

// Copies these files into a tree of their own, which then installs like any file mod. The user's folder is never changed.
static bool stage(const FileList& files, InstallPlan& p)
{
    if (p.temp.empty()) {
        p.temp = new_temp();
    }
    for (const auto& [src, rel] : files) {
        const fs::path to = p.temp / k_staged / rel;
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        if (!ec) {
            fs::copy_file(src, to, fs::copy_options::overwrite_existing, ec);
        }
        if (ec) {
            p.error = tx("Dosya kopyalanamadı.", "The file could not be copied.");
            return false;
        }
    }
    return true;
}

// Game files gathered from here and there become the file mod `name`: the whole package, or its second half beside DLL mods.
static void add_file_mod(const FileList& files, std::string name, const fs::path& mods, InstallPlan& p)
{
    if (files.empty() || !stage(files, p)) {
        return;
    }
    const bool beside = p.kind == ModKind::Dll && !p.copies.empty();
    // A folder named like a DLL would be that DLL's own.
    if (beside && std::any_of(p.copies.begin(), p.copies.end(), [&](const auto& c) { return lower(c.second.extension()) == L".dll" && lower(c.second.stem()) == lower(wide(name)); })) {
        name += " files";
    }
    if (!beside) {
        p.kind = ModKind::Files;
    }
    (beside ? p.files_name : p.name) = name;
    p.copies.push_back({ p.temp / k_staged, mods / wide(name) });
}

// The game files that come with a DLL mod: game folders, regulation.bin and loose game files beside it, else its mod\ folder.
static FileList files_beside_dll(const fs::path& root)
{
    FileList out;
    const auto take = [&](const fs::path& from, const fs::path& to) { // a file, or all of a folder
        std::error_code ec, e2;
        if (fs::is_regular_file(from, ec)) {
            out.push_back({ from, to });
            return;
        }
        for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(e2)) {
                out.push_back({ it->path(), to / it->path().lexically_relative(from) });
            }
        }
    };
    for (const auto& e : entries(root)) {
        const fs::path name = e.path().filename();
        if (is_game_marker(e)) {
            take(e.path(), name);
        } else if (const wchar_t* dir = folder_for(e)) {
            take(e.path(), fs::path(dir) / name);
        } else if (is_text_folder(e)) {
            take(e.path(), fs::path(L"msg") / name);
        }
    }
    if (out.empty() && has_me2_folder(root)) {
        take(root / L"mod", {});
    }
    return out;
}

// The DLLs at the top of root, each with its own folder and settings, and what else beside them they look for by name.
static void plan_dlls(const fs::path& root, const fs::path& mods, InstallPlan& p)
{
    const auto list = entries(root);
    const size_t first = p.copies.size();
    p.kind = ModKind::Dll;
    for (const auto& e : list) {
        const fs::path& f = e.path();
        if (e.is_regular_file() && (is_mod_dll(f) || is_proxy_dll(f))) {
            if (p.name.empty()) {
                p.name = u8(f.stem().native());
            }
            p.copies.push_back({ f, mods / f.filename() });
            if (fs::is_directory(root / f.stem())) {
                p.copies.push_back({ root / f.stem(), mods / f.stem() });
            }
        }
    }
    const FileList dlls(p.copies.begin() + first, p.copies.end());
    const auto is_dll = [](const auto& c) { return lower(c.second.extension()) == L".dll"; };

    // The rest beside them: settings go along; anything else only when one of the DLLs holds its name.
    std::vector<fs::directory_entry> rest;
    std::set<std::wstring> wanted;
    for (const auto& e : list) {
        const fs::path& f = e.path();
        const std::wstring name = lower(f.filename()), ext = lower(f.extension());
        const bool taken = std::any_of(dlls.begin(), dlls.end(), [&](const auto& c) { return c.first == f; });
        if (taken || is_game_marker(e) || folder_for(e) || is_text_folder(e) || name == L"mod" || (e.is_regular_file() && ext == L".dll")) {
            continue;
        }
        rest.push_back(e);
        // Words many DLLs hold anyway, versions to choose from, and what only programmers need.
        const auto starts = [&](std::initializer_list<const wchar_t*> with) { return std::any_of(with.begin(), with.end(), [&](const wchar_t* w) { return name.starts_with(w); }); };
        const bool another = std::any_of(dlls.begin(), dlls.end(), [&](const auto& c) { return is_dll(c) && fs::exists(f / c.second.filename()); });
        if (!another && name != L"mods" && name != L"me3" && name != L"src" && ext != L".pdb" && !starts({ L"optional", L"alternative", L"source", L"doc", L"screenshot", L"modengine" })) {
            wanted.insert(name);
        }
    }
    std::map<std::wstring, std::vector<std::string>> named; // by which of the DLLs
    std::vector<std::string> all;
    for (const auto& c : dlls) {
        if (is_dll(c)) {
            all.push_back(u8(c.second.stem().native()));
            for (const auto& n : wanted.empty() ? wanted : names_in_dll(c.first, wanted)) {
                named[n].push_back(all.back());
            }
        }
    }
    const Ini ini = read_ini(mods.parent_path() / L"mod_loader_config.ini");
    for (const auto& e : rest) {
        const fs::path& f = e.path();
        const std::string name = u8(f.filename().native());
        const bool file = e.is_regular_file();
        const bool own = file && std::any_of(dlls.begin(), dlls.end(), [&](const auto& c) { return lower(c.first.stem()) == lower(f.stem()); });
        const bool settings = file && is_settings_file(f, own);
        // Never into a file mod that happens to have that name.
        const bool free = !fs::is_directory(mods / f.filename()) || !part_owners(ini, name).empty() || game_files(mods / f.filename()).empty();
        const auto by = named.find(lower(f.filename()));
        if (settings || (by != named.end() && free)) {
            p.copies.push_back({ f, mods / f.filename() });
            if (!own) {
                p.parts.push_back({ name, by != named.end() ? by->second : all });
            }
        } else if (!file || !is_side_note(f)) {
            p.skipped.push_back(name);
        }
    }
}

// Two DLL mods of one package can both bring a "config.ini" or a "data" folder, and mods\ has room for one of that name. A folder
// gets the files of both; of a file both have, the first mod's stays, as when they are installed one after the other.
static void join_same_names(InstallPlan& p)
{
    FileList kept;
    std::error_code ec;
    const auto tell_unused = [&](const fs::path& theirs, const fs::path& used, const fs::path& mod, const fs::path& rel) {
        if (sha256_file(theirs) != sha256_file(used)) {
            p.skipped.push_back(u8((mod.filename() / rel).native()));
        }
    };
    for (const auto& [src, dst] : p.copies) {
        const auto had = std::find_if(kept.begin(), kept.end(), [&](const auto& k) { return lower(k.second) == lower(dst); });
        if (had == kept.end()) {
            kept.push_back({ src, dst });
            continue;
        }
        if (!fs::is_directory(src, ec) || !fs::is_directory(had->first, ec)) {
            tell_unused(src, had->first, src.parent_path(), src.filename());
            continue;
        }
        if (p.temp.empty()) {
            p.temp = new_temp();
        }
        const fs::path both = p.temp / L"~joined" / dst.filename();
        std::error_code failed;
        if (had->first != both) {
            fs::remove_all(both, ec);
            fs::create_directories(both, failed);
            if (!failed) {
                fs::copy(had->first, both, fs::copy_options::recursive, failed);
            }
            had->first = both;
        }
        for (fs::recursive_directory_iterator it(src, ec), end; !failed && !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            const fs::path rel = it->path().lexically_relative(src), to = both / rel;
            if (!it->is_regular_file(e2)) {
                continue;
            }
            if (fs::exists(to, e2)) {
                tell_unused(it->path(), to, src.parent_path(), src.filename() / rel);
                continue;
            }
            fs::create_directories(to.parent_path(), failed);
            if (!failed) {
                fs::copy_file(it->path(), to, failed);
            }
        }
        if (failed || ec) {
            p.error = tx("Dosya kopyalanamadı.", "The file could not be copied.");
            return;
        }
    }
    p.copies = kept;
    decltype(p.parts) parts; // what both use belongs to both
    for (auto& part : p.parts) {
        const auto had = std::find_if(parts.begin(), parts.end(), [&](const auto& x) { return lower(wide(x.name)) == lower(wide(part.name)); });
        if (had == parts.end()) {
            parts.push_back(part);
        } else {
            had->owners.insert(had->owners.end(), part.owners.begin(), part.owners.end());
        }
    }
    p.parts = parts;
}

// A package of packages: each archive in it is unpacked into a folder named like it. The folder with all of them; empty when there
// is nothing to unpack. Only once: an archive inside those stays closed.
static fs::path unpack_inner(const fs::path& root, InstallPlan& p)
{
    constexpr size_t k_most = 60;
    std::vector<fs::path> found;
    uint64_t need = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && is_archive(it->path()) && found.size() <= k_most) {
            found.push_back(it->path());
        }
    }
    if (p.temp.empty()) {
        p.temp = new_temp();
    }
    const fs::path inner = p.temp / k_inner;
    if (found.empty() || found.size() > k_most || fs::exists(inner, ec)) {
        return {};
    }
    for (const auto& f : found) {
        need += unpacked_size(f);
    }
    fs::create_directories(inner, ec);
    if (p.error = space_error(inner, need); !p.error.empty()) {
        return {};
    }
    std::vector<std::string> closed;
    for (const auto& f : found) {
        const fs::path dir = inner / f.parent_path().lexically_relative(root);
        fs::path to;
        // Two files of one mod can lose their difference with the number and version in their names; then the full name.
        for (std::wstring name : { wide(parse_nexus_name(u8(f.stem().native())).name), f.stem().native(), f.filename().native() }) {
            name.resize(name.find_last_not_of(L". ") + 1); // Windows drops these: "..zip" would name the folder above
            if (to.empty() && !name.empty() && !fs::exists(dir / name, ec)) {
                to = dir / name;
            }
        }
        if (!to.empty()) {
            fs::create_directories(to, ec);
        }
        if (to.empty() || ec || !extract_archive(f, to)) {
            closed.push_back(u8(f.filename().native()));
        }
    }
    if (closed.size() == found.size()) {
        fs::remove_all(inner, ec);
        return {};
    }
    p.skipped.insert(p.skipped.end(), closed.begin(), closed.end());
    return inner;
}

// A wrapper folder names the mod ("ModName\..."), without its version: the next one is to go over this one. A name that says
// nothing leaves the package's.
static std::string wrapper_name(const fs::path& folder, const std::string& package, const fs::path& mods)
{
    static const wchar_t* dull[] = { L"game", L"mods", L"mod_files", L"mod files", L"modfiles", L"files", L"data", L"release", L"modengine", L"me2", L"me3", L"eldenring",
        L"elden ring", L"new folder" };
    const std::wstring name = lower(folder.filename());
    if (!package.empty() && (name.starts_with(L"modengine-") || std::any_of(std::begin(dull), std::end(dull), [&](const wchar_t* d) { return name == d; }))) {
        return package;
    }
    std::error_code ec;
    const std::string full = u8(folder.filename().native());
    return fs::is_directory(mods / folder.filename(), ec) ? full : without_version(full); // installed under the full name before
}

static void plan_folder(fs::path root, std::string name, const fs::path& mods, InstallPlan& p);

static void plan_files(const fs::path& root, const std::string& name, const fs::path& mods, InstallPlan& p)
{
    const auto list = entries(root);
    const auto tell = [&](const std::vector<std::string>& more) { p.skipped.insert(p.skipped.end(), more.begin(), more.end()); };
    p.kind = ModKind::Files;
    p.name = name;
    if (p.savefile.empty()) {
        p.savefile = me3_savefile(root);
    }
    if (p.savefile.empty() && lower(wide(name)).find(L"convergence") != std::wstring::npos) {
        p.savefile = "ER0000.cnv"; // Convergence's own save, even without its .me3 profile
    }
    const bool me2 = has_me2_folder(root);
    const bool whole = std::any_of(list.begin(), list.end(), is_game_marker) || (!me2 && std::any_of(list.begin(), list.end(), is_rare_marker));
    if (whole || me2) {
        fs::path from = whole ? root : root / L"mod";
        std::vector<fs::path> used;
        // A ModEngine2 pack with its regulation.bin beside it instead of in its mod\: the two are one mod.
        if (whole && std::none_of(list.begin(), list.end(), [](const auto& e) { return e.is_directory() && (is_game_marker(e) || is_rare_marker(e)); })) {
            std::vector<fs::path> packs;
            for (const auto& o : me2 ? std::vector<InstallOption> {} : find_options(root)) {
                if (!o.loose && !o.alone && o.excludes.empty() && has_me2_folder(o.dir)) {
                    packs.push_back(o.dir);
                }
            }
            if (me2 || packs.size() == 1) {
                from = (me2 ? root : packs[0]) / L"mod";
                p.extras.push_back({ root / L"regulation.bin", L"regulation.bin" });
                used.push_back(p.extras.back().first);
            }
        }
        p.copies.push_back({ from, mods / wide(name) });
        used.push_back(from);
        for (const auto& x : launched_dlls(root)) {
            if (lower(x.first) != lower(from / x.second)) { // else it goes in as it is
                p.extras.push_back(x);
                used.push_back(x.first.parent_path());
            }
            if (lower(x.first.filename()) == L"reforged.dll") { // Elden Ring Reforged keeps its characters apart, and says so only in its own launcher
                p.savefile = p.savefile.empty() ? "ER0000.err" : p.savefile;
                p.note = tx("Reforged'un yapımcısı onu kendi ReforgedLauncher.exe programıyla başlatıyor; bu programdan başlatmak denenmedi.",
                    "Reforged's maker starts it with its own ReforgedLauncher.exe; starting it from this program has not been tried.");
            }
        }
        tell(left_out(root, used));
        return;
    }
    const auto found = find_options(root);
    std::vector<fs::path> used;
    for (const auto& o : found) {
        used.push_back(o.dir);
    }
    if (found.size() > 1 && std::any_of(found.begin(), found.end(), [](const InstallOption& o) { return o.alone || !o.excludes.empty(); })) {
        p.options = found; // asked first: choose_options goes on from here
        tell(left_out(root, used));
    } else if (found.size() == 1 && !found[0].loose) {
        p.name.clear();
        plan_folder(found[0].dir, name, mods, p);
        tell(left_out(root, used));
    } else if (!found.empty()) {
        tell(left_out(root, used));
        FileList files;
        for (const auto& o : found) {
            const auto own = game_files(o.dir);
            files.insert(files.end(), own.begin(), own.end());
        }
        add_file_mod(files, name, mods, p);
    } else if (const fs::path inner = unpack_inner(root, p); !inner.empty()) {
        plan_folder(inner, name, mods, p);
    } else if (p.error.empty()) {
        describe_unknown(root, p);
        p.error = tx("Tanınmayan paket: içinde .dll, .exe, oyun klasörü (parts, regulation.bin...), oyun dosyası (.partsbnd.dcx...) veya mod\\ klasörü yok.", "Unrecognized package: it has no .dll, .exe, game folder (parts, regulation.bin...), game file (.partsbnd.dcx...) or mod\\ folder.");
    }
}

static void plan_folder(fs::path root, std::string name, const fs::path& mods, InstallPlan& p)
{
    // A lone top folder is a wrapper, unless it already is game structure, a language of the game's texts or ME2's mod\.
    for (auto list = entries(root); list.size() == 1 && list[0].is_directory() && !is_game_marker(list[0]) && !is_rare_marker(list[0]) && !is_text_folder(list[0])
         && lower(list[0].path().filename()) != L"mod";
         list = entries(root)) {
        root = list[0].path();
        name = wrapper_name(root, name, mods);
    }
    const auto list = entries(root);
    const auto top = [&](const auto& is) { return std::any_of(list.begin(), list.end(), [&](const auto& e) { return e.is_regular_file() && is(e.path()); }); };
    const bool game = std::any_of(list.begin(), list.end(), is_game_marker) || has_me2_folder(root);

    if (!randomizer_program(root).empty()) { // it makes its mod in its own folder, so all of it is the mod
        const auto installed = entries(mods);
        const std::wstring program = lower(randomizer_program(root).filename());
        const auto old = std::find_if(installed.begin(), installed.end(), [&](const auto& e) { return e.is_directory() && lower(randomizer_program(e.path()).filename()) == program; });
        p.kind = ModKind::Files;
        p.randomizer = true;
        p.name = old != installed.end() ? u8(old->path().filename().native()) : name;
        p.copies.push_back({ root, mods / wide(p.name) });
        return;
    }
    // Packed with another loader for the game folder: only the mods in its mods\ are wanted.
    if (!game && top(is_loader_dll) && has_mod_dll(root / L"mods")) {
        for (const auto& e : list) {
            const std::wstring n = lower(e.path().filename());
            if (n != L"mods" && !is_loader_dll(e.path()) && !n.starts_with(L"mod_loader_") && !(e.is_regular_file() && is_side_note(e.path()))) {
                p.skipped.push_back(u8(e.path().filename().native()));
            }
        }
        plan_folder(root / L"mods", name, mods, p);
        return;
    }
    // Programs and proxy DLLs work only from the game folder (Seamless-style launcher + folder, ReShade, upscalers);
    // ModEngine2 packs also carry a launcher but bring their mod in mod\ (or game folders), handled below.
    if (!game && top([](const fs::path& f) { return lower(f.extension()) == L".exe" || is_proxy_dll(f); })) {
        plan_game_folder(list, name, mods.parent_path(), p);
        return;
    }
    if (!top([](const fs::path& f) { return is_mod_dll(f) || is_proxy_dll(f); })) {
        plan_files(root, name, mods, p);
        return;
    }
    plan_dlls(root, mods, p);
    const auto files = files_beside_dll(root);
    p.savefile = files.empty() ? "" : me3_savefile(root);
    add_file_mod(files, p.name + " files", mods, p);
}

// run_install deletes each destination before copying: it must be an entry of its own and must not hold the source.
static std::string unsafe_copy(const fs::path& src, const fs::path& dst)
{
    // "", "..", "... ": Windows drops trailing dots and spaces, so these name the parent folder itself.
    if (dst.filename().native().find_last_not_of(L". ") == std::wstring::npos) {
        return tx("Dosya adı geçersiz; adını değiştirip tekrar dene.", "The file name is not valid; rename it and try again.");
    }
    std::error_code ec;
    for (fs::path p = src;; p = p.parent_path()) {
        if (fs::equivalent(p, dst, ec)) {
            return tx("Bu mod zaten kurulu olduğu yerden ekleniyor; hiçbir şey değişmedi.", "This mod is being added from where it is already installed; nothing changed.");
        }
        if (p == p.parent_path()) {
            return "";
        }
    }
}

// What a mod does not need but a trojan arrives as. DLLs are not listed: nearly every mod is one.
static std::vector<fs::path> find_programs(const std::vector<std::pair<fs::path, fs::path>>& copies)
{
    static const wchar_t* exts[] = { L".exe", L".scr", L".com", L".msi", L".bat", L".cmd", L".ps1", L".vbs", L".js", L".hta",
        L".lnk", L".jar" };
    std::vector<fs::path> out;
    const auto add = [&](const fs::path& f) {
        // Trailing dots and spaces are dropped by Windows: "run.exe." runs like "run.exe".
        std::wstring name = lower(f.filename());
        name.erase(name.find_last_not_of(L". ") + 1);
        const std::wstring ext = fs::path(name).extension().native();
        if (std::any_of(std::begin(exts), std::end(exts), [&](const wchar_t* x) { return ext == x; })) {
            out.push_back(f);
        }
    };
    for (const auto& [src, dst] : copies) {
        std::error_code ec;
        if (!fs::is_directory(src, ec)) {
            add(src);
            continue;
        }
        for (fs::recursive_directory_iterator it(src, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                add(it->path());
            }
        }
    }
    return out;
}

// Which installed file mods hold a file this package also brings, and whether it brings regulation.bin.
static void find_clashes(const fs::path& mods, const std::string& name, InstallPlan& p)
{
    const fs::path own = mods / wide(name);
    std::vector<fs::path> files; // relative to the mod's folder
    std::error_code ec;
    for (const auto& [src, dst] : p.copies) {
        if (dst != own) {
            continue; // the DLL side of a package that has both
        }
        const fs::path base; // the file mod's own folder is the destination
        if (!fs::is_directory(src, ec)) {
            files.push_back(base);
            continue;
        }
        for (fs::recursive_directory_iterator it(src, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (it->is_regular_file(e2)) {
                files.push_back((base / it->path().lexically_relative(src)).lexically_normal());
            }
        }
    }
    p.own_regulation = std::any_of(files.begin(), files.end(), [](const fs::path& f) { return lower(f) == L"regulation.bin"; });
    std::set<std::wstring> shared;
    for (fs::directory_iterator it(mods, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_directory(e2) || is_install_leftover(it->path()) || lower(it->path().filename()) == lower(wide(name))) {
            continue;
        }
        bool clashes = false;
        for (const auto& f : files) {
            if (fs::is_regular_file(it->path() / f, e2)) {
                clashes = true;
                shared.insert(lower(f));
            }
        }
        if (clashes) {
            p.clash_mods.push_back(u8(it->path().filename().native()));
        }
    }
    p.clash_files = shared.size();
    p.clash_joinable = (size_t)std::count_if(shared.begin(), shared.end(), can_combine);
}

static bool disabled_twin(const fs::path& p, const fs::path& fresh);
static bool lays_over(const fs::path& mods, const InstallPlan& p, const fs::path& dst);
static void finish_plan(const fs::path& mods, InstallPlan& p);

// The game's own data files are no mod: they are kept for bringing old mods up to date.
static bool plan_originals(const fs::path& dir, InstallPlan& p)
{
    p.originals = originals_in(dir);
    if (!p.originals.empty()) {
        p.error = tx("Bunlar oyunun orijinal veri dosyaları, mod değil.", "These are the game's original data files, not a mod.");
    }
    return !p.originals.empty();
}

InstallPlan plan_install(const fs::path& game_dir, const fs::path& input)
{
    InstallPlan p;
    const fs::path mods = game_dir / L"mods";
    const std::wstring ext = lower(input.extension());
    // "LeovvayGore 1836 1.1.2 2026-12-12T13-08Z QXvudX1eC.zip" is the mod "LeovvayGore": the next version then replaces it.
    const NexusName nexus = parse_nexus_name(u8((fs::is_directory(input) ? input.filename() : input.stem()).native()));
    const std::string package = folder_name(nexus.name);
    p.nexus_mod = nexus.mod;
    p.nexus_version = nexus.version;
    std::error_code ec;

    if (fs::is_regular_file(input, ec) && ext == L".dll") {
        if (is_loader_dll(input)) {
            p.error = tx("dinput8.dll bir mod değil, başka bir loader.", "dinput8.dll is not a mod, it is another loader.");
            return p;
        }
        p.kind = ModKind::Dll;
        p.name = u8(input.stem().native());
        p.copies.push_back({ input, mods / input.filename() });
    } else if (fs::is_regular_file(input, ec) && (ext == L".zip" || ext == L".7z" || ext == L".rar")) { // tar.exe (libarchive) reads all three
        p.temp = new_temp();
        fs::create_directories(p.temp, ec);
        if (p.error = space_error(p.temp, unpacked_size(input)); !p.error.empty()) {
            // said before anything is unpacked
        } else if (ec || !extract_zip(input, p.temp)) {
            p.error = tx("Arşiv açılamadı.", "Could not open the archive.");
        } else if (!plan_originals(p.temp, p)) {
            plan_folder(p.temp, package, mods, p);
            p.source = p.temp;
        }
    } else if (fs::is_regular_file(input, ec) && is_randomizer_program(input)) {
        p.error = tx("Bu yalnız programın kendisi; yanındaki dosyalar olmadan çalışmaz. İndirdiğin .zip dosyasını ya da klasörün tamamını ekle.",
            "This is only the program itself; it does not work without the files beside it. Add the .zip you downloaded, or its whole folder.");
        return p;
    } else if (fs::is_regular_file(input, ec) && ext == L".exe") {
        // A self-extracting archive opens like one; any other program goes into the game folder as it is.
        p.temp = new_temp();
        fs::create_directories(p.temp, ec);
        if (p.error = space_error(p.temp, unpacked_size(input)); !p.error.empty()) {
            // said before anything is unpacked
        } else if (!ec && extract_zip(input, p.temp) && !fs::is_empty(p.temp, ec)) {
            plan_folder(p.temp, package, mods, p);
            p.source = p.temp;
        } else {
            discard_install(p);
            p.temp.clear();
            plan_game_folder({ fs::directory_entry(input) }, u8(input.stem().native()), game_dir, p);
        }
    } else if (fs::is_regular_file(input, ec) && ext == L".bin") {
        // A regulation.bin on its own, as some mods are shared: it gets a mod folder of its own.
        std::string error;
        if (!read_regulation(input, error)) {
            p.error = error;
            return p;
        }
        // Named after its folder; a renamed file ("easy mode.bin") names itself.
        const fs::path own = lower(input.stem()) == L"regulation" ? input.parent_path().filename() : input.stem();
        p.kind = ModKind::Files;
        p.name = own.empty() ? std::string("regulation") : folder_name(u8(own.native()));
        p.temp = new_temp();
        fs::create_directories(p.temp, ec);
        if (!ec) {
            fs::copy_file(input, p.temp / L"regulation.bin", ec);
        }
        if (ec) {
            p.error = tx("Dosya kopyalanamadı.", "The file could not be copied.");
        } else {
            plan_originals(p.temp, p);
        }
        p.copies.push_back({ p.temp, mods / wide(p.name) });
    } else if (fs::is_directory(input, ec) && plan_originals(input, p)) {
        // nothing to install
    } else if (fs::is_directory(input, ec)) {
        plan_folder(input, package, mods, p);
        p.source = input;
    } else {
        p.error = tx("Desteklenmeyen dosya: .dll, .exe, .zip, .7z, .rar, regulation.bin veya klasör kurulur.", "Unsupported file: you can install a .dll, .exe, .zip, .7z, .rar, regulation.bin or a folder.");
    }

    finish_plan(mods, p);
    return p;
}

InstallPlan choose_options(const fs::path& game_dir, const InstallPlan& plan, const std::set<size_t>& chosen)
{
    const fs::path mods = game_dir / L"mods";
    InstallPlan p;
    p.name = plan.name;
    p.temp = plan.temp;
    p.source = plan.source;
    p.nexus_mod = plan.nexus_mod;
    p.nexus_version = plan.nexus_version;
    p.savefile = plan.savefile;
    p.skipped = plan.skipped;
    std::vector<const InstallOption*> picked;
    bool fits = !chosen.empty();
    for (const size_t i : chosen) {
        fits = fits && i < plan.options.size() && std::none_of(chosen.begin(), chosen.end(), [&](size_t other) { return plan.options[i].excludes.count(other) != 0; });
        if (fits) {
            picked.push_back(&plan.options[i]);
        }
    }
    if (!fits) {
        p.error = tx("Aynı dosyayı getiren seçeneklerden yalnız biri seçilebilir.", "Only one of the options that bring the same file can be chosen.");
    } else if (picked.size() == 1 && !picked[0]->loose) {
        p.name.clear();
        plan_folder(picked[0]->dir, plan.name, mods, p);
    } else {
        FileList files;
        p.name.clear();
        for (const InstallOption* o : picked) {
            auto own = o->alone ? files_beside_dll(o->dir) : game_files(o->dir);
            if (o->alone) {
                plan_dlls(o->dir, mods, p);
            } else if (!o->loose) {
                const auto dlls = launched_dlls(o->dir);
                own.insert(own.end(), dlls.begin(), dlls.end());
            }
            if (p.savefile.empty() && !own.empty()) {
                p.savefile = me3_savefile(o->dir);
            }
            files.insert(files.end(), own.begin(), own.end());
        }
        join_same_names(p);
        add_file_mod(files, plan.name, mods, p);
    }
    // The chosen option's own picture; a package-wide one only when no option has its own.
    if (std::any_of(plan.options.begin(), plan.options.end(), [](const InstallOption& o) { return o.picture.has_value(); })) {
        p.source.clear();
        for (const InstallOption* o : picked) {
            if (p.source.empty() && o->picture) {
                p.source = *o->picture;
            }
        }
    }
    finish_plan(mods, p);
    return p;
}

// What is the same for every plan once its copies are known: safety, clashes and what is already there.
static void finish_plan(const fs::path& mods, InstallPlan& p)
{
    uint64_t need = 0;
    for (const auto& x : p.extras) {
        need += size_on_disk(x.first);
    }
    for (const auto& [src, dst] : p.copies) {
        std::error_code ec;
        if (p.error.empty()) {
            p.error = unsafe_copy(src, dst);
        }
        need += size_on_disk(src);
        if (lays_over(mods, p, dst) && fs::is_directory(src, ec) && fs::is_directory(dst, ec)) { // what is there is copied along
            need += size_on_disk(dst);
        }
    }
    if (p.error.empty()) {
        p.error = space_error(mods, need); // the old version stays until the new one is complete
    }

    if (!p.error.empty()) {
        if (p.saves.empty() && p.originals.empty()) {
            discard_install(p);
            p.temp.clear();
        }
        p.copies.clear();
        p.extras.clear();
        p.parts.clear();
        return;
    }
    if (!p.options.empty()) {
        return;
    }
    // "Merged regulation" is the app's own mod, and a part belongs to a DLL mod: a mod of that name is added beside it, not over it.
    if (p.kind == ModKind::Files && !p.game_folder
        && (_stricmp(p.name.c_str(), k_merged_name) == 0 || !part_owners(read_ini(mods.parent_path() / L"mod_loader_config.ini"), p.name).empty())) {
        const fs::path taken = mods / wide(p.name);
        p.name += " (2)";
        for (auto& [src, dst] : p.copies) {
            if (_wcsicmp(dst.c_str(), taken.c_str()) == 0) {
                dst = mods / wide(p.name);
            }
        }
    }
    // Installed before names were shortened, as "LeovvayGore 1836 1.0 2026-..." or "NomadsBurden-0.1.0": the update goes over that one.
    if (p.kind == ModKind::Files && !p.game_folder && p.nexus_mod && p.copies.size() == 1 && !fs::exists(p.copies[0].second)) {
        for (const auto& e : entries(mods)) {
            const std::string had = u8(e.path().filename().native());
            const NexusName n = parse_nexus_name(had);
            if (e.is_directory() && (n.mod == p.nexus_mod || !n.mod) && lower(wide(n.mod ? n.name : without_version(had))) == lower(wide(p.name))) {
                p.name = had;
                p.copies[0].second = e.path();
                break;
            }
        }
    }
    auto coming = p.copies;
    coming.insert(coming.end(), p.extras.begin(), p.extras.end());
    p.programs = find_programs(coming);
    if (!p.files_name.empty()) {
        find_clashes(mods, p.files_name, p);
    } else if (p.kind == ModKind::Files && !p.game_folder) {
        find_clashes(mods, p.name, p);
    }
    for (const auto& c : p.copies) {
        const fs::path own = c.first / L"regulation.bin";
        if (p.own_regulation && p.made_for.empty() && made_for_another(mods.parent_path(), own)) {
            p.made_for = data_version(own);
        }
    }
    p.exists = std::any_of(p.copies.begin(), p.copies.end(), [&](const auto& c) {
        const bool kept = p.kind == ModKind::Dll && !p.game_folder && fs::is_regular_file(c.first) && lower(c.second.extension()) != L".dll";
        return !kept && (fs::exists(c.second) || (p.game_folder && disabled_twin(c.second, c.first)));
    });
}

void discard_install(const InstallPlan& p)
{
    if (!p.temp.empty()) {
        std::error_code ec;
        fs::remove_all(p.temp, ec);
    }
}

static fs::path disabled_path(const fs::path& p) { return p.native() + L".disabled"; }

// p.disabled is the same mod switched off, not another mod that happened to use the name (two dxgi.dll mods): a folder,
// Seamless Co-op's launcher, or a program with the same product name as the new file.
static bool disabled_twin(const fs::path& p, const fs::path& fresh)
{
    std::error_code ec;
    const fs::path off = disabled_path(p);
    if (!fs::exists(off, ec) || fs::is_directory(off, ec) != fs::is_directory(fresh, ec)) {
        return false;
    }
    if (fs::is_directory(off, ec) || lower(p.filename()) == L"ersc_launcher.exe") {
        return true;
    }
    const auto a = read_file_version(off), b = read_file_version(fresh);
    return a && b && !a->product.empty() && a->product == b->product;
}

std::vector<fs::path> wake_disabled(const std::vector<fs::path>& files)
{
    std::vector<fs::path> woken;
    for (const auto& f : files) {
        std::error_code ec;
        if (!fs::exists(f, ec) && fs::exists(disabled_path(f), ec) && MoveFileExW(disabled_path(f).c_str(), f.c_str(), 0)) {
            woken.push_back(f);
        }
    }
    return woken;
}

void sleep_again(const std::vector<fs::path>& woken)
{
    for (const auto& f : woken) {
        MoveFileExW(f.c_str(), disabled_path(f).c_str(), 0);
    }
}

void drop_disabled(const std::vector<fs::path>& files)
{
    for (const auto& f : files) {
        std::error_code ec;
        if (fs::exists(f, ec)) {
            fs::remove_all(disabled_path(f), ec);
        }
    }
}

// A DLL mod's folder holds its settings too, and a randomizer's its last result; a file mod is only game files, and an old one left
// there would load.
static bool lays_over(const fs::path& mods, const InstallPlan& p, const fs::path& dst)
{
    return p.game_folder || p.randomizer || (p.kind == ModKind::Dll && (p.files_name.empty() || dst != mods / wide(p.files_name)));
}

// A package going into the game folder is laid over what is there, as by hand: other files stay, and so do the user's
// settings files. Co-op's settings keep the user's values inside the package's new file.
static void lay_over(const fs::path& src, const fs::path& dst, const fs::path& fresh, std::error_code& ec)
{
    constexpr auto k_over = fs::copy_options::recursive | fs::copy_options::overwrite_existing;
    std::error_code e2;
    const bool dir = fs::is_directory(src, e2);
    if (dir && fs::is_directory(dst, e2)) {
        fs::copy(dst, fresh, k_over, ec);
    }
    if (ec) {
        return;
    }
    fs::copy(src, fresh, k_over, ec);
    // A mod that is switched off has its folder renamed: its settings are still the user's.
    const fs::path had = fs::exists(dst, e2) ? dst : fs::path(dst.native() + L".disabled");
    const auto keep = [&](const fs::path& rel) {
        const fs::path mine = rel.empty() ? had : had / rel, to = rel.empty() ? fresh : fresh / rel;
        const std::wstring ext = lower(to.extension() == L".emm-new" ? dst.extension() : to.extension());
        const bool json = ext == L".json" && is_settings_file(rel.empty() ? dst : rel, rel.empty() || lower(rel.stem()) == lower(dst.filename()));
        if (ec || (ext != L".ini" && ext != L".toml" && ext != L".cfg" && !json) || !fs::is_regular_file(mine, e2)) {
            return;
        }
        if (lower(dst.filename() / rel).ends_with(L"ersc_settings.ini")) {
            const auto read = [](const fs::path& f) {
                std::ifstream in(f, std::ios::binary);
                return std::string((std::istreambuf_iterator<char>(in)), {});
            };
            const std::string text = apply_coop_settings(read(to), parse_coop_settings(read(mine)));
            std::ofstream out(to, std::ios::binary | std::ios::trunc);
            out << text;
            if (!out.flush()) {
                ec = std::make_error_code(std::errc::io_error);
            }
        } else {
            fs::copy_file(mine, to, fs::copy_options::overwrite_existing, ec);
        }
    };
    if (!dir) {
        keep({});
        return;
    }
    for (fs::recursive_directory_iterator it(src, e2), end; !ec && !e2 && it != end; it.increment(e2)) {
        keep(it->path().lexically_relative(src));
    }
}

static void restore_old(const fs::path& dst)
{
    std::error_code ec;
    const fs::path old = dst.native() + L".emm-old";
    if (!fs::exists(dst, ec) && !ec && fs::exists(old, ec)) {
        fs::rename(old, dst, ec);
    }
}

void restore_cut_installs(const fs::path& game_dir)
{
    for (const auto& e : entries(game_dir / L"mods")) {
        if (lower(e.path().extension()) == L".emm-old") {
            restore_old(fs::path(e.path()).replace_extension());
        }
    }
    recover_previous(game_dir);
}

// What an update replaced goes to the store of the mod it belongs to: a package can hold several DLL mods and a file mod.
static void keep_replaced(const fs::path& game_dir, const InstallPlan& p, const std::vector<bool>& had)
{
    std::map<std::pair<ModKind, std::string>, std::vector<Replaced>> by_mod;
    for (size_t i = 0; i < p.copies.size(); ++i) {
        const fs::path& dst = p.copies[i].second;
        std::pair<ModKind, std::string> owner { p.kind, p.name };
        if (!p.files_name.empty() && dst == game_dir / L"mods" / wide(p.files_name)) {
            owner = { ModKind::Files, p.files_name };
        } else if (p.kind == ModKind::Dll) {
            for (const auto& [src, dll] : p.copies) { // "X.dll", its folder "X" and its settings "X.ini"
                if (lower(dll.extension()) == L".dll" && (lower(dst.filename()) == lower(dll.stem()) || lower(dst.stem()) == lower(dll.stem()))) {
                    owner.second = u8(dll.stem().native());
                    break;
                }
            }
        }
        by_mod[owner].push_back({ dst, had[i] });
    }
    for (const auto& [owner, files] : by_mod) {
        keep_previous(game_dir, owner.first, owner.second, files);
    }
}

bool run_install(const fs::path& game_dir, const InstallPlan& p, const fs::path& previews_dir)
{
    if (!p.error.empty() || !p.options.empty()) {
        return false;
    }
    bool ok = true;
    std::error_code ec;
    fs::create_directories(game_dir / L"mods", ec);
    // All new files are copied beside their targets first and swapped in only when every copy worked:
    // a failed update leaves the installed mod as it was.
    std::vector<fs::path> twins;
    for (const auto& [src, dst] : p.copies) {
        if (p.game_folder && disabled_twin(dst, src)) {
            twins.push_back(dst);
        }
    }
    const auto woken = wake_disabled(twins);
    ok = std::all_of(twins.begin(), twins.end(), [&](const fs::path& f) { return fs::exists(f, ec); }); // one is locked: change nothing
    const auto beside = [](const fs::path& dst, const wchar_t* suffix) { return fs::path(dst.native() + suffix); };
    for (const auto& [src, dst] : p.copies) {
        if (!ok) {
            break;
        }
        restore_old(dst); // else the only copy left of the installed mod would be deleted below
        const fs::path fresh = beside(dst, L".emm-new");
        fs::remove_all(fresh, ec); // left over from an install that was cut off
        if (lays_over(game_dir / L"mods", p, dst)) {
            lay_over(src, dst, fresh, ec);
        } else {
            fs::copy(src, fresh, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        }
        for (const auto& [file, rel] : p.extras) { // only a file mod has these, and it is one folder
            std::error_code e2;
            if (!ec && !fs::exists(fresh / rel, e2)) {
                fs::create_directories((fresh / rel).parent_path(), ec);
                if (!ec) {
                    fs::copy_file(file, fresh / rel, ec);
                }
            }
        }
        if (ec) {
            ok = false;
            break;
        }
    }
    size_t swapped = 0;
    std::vector<bool> had(p.copies.size(), false);
    for (; ok && swapped < p.copies.size(); ++swapped) {
        const fs::path& dst = p.copies[swapped].second;
        const fs::path old = beside(dst, L".emm-old");
        fs::remove_all(old, ec);
        had[swapped] = fs::exists(dst, ec);
        if (had[swapped]) {
            fs::rename(dst, old, ec);
            if (ec) {
                ok = false;
                break;
            }
        }
        fs::rename(beside(dst, L".emm-new"), dst, ec);
        if (ec) {
            if (had[swapped]) {
                fs::rename(old, dst, ec);
            }
            ok = false;
            break;
        }
    }
    // A shared copy of a merged mod is an ordinary mod here: without its record the app never takes it for its own.
    for (size_t i = 0; ok && i < p.copies.size(); ++i) {
        fs::remove(p.copies[i].second / L"merge_info.txt", ec);
        fs::remove(p.copies[i].second / L"merge_info.txt.new", ec);
    }
    if (ok && !p.game_folder) {
        keep_replaced(game_dir, p, had);
    }
    for (size_t i = 0; i < p.copies.size(); ++i) {
        const fs::path& dst = p.copies[i].second;
        if (!ok && i < swapped) { // put back what was already swapped
            fs::remove_all(dst, ec);
            if (had[i]) {
                fs::rename(beside(dst, L".emm-old"), dst, ec);
            }
        }
        if (ok) {
            fs::remove_all(beside(dst, L".emm-old"), ec);
        }
        fs::remove_all(beside(dst, L".emm-new"), ec);
    }
    if (ok) {
        drop_disabled(twins);
    } else {
        sleep_again(woken);
    }
    if (p.game_folder) { // not a loader mod: nothing to enable in the config
        discard_install(p);
        return ok;
    }
    // Before discard_install: the image may live in the extracted zip. A preview the user picked is kept.
    if (ok && !previews_dir.empty() && !p.source.empty() && !fs::exists(preview_path(previews_dir, p.name), ec)) {
        if (auto file = fs::is_regular_file(p.source, ec) ? std::optional(p.source) : pick_preview_image(p.source)) {
            if (auto img = load_image(*file)) {
                save_png(*img, preview_path(previews_dir, p.name)); // optional extra: a failure does not fail the install
            }
        }
    }
    discard_install(p);
    if (!ok) {
        return false;
    }
    const Ini ini = read_ini(game_dir / L"mod_loader_config.ini");
    for (const auto& part : p.parts) { // before the mods are looked through: it is none
        auto owners = part_owners(ini, part.name);
        for (const auto& o : part.owners) {
            if (std::none_of(owners.begin(), owners.end(), [&](const std::string& had_it) { return _stricmp(had_it.c_str(), o.c_str()) == 0; })) {
                owners.push_back(o);
            }
        }
        ok = set_part_owners(game_dir, part.name, owners) && ok;
    }
    if (p.randomizer) {
        return after_randomizer_install(game_dir, p.name, had[0]) && ok;
    }
    // A new mod can still be off: missing from an existing [files] list, or a leftover [disabled] entry.
    const auto enable = [&](ModKind kind, const std::string& name) {
        const auto mods = scan_mods(game_dir, read_ini(game_dir / L"mod_loader_config.ini"), SessionLog {});
        auto it = std::find_if(mods.begin(), mods.end(), [&](const ModEntry& m) { return m.kind == kind && m.name == name; });
        return it != mods.end() && (it->enabled || set_enabled(game_dir, *it, true));
    };
    bool on = enable(p.kind, p.name) && ok;
    for (const auto& [src, dst] : p.copies) { // a package can hold several DLL mods
        if (p.kind == ModKind::Dll && lower(dst.extension()) == L".dll" && fs::is_regular_file(dst, ec)) {
            on = enable(ModKind::Dll, u8(dst.stem().native())) && on;
        }
    }
    if (!p.files_name.empty()) {
        on = enable(ModKind::Files, p.files_name) && on;
    }
    const std::string& files = p.files_name.empty() ? p.name : p.files_name;
    return on && (p.savefile.empty() || set_savefile(game_dir, files, p.savefile));
}

} // namespace mgr
