#include "contract.h"
#include "lang.h"
#include "loader.h"

#include <algorithm>
#include <thread>

using DllMod = DllModInfo;

// A [required] mod that did not load: say so and stop, instead of letting the game start half-modded.
static void stop_for_missing(const DllMod& mod, DWORD err)
{
    lang::english = !lang::system_is_turkish();
    const std::wstring text = std::wstring(tx(L"Gerekli mod yüklenemedi: ", L"A required mod did not load: ")) + wide(mod.name)
        + tx(L"\n\nWindows hata kodu: ", L"\n\nWindows error code: ") + std::to_wstring(err)
        + tx(L"\n\nOyun kapatılıyor. Modu düzeltin ya da mod_loader_config.ini içindeki [required] listesinden çıkarın.",
            L"\n\nThe game will close. Fix the mod, or remove it from [required] in mod_loader_config.ini.");
    MessageBoxW(nullptr, text.c_str(), L"" LOADER_PRODUCT, MB_OK | MB_ICONERROR | MB_SYSTEMMODAL);
    TerminateProcess(GetCurrentProcess(), 1);
}

static void load_one(const DllMod& mod)
{
    // Altered search path lets a mod find DLLs that sit next to it.
    if (HMODULE m = LoadLibraryExW(mod.path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) {
        log_line(LOG_LOADED "\t%s", mod.name.c_str());
        crash_register(mod.name.c_str(), m);
        return;
    }
    DWORD err = GetLastError();
    // A normal mod only gets a log line (a box would freeze the game's thread); the manager shows FAILED lines.
    log_line(LOG_FAILED "\t%s\t%lu", mod.name.c_str(), err);
    if (mod.required) {
        stop_for_missing(mod, err);
    }
}

void load_file_mod_dlls(const std::vector<FileRoot>& roots)
{
    for (const auto& root : roots) {
        std::vector<fs::path> dlls;
        std::error_code ec;
        for (fs::directory_iterator it(root.path / L"dll", ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec) && _wcsicmp(it->path().extension().c_str(), L".dll") == 0) {
                dlls.push_back(it->path());
            }
        }
        // shortcut: alphabetical, not the me3 profile's natives order; read the profile if a pack ever needs its order.
        std::sort(dlls.begin(), dlls.end());
        for (const auto& p : dlls) {
            // Not a LOADED line: the manager counts those as mods, and these belong to the file mod.
            const std::string name = root.name + "/" + u8(p.stem().native());
            if (HMODULE m = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) {
                log_line("Loaded %s", name.c_str());
                crash_register(name.c_str(), m);
            } else {
                log_line(LOG_FAILED "\t%s\t%lu", root.name.c_str(), GetLastError());
            }
        }
    }
}

// Order 0 loads at once; the rest after load_delay, in order groups (rules in list_dll_mods).
void load_dll_mods(const fs::path& mods_dir, const Ini& ini)
{
    std::vector<DllMod> mods = list_dll_mods(mods_dir, ini);
    std::erase_if(mods, [](const DllMod& m) { return m.disabled; });
    if (!order_by_dependencies(mods, ini)) {
        log_line("[load_after] / [load_before] rules form a loop, the loop's rules were skipped");
    }
    log_line("Found %zu DLL mods", mods.size());

    auto later = std::find_if(mods.begin(), mods.end(), [](const DllMod& m) { return m.order != 0; });
    std::for_each(mods.begin(), later, load_one);
    if (later == mods.end()) {
        return;
    }

    const auto* delay_str = ini_get(ini, "modloader", "load_delay");
    const DWORD delay = delay_str ? (DWORD)atol(delay_str->c_str()) : 5000;
    std::thread([rest = std::vector<DllMod>(later, mods.end()), delay] {
        Sleep(delay);
        for (size_t i = 0; i < rest.size(); ++i) {
            // A 1 s gap between order groups, as in the original: mods that hook the same code race otherwise.
            if (i > 0 && rest[i].order != rest[i - 1].order) {
                Sleep(1000);
            }
            load_one(rest[i]);
        }
    }).detach();
}
