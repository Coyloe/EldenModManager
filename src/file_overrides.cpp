#include "contract.h"
#include "loader.h"

#include <MinHook.h>
#include <atomic>
#include <fstream>
#include <unordered_map>
#include <winternl.h>

// File mods, after ModEngine2's mod_loader extension (soulsmods/ModEngine2, MIT).
//
// 1. The game turns virtual paths into archive paths ("data0:/map/x.dcx") and then looks them up in the
//    BDT archives. After that function runs we check our index; on a hit we rewrite the prefix in place
//    to ".//////", which makes the game read "map/x.dcx" from disk instead.
// 2. That disk read, and every loose file (regulation.bin...), goes through CreateFileW, where we swap
//    the game-folder path for the mod file's path.
// 3. Wwise sound files skip the virtual path step, so its open() gets a hook of its own.
//
// Unlike ModEngine2, all mod folders are indexed once at startup, so a lookup is one hash lookup with no
// disk access and no regex. The index never changes after the hooks go live, so it needs no lock.

static std::unordered_map<std::wstring, std::wstring> g_index; // normalized relative path -> mod file
static std::wstring g_game_dir;                                // normalized

static const std::wstring* find_override(const std::wstring& rel)
{
    auto it = g_index.find(rel);
    return it == g_index.end() ? nullptr : &it->second;
}

size_t build_file_index(const fs::path& game_dir, const std::vector<FileRoot>& roots)
{
    g_game_dir = normalize_rel(game_dir.native());
    for (const auto& root : roots) {
        std::error_code ec;
        size_t added = 0;
        for (fs::recursive_directory_iterator it(root.path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) {
                continue;
            }
            // emplace keeps the first root's file on conflict: earlier root = higher priority.
            if (g_index.emplace(normalize_rel(it->path().lexically_relative(root.path).native()), it->path().native()).second) {
                ++added;
            }
        }
        if (ec) {
            log_line("Folder unreadable: %s", u8(root.path.native()).c_str());
        }
        log_line(LOG_FILES "\t%s\t%zu", root.name.c_str(), added);
    }
    return g_index.size();
}

// --- separate save file (me3 profile's savefile = "ER0000.cnv") ---
// The game builds the save path itself, so every Win32 call that names a file gets the same rename. Logged, so the
// first run shows which calls the game makes.

static std::wstring g_save_name;

// Convergence can leave an all-zero save (right size, valid MD5s, no data) that the game reports as corrupted or
// fails to load. Move it and its .bak aside so the game creates a new save, as it does when none exists.
static void retire_blank_saves(const std::wstring& name)
{
    wchar_t* appdata = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&appdata, &len, L"APPDATA") || !appdata) {
        return;
    }
    const fs::path root = fs::path(appdata) / L"EldenRing";
    free(appdata);
    std::error_code ec;
    for (const auto& dir : fs::directory_iterator(root, ec)) {
        const std::wstring folder = dir.path().filename().native();
        if (!dir.is_directory(ec) || folder.size() != 17 || folder.find_first_not_of(L"0123456789") != std::wstring::npos) {
            continue;
        }
        for (const auto& file : { dir.path() / name, dir.path() / (name + L".bak") }) {
            if (retire_blank_save(file)) {
                log_line("Blank save moved aside, the game will create a new one: %s\\%s", u8(folder).c_str(), u8(file.filename().native()).c_str());
            }
        }
    }
}

void set_save_name(const std::wstring& name)
{
    g_save_name = name;
    if (!name.empty()) {
        retire_blank_saves(name);
        log_line("Save file: %s", u8(name).c_str());
    }
}

static LPCWSTR save_path(LPCWSTR name, std::wstring& buf, const char* api)
{
    if (!name || g_save_name.empty() || (buf = redirect_save(name, g_save_name)).empty()) {
        return name;
    }
    log_line("Save %s %s", api, u8(buf).c_str());
    return buf.c_str();
}

static decltype(&GetFileAttributesW) orig_GetFileAttributesW;
static DWORD WINAPI hooked_GetFileAttributesW(LPCWSTR name)
{
    std::wstring b;
    return orig_GetFileAttributesW(save_path(name, b, "GetFileAttributesW"));
}

static decltype(&GetFileAttributesExW) orig_GetFileAttributesExW;
static BOOL WINAPI hooked_GetFileAttributesExW(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info)
{
    std::wstring b;
    return orig_GetFileAttributesExW(save_path(name, b, "GetFileAttributesExW"), level, info);
}

