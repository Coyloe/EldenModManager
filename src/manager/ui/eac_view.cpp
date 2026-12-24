// Anti-cheat card switch and the "turn EAC on" confirmation (spec/SPEC-delta-v3.md §1).
// Turning EAC on first disables active DLL mods (V2 .disabled path); if anything fails, those mods are turned back on.
#include "manager/lang.h"
#include "app_state.h"
#include "theme.h"
#include "integrity.h" // build-time fingerprints of dinput8.dll and eac_off_stub.exe

#include <algorithm>
#include <imgui.h>

namespace {

bool g_ask_on = false;
ULONGLONG g_quiet_until = 0; // the switch ignores clicks until then (a double click, or one queued during a slow change)
std::vector<mgr::ExternalMod> g_mods_to_disable;

fs::path stub()
{
    return g.exe_dir / L"eac_off_stub.exe";
}

// Left to the Anti-cheat Toggler: set_eac renames its unversioned winhttp.dll to _winhttp.dll itself (a .disabled one
// would break it), and a "_X.dll" is a mod the Toggler already turned off; it does not load.
bool is_toggler_file(const mgr::ExternalMod& m)
{
    for (const auto& f : m.files) {
        const std::wstring name = f.filename().native();
        if (f.extension() == L".dll" && name[0] == L'_') {
            return true;
        }
        if (_wcsicmp(name.c_str(), L"winhttp.dll") == 0 && !mgr::read_file_version(f)) {
            return true;
        }
    }
    return false;
}

// DLL mods that must not load under EAC. The Anti-cheat Toggler's own files are handled by set_eac itself.
std::vector<mgr::ExternalMod> active_dll_mods()
{
    std::vector<mgr::ExternalMod> out;
    for (auto& m : mgr::scan_external(*g.game_dir)) {
        // Libraries (XeSS, FidelityFX...) are only loaded by another mod, never by the game itself: left alone.
        const bool dll = m.kind == mgr::ExternalKind::Tool || m.kind == mgr::ExternalKind::UnknownDll;
        if (m.enabled && dll && m.name != "Anti-cheat Toggler" && !is_toggler_file(m)) {
            out.push_back(std::move(m));
        }
    }
    return out;
}

void after_eac(const std::string& err, const char* done)
{
    g.message = err.empty() ? done : tx("EAC değiştirilemedi: ", "Could not change EAC: ") + err;
    g.eac = mgr::eac_state(*g.game_dir);
    g.loader = mgr::loader_state(*g.game_dir, g.bundled_version);
    rescan_external();
    g_quiet_until = GetTickCount64() + 1000; // wall clock, taken after the (possibly slow) file work
}

// The names it could not switch back on: the file is in use, or another file took its place. One removed since is not told.
std::vector<std::string> restore_mods(const std::vector<std::string>& names)
{
    std::vector<std::string> stuck;
    for (const auto& m : mgr::scan_external(*g.game_dir)) {
        if (!m.enabled && std::find(names.begin(), names.end(), m.name) != names.end() && !mgr::set_external_enabled(*g.game_dir, m, true)) {
            stuck.push_back(m.name);
        }
    }
    return stuck;
}

// What turning EAC on switched off comes back; what could not is kept for the next time and named.
void bring_back_mods()
{
    if (g.eac_off_mods.empty()) {
        return;
    }
    const auto stuck = restore_mods(g.eac_off_mods);
    std::string names;
    for (const auto& n : stuck) {
        names += (names.empty() ? "" : ", ") + n;
    }
    g.message += stuck.empty() ? tx(" EAC açılırken kapatılan DLL modları geri açıldı.", " The DLL mods turned off with it are back on.")
                               : tx(" Geri açılamayan DLL modları: ", " DLL mods that could not be turned back on: ") + names + ".";
    g.eac_off_mods = stuck;
    save_settings();
    rescan_external();
}

void turn_on()
{
    std::vector<std::string> done;
    std::string err;
    for (const auto& m : g_mods_to_disable) {
        if (!mgr::set_external_enabled(*g.game_dir, m, false)) {
            err = m.name + tx(" kapatılamadı (dosya kullanımda veya izin yok).", " could not be turned off (file in use or no permission).");
            break;
        }
        done.push_back(m.name);
    }
    if (err.empty()) {
        err = mgr::set_eac(*g.game_dir, true, stub());
    }
    if (!err.empty()) {
        restore_mods(done);
    } else if (!done.empty()) {
        for (const auto& name : done) {
            if (std::find(g.eac_off_mods.begin(), g.eac_off_mods.end(), name) == g.eac_off_mods.end()) {
                g.eac_off_mods.push_back(name);
            }
        }
        save_settings();
    }
    after_eac(err, tx("EAC açıldı: çevrimiçi oynanabilir. Loader ve DLL modları kapalı.", "EAC turned on: you can play online. The loader and DLL mods are off."));
}

} // namespace

void draw_eac_toggle()
{
    const bool on = g.eac.state == mgr::EacState::On;
    if (!ui::toggle("eac", on, !g.running && g.eac.state != mgr::EacState::Broken) || GetTickCount64() < g_quiet_until) {
        return;
    }
    if (on) {
        if (std::string bad = mgr::fingerprint_problem(stub(), k_stub_sha256); !bad.empty()) {
            g.message = bad; // start_protected_game.exe is left as it is
            return;
        }
        const std::string err = mgr::set_eac(*g.game_dir, false, stub());
        after_eac(err, tx("EAC kapatıldı: Steam'in Oyna düğmesi de artık EAC'siz açar. Çevrimiçi oynanmaz.", "EAC turned off: Steam's Play button now also starts without EAC. You cannot play online."));
        if (err.empty()) {
            bring_back_mods();
        }
    } else {
        g_mods_to_disable = active_dll_mods();
        g_ask_on = true;
    }
}

void draw_eac_modal()
{
    if (g_ask_on) {
        ImGui::OpenPopup("eac_on");
        g_ask_on = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("eac_on", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(tx("EAC açılsın mı?", "Turn EAC on?"));
        ImGui::PopFont();
        ui::text2(tx("Çevrimiçi oynanabilir. Elden Mod Loader kapatılır, modlar yüklenmez.", "You can play online. Elden Mod Loader is turned off and mods do not load."));
        if (!g_mods_to_disable.empty()) {
            ImGui::Dummy(ImVec2(0, 2));
            ui::text2(tx("Bu DLL modları da kapatılacak; EAC'yi kapattığında kendiliğinden geri açılırlar:", "These DLL mods will also be turned off; they come back on when you turn EAC off:"));
            for (const auto& m : g_mods_to_disable) {
                ui::bullet_text(m.name.c_str());
            }
        }
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::primary_button(g_mods_to_disable.empty() ? tx("EAC'yi aç", "Turn EAC on") : tx("Modları kapat ve EAC'yi aç", "Turn mods off and EAC on"), !g.running)) {
            turn_on();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ui::cancel_button(tx("Vazgeç", "Cancel"))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
