#include "manager/core/package.h"

#include "manager/lang.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace mgr {

std::wstring lower(const fs::path& p)
{
    return normalize_rel(p.native()); // lowercases
}

static bool one_of(const std::wstring& name, std::initializer_list<const wchar_t*> list)
{
    return std::any_of(list.begin(), list.end(), [&](const wchar_t* x) { return name == x; });
}

std::vector<fs::directory_entry> entries(const fs::path& dir)
{
    std::vector<fs::directory_entry> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        out.push_back(*it);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return lower(a.path()) < lower(b.path()); });
    return out;
}

bool is_loader_dll(const fs::path& p)
{
    return lower(p.filename()) == L"dinput8.dll";
}

// DLLs the game loads by name from its own folder (ReShade, upscalers, hook DLLs): they only work there.
// dinput8.dll is not one of them here: that name is a loader, never installed.
bool is_proxy_dll(const fs::path& p)
{
    return one_of(lower(p.filename()), { L"dxgi.dll", L"d3d11.dll", L"d3d12.dll", L"winmm.dll", L"version.dll", L"winhttp.dll", L"xinput1_3.dll",
        L"xinput1_4.dll", L"dsound.dll", L"nvngx.dll" });
}

bool is_mod_dll(const fs::path& p)
{
    return lower(p.extension()) == L".dll" && !is_loader_dll(p) && !is_proxy_dll(p)
        && !one_of(lower(p.filename()), { L"modengine2.dll", L"me3_mod_host.dll", L"mod_loader.dll", L"lua.dll", L"zlib1.dll" });
}

bool is_archive(const fs::path& p)
{
    return one_of(lower(p.extension()), { L".zip", L".7z", L".rar" });
}

bool is_note(const fs::path& p)
{
    return one_of(lower(p.extension()), { L".txt", L".md", L".url", L".pdf", L".html", L".htm", L".png", L".jpg", L".jpeg", L".webp" });
}

bool is_side_note(const fs::path& p)
{
    const std::wstring name = lower(p.filename());
    const auto starts = [&](const wchar_t* x) { return name.starts_with(x); };
    return is_note(p) || one_of(lower(p.extension()), { L".pdb", L".lnk", L".me3", L".rtf", L".docx" })
        || (p.extension().empty() && (starts(L"licen") || starts(L"copying") || starts(L"readme") || starts(L"changelog") || starts(L"credits") || starts(L"notice")));
}

bool is_game_marker(const fs::directory_entry& e)
{
    const std::wstring name = lower(e.path().filename());
    return e.is_directory() ? one_of(name, { L"parts", L"chr", L"map", L"msg", L"menu", L"sd", L"action", L"event", L"param", L"script", L"sfx", L"obj", L"asset" })
                            : name == L"regulation.bin";
}

// Game folders the loader serves just as well but that say less about a package: they only decide when nothing else in
// it does (a movie or font replacement).
bool is_rare_marker(const fs::directory_entry& e)
{
    return e.is_directory()
        && one_of(lower(e.path().filename()), { L"movie", L"movie_dlc", L"font", L"material", L"shader", L"facegen", L"cutscene", L"expression" });
}

static bool is_text_file(const fs::path& p)
{
    return lower(p.filename()).ends_with(L".msgbnd.dcx");
}

bool is_text_folder(const fs::directory_entry& e)
{
    if (!e.is_directory() || !one_of(lower(e.path().filename()), { L"araae", L"deude", L"engus", L"frafr", L"itait", L"jpnjp", L"korkr", L"polpl", L"porbr",
                                  L"rusru", L"spaar", L"spaes", L"thath", L"zhocn", L"zhotw" })) {
        return false;
    }
    const auto list = entries(e.path());
    return std::any_of(list.begin(), list.end(), [](const auto& f) { return f.is_regular_file() && is_text_file(f.path()); });
}

bool has_me2_folder(const fs::path& dir)
{
    const auto list = entries(dir / L"mod"); // only a note in it: "put your mods here"
    return std::any_of(list.begin(), list.end(), [](const auto& e) { return e.is_directory() || !is_note(e.path()); });
}

bool has_mod_dll(const fs::path& dir)
{
    const auto list = entries(dir);
    return std::any_of(list.begin(), list.end(), [](const auto& e) { return e.is_regular_file() && is_mod_dll(e.path()); });
}

