#include "manager/core/load_help.h"

#include "manager/lang.h"

#include <algorithm>
#include <fstream>
#include <regex>

namespace mgr {

namespace {

// A PE file read piece by piece: every offset in it comes from the file, so every read is checked.
struct Pe {
    std::ifstream f;
    std::vector<IMAGE_SECTION_HEADER> sections;
    DWORD imports = 0; // RVA of the import table

    explicit Pe(const fs::path& file) : f(file, std::ios::binary)
    {
        IMAGE_DOS_HEADER dos {};
        IMAGE_NT_HEADERS64 nt {};
        if (!read(0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || !read((uint64_t)dos.e_lfanew, nt) || nt.Signature != IMAGE_NT_SIGNATURE
            || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || nt.OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
            return;
        }
        const uint64_t table = (uint64_t)dos.e_lfanew + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;
        for (WORD i = 0; i < nt.FileHeader.NumberOfSections && i < 96; ++i) {
            IMAGE_SECTION_HEADER s {};
            if (!read(table + i * sizeof(s), s)) {
                return;
            }
            sections.push_back(s);
        }
        imports = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    }

    template <class T> bool read(uint64_t at, T& out)
    {
        f.clear();
        f.seekg((std::streamoff)at);
        return (bool)f.read((char*)&out, sizeof(T));
    }

    uint64_t offset(DWORD rva) const // 0: not in the file
    {
        for (const auto& s : sections) {
            if (rva >= s.VirtualAddress && rva - s.VirtualAddress < s.SizeOfRawData) {
                return (uint64_t)s.PointerToRawData + (rva - s.VirtualAddress);
            }
        }
        return 0;
    }

    std::string text(DWORD rva)
    {
        std::string out;
        const uint64_t at = offset(rva);
        f.clear();
        f.seekg((std::streamoff)at);
        for (char c; at && out.size() < 260 && f.get(c) && c;) {
            out += c;
        }
        return out;
    }
};

std::wstring lower(const std::string& name) { return normalize_rel(wide(name)); }

// Microsoft Visual C++'s own files. The ones ending in "d" are for developers and no installer brings them.
bool is_runtime(const std::string& name)
{
    static const std::regex own(R"((vcruntime|msvcp|msvcr|concrt|vcomp|vcamp|vccorlib|mfc)\d{2,3}.*\.dll)", std::regex::icase);
    return std::regex_match(name, own);
}

bool is_test_runtime(const std::string& name)
{
    static const std::regex own(R"(ucrtbased\.dll|(vcruntime|msvcp|msvcr|concrt|vcomp|vcamp|vccorlib|mfc)\d{2,3}(d_\w+|(_\w+?)?u?d)\.dll)", std::regex::icase);
    return std::regex_match(name, own);
}

} // namespace

std::vector<std::string> dll_imports(const fs::path& dll)
{
    std::vector<std::string> out;
    Pe pe(dll);
    const uint64_t at = pe.imports ? pe.offset(pe.imports) : 0;
    for (size_t i = 0; at && i < 1000; ++i) {
        IMAGE_IMPORT_DESCRIPTOR d {};
        if (!pe.read(at + i * sizeof(d), d) || !d.Name) {
            break;
        }
        const std::string name = pe.text(d.Name);
        if (name.empty() || !std::all_of(name.begin(), name.end(), [](unsigned char c) { return c > 32 && c < 127 && !strchr("\\/:*?\"<>|", c); })) {
            break; // not a file name: the table is damaged
        }
        out.push_back(name);
    }
    return out;
}

std::vector<fs::path> dll_places(const fs::path& game_dir)
{
    std::vector<fs::path> out { game_dir };
    wchar_t dir[MAX_PATH];
    if (GetSystemDirectoryW(dir, MAX_PATH)) {
        out.push_back(dir);
    }
    if (GetWindowsDirectoryW(dir, MAX_PATH)) {
        out.push_back(dir);
    }
    std::wstring path(GetEnvironmentVariableW(L"PATH", nullptr, 0), L'\0');
    path.resize(GetEnvironmentVariableW(L"PATH", path.data(), (DWORD)path.size()));
    for (size_t at = 0; at < path.size();) {
        const size_t end = std::min(path.find(L';', at), path.size());
        if (end > at) {
            out.push_back(path.substr(at, end - at));
        }
        at = end + 1;
    }
    return out;
}

std::vector<std::string> missing_dlls(const fs::path& dll, const std::vector<fs::path>& places)
{
    std::vector<std::string> out;
    std::set<std::wstring> seen;
    std::vector<fs::path> look { dll };
    for (size_t i = 0; i < look.size() && i < 40; ++i) {
        for (const std::string& name : dll_imports(look[i])) {
            const std::wstring n = lower(name);
            if (n.starts_with(L"api-ms-") || n.starts_with(L"ext-ms-") || !seen.insert(n).second) { // names Windows answers itself, not files
                continue;
            }
            std::error_code ec;
            if (const fs::path beside = dll.parent_path() / n; fs::exists(beside, ec)) {
                look.push_back(beside);
            } else if (std::none_of(places.begin(), places.end(), [&](const fs::path& p) { return fs::exists(p / n, ec); })) {
                out.push_back(name);
            }
        }
    }
    return out;
}

LoadHelp load_help(const std::string& code, const std::vector<std::string>& missing)
{
    const char* const page = tx("Modun sayfasındaki \"Requirements\" (gerekenler) bölümüne bak ve orada yazanları kur.", "Look under \"Requirements\" on the mod's page and install what is listed there.");
    std::string names;
    for (size_t i = 0; i < missing.size() && i < 4; ++i) {
        names += (i ? ", " : "") + missing[i];
    }
    LoadHelp h;
    switch (strtoul(code.c_str(), nullptr, 10)) {
    case ERROR_MOD_NOT_FOUND:
    case ERROR_DLL_NOT_FOUND:
        if (missing.empty()) {
            h.what = tx("Bu modun ihtiyaç duyduğu bir dosya yoktu.", "A file this mod needs was missing.");
            h.todo = tx("Şimdi eksik görünen bir dosya yok; oyunu bir kez daha aç. Hata sürerse modun sayfasındaki \"Requirements\" (gerekenler) bölümüne bak.",
                "Nothing seems to be missing now, so start the game once more. If the error stays, look under \"Requirements\" on the mod's page.");
        } else if (std::any_of(missing.begin(), missing.end(), is_test_runtime)) {
            h.what = tx("Yapımcı bu modun deneme sürümünü yayınlamış; yalnızca geliştiricilerde olan bir dosya istiyor: ", "The author published a test build of this mod; it needs a file only developers have: ") + names + ".";
            h.todo = tx("Bunu yalnızca yapımcı düzeltebilir. Sayfasında başka bir sürüm ara ya da yapımcıya yaz.", "Only the author can fix this. Look for another version on its page, or tell them.");
        } else if (std::all_of(missing.begin(), missing.end(), is_runtime)) {
            h.runtime = true;
            h.what = tx("Bu mod Microsoft Visual C++ istiyor; bu bilgisayarda eksik olan: ", "This mod needs Microsoft Visual C++. Missing on this PC: ") + names + ".";
            h.todo = tx("Microsoft'un sayfasından X64 sürümünü kur, sonra oyunu yeniden aç.", "Install the X64 version from Microsoft's page, then start the game again.");
        } else {
            h.what = tx("Bu modun ihtiyaç duyduğu dosya eksik: ", "A file this mod needs is missing: ") + names + ".";
            h.todo = page;
        }
        break;
    case ERROR_PROC_NOT_FOUND:
        h.what = tx("Bu modun ihtiyaç duyduğu dosya var, ama başka bir sürümü.", "A file this mod needs is there, but in another version.");
        h.todo = tx("Modun ve sayfasındaki \"Requirements\" (gerekenler) bölümünde yazanların en yeni sürümünü kur.", "Install the newest version of the mod and of what is listed under \"Requirements\" on its page.");
        break;
    case ERROR_BAD_EXE_FORMAT:
        h.what = tx("Modun dosyası bozuk ya da 32 bit; Elden Ring 64 bit mod ister.", "The mod's file is damaged or 32-bit; Elden Ring needs 64-bit mods.");
        h.todo = tx("Modu yeniden indirip bunun üzerine kur.", "Download the mod again and install it over this one.");
        break;
    case ERROR_DLL_INIT_FAILED:
    case ERROR_NOACCESS:
        h.what = tx("Modun dosyası bulundu, ama mod açılırken kendisi durdu.", "The mod's file was found, but the mod itself stopped while starting.");
        h.todo = tx("Çoğu zaman mod oyunun başka bir sürümü için yapılmıştır. Sayfasında yeni sürümüne bak.", "Often it was made for another version of the game. Look for a newer version on its page.");
        break;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
        h.what = tx("Windows oyunun bu dosyayı açmasına izin vermedi.", "Windows did not let the game open this file.");
        h.todo = tx("Bunu çoğu zaman antivirüs programı yapar: onun geçmişine bak. Dosyaya yalnızca kaynağına güveniyorsan izin ver.", "An antivirus program often does this: look at its history. Allow the file only if you trust where it came from.");
        break;
    case ERROR_VIRUS_INFECTED:
    case ERROR_VIRUS_DELETED:
        h.what = tx("Antivirüs programın bu dosyayı zararlı bulup engelledi.", "Your antivirus program blocked this file as harmful.");
        h.todo = tx("Kaynağından emin değilsen modu sil.", "Delete the mod unless you are sure about where it came from.");
        break;
    case ERROR_INVALID_IMAGE_HASH:
    case ERROR_ACCESS_DISABLED_BY_POLICY:
    case ERROR_SYSTEM_INTEGRITY_POLICY_VIOLATION:
        h.what = tx("Windows bu dosyayı tanımadığı için çalıştırmadı.", "Windows did not run this file because it does not know it.");
        h.todo = tx("Bunu çoğu zaman Windows Güvenliği'ndeki \"Akıllı Uygulama Denetimi\" yapar; imzası olmayan modları engelleyebilir.", "Usually this is \"Smart App Control\" in Windows Security: it can block mods that are not signed.");
        break;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        h.what = tx("Oyun açılırken modun dosyası yerinde değildi.", "The mod's file was not there when the game started.");
        h.todo = tx("Oyunu yeniden aç. Hata sürerse modu yeniden kur; dosyayı antivirüs programın da silmiş olabilir.", "Start the game again. If the error stays, install the mod again; your antivirus program may have removed the file.");
        break;
    case ERROR_SXS_CANT_GEN_ACTCTX:
        h.runtime = true;
        h.what = tx("Bu mod eski bir Microsoft Visual C++ sürümü istiyor.", "This mod needs an older Microsoft Visual C++ version.");
        h.todo = tx("Hangisi olduğu modun sayfasında yazar; hepsi Microsoft'un sayfasından indirilir.", "The mod's page says which one; Microsoft's page has them all.");
        break;
    default:
        h.todo = tx("Modun sayfasındaki yorumlara bak: aynı hatayı alan başka biri çözümünü yazmış olabilir.", "Look at the comments on the mod's page: someone with the same error may have written what helped.");
    }
    return h;
}

LoadHelp load_help(const ModEntry& mod, const fs::path& game_dir)
{
    std::vector<fs::path> files;
    if (mod.kind == ModKind::Dll) {
        files.push_back(mod.path);
    } else { // a file mod's own DLLs are in its dll folder
        std::error_code ec;
        for (fs::directory_iterator it(mod.path / L"dll", ec), end; !ec && it != end; it.increment(ec)) {
            if (_wcsicmp(it->path().extension().c_str(), L".dll") == 0) {
                files.push_back(it->path());
            }
        }
    }
    std::vector<std::string> missing;
    const auto places = dll_places(game_dir);
    for (const auto& f : files) {
        for (auto& name : missing_dlls(f, places)) {
            if (std::find(missing.begin(), missing.end(), name) == missing.end()) {
                missing.push_back(std::move(name));
            }
        }
    }
    return load_help(mod.last_detail, missing);
}

} // namespace mgr
