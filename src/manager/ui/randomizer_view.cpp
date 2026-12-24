// A mod that a program in its folder makes (core: randomizer.cpp): its part of the details panel opens the program and says when it
// was last run. A finished run is taken over by itself, whether the program was started here or from its folder.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/randomizer.h"
#include "theme.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <imgui.h>
#include <shellapi.h>

namespace {

struct Program {
    fs::path folder, file;
    std::string id; // of the run that was read, "" for none
    std::optional<mgr::RandomizerRun> run;
    bool unfinished = false; // there is a result, but no finished run
    std::vector<std::string> missing, coop_missing; // by the switches of each list
};
std::map<std::string, Program> g_programs; // file mods that have one, by name

HANDLE g_process = nullptr;  // the program started here
std::string g_process_mod;
std::string g_seen;          // a new run, as of the last look: taken over when it is the same a second later
std::string g_failed;        // one that could not be taken over: not tried again every second

std::string time_text(fs::file_time_type when)
{
    const time_t t = std::chrono::system_clock::to_time_t(std::chrono::time_point_cast<std::chrono::system_clock::duration>(std::chrono::clock_cast<std::chrono::system_clock>(when)));
    tm local {};
    localtime_s(&local, &t);
    char text[24];
    strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local);
    return text;
}

void read(Program& p)
{
    std::error_code ec;
    p.run = mgr::randomizer_run(p.folder);
    p.id = p.run ? p.run->id : "";
    p.unfinished = !p.run && fs::exists(p.folder / L"regulation.bin", ec);
    p.missing.clear();
    p.coop_missing.clear();
    if (p.run) {
        ui::need_glyphs(p.run->made_by);
        p.missing = mgr::randomizer_missing(p.folder, *p.run, g.mods);
        p.coop_missing = mgr::randomizer_missing(p.folder, *p.run, g.coop_mods);
    }
    for (const auto* list : { &p.missing, &p.coop_missing }) {
        for (const auto& m : *list) {
            ui::need_glyphs(m);
        }
    }
}

const mgr::ModEntry* mod_of(const std::string& name, bool coop = false)
{
    const auto& mods = coop ? g.coop_mods : g.mods;
    const auto it = std::find_if(mods.begin(), mods.end(), [&](const mgr::ModEntry& m) { return m.kind == mgr::ModKind::Files && m.name == name; });
    return it == mods.end() ? nullptr : &*it;
}

// The new run of this mod goes into use. It ends with a rescan, which makes g_programs again.
void take_over(const std::string& name, const std::string& id)
{
    const mgr::ModEntry* m = mod_of(name);
    const bool ok = m && mgr::use_randomizer(*g.game_dir, *m);
    g_failed = ok ? "" : id;
    rescan_mods();
    g.message = name + (ok ? tx(": yeni sonuç alındı, mod açık.", ": the new result is in use and the mod is on.")
                           : tx(": yeni sonuç alınamadı (dosya kilitli veya yazma izni yok).", ": the new result could not be put to use (file locked or no write permission)."));
}

void open_program(const std::string& name, const Program& p)
{
    mgr::set_randomizer_dlls(p.folder, nullptr); // it offers only the DLLs it finds
    SHELLEXECUTEINFOW run { sizeof(run) };
    run.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    run.hwnd = g.hwnd;
    run.lpFile = p.file.c_str();
    run.lpDirectory = p.folder.c_str(); // it looks for its files where it is started
    run.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&run)) {
        const DWORD error = GetLastError();
        if (p.run) {
            mgr::set_randomizer_dlls(p.folder, &*p.run);
        }
        if (error != ERROR_CANCELLED) {
            g.message = tx("Program açılamadı. Windows hata kodu: ", "The program could not be opened. Windows error code: ") + std::to_string(error);
        }
        return;
    }
    if (g_process) {
        CloseHandle(g_process);
    }
    g_process = run.hProcess;
    g_process_mod = name;
}

void line(ImU32 color, const std::string& text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(color));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

} // namespace

void randomizer_rescan()
{
    g_programs.clear();
    for (const auto& m : g.mods) {
        if (m.kind != mgr::ModKind::Files) {
            continue;
        }
        if (const fs::path file = mgr::randomizer_program(m.path); !file.empty()) {
            Program& p = g_programs[m.name];
            p.folder = m.path;
            p.file = file;
            read(p);
        }
    }
}