const wchar_t* folder_for(const fs::directory_entry& e)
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

FileList game_files(const fs::path& dir)
{
    FileList out;
    const auto list = entries(dir);
    const bool me2 = has_me2_folder(dir);
    const bool whole = std::any_of(list.begin(), list.end(), is_game_marker) || (!me2 && std::any_of(list.begin(), list.end(), is_rare_marker));
    if (!whole && !me2) {
        for (const auto& e : list) {
            if (const wchar_t* to = folder_for(e)) {
                out.push_back({ e.path(), fs::path(to) / e.path().filename() });
            } else if (is_text_folder(e)) {
                for (const auto& f : entries(e.path())) {
                    if (f.is_regular_file() && is_text_file(f.path())) {
                        out.push_back({ f.path(), fs::path(L"msg") / e.path().filename() / f.path().filename() });
                    }
                }
            }
        }
        return out;
    }
    const fs::path base = whole ? dir : dir / L"mod";
    std::error_code ec;
    for (fs::recursive_directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && !(it.depth() == 0 && is_note(it->path()))) {
            out.push_back({ it->path(), it->path().lexically_relative(base) });
        }
    }
    return out;
}

// An image inside the option, or one beside it named like it ("Black.png" next to "Black\").
static std::optional<fs::path> option_picture(const fs::path& dir)
{
    if (auto inside = pick_preview_image(dir)) {
        return inside;
    }
    for (const auto& e : entries(dir.parent_path())) {
        if (e.is_regular_file() && one_of(lower(e.path().extension()), { L".png", L".jpg", L".jpeg" }) && lower(e.path().stem()) == lower(dir.filename())) {
            return e.path();
        }
    }
    return std::nullopt;
}

// "Body / Black"; an archive and the folder in it often share a name, which is then said once.
static std::string option_name(const fs::path& rel)
{
    std::string out, last;
    for (const auto& part : rel) {
        const std::string s = u8(part.native());
        if (_stricmp(s.c_str(), last.c_str()) != 0) {
            out += (out.empty() ? "" : " / ") + s;
        }
        last = s;
    }
    return out;
}

std::vector<InstallOption> find_options(const fs::path& root)
{
    constexpr int k_depth = 6;
    constexpr size_t k_most = 200;
    std::vector<InstallOption> out;
    std::vector<std::set<std::wstring>> files;
    const auto add = [&](const fs::path& dir, const std::string& name, const FileList& own) {
        InstallOption o;
        o.name = name;
        o.dir = dir;
        files.emplace_back();
        for (const auto& [src, rel] : own) {
            files.back().insert(lower(rel));
        }
        if (own.empty()) { // DLL mods: two with the same file name are versions of one
            o.alone = true;
            for (const auto& e : entries(dir)) {
                if (e.is_regular_file() && is_mod_dll(e.path())) {
                    files.back().insert(L"mods\\" + lower(e.path().filename()));
                }
            }
        }
        out.push_back(std::move(o));
    };
    if (const auto loose = game_files(root); !loose.empty()) {
        add(root, tx("Ana dosyalar", "Main files"), loose);
        out[0].loose = true;
    }
    const auto walk = [&](const auto& self, const fs::path& dir, int depth) -> void {
        for (const auto& e : entries(dir)) {
            std::error_code ec;
            const std::wstring name = lower(e.path().filename());
            if (!e.is_directory(ec) || out.size() >= k_most || is_game_marker(e) || is_rare_marker(e) || name == L"modengine2" || name == k_staged || name == k_inner) {
                continue;
            }
            const auto own = has_mod_dll(e.path()) ? FileList {} : game_files(e.path());
            if (!own.empty() || has_mod_dll(e.path())) {
                add(e.path(), option_name(e.path().lexically_relative(root)), own);
                out.back().picture = option_picture(e.path());
            } else if (depth < k_depth) {
                self(self, e.path(), depth + 1);
            }
        }
    };
    walk(walk, root, 0);
    for (size_t a = 0; a < out.size(); ++a) {
        for (size_t b = a + 1; b < out.size(); ++b) {
            if (std::any_of(files[a].begin(), files[a].end(), [&](const std::wstring& f) { return files[b].count(f) != 0; })) {
                out[a].excludes.insert(b);
                out[b].excludes.insert(a);
            }
        }
    }
    return out;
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

// f is dir or lies in it, whatever letters the two are written in.
static bool is_in(const fs::path& f, const fs::path& dir)
{
    const fs::path rel = fs::path(lower(f)).lexically_relative(lower(dir));
    return !rel.empty() && *rel.begin() != L"..";
}

std::vector<std::pair<std::string, std::string>> quoted_values(const std::string& line)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (size_t open = line.find_first_of("\"'"); open != std::string::npos;) {
        const std::string quote = line.compare(open, 3, "'''") == 0 ? "'''" : line.substr(open, 1);
        const size_t from = open + quote.size(), close = line.find(quote, from);
        if (close == std::string::npos) {
            break;
        }
        std::string value = line.substr(from, close - from), key;
        for (size_t at = 0; quote == "\"" && (at = value.find("\\\\", at)) != std::string::npos; ++at) {
            value.erase(at, 1);
        }
        size_t end = line.substr(0, open).find_last_not_of(" \t");
        if (end != std::string::npos && line[end] == '=') {
            end = line.substr(0, end).find_last_not_of(" \t");
            for (; end != std::string::npos && (isalnum((unsigned char)line[end]) || line[end] == '_'); --end) { // one below 0 is npos
                key.insert(key.begin(), line[end]);
            }
        }
        out.push_back({ std::move(key), std::move(value) });
        open = line.find_first_of("\"'", close + quote.size());
    }
    return out;
}