static decltype(&FindFirstFileW) orig_FindFirstFileW;
static HANDLE WINAPI hooked_FindFirstFileW(LPCWSTR name, LPWIN32_FIND_DATAW data)
{
    std::wstring b;
    return orig_FindFirstFileW(save_path(name, b, "FindFirstFileW"), data);
}

static decltype(&FindFirstFileExW) orig_FindFirstFileExW;
static HANDLE WINAPI hooked_FindFirstFileExW(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags)
{
    std::wstring b;
    return orig_FindFirstFileExW(save_path(name, b, "FindFirstFileExW"), level, data, op, filter, flags);
}

static decltype(&DeleteFileW) orig_DeleteFileW;
static BOOL WINAPI hooked_DeleteFileW(LPCWSTR name)
{
    std::wstring b;
    return orig_DeleteFileW(save_path(name, b, "DeleteFileW"));
}

static decltype(&CopyFileW) orig_CopyFileW;
static BOOL WINAPI hooked_CopyFileW(LPCWSTR from, LPCWSTR to, BOOL fail_if_exists)
{
    std::wstring a, b;
    return orig_CopyFileW(save_path(from, a, "CopyFileW"), save_path(to, b, "CopyFileW"), fail_if_exists);
}

static decltype(&MoveFileW) orig_MoveFileW;
static BOOL WINAPI hooked_MoveFileW(LPCWSTR from, LPCWSTR to)
{
    std::wstring a, b;
    return orig_MoveFileW(save_path(from, a, "MoveFileW"), save_path(to, b, "MoveFileW"));
}

static decltype(&MoveFileExW) orig_MoveFileExW;
static BOOL WINAPI hooked_MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags)
{
    std::wstring a, b;
    return orig_MoveFileExW(save_path(from, a, "MoveFileExW"), save_path(to, b, "MoveFileExW"), flags);
}

static decltype(&ReplaceFileW) orig_ReplaceFileW;
static BOOL WINAPI hooked_ReplaceFileW(LPCWSTR replaced, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID e1, LPVOID e2)
{
    std::wstring a, b, c;
    return orig_ReplaceFileW(save_path(replaced, a, "ReplaceFileW"), save_path(replacement, b, "ReplaceFileW"),
        save_path(backup, c, "ReplaceFileW"), flags, e1, e2);
}

// The same rename one level lower, in ntdll, for save calls that don't go through the kernel32 functions above
// (the game still read the normal save that way). A call the hooks above already renamed passes through unchanged,
// so a "Save Nt..." log line marks a call that used to slip past.
static POBJECT_ATTRIBUTES save_attr(POBJECT_ATTRIBUTES attr, OBJECT_ATTRIBUTES& copy, UNICODE_STRING& name, std::wstring& buf, const char* api)
{
    if (!attr || !attr->ObjectName || !attr->ObjectName->Buffer || g_save_name.empty()) {
        return attr;
    }
    const std::wstring_view path(attr->ObjectName->Buffer, attr->ObjectName->Length / sizeof(wchar_t));
    if (path.size() < 10 || (_wcsnicmp(path.data() + path.size() - 4, L".sl2", 4) != 0 && _wcsnicmp(path.data() + path.size() - 4, L".bak", 4) != 0)) {
        return attr; // cheap test first: this runs on every file the game opens
    }
    if (attr->RootDirectory) {
        log_line("Save %s relative to a folder, not renamed: %s", api, u8(std::wstring(path)).c_str());
        return attr;
    }
    if ((buf = redirect_save(path, g_save_name)).empty()) {
        return attr;
    }
    log_line("Save %s %s", api, u8(buf).c_str());
    name.Buffer = buf.data();
    name.Length = name.MaximumLength = (USHORT)(buf.size() * sizeof(wchar_t));
    copy = *attr;
    copy.ObjectName = &name;
    return &copy;
}

using NtCreateFileFn = NTSTATUS(NTAPI*)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
static NtCreateFileFn orig_NtCreateFile;
static NTSTATUS NTAPI hooked_NtCreateFile(PHANDLE h, ACCESS_MASK access, POBJECT_ATTRIBUTES attr, PIO_STATUS_BLOCK io, PLARGE_INTEGER size,
    ULONG file_attr, ULONG share, ULONG disposition, ULONG options, PVOID ea, ULONG ea_len)
{
    OBJECT_ATTRIBUTES copy;
    UNICODE_STRING name;
    std::wstring buf;
    return orig_NtCreateFile(h, access, save_attr(attr, copy, name, buf, "NtCreateFile"), io, size, file_attr, share, disposition, options, ea, ea_len);
}