void randomizer_poll()
{
    static ULONGLONG next = 0;
    if (GetTickCount64() < next || !g.game_dir || (g_programs.empty() && !g_process)) {
        return;
    }
    next = GetTickCount64() + 1000;
    if (g_process && WaitForSingleObject(g_process, 0) == WAIT_OBJECT_0) {
        CloseHandle(g_process);
        g_process = nullptr;
        const auto it = g_programs.find(g_process_mod);
        if (it != g_programs.end() && it->second.run) { // closed without a new run: the DLLs of the last one again
            mgr::set_randomizer_dlls(it->second.folder, &*it->second.run);
        }
    }
    const bool busy = g.running || mods_busy() || crash_hunt_active(); // a crash search decides itself which mods are on
    for (auto& [name, p] : g_programs) {
        const std::string id = mgr::randomizer_run_id(p.folder);
        if (!busy && !id.empty() && id != g_failed && mgr::randomizer_is_new(p.folder)) {
            if (id == g_seen) {
                take_over(std::string(name), id); // a copy: g_programs is made again
                return;
            }
            g_seen = id;
        } else if (id != p.id) {
            read(p);
        }
    }
}

std::string randomizer_before_launch(bool coop)
{
    std::string said;
    for (const auto& [name, p] : std::map(g_programs)) { // a copy: taking over makes the list again
        const mgr::ModEntry* m = mod_of(name, coop);
        if (mgr::randomizer_is_new(p.folder)) {
            take_over(name, mgr::randomizer_run_id(p.folder));
            said += (said.empty() ? "" : "  ") + g.message;
        } else if (const auto run = mgr::randomizer_run(p.folder)) {
            mgr::set_randomizer_dlls(p.folder, &*run); // all are on while the program is open
        } else if (m && m->enabled && g_process && g_process_mod == name) {
            said += (said.empty() ? "" : "  ") + name + tx(": program açık ve son karıştırma bitmemiş; mod eksik çalışabilir.", ": the program is open and its last run is not finished; the mod may not work properly.");
        }
    }
    return said;
}

bool has_randomizer(const mgr::ModEntry& m)
{
    return m.kind == mgr::ModKind::Files && g_programs.count(m.name) != 0;
}

void draw_randomizer(const mgr::ModEntry& m, bool coop)
{
    if (!has_randomizer(m)) {
        return;
    }
    const Program& p = g_programs.at(m.name);
    const bool open = g_process && g_process_mod == m.name;
    ImGui::PushFont(ui::small_font());
    if (p.run) {
        line(ui::col::green, tx("Son karıştırma: ", "Last randomized: ") + time_text(p.run->at) + (p.run->made_by.empty() ? "" : "  ·  " + p.run->made_by));
    } else if (p.unfinished) {
        line(ui::col::orange, tx("Son karıştırma bitmedi ya da seçenekler sonradan değişti. Programda yeniden \"Randomize\" düğmesine bas.",
            "The last run did not finish, or the options were changed after it. Press \"Randomize\" in the program again."));
    } else {
        line(ui::col::orange, tx("Henüz karıştırılmadı: bu mod şimdilik hiçbir şeyi değiştirmiyor.", "Not randomized yet: for now this mod changes nothing."));
    }
    if (const auto& missing = coop ? p.coop_missing : p.missing; !missing.empty()) {
        std::string names;
        for (const auto& n : missing) {
            names += (names.empty() ? "" : ", ") + n;
        }
        line(ui::col::orange, tx("Şunlarla birlikte karıştırıldı, ama açık değiller: ", "It was made together with these, but they are not on: ") + names);
    }
    const mgr::Conflicts& clashes = coop ? g.coop_conflicts : g.conflicts;
    if (const auto it = clashes.find(L"regulation.bin"); m.enabled && it != clashes.end() && std::count(it->second.begin(), it->second.end(), m.name)) {
        line(ui::col::orange, tx("Başka bir mod da oyun ayarlarını değiştiriyor. İkisi birlikte çalışsın istersen onu programda \"Merge other mod\" ile seç ve yeniden karıştır.",
            "Another mod changes game values too. To have both, choose it in the program under \"Merge other mod\" and randomize again."));
    }
    if (!p.run || open) {
        ImGui::PushTextWrapPos(0);
        ui::text2(tx("Programda seçeneklerini ayarla ve \"Randomize\" düğmesine bas; sonucu kendiliğinden yüklenir. Oyunu programdaki düğmeyle değil, buradan başlat.",
            "Set your options in the program and press \"Randomize\"; the result is loaded by itself. Start the game here, not with the program's own button."));
        ImGui::PopTextWrapPos();
    }
    ImGui::PopFont();
    if (ui::button(open ? tx("Randomizer açık", "The Randomizer is open") : tx("Randomizer'ı aç", "Open the Randomizer"), !open && !g.running && !mods_busy())) {
        open_program(m.name, p);
    }
    ImGui::Dummy(ImVec2(0, 2));
}