// The DLLs a launch file names: me3's path = '...', ModEngine2's external_dlls = [ "..." ]. Comment lines name none.
static std::vector<fs::path> named_dlls(const fs::path& file)
{
    std::vector<fs::path> out;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line) && out.size() < 64;) {
        const size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#') {
            continue;
        }
        for (const auto& [_, v] : quoted_values(line)) {
            if (v.size() < 260 && v.size() > 4 && _stricmp(v.c_str() + v.size() - 4, ".dll") == 0) {
                out.push_back((file.parent_path() / wide(v)).lexically_normal());
            }
        }
    }
    return out;
}

FileList launched_dlls(const fs::path& root)
{
    FileList out;
    std::set<std::wstring> had;
    const auto add = [&](const fs::path& f, const fs::path& rel) {
        if (had.insert(lower(rel)).second) {
            out.push_back({ f, L"dll" / rel });
        }
    };
    const auto wanted = [](const fs::path& f) { // Seamless Co-op has a launcher of its own, which this app knows
        return is_mod_dll(f) && lower(f.filename()) != L"ersc.dll";
    };
    // A DLL with what is named like it: its settings and its own folder.
    const auto add_dll = [&](const fs::path& dll) {
        add(dll, dll.filename());
        for (const auto& e : entries(dll.parent_path())) {
            const fs::path& f = e.path();
            if (e.is_regular_file() && lower(f.stem()).starts_with(lower(dll.stem())) && lower(f.extension()) != L".dll" && lower(f.extension()) != L".pdb") {
                add(f, f.filename());
            } else if (e.is_directory() && lower(f.filename()) == lower(dll.stem())) {
                std::error_code ec, e2;
                for (fs::recursive_directory_iterator it(f, ec), end; !ec && it != end; it.increment(ec)) {
                    if (it->is_regular_file(e2)) {
                        add(it->path(), it->path().lexically_relative(dll.parent_path()));
                    }
                }
            }
        }
    };
    const auto add_folder = [&](const fs::path& dir) {
        for (const auto& e : entries(dir)) {
            if (e.is_regular_file() && wanted(e.path())) {
                add_dll(e.path());
            }
        }
    };
    add_folder(root / L"dll");
    // me3 and ModEngine2 packed away in a folder of the package ("internals\modengine\bin\win64\me3.exe") have a dll\ there.
    const auto launcher_in = [](const fs::path& dir) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(dir / L"bin", ec), end; !ec && it != end; it.increment(ec)) {
            const std::wstring name = lower(it->path().filename());
            if (name.starts_with(L"me3") || name.starts_with(L"modengine2")) {
                return true;
            }
        }
        return fs::exists(dir / L"me3_mod_host.dll", ec) || fs::exists(dir / L"modengine2.dll", ec);
    };
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        const std::wstring name = lower(it->path().filename());
        if (!it->is_directory(e2)) {
            continue;
        }
        if (it.depth() >= 4 || is_game_marker(*it) || (it.depth() == 0 && (name == L"mod" || name == L"dll")) || name == k_staged || name == k_inner) {
            it.disable_recursion_pending();
        } else if (name == L"dll" && launcher_in(it->path().parent_path())) {
            add_folder(it->path());
        }
    }
    for (const fs::path& dir : { root, root / L"me3" }) {
        for (const auto& e : entries(dir)) {
            if (e.is_regular_file() && one_of(lower(e.path().extension()), { L".me3", L".toml" })) {
                for (const auto& dll : named_dlls(e.path())) {
                    std::error_code e2;
                    if (wanted(dll) && is_in(dll, root) && fs::is_regular_file(dll, e2)) {
                        add_dll(dll);
                    }
                }
            }
        }
    }
    return out;
}

