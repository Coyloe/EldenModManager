#include "manager/lang.h"
#include "manager/core/manager_core.h"

#include <algorithm>
#include <fstream>

// library.ini is one tab-separated record per line (mod and folder names may hold '=', '[' or ';', never a tab):
//   folder <name>  |  favorite <mod key>  |  member <mod key> <folder>  |  note <mod key> <text>
// with mod key = "dll:name" / "files:name"; a note's line breaks are written as \n and a backslash as \\

namespace mgr {

static std::wstring lower(const std::string& s)
{
    std::wstring w = wide(s);
    CharLowerBuffW(w.data(), (DWORD)w.size()); // Turkish letters too
    return w;
}

static std::string mod_key(ModKind kind, const std::string& name)
{
    return (kind == ModKind::Dll ? "dll:" : "files:") + u8(lower(name));
}

static std::string trimmed(const std::string& s)
{
    const auto b = s.find_first_not_of(' ');
    return b == std::string::npos ? std::string() : s.substr(b, s.find_last_not_of(' ') - b + 1);
}

// Why name cannot be a folder, "" when it can. skip: the folder being renamed.
static std::string folder_name_error(const Library& lib, const std::string& name, const std::string& skip)
{
    if (name.empty()) {
        return tx("Klasör adı boş olamaz.", "The folder name cannot be empty.");
    }
    if (std::any_of(name.begin(), name.end(), [](char c) { return (unsigned char)c < 32; })) {
        return tx("Klasör adında geçersiz karakter var.", "The folder name has an invalid character.");
    }
    for (const auto& f : lib.folders) {
        if (f != skip && lower(f) == lower(name)) {
            return tx("Bu adda bir klasör zaten var.", "A folder with this name already exists.");
        }
    }
    return {};
}

static bool has_folder(const Library& lib, const std::string& name)
{
    return std::find(lib.folders.begin(), lib.folders.end(), name) != lib.folders.end();
}

static std::string escape_note(const std::string& s)
{
    std::string out;
    for (char c : s) {
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c != '\r' && c != '\t') {
            out += c;
        }
    }
    return out;
}

static std::string unescape_note(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            out += s[i] == 'n' ? '\n' : s[i];
        } else {
            out += s[i];
        }
    }
    return out;
}

Library load_library(const fs::path& file)
{
    Library lib;
    std::ifstream in(file, std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t a = line.find('\t');
        if (a == std::string::npos) {
            continue;
        }
        const std::string type = line.substr(0, a), rest = line.substr(a + 1);
        const size_t b = rest.find('\t');
        if (type == "folder" && folder_name_error(lib, rest, {}).empty()) {
            lib.folders.push_back(rest);
        } else if (type == "favorite") {
            lib.favorites.insert(rest);
        } else if (type == "member" && b != std::string::npos && has_folder(lib, rest.substr(b + 1))) {
            lib.members[rest.substr(0, b)] = rest.substr(b + 1);
        } else if (type == "note" && b != std::string::npos) {
            lib.notes[rest.substr(0, b)] = unescape_note(rest.substr(b + 1));
        }
    }
    return lib;
}

bool save_library(const Library& lib, const fs::path& file)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    fs::path tmp = file;
    tmp += L".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        for (const auto& f : lib.folders) { // before the members that name them
            out << "folder\t" << f << '\n';
        }
        for (const auto& key : lib.favorites) {
            out << "favorite\t" << key << '\n';
        }
        for (const auto& [key, folder] : lib.members) {
            out << "member\t" << key << '\t' << folder << '\n';
        }
        for (const auto& [key, note] : lib.notes) {
            out << "note\t" << key << '\t' << escape_note(note) << '\n';
        }
        out.close();
        if (!out) {
            return false;
        }
    }
    return MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool is_favorite(const Library& lib, const ModEntry& mod)
{
    return lib.favorites.count(mod_key(mod.kind, mod.name)) != 0;
}

void toggle_favorite(Library& lib, const ModEntry& mod)
{
    const std::string key = mod_key(mod.kind, mod.name);
    if (!lib.favorites.erase(key)) {
        lib.favorites.insert(key);
    }
}

std::string folder_of(const Library& lib, const ModEntry& mod)
{
    auto it = lib.members.find(mod_key(mod.kind, mod.name));
    return it == lib.members.end() ? std::string() : it->second;
}

std::string mod_note(const Library& lib, const ModEntry& mod)
{
    auto it = lib.notes.find(mod_key(mod.kind, mod.name));
    return it == lib.notes.end() ? std::string() : it->second;
}

void set_mod_note(Library& lib, const ModEntry& mod, const std::string& text)
{
    const std::string key = mod_key(mod.kind, mod.name);
    if (trimmed(text).empty()) {
        lib.notes.erase(key);
    } else {
        lib.notes[key] = text;
    }
}

std::string create_folder(Library& lib, const std::string& name)
{
    const std::string n = trimmed(name);
    std::string error = folder_name_error(lib, n, {});
    if (error.empty()) {
        lib.folders.push_back(n);
    }
    return error;
}

std::string rename_folder(Library& lib, const std::string& from, const std::string& to)
{
    auto it = std::find(lib.folders.begin(), lib.folders.end(), from);
    if (it == lib.folders.end()) {
        return tx("Klasör bulunamadı.", "Folder not found.");
    }
    const std::string n = trimmed(to), old = *it; // from may point into lib.folders
    std::string error = folder_name_error(lib, n, old);
    if (!error.empty()) {
        return error;
    }
    *it = n;
    for (auto& [key, folder] : lib.members) {
        if (folder == old) {
            folder = n;
        }
    }
    return {};
}

void delete_folder(Library& lib, const std::string& name)
{
    const std::string n = name; // name may point into lib.folders
    std::erase_if(lib.members, [&](const auto& m) { return m.second == n; });
    std::erase(lib.folders, n);
}

void move_to_folder(Library& lib, const ModEntry& mod, const std::string& folder)
{
    if (folder.empty()) {
        lib.members.erase(mod_key(mod.kind, mod.name));
    } else if (has_folder(lib, folder)) {
        lib.members[mod_key(mod.kind, mod.name)] = folder;
    }
}

void library_rename_mod(Library& lib, const ModEntry& mod, const std::string& new_name)
{
    const bool favorite = is_favorite(lib, mod);
    const std::string folder = folder_of(lib, mod);
    const std::string note = mod_note(lib, mod);
    library_remove_mod(lib, mod);
    const ModEntry renamed { new_name, mod.kind };
    library_remove_mod(lib, renamed); // leftovers of an earlier mod with that name
    if (favorite) {
        toggle_favorite(lib, renamed);
    }
    move_to_folder(lib, renamed, folder);
    set_mod_note(lib, renamed, note);
}

void library_remove_mod(Library& lib, const ModEntry& mod)
{
    const std::string key = mod_key(mod.kind, mod.name);
    lib.favorites.erase(key);
    lib.members.erase(key);
    lib.notes.erase(key);
}

} // namespace mgr
