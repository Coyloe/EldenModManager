#include "lang.h"
#include "manager/core/regulation.h"
#include "manager/core/manager_core.h"
#include "manager/core/merged_mod.h"
#include "manager/core/coop.h"

#include <algorithm>
#include <fstream>
#include <set>

namespace mgr {

static std::wstring lower(const fs::path& p)
{
    return normalize_rel(p.native()); // lowercases
}

static bool is_game_marker(const fs::directory_entry& e)
{
    static const wchar_t* dirs[] = { L"parts", L"chr", L"map", L"msg", L"menu", L"sd", L"action", L"event",
        L"param", L"script", L"sfx", L"obj", L"asset" };
    const std::wstring name = lower(e.path().filename());
    if (!e.is_directory()) {
        return name == L"regulation.bin";
    }
    return std::any_of(std::begin(dirs), std::end(dirs), [&](const wchar_t* d) { return name == d; });
}

// Game folders the loader serves just as well but that say less about a package: they only decide when nothing else in
// it does (a movie or font replacement).
static bool is_rare_marker(const fs::directory_entry& e)
{
    static const wchar_t* dirs[] = { L"movie", L"movie_dlc", L"font", L"material", L"shader", L"facegen", L"cutscene", L"expression" };
    const std::wstring name = lower(e.path().filename());
    return e.is_directory() && std::any_of(std::begin(dirs), std::end(dirs), [&](const wchar_t* d) { return name == d; });
}

static std::vector<fs::directory_entry> entries(const fs::path& dir)
{
    std::vector<fs::directory_entry> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        out.push_back(*it);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return lower(a.path()) < lower(b.path()); });
    return out;
}