std::vector<std::string> left_out(const fs::path& root, const std::vector<fs::path>& used)
{
    std::vector<std::string> out;
    std::set<std::wstring> told;
    const bool whole = std::find(used.begin(), used.end(), root) != used.end();
    const auto has_program = [](const fs::path& dir) {
        const auto list = entries(dir);
        return std::any_of(list.begin(), list.end(), [](const auto& e) { return lower(e.path().extension()) == L".exe"; });
    };
    const auto goes_in = [&](const fs::path& f) { return std::any_of(used.begin(), used.end(), [&](const fs::path& u) { return u != root && is_in(f, u); }); };
    const auto tell = [&](const fs::path& f) {
        const fs::path rel = f.lexically_relative(root);
        fs::path shown = *rel.begin();
        std::error_code ec;
        const fs::directory_entry top(root / shown, ec);
        if (ec || (whole && (is_game_marker(top) || is_rare_marker(top) || lower(shown) == L"dll"))) {
            return;
        }
        // "dll" says little, and of some folders a part goes in: then the folder below is meant.
        const bool parted = std::any_of(used.begin(), used.end(), [&](const fs::path& u) { return u != root && is_in(u, root / shown); });
        if ((parted || lower(shown) == L"dll") && std::next(rel.begin()) != rel.end()) {
            shown /= *std::next(rel.begin());
        }
        if (told.insert(lower(shown)).second) {
            out.push_back(u8(shown.native()));
        }
    };
    for (const auto& o : find_options(root)) {
        const bool around = std::any_of(used.begin(), used.end(), [&](const fs::path& u) { return u != root && is_in(u, o.dir); });
        if (!o.loose && !around && !goes_in(o.dir) && !(o.alone && has_program(o.dir))) { // a launcher with its DLLs is no mod
            tell(o.dir);
        }
    }
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_directory(e2)) {
            const std::wstring name = lower(it->path().filename());
            if (goes_in(it->path()) || name == k_staged || name == k_inner) {
                it.disable_recursion_pending();
            }
        } else if (is_archive(it->path()) && !goes_in(it->path())) {
            tell(it->path());
        }
    }
    return out;
}

std::set<std::wstring> names_in_dll(const fs::path& dll, const std::set<std::wstring>& names)
{
    constexpr uintmax_t k_most = 256u << 20;
    std::set<std::wstring> out;
    std::error_code ec;
    const auto size = fs::file_size(dll, ec);
    std::ifstream in(dll, std::ios::binary);
    if (ec || size > k_most || !in) {
        return out;
    }
    std::string bytes((size_t)size, '\0');
    in.read(bytes.data(), (std::streamsize)size);
    std::transform(bytes.begin(), bytes.end(), bytes.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; });
    const auto letter = [](char c) { return isalnum((unsigned char)c) || c == '_'; };
    // The whole name only: "data" is not in "metadata", but is in "\data\". step: bytes per letter. A UTF-16 text may follow right
    // after a plain one, whose last letter and closing zero look like a letter of its own; the byte before them tells.
    const auto holds = [&](const std::string& text, size_t step) {
        for (size_t at = bytes.find(text); at != std::string::npos; at = bytes.find(text, at + 1)) {
            const size_t after = at + text.size();
            const bool in_word = at >= step && letter(bytes[at - step]) && (step == 1 || (bytes[at - 1] == 0 && (at < 3 || bytes[at - 3] == 0)));
            if (!in_word && (after >= bytes.size() || !letter(bytes[after]))) {
                return true;
            }
        }
        return false;
    };
    for (const auto& name : names) {
        if (holds(u8(name), 1) || holds(std::string((const char*)name.data(), name.size() * sizeof(wchar_t)), sizeof(wchar_t))) {
            out.insert(name);
        }
    }
    return out;
}