using NtOpenFileFn = NTSTATUS(NTAPI*)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, ULONG, ULONG);
static NtOpenFileFn orig_NtOpenFile;
static NTSTATUS NTAPI hooked_NtOpenFile(PHANDLE h, ACCESS_MASK access, POBJECT_ATTRIBUTES attr, PIO_STATUS_BLOCK io, ULONG share, ULONG options)
{
    OBJECT_ATTRIBUTES copy;
    UNICODE_STRING name;
    std::wstring buf;
    return orig_NtOpenFile(h, access, save_attr(attr, copy, name, buf, "NtOpenFile"), io, share, options);
}

using NtQueryAttributesFn = NTSTATUS(NTAPI*)(POBJECT_ATTRIBUTES, PVOID);
static NtQueryAttributesFn orig_NtQueryAttributesFile, orig_NtQueryFullAttributesFile;
static NTSTATUS NTAPI hooked_NtQueryAttributesFile(POBJECT_ATTRIBUTES attr, PVOID info)
{
    OBJECT_ATTRIBUTES copy;
    UNICODE_STRING name;
    std::wstring buf;
    return orig_NtQueryAttributesFile(save_attr(attr, copy, name, buf, "NtQueryAttributesFile"), info);
}
static NTSTATUS NTAPI hooked_NtQueryFullAttributesFile(POBJECT_ATTRIBUTES attr, PVOID info)
{
    OBJECT_ATTRIBUTES copy;
    UNICODE_STRING name;
    std::wstring buf;
    return orig_NtQueryFullAttributesFile(save_attr(attr, copy, name, buf, "NtQueryFullAttributesFile"), info);
}

// --- a mod regulation.bin too big for the save ---
// Every save keeps a copy of the raw regulation.bin in a 0x240000-byte slot (USER_DATA011). A bigger one, like
// Convergence's 2.9 MB, makes every save fail with "Failed to save game. Save data is corrupted." The game keeps
// {pointer, size} of the raw file; size 0 makes it store no copy, which it never needs: it reads regulation.bin from
// disk at every start. Found by a memory scan once the file is loaded, because it lives on the heap.

constexpr size_t k_save_regulation_cap = 0x240000;
static std::wstring g_big_regulation; // set once, before its thread starts

