// Archives through Windows' own libarchive (System32\archiveint.dll), the library behind tar.exe. tar.exe itself
// crashes or renames files when a name has letters outside the PC's code page; the library's wide functions do not.
// tar.exe is still used where the library is missing.
#include "manager/core/disk.h"
#include "manager/core/manager_core.h"

#include <algorithm>
#include <chrono>
#include <fstream>

namespace mgr {

namespace {

constexpr int k_ok = 0, k_eof = 1, k_warn = -20;
constexpr unsigned k_regular = 0100000, k_directory = 0040000, k_type_mask = 0170000;

struct Lib {
    void* (*read_new)();
    int (*read_all_formats)(void*);
    int (*read_all_filters)(void*);
    int (*read_options)(void*, const char*);
    int (*read_open)(void*, const wchar_t*, size_t);
    int (*read_next)(void*, void**);
    ptrdiff_t (*read_data)(void*, void*, size_t);
    int (*read_free)(void*);
    const wchar_t* (*entry_path_w)(void*);
    const char* (*entry_path)(void*);
    unsigned short (*entry_type)(void*);
    int64_t (*entry_size)(void*);
    void* (*write_new)();
    int (*write_zip)(void*);
    int (*write_options)(void*, const char*);
    int (*write_open)(void*, const wchar_t*);
    int (*write_header)(void*, void*);
    ptrdiff_t (*write_data)(void*, const void*, size_t);
    int (*write_close)(void*);
    int (*write_free)(void*);
    void* (*entry_new)();
    void (*entry_free)(void*);
    void (*entry_set_path)(void*, const wchar_t*);
    void (*entry_set_size)(void*, int64_t);
    void (*entry_set_type)(void*, unsigned);
    void (*entry_set_perm)(void*, unsigned short);
    void (*entry_set_mtime)(void*, time_t, long);
    bool ok = false;

    Lib()
    {
        const HMODULE dll = LoadLibraryExW(L"archiveint.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) {
            return;
        }
        ok = true;
        const auto get = [&](auto& fn, const char* name) {
            fn = (std::remove_reference_t<decltype(fn)>)GetProcAddress(dll, name);
            ok = ok && fn;
        };
        get(read_new, "archive_read_new");
        get(read_all_formats, "archive_read_support_format_all");
        get(read_all_filters, "archive_read_support_filter_all");
        get(read_options, "archive_read_set_options");
        get(read_open, "archive_read_open_filename_w");
        get(read_next, "archive_read_next_header");
        get(read_data, "archive_read_data");
        get(read_free, "archive_read_free");
        get(entry_path_w, "archive_entry_pathname_w");
        get(entry_path, "archive_entry_pathname");
        get(entry_type, "archive_entry_filetype");
        get(entry_size, "archive_entry_size");
        get(write_new, "archive_write_new");
        get(write_zip, "archive_write_set_format_zip");
        get(write_options, "archive_write_set_options");
        get(write_open, "archive_write_open_filename_w");
        get(write_header, "archive_write_header");
        get(write_data, "archive_write_data");
        get(write_close, "archive_write_close");
        get(write_free, "archive_write_free");
        get(entry_new, "archive_entry_new");
        get(entry_free, "archive_entry_free");
        get(entry_set_path, "archive_entry_copy_pathname_w");
        get(entry_set_size, "archive_entry_set_size");
        get(entry_set_type, "archive_entry_set_filetype");
        get(entry_set_perm, "archive_entry_set_perm");
        get(entry_set_mtime, "archive_entry_set_mtime");
    }
};

const Lib& lib()
{
    static const Lib l;
    return l;
}

// The entry's name; one without a usable encoding mark is read as UTF-8 if it is that, else in the old DOS code page.
std::wstring entry_name(void* entry)
{
    if (const wchar_t* w = lib().entry_path_w(entry); w && *w) {
        return w;
    }
    const char* raw = lib().entry_path(entry);
    if (!raw || !*raw) {
        return {};
    }
    const bool utf8 = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, -1, nullptr, 0) > 0;
    const UINT page = utf8 ? CP_UTF8 : CP_OEMCP;
    std::wstring out(MultiByteToWideChar(page, 0, raw, -1, nullptr, 0), L'\0');
    MultiByteToWideChar(page, 0, raw, -1, out.data(), (int)out.size());
    out.resize(wcslen(out.c_str()));
    return out;
}

// An entry may only land inside the target folder: no drive, no root, no ".." and no stream (":").
// The parts are checked as Windows reads them, which drops trailing dots and spaces.
bool safe_name(const std::wstring& name)
{
    if (name.empty() || name[0] == L'/' || name[0] == L'\\' || name.find(L':') != std::wstring::npos) {
        return false;
    }
    for (size_t from = 0; from <= name.size();) {
        const size_t to = std::min(name.find_first_of(L"/\\", from), name.size());
        const std::wstring part = name.substr(from, to - from);
        if (!part.empty() && part != L"." && part.find_last_not_of(L". ") == std::wstring::npos) {
            return false;
        }
        from = to + 1;
    }
    return true;
}

bool add_entry(void* a, const fs::path& file, const std::wstring& name, bool dir, std::vector<char>& buf)
{
    const Lib& l = lib();
    HANDLE h = INVALID_HANDLE_VALUE;
    int64_t size = 0;
    time_t when = 0;
    WIN32_FILE_ATTRIBUTE_DATA info {};
    if (GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info)) {
        const uint64_t t = ((uint64_t)info.ftLastWriteTime.dwHighDateTime << 32) | info.ftLastWriteTime.dwLowDateTime;
        when = (time_t)(t / 10'000'000 - 11'644'473'600ull);
    }
    if (!dir) {
        h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        LARGE_INTEGER n {};
        if (h == INVALID_HANDLE_VALUE || !GetFileSizeEx(h, &n)) {
            if (h != INVALID_HANDLE_VALUE) {
                CloseHandle(h);
            }
            return false;
        }
        size = n.QuadPart;
    }
    void* e = l.entry_new();
    l.entry_set_path(e, (dir ? name + L"/" : name).c_str());
    l.entry_set_size(e, size);
    l.entry_set_type(e, dir ? k_directory : k_regular);
    l.entry_set_perm(e, dir ? 0755 : 0644);
    l.entry_set_mtime(e, when, 0);
    bool ok = l.write_header(a, e) == k_ok;
    int64_t left = size;
    while (ok && left > 0) {
        DWORD got = 0;
        ok = ReadFile(h, buf.data(), (DWORD)std::min<int64_t>(left, (int64_t)buf.size()), &got, nullptr) && got
            && l.write_data(a, buf.data(), got) == (ptrdiff_t)got;
        left -= got;
    }
    l.entry_free(e);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
    }
    return ok;
}