static bool is_save(const fs::path& f)
{
    const std::wstring ext = lower(f.extension());
    return ext == L".sl2" || ext == L".co2";
}

void keep_only_saves(InstallPlan& p)
{
    if (!p.saves.empty() || (!p.error.empty() && !p.unknown)) { // that is all there is, or the package did not open
        return;
    }
    InstallPlan only;
    only.temp = p.temp;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(p.temp, ec), end; !p.temp.empty() && !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && is_save(it->path())) {
            only.saves.push_back(it->path());
        }
    }
    only.error = tx("Bu pakette kayıt dosyası (.sl2, .co2) yok.", "There is no save file (.sl2, .co2) in this package.");
    if (only.saves.empty()) {
        discard_install(p);
        only.temp.clear();
    }
    p = only;
}

void describe_unknown(const fs::path& root, InstallPlan& p)
{
    constexpr size_t k_most = 200, k_count = 20000;
    std::vector<std::pair<int, std::wstring>> files; // depth, path
    std::error_code ec;
    bool loader = false, dll = false, archive = false, table = false, text = false;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end && files.size() < k_count; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) {
            continue;
        }
        files.push_back({ it.depth(), it->path().lexically_relative(root).native() });
        const std::wstring ext = lower(it->path().extension());
        loader = loader || is_loader_dll(it->path());
        dll = dll || is_mod_dll(it->path()) || is_proxy_dll(it->path());
        archive = archive || is_archive(it->path());
        table = table || ext == L".ct";
        text = text || is_text_file(it->path());
        if (is_save(it->path())) {
            p.saves.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    p.unknown = true;
    p.content_count = files.size();
    for (size_t i = 0; i < files.size() && i < k_most; ++i) {
        p.contents.push_back(u8(files[i].second));
        const std::wstring name = lower(fs::path(files[i].second).filename());
        const bool note = is_note(name) || name.ends_with(L".rtf") || name.ends_with(L".docx");
        if (p.notes.empty() && note && (name.find(L"read") != std::wstring::npos || name.find(L"install") != std::wstring::npos || name.find(L"oku") != std::wstring::npos)) {
            p.notes = p.contents.back();
        }
    }
    p.looks_like = files.empty() ? tx("Paket boş.", "The package is empty.")
        : loader && dll ? tx("Kendi mod loader'ını (dinput8.dll) da getiriyor; ona gerek yok. Paketi aç ve yalnız içindeki modun .dll dosyasını buraya ekle.", "It brings its own mod loader (dinput8.dll), which you do not need. Unpack the package and add only the mod's own .dll to this program.")
        : loader  ? tx("Bu başka bir mod loader'ı (dinput8.dll). Ona gerek yok: modlarını bu program yüklüyor.", "This is another mod loader (dinput8.dll). You do not need it: this program loads your mods.")
        : !p.saves.empty() ? tx("Bu bir kayıt dosyası, mod değil.", "This is a save file, not a mod.")
        : text    ? tx("Bunlar oyunun metin dosyaları, ama paket hangi dil için olduklarını söylemiyor. Onları bir klasörde msg\\<dil>\\ içine koy (İngilizce: msg\\engus) ve o klasörü ekle.",
                 "These are the game's text files, but the package does not say for which language. Put them into a folder as msg\\<language>\\ (English: msg\\engus) and add that folder.")
        : archive ? tx("İçinde başka bir arşiv var. Paketi aç ve içindeki arşivi buraya ekle.", "There is another archive in it. Unpack the package and add the archive inside to this program.")
        : table   ? tx("Bu bir Cheat Engine tablosu; kurulmaz, Cheat Engine ile açılır.", "This is a Cheat Engine table; it is opened with Cheat Engine, not installed.")
                  : "";
}

} // namespace mgr