// First match of pat in [p, p + size) other than at skip. Guarded: the game may free a region while we read it.
static const uint8_t* find_guarded(const uint8_t* p, size_t size, const uint8_t* pat, size_t n, const void* skip)
{
    __try {
        for (const uint8_t* end = p + size - n; size >= n && p <= end; ++p) {
            if (!(p = (const uint8_t*)memchr(p, pat[0], end - p + 1))) {
                return nullptr;
            }
            if (p != skip && memcmp(p, pat, n) == 0) {
                return p;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return nullptr;
}

static bool equal_guarded(const uint8_t* a, const uint8_t* b, size_t n)
{
    __try {
        return memcmp(a, b, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// First match at or after from, in writable non-image memory.
static const uint8_t* find_in_heap(const uint8_t* pat, size_t n, const void* skip, const uint8_t* from = (const uint8_t*)0x10000)
{
    MEMORY_BASIC_INFORMATION mbi;
    for (auto* p = from; VirtualQuery(p, &mbi, sizeof(mbi)); p = (const uint8_t*)mbi.BaseAddress + mbi.RegionSize) {
        if (mbi.State == MEM_COMMIT && mbi.Type != MEM_IMAGE && mbi.Protect == PAGE_READWRITE) {
            const uint8_t* end = (const uint8_t*)mbi.BaseAddress + mbi.RegionSize;
            const uint8_t* start = std::max(p, (const uint8_t*)mbi.BaseAddress);
            if (const uint8_t* hit = find_guarded(start, end - start, pat, n, skip)) {
                return hit;
            }
        }
    }
    return nullptr;
}

static DWORD WINAPI drop_saved_regulation(void*)
{
    std::vector<uint8_t> file;
    if (std::ifstream in(g_big_regulation, std::ios::binary); in) {
        file.assign(std::istreambuf_iterator<char>(in), {});
    }
    if (file.size() < 128) {
        return 0;
    }
    Sleep(10000); // the game reads and unpacks it first
    for (int tries = 0; tries < 60; Sleep(2000), ++tries) {
        // The game holds several copies (read buffers too); the one to change is the copy that {pointer, size} names.
        // The file opens with 16 zero bytes: search from byte 16. Our own copy is skipped.
        for (const uint8_t* body = nullptr; (body = find_in_heap(file.data() + 16, 64, file.data() + 16, body ? body + 1 : (const uint8_t*)0x10000));) {
            if (!equal_guarded(body - 16, file.data(), file.size())) {
                continue;
            }
            const uint64_t field[2] = { (uint64_t)(body - 16), file.size() };
            if (auto* hit = (uint64_t*)find_in_heap((const uint8_t*)field, sizeof(field), field)) {
                InterlockedExchange64((volatile LONG64*)(hit + 1), 0);
                log_line("regulation.bin is %zu bytes, over the save's %zu: the save keeps no copy of it", file.size(), k_save_regulation_cap);
                return 0;
            }
        }
    }
    log_line("regulation.bin is too big for the save and its size was not found in memory: saving will fail");
    return 0;
}

static void on_regulation_override(const std::wstring& mod_file)
{
    static std::atomic<bool> started;
    std::error_code ec;
    if (fs::file_size(mod_file, ec) > k_save_regulation_cap && !ec && !started.exchange(true)) {
        g_big_regulation = mod_file;
        CloseHandle(CreateThread(nullptr, 0, drop_saved_regulation, nullptr, 0, nullptr));
    }
}

// --- CreateFileW ---

static decltype(&CreateFileW) orig_CreateFileW;

static HANDLE WINAPI hooked_CreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
    DWORD disposition, DWORD flags, HANDLE templ)
{
    std::wstring save;
    name = save_path(name, save, "CreateFileW");
    if (name) {
        std::wstring rel = normalize_rel(name);
        if (rel.starts_with(L"?\\")) {
            rel.erase(0, 2);
        }
        // Absolute paths only count inside the game folder; relative ones are already game-relative.
        if (rel.size() > 1 && rel[1] == L':') {
            bool inside = rel.size() > g_game_dir.size() && rel.starts_with(g_game_dir) && rel[g_game_dir.size()] == L'\\';
            rel.erase(0, inside ? g_game_dir.size() + 1 : rel.size());
        }
        if (const auto* mod_file = find_override(rel)) {
            log_line("Override %s", u8(rel).c_str());
            if (rel == L"regulation.bin") {
                on_regulation_override(*mod_file);
            }
            return orig_CreateFileW(mod_file->c_str(), access, share, sa, disposition, flags, templ);
        }
    }
    return orig_CreateFileW(name, access, share, sa, disposition, flags, templ);
}

// --- virtual path -> archive path ---

// DLString layout used by Sekiro, Elden Ring and AC6 (see ModEngine2 dlstring.h).
struct DLStringW {
    void* unk;
    wchar_t* heap;
    void* unk2;
    uint64_t length;
    uint64_t capacity;

    wchar_t* str() { return capacity >= 8 ? heap : (wchar_t*)&heap; }
};

using VirtualToArchiveFn = void*(__cdecl*)(DLStringW*, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static VirtualToArchiveFn orig_virtual_to_archive;

static void* __cdecl hooked_virtual_to_archive(DLStringW* path, uint64_t p2, uint64_t p3, uint64_t p4, uint64_t p5, uint64_t p6)
{
    void* res = orig_virtual_to_archive(path, p2, p3, p4, p5, p6);
    if (!path) {
        return res;
    }
    wchar_t* raw = path->str();
    std::wstring_view view(raw, path->length);
    size_t prefix = archive_prefix_len(view);
    if (prefix && find_override(normalize_rel(view.substr(prefix)))) {
        // Same length, so the game's buffer is reused: "data0:/" -> ".//////".
        raw[0] = L'.';
        for (size_t i = 1; i < prefix; ++i) {
            raw[i] = L'/';
        }
    }
    return res;
}

// --- Wwise IAkFileLocationResolver::open ---

constexpr uint32_t AK_OPEN_READ = 0; // FromSoftware's custom mode 9 reads from sd.bdt instead.
using AkOpenFn = void*(__cdecl*)(uint64_t, wchar_t*, uint32_t, uint64_t, uint64_t, uint64_t);
static AkOpenFn orig_ak_open;

static const std::wstring* find_sound_override(std::wstring_view name)
{
    static const wchar_t* const prefixes[] = { L"sd\\", L"sd\\enus\\", L"sd\\ja\\" };
    std::wstring rel = normalize_rel(name);
    std::vector<std::wstring> candidates;
    // Elden Ring files .wem sounds under wem\<first two digits>\.
    if (rel.ends_with(L".wem") && rel.size() > 6) {
        candidates.push_back(L"wem\\" + rel.substr(0, 2) + L"\\" + rel);
    }
    candidates.push_back(rel);
    for (const auto& c : candidates) {
        for (const auto* prefix : prefixes) {
            if (const auto* hit = find_override(prefix + c)) {
                return hit;
            }
        }
    }
    return nullptr;
}

static void* __cdecl hooked_ak_open(uint64_t p1, wchar_t* path, uint32_t mode, uint64_t p4, uint64_t p5, uint64_t p6)
{
    if (path && wcsncmp(path, L"sd:/", 4) == 0) {
        if (const auto* mod_file = find_sound_override(path + 4)) {
            log_line("Sound override %s", u8(*mod_file).c_str());
            // The index outlives the game, so its string is safe to hand over.
            return orig_ak_open(p1, const_cast<wchar_t*>(mod_file->c_str()), AK_OPEN_READ, p4, p5, p6);
        }
    }
    return orig_ak_open(p1, path, mode, p4, p5, p6);
}

// --- install ---

template <typename Fn>
static void hook_scanned(const char* name, const char* pattern, size_t call_offset, Fn detour, Fn* original)
{
    uint8_t* hit = scan_game(pattern);
    if (!hit) {
        log_line(LOG_HOOKFAIL "\t%s\tpattern not found", name); // after a game update: those files will not be overridden
        return;
    }
    uint8_t* target = follow_call(hit + call_offset);
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original));
    if (st != MH_OK) {
        log_line(LOG_HOOKFAIL "\t%s\t%s", name, MH_StatusToString(st));
        return;
    }
    log_line("Hook %s at %p: %s", name, target, MH_StatusToString(st));
}

template <typename Fn>
static void hook_api(const char* name, Fn detour, Fn* original, const wchar_t* module = L"kernel32")
{
    MH_STATUS st = MH_CreateHookApi(module, name, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original));
    if (st != MH_OK) {
        log_line(LOG_HOOKFAIL "\t%s\t%s", name, MH_StatusToString(st));
        return;
    }
    log_line("Hook %s: %s", name, MH_StatusToString(st));
}

void install_file_hooks()
{
    hook_api("CreateFileW", &hooked_CreateFileW, &orig_CreateFileW);
    if (!g_save_name.empty()) {
        hook_api("GetFileAttributesW", &hooked_GetFileAttributesW, &orig_GetFileAttributesW);
        hook_api("GetFileAttributesExW", &hooked_GetFileAttributesExW, &orig_GetFileAttributesExW);
        hook_api("FindFirstFileW", &hooked_FindFirstFileW, &orig_FindFirstFileW);
        hook_api("FindFirstFileExW", &hooked_FindFirstFileExW, &orig_FindFirstFileExW);
        hook_api("DeleteFileW", &hooked_DeleteFileW, &orig_DeleteFileW);
        hook_api("CopyFileW", &hooked_CopyFileW, &orig_CopyFileW);
        hook_api("MoveFileW", &hooked_MoveFileW, &orig_MoveFileW);
        hook_api("MoveFileExW", &hooked_MoveFileExW, &orig_MoveFileExW);
        hook_api("ReplaceFileW", &hooked_ReplaceFileW, &orig_ReplaceFileW);
        hook_api("NtCreateFile", &hooked_NtCreateFile, &orig_NtCreateFile, L"ntdll");
        hook_api("NtOpenFile", &hooked_NtOpenFile, &orig_NtOpenFile, L"ntdll");
        hook_api("NtQueryAttributesFile", &hooked_NtQueryAttributesFile, &orig_NtQueryAttributesFile, L"ntdll");
        hook_api("NtQueryFullAttributesFile", &hooked_NtQueryFullAttributesFile, &orig_NtQueryFullAttributesFile, L"ntdll");
    }
    hook_scanned("virtual_to_archive_path", VIRTUAL_TO_ARCHIVE_AOB, 0, &hooked_virtual_to_archive, &orig_virtual_to_archive);
    hook_scanned("ak_file_location_resolver_open", AK_OPEN_AOB, AK_OPEN_CALL_OFFSET, &hooked_ak_open, &orig_ak_open);
    const MH_STATUS enabled = MH_EnableHook(MH_ALL_HOOKS);
    if (enabled != MH_OK) {
        log_line(LOG_HOOKFAIL "\tenable\t%s", MH_StatusToString(enabled));
        return;
    }
    log_line("Enable hooks: %s", MH_StatusToString(enabled));
}