static bool is_loader_dll(const fs::path& p)
{
    return lower(p.filename()) == L"dinput8.dll";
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

static bool extract_zip(const fs::path& zip, const fs::path& to)
{
    return extract_archive(zip, to);
}

// DLLs the game loads by name from its own folder (ReShade, upscalers, hook DLLs): they only work there.
// dinput8.dll is not one of them here: that name is a loader, never installed.
static bool is_proxy_dll(const fs::path& p)
{
    static const wchar_t* names[] = { L"dxgi.dll", L"d3d11.dll", L"d3d12.dll", L"winmm.dll", L"version.dll", L"winhttp.dll",
        L"xinput1_3.dll", L"xinput1_4.dll", L"dsound.dll", L"nvngx.dll" };
    const std::wstring n = lower(p.filename());
    return std::any_of(std::begin(names), std::end(names), [&](const wchar_t* x) { return n == x; });
}

static bool is_note(const fs::path& p) // readmes and screenshots stay in the package
{
    static const wchar_t* exts[] = { L".txt", L".md", L".url", L".pdf", L".html", L".htm", L".png", L".jpg", L".jpeg", L".webp" };
    const std::wstring e = lower(p.extension());
    return std::any_of(std::begin(exts), std::end(exts), [&](const wchar_t* x) { return e == x; });
}

// Copies the package root's entries beside eldenring.exe; they show up under "Harici Modlar". A package that would
// replace one of the game's own files (or our loader and its files) is refused whole.
static void plan_game_folder(const std::vector<fs::directory_entry>& list, const std::string& name, const fs::path& game_dir, InstallPlan& p)
{
    p.game_folder = true;
    p.name = name;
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

static fs::path new_temp()
{
    return fs::temp_directory_path() / L"elden_mod_install" / std::to_wstring(GetTickCount64());
}

// Bare game files whose folder is clear from the name: "bd_f_0000.partsbnd.dcx" belongs in parts\.
static const wchar_t* folder_for(const fs::directory_entry& e)
{
    static const std::pair<const wchar_t*, const wchar_t*> map[] = { { L".partsbnd.dcx", L"parts" }, { L".chrbnd.dcx", L"chr" },
        { L".anibnd.dcx", L"chr" }, { L".behbnd.dcx", L"chr" }, { L".texbnd.dcx", L"chr" }, { L".ffxbnd.dcx", L"sfx" } };
    const std::wstring name = lower(e.path().filename());
    for (const auto& [suffix, dir] : map) {
        if (e.is_regular_file() && name.ends_with(suffix)) {
            return dir;
        }
    }
    return nullptr;
}

// Copies those files, from any depth ("Arms Slot\parts\..." packs), into a temp tree (parts\..., chr\...) that installs
// like a normal file mod; other files are skipped. The user's own folder is never changed.
static bool stage_loose_files(const fs::path& root, const std::string& name, const fs::path& mods, InstallPlan& p)
{
    std::vector<fs::directory_entry> list;
    std::set<std::wstring> seen;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (folder_for(*it)) {
            if (!seen.insert(lower(it->path().filename())).second) {
                p.error = tx("Pakette aynı oyun dosyasının birden fazla seçeneği var (", "The package has more than one option for the same game file (") + u8(it->path().filename().native())
                    + tx("). İstediğin seçeneğin klasörünü tek başına kur.", "). Install just the folder of the option you want.");
                return true;
            }
            list.push_back(*it);
        }
    }
    if (list.empty()) {
        return false;
    }
    if (p.temp.empty()) {
        p.temp = new_temp();
    }
    const fs::path staged = p.temp / L"~staged";
    for (const auto& e : list) {
        if (const wchar_t* dir = folder_for(e)) {
            fs::create_directories(staged / dir, ec);
            fs::copy_file(e.path(), staged / dir / e.path().filename(), fs::copy_options::overwrite_existing, ec);
            if (ec) {
                return false;
            }
        }
    }
    p.copies.push_back({ staged, mods / wide(name) });
    return true;
}

std::string me3_savefile(const fs::path& root)
{
    for (const fs::path& dir : { root, root / L"me3" }) {
        for (const auto& e : entries(dir)) {
            if (!e.is_regular_file() || lower(e.path().extension()) != L".me3") {
                continue;
            }
            std::ifstream in(e.path());
            for (std::string line; std::getline(in, line);) { // TOML: savefile = "ER0000.cnv"
                const size_t eq = line.find('=');
                if (eq == std::string::npos || line.substr(0, line.find_first_of(" \t=")) != "savefile") {
                    continue;
                }
                std::string v = line.substr(eq + 1);
                const size_t open = v.find_first_not_of(" \t"); // a comment may follow the value
                const bool quoted = open != std::string::npos && (v[open] == '"' || v[open] == '\'');
                v.resize(std::min(v.size(), quoted ? v.find(v[open], open + 1) : v.find('#')));
                std::erase_if(v, [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '"' || c == '\''; });
                if (is_save_name(v)) {
                    return v;
                }
            }
        }
    }
    return {};
}

// The game files that come with a DLL mod (game folders, regulation.bin, mod\\, loose game files at the top) become a
// file mod of their own beside it.
static bool stage_dll_extras(const fs::path& root, const std::vector<fs::directory_entry>& list, const fs::path& mods, InstallPlan& p)
{
    std::vector<fs::directory_entry> game;
    for (const auto& e : list) {
        if (is_game_marker(e) || folder_for(e)) {
            game.push_back(e);
        }
    }
    std::error_code ec;
    const bool me2 = game.empty() && fs::is_directory(root / L"mod", ec);
    if (game.empty() && !me2) {
        return true;
    }
    if (p.temp.empty()) {
        p.temp = new_temp();
    }
    const fs::path staged = p.temp / L"~staged";
    fs::create_directories(staged, ec);
    if (me2) {
        fs::copy(root / L"mod", staged, fs::copy_options::recursive, ec);
    }
    for (const auto& e : game) {
        if (ec) {
            break;
        }
        const wchar_t* dir = folder_for(e);
        const fs::path to = dir ? staged / dir : staged;
        fs::create_directories(to, ec);
        fs::copy(e.path(), to / e.path().filename(), fs::copy_options::recursive, ec);
    }
    if (ec) {
        return false;
    }
    p.files_name = p.name + " files";
    p.savefile = me3_savefile(root);
    p.copies.push_back({ staged, mods / wide(p.files_name) });
    return true;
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

static void plan_folder(fs::path root, std::string name, const fs::path& mods, InstallPlan& p)
{
    // A lone top folder is a wrapper ("ModName\..."), unless it already is game structure or ME2's mod\.
    for (auto list = entries(root); list.size() == 1 && list[0].is_directory() && !is_game_marker(list[0]) && !is_rare_marker(list[0])
         && lower(list[0].path().filename()) != L"mod";
         list = entries(root)) {
        root = list[0].path();
        name = u8(root.filename().native());
    }
    const auto list = entries(root);

    // Programs and proxy DLLs work only from the game folder (Seamless-style launcher + folder, ReShade, upscalers);
    // ModEngine2 packs also carry a launcher but bring their mod in mod\ (or game folders), handled below.
    const bool tool = std::any_of(list.begin(), list.end(), [](const fs::directory_entry& e) {
        return e.is_regular_file() && (lower(e.path().extension()) == L".exe" || is_proxy_dll(e.path()));
    });
    if (tool && std::none_of(list.begin(), list.end(), is_game_marker) && !fs::is_directory(root / L"mod")) {
        plan_game_folder(list, name, mods.parent_path(), p);
        return;
    }

    for (const auto& e : list) {
        if (e.is_regular_file() && lower(e.path().extension()) == L".dll" && !is_loader_dll(e.path())) {
            if (p.name.empty()) {
                p.name = u8(e.path().stem().native());
            }
            p.copies.push_back({ e.path(), mods / e.path().filename() });
            const fs::path own = root / e.path().stem();
            if (fs::is_directory(own)) {
                p.copies.push_back({ own, mods / e.path().stem() });
            }
        }
    }
    if (!p.copies.empty()) {
        p.kind = ModKind::Dll;
        // Settings files beside the DLL go with it; anything else that stays behind is named to the user.
        const auto dlls = p.copies;
        for (const auto& e : list) {
            const fs::path f = e.path();
            const bool taken = std::any_of(dlls.begin(), dlls.end(), [&](const auto& c) { return c.first == f; });
            if (taken || is_loader_dll(f) || is_game_marker(e) || folder_for(e) || lower(f.filename()) == L"mod" || (e.is_regular_file() && is_note(f))) {
                continue;
            }
            const bool own = std::any_of(dlls.begin(), dlls.end(), [&](const auto& c) { return lower(c.first.stem()) == lower(f.stem()); });
            if (e.is_regular_file() && is_settings_file(f, own)) {
                p.copies.push_back({ f, mods / f.filename() });
            } else {
                p.skipped.push_back(u8(f.filename().native()));
            }
        }
        if (!stage_dll_extras(root, list, mods, p)) {
            p.error = tx("Dosya kopyalanamadı.", "The file could not be copied.");
        }
        return;
    }
    p.kind = ModKind::Files;
    p.name = name;
    p.savefile = me3_savefile(root);
    if (p.savefile.empty() && lower(wide(name)).find(L"convergence") != std::wstring::npos) {
        p.savefile = "ER0000.cnv"; // Convergence's own save, even without its .me3 profile
    }
    if (std::any_of(list.begin(), list.end(), is_game_marker)
        || (!fs::is_directory(root / L"mod") && std::any_of(list.begin(), list.end(), is_rare_marker))) {
        p.copies.push_back({ root, mods / wide(name) });
    } else if (fs::is_directory(root / L"mod")) {
        p.copies.push_back({ root / L"mod", mods / wide(name) });
    } else if (!stage_loose_files(root, name, mods, p)) {
        p.error = tx("Tanınmayan paket: içinde .dll, .exe, oyun klasörü (parts, regulation.bin...), oyun dosyası (.partsbnd.dcx...) veya mod\\ klasörü yok.", "Unrecognized package: it has no .dll, .exe, game folder (parts, regulation.bin...), game file (.partsbnd.dcx...) or mod\\ folder.");
    }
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
}

static bool disabled_twin(const fs::path& p, const fs::path& fresh);

InstallPlan plan_install(const fs::path& game_dir, const fs::path& input)
{
    InstallPlan p;
    const fs::path mods = game_dir / L"mods";
    const std::wstring ext = lower(input.extension());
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
        if (ec || !extract_zip(input, p.temp)) {
            p.error = tx("Arşiv açılamadı.", "Could not open the archive.");
        } else {
            plan_folder(p.temp, u8(input.stem().native()), mods, p);
            p.source = p.temp;
        }
    } else if (fs::is_regular_file(input, ec) && ext == L".exe") {
        // A self-extracting archive opens like one; any other program goes into the game folder as it is.
        p.temp = new_temp();
        fs::create_directories(p.temp, ec);
        if (!ec && extract_zip(input, p.temp) && !fs::is_empty(p.temp, ec)) {
            plan_folder(p.temp, u8(input.stem().native()), mods, p);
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
        p.name = own.empty() ? std::string("regulation") : u8(own.native());
        p.temp = new_temp();
        fs::create_directories(p.temp, ec);
        if (!ec) {
            fs::copy_file(input, p.temp / L"regulation.bin", ec);
        }
        if (ec) {
            p.error = tx("Dosya kopyalanamadı.", "The file could not be copied.");
        }
        p.copies.push_back({ p.temp, mods / wide(p.name) });
    } else if (fs::is_directory(input, ec)) {
        plan_folder(input, u8(input.filename().native()), mods, p);
        p.source = input;
    } else {
        p.error = tx("Desteklenmeyen dosya: .dll, .exe, .zip, .7z, .rar, regulation.bin veya klasör kurulur.", "Unsupported file: you can install a .dll, .exe, .zip, .7z, .rar, regulation.bin or a folder.");
    }

    for (const auto& [src, dst] : p.copies) {
        if (p.error.empty()) {
            p.error = unsafe_copy(src, dst);
        }
    }

    if (!p.error.empty()) {
        discard_install(p);
        p.temp.clear();
        p.copies.clear();
        return p;
    }
    // "Merged regulation" is the app's own mod: a shared copy of one is added beside it, not over it.
    if (p.kind == ModKind::Files && !p.game_folder && _stricmp(p.name.c_str(), k_merged_name) == 0) {
        const fs::path taken = mods / wide(p.name);
        p.name += " (2)";
        for (auto& [src, dst] : p.copies) {
            if (_wcsicmp(dst.c_str(), taken.c_str()) == 0) {
                dst = mods / wide(p.name);
            }
        }
    }
    p.programs = find_programs(p.copies);
    if (!p.files_name.empty()) {
        find_clashes(mods, p.files_name, p);
    } else if (p.kind == ModKind::Files && !p.game_folder) {
        find_clashes(mods, p.name, p);
    }
    p.exists = std::any_of(p.copies.begin(), p.copies.end(), [&](const auto& c) {
        const bool kept = p.kind == ModKind::Dll && !p.game_folder && fs::is_regular_file(c.first) && lower(c.second.extension()) != L".dll";
        return !kept && (fs::exists(c.second) || (p.game_folder && disabled_twin(c.second, c.first)));
    });
    return p;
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
}

bool run_install(const fs::path& game_dir, const InstallPlan& p, const fs::path& previews_dir)
{
    if (!p.error.empty()) {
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
        // A DLL mod's folder holds its settings too; a file mod is only game files, and an old one left there would load.
        if (p.game_folder || (p.kind == ModKind::Dll && (p.files_name.empty() || dst != game_dir / L"mods" / wide(p.files_name)))) {
            lay_over(src, dst, fresh, ec);
        } else {
            fs::copy(src, fresh, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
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
        if (auto file = pick_preview_image(p.source)) {
            if (auto img = load_image(*file)) {
                save_png(*img, preview_path(previews_dir, p.name)); // optional extra: a failure does not fail the install
            }
        }
    }
    discard_install(p);
    if (!ok) {
        return false;
    }
    // A new mod can still be off: missing from an existing [files] list, or a leftover [disabled] entry.
    const auto enable = [&](ModKind kind, const std::string& name) {
        const auto mods = scan_mods(game_dir, read_ini(game_dir / L"mod_loader_config.ini"), SessionLog {});
        auto it = std::find_if(mods.begin(), mods.end(), [&](const ModEntry& m) { return m.kind == kind && m.name == name; });
        return it != mods.end() && (it->enabled || set_enabled(game_dir, *it, true));
    };
    bool on = enable(p.kind, p.name);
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