// To be closed with read_free, also when it could not be opened.
void* open_to_read(const fs::path& archive, bool& ok)
{
    const Lib& l = lib();
    void* a = l.read_new();
    l.read_all_formats(a);
    l.read_all_filters(a);
    // Names in a zip that are not marked UTF-8 are in the DOS code page: tar.exe wrote them so, and so do older tools.
    l.read_options(a, ("zip:hdrcharset=CP" + std::to_string(GetOEMCP())).c_str());
    ok = l.read_open(a, archive.c_str(), 1u << 16) == k_ok;
    return a;
}

} // namespace

bool list_archive(const fs::path& archive, const std::function<bool(const std::wstring& name, uint64_t size, bool folder)>& each)
{
    const Lib& l = lib();
    if (!l.ok) {
        return false;
    }
    bool ok = false;
    void* a = open_to_read(archive, ok);
    while (ok) {
        void* e = nullptr;
        const int r = l.read_next(a, &e);
        if (r == k_eof) {
            break;
        }
        ok = r == k_ok || r == k_warn;
        if (ok && !each(entry_name(e), (uint64_t)std::max<int64_t>(0, l.entry_size(e)), (l.entry_type(e) & k_type_mask) == k_directory)) {
            break;
        }
    }
    l.read_free(a);
    return ok;
}

uint64_t unpacked_size(const fs::path& archive)
{
    const auto start = std::chrono::steady_clock::now();
    uint64_t sum = 0;
    list_archive(archive, [&](const std::wstring&, uint64_t size, bool folder) {
        sum += folder ? 0 : on_disk(size);
        return std::chrono::steady_clock::now() - start < std::chrono::seconds(2);
    });
    return sum;
}

bool extract_archive(const fs::path& archive, const fs::path& to)
{
    const Lib& l = lib();
    if (!l.ok) {
        return run_tar(L"-xf \"" + archive.native() + L"\" -C \"" + to.native() + L"\"");
    }
    bool ok = false;
    void* a = open_to_read(archive, ok);
    std::vector<char> buf(1u << 18);
    while (ok) {
        void* e = nullptr;
        const int r = l.read_next(a, &e);
        if (r == k_eof) {
            break;
        }
        const std::wstring name = r == k_ok || r == k_warn ? entry_name(e) : std::wstring();
        const unsigned type = r == k_ok || r == k_warn ? l.entry_type(e) & k_type_mask : 0;
        if (!safe_name(name)) {
            ok = false;
            break;
        }
        const fs::path dst = to / fs::path(name).make_preferred();
        std::error_code ec;
        if (type == k_directory) {
            fs::create_directories(dst, ec);
            ok = fs::is_directory(dst, ec);
            continue;
        }
        if (type != k_regular) { // a link could point outside the folder
            continue;
        }
        fs::create_directories(dst.parent_path(), ec);
        std::ofstream out(dst, std::ios::binary | std::ios::trunc);
        ok = out.good();
        while (ok) {
            const ptrdiff_t n = l.read_data(a, buf.data(), buf.size());
            if (n <= 0) {
                ok = n == 0;
                break;
            }
            ok = (bool)out.write(buf.data(), n);
        }
        ok = ok && out.flush().good();
    }
    l.read_free(a);
    return ok;
}

bool pack_zip(const fs::path& base, const std::vector<std::wstring>& names, const fs::path& zip)
{
    const Lib& l = lib();
    if (!l.ok) {
        std::wstring args = L"-a -c -f \"" + zip.native() + L"\" -C \"" + base.native() + L"\"";
        for (const auto& n : names) {
            args += L" " + n;
        }
        return run_tar(args);
    }
    void* a = l.write_new();
    bool ok = l.write_zip(a) == k_ok && l.write_options(a, "zip:hdrcharset=UTF-8") == k_ok && l.write_open(a, zip.c_str()) == k_ok;
    std::vector<char> buf(1u << 18);
    for (const auto& n : names) {
        std::error_code ec;
        const fs::path top = base / n;
        if (!fs::is_directory(top, ec)) {
            ok = ok && add_entry(a, top, n, false, buf);
            continue;
        }
        ok = ok && add_entry(a, top, n, true, buf);
        fs::recursive_directory_iterator it(top, ec), end;
        for (; ok && !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            const bool dir = it->is_directory(e2);
            if (dir || it->is_regular_file(e2)) {
                ok = add_entry(a, it->path(), it->path().lexically_relative(base).generic_wstring(), dir, buf);
            }
        }
        ok = ok && !ec;
    }
    ok = l.write_close(a) == k_ok && ok;
    l.write_free(a);
    return ok;
}

} // namespace mgr
