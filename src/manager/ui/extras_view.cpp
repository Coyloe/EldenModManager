// Restore points and the loader's own options (both on "Ayarlar"), and the play history ("Log").
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/restore_point.h"
#include "settings.h"
#include "theme.h"
#include "unroll.h"

#include <imgui.h>

#include <algorithm>
#include <sstream>

namespace {

std::vector<mgr::RestorePoint> g_points;
double g_points_next = 0;
std::string g_ask; // the point (its date) waiting for "yes"

fs::path points_dir() { return g.backups_root.parent_path() / L"restore_points"; }

void draw_restore_modal()
{
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("restore_point", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const float w = ImGui::GetFontSize() * 30;
        ui::title(tx("", "Go back to ") + g_ask + tx(" noktasına dönülsün mü?", "?"), ImGui::GetCursorPosX() + w);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        ui::text2(tx("Mod ayarları, co-op ayarları ve kayıt dosyaları o andaki hale döner.", "Mod settings, co-op settings and save files return to how they were then."));
        ui::text2(tx("Değişen kayıtlar önce yedeklenir. O günden sonra kurulan modlar kapatılır; silinen modlar geri gelmez.",
            "Saves that changed are backed up first. Mods installed since are switched off; deleted mods do not come back."));
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::primary_button(tx("Geri yükle", "Restore"), !g.running)) {
            const auto it = std::find_if(g_points.begin(), g_points.end(), [](const mgr::RestorePoint& p) { return p.created == g_ask; });
            if (it != g_points.end()) {
                const std::string error = mgr::apply_restore_point(*it, *g.game_dir, g.save_root, g.backups_root);
                g.message = error.empty() ? tx("Geri yükleme noktasına dönüldü.", "Restored.") : error;
                rescan_mods();
                rescan_saves();
                coop_reload();
            }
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

bool config_is(const char* section, const char* key, const char* value)
{
    const std::string* v = ini_get(g.ini, section, key);
    return v && *v == value;
}

void write_config(const char* section, const std::string& key, const std::optional<std::string>& value)
{
    if (!mgr::set_config_key(*g.game_dir, section, key, value)) {
        g.message = tx("Ayar yazılamadı (dosya kilitli ya da izin yok).", "Could not write the setting (file locked or no permission).");
    }
    rescan_mods();
}

// "[switch] name"; true when clicked.
bool switch_line(const char* id, const std::string& name, bool on)
{
    const float y = ImGui::GetCursorPosY();
    const bool clicked = ui::toggle(id, on, !g.running);
    ImGui::SameLine();
    ImGui::SetCursorPosY(y + (ImGui::GetFrameHeight() * 0.82f - ImGui::GetTextLineHeight()) * 0.5f); // sized as ui::toggle
    ImGui::TextUnformatted(name.c_str());
    return clicked;
}

std::vector<std::string> split_names(const std::string& list)
{
    std::vector<std::string> out;
    std::stringstream in(list);
    for (std::string part; std::getline(in, part, ',');) {
        const size_t a = part.find_first_not_of(" \t"), b = part.find_last_not_of(" \t");
        if (a != std::string::npos) {
            out.push_back(part.substr(a, b - a + 1));
        }
    }
    return out;
}

// The "[section] mod" line, with or without ".dll".
const std::string* mod_line(const char* section, const std::string& mod)
{
    const std::string* v = ini_get(g.ini, section, mod);
    return v ? v : ini_get(g.ini, section, mod + ".dll");
}

bool same_mod(std::string a, const std::string& stem)
{
    if (a.size() > 4 && _stricmp(a.c_str() + a.size() - 4, ".dll") == 0) {
        a.resize(a.size() - 4);
    }
    return _stricmp(a.c_str(), stem.c_str()) == 0;
}

void draw_dll_rules(const std::vector<std::string>& dlls, const std::string& mod)
{
    ImGui::PushID(mod.c_str());
    ImGui::Spacing();
    const bool required = mod_line("required", mod) != nullptr;
    std::string ask = tx("%s olmadan oyunu açma", "Do not start the game without %s");
    ask.replace(ask.find("%s"), 2, mod);
    if (switch_line("required", ask, required)) {
        write_config("required", mod, required ? std::nullopt : std::optional<std::string>(""));
    }
    if (dlls.size() > 1) {
        const std::string* line = mod_line("load_after", mod);
        std::vector<std::string> after = line ? split_names(*line) : std::vector<std::string> {};
        std::string shown;
        for (const auto& n : after) {
            shown += (shown.empty() ? "" : ", ") + n;
        }
        const char* const label = tx("Sonra yüklensin", "Load after");
        ui::row_label(label, ui::label_column({ label }));
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
        ImGui::BeginDisabled(g.running);
        if (ui::begin_combo("##after", shown.empty() ? tx("Sıra fark etmez", "Any order") : shown.c_str())) {
            for (const auto& other : dlls) {
                if (other == mod) {
                    continue;
                }
                const bool picked = std::any_of(after.begin(), after.end(), [&](const std::string& n) { return same_mod(n, other); });
                if (ImGui::Selectable(other.c_str(), picked, ImGuiSelectableFlags_DontClosePopups)) {
                    if (picked) {
                        std::erase_if(after, [&](const std::string& n) { return same_mod(n, other); });
                    } else {
                        after.push_back(other);
                    }
                    std::string value;
                    for (const auto& n : after) {
                        value += (value.empty() ? "" : ", ") + n;
                    }
                    write_config("load_after", mod, value.empty() ? std::nullopt : std::optional<std::string>(value));
                }
            }
            ui::end_combo();
        }
        ImGui::EndDisabled();
    }
    ImGui::PopID();
}

} // namespace

void draw_settings_restore()
{
    if (ImGui::GetTime() >= g_points_next) {
        g_points = mgr::list_restore_points(points_dir());
        g_points_next = ImGui::GetTime() + 1.0;
    }
    begin_setting("set_restore", tx("Geri yükleme noktası", "Restore point"),
        tx("Mod listesini, loader ve co-op ayarlarını ve kayıt dosyalarını birlikte saklar. Yeni bir mod oyunu bozarsa hepsine birden dönersin. Son 5 nokta tutulur.",
            "Keeps your mod list, loader and co-op settings and save files together. If a new mod breaks the game, bring them all back. The last 5 are kept."));
    if (ui::button(tx("Şimdi nokta oluştur", "Create restore point"), !g.running)) {
        const std::string error = mgr::create_restore_point(points_dir(), *g.game_dir, g.save_root);
        g.message = error.empty() ? tx("Geri yükleme noktası oluşturuldu.", "Restore point created.") : error;
        g_points_next = 0;
    }
    bool open = false;
    for (const auto& p : g_points) {
        ImGui::PushID(p.created.c_str());
        if (ui::button(tx("Geri dön", "Restore"), !g.running)) {
            g_ask = p.created;
            open = true;
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ui::text2((p.created + "  ·  " + std::to_string(p.mods) + tx_n(p.mods, " mod  ·  ", " mod  ·  ", " mods  ·  ") + std::to_string(p.saves) + tx_n(p.saves, " kayıt dosyası", " save file", " save files")).c_str());
        ImGui::PopID();
    }
    if (open) {
        ImGui::OpenPopup("restore_point");
    }
    draw_restore_modal();
    ui::end_card();
}

void draw_settings_loader()
{
    begin_setting("set_loader", tx("Oyun açılışı", "Game start"), tx("Oyun bir sonraki açılışta uygular.", "Applies the next time the game starts."));
    const bool skip = config_is("modloader", "skip_logos", "1");
    if (switch_line("skip_logos", tx("Açılış logolarını geç", "Skip the intro logos"), skip)) {
        write_config("modloader", "skip_logos", skip ? "0" : "1");
    }
    const bool detect = !config_is("modloader", "crash_detector", "0");
    if (switch_line("crash_detector", tx("Çökmeye yol açan modu günlüğe yaz", "Record which mod crashed the game"), detect)) {
        write_config("modloader", "crash_detector", detect ? "0" : "1");
    }
    ui::end_card();

    std::vector<std::string> dlls;
    for (const auto& m : g.mods) {
        if (m.kind == mgr::ModKind::Dll) {
            dlls.push_back(m.name);
        }
    }
    begin_setting("set_dll_rules", tx("DLL mod kuralları", "DLL mod rules"),
        tx("Çoğu mod için gerekmez. Anahtar açıkken mod yüklenemezse oyun onsuz devam etmez, bir mesaj gösterip kapanır. Sonra yüklensin: yalnız modun sayfası başka bir moddan sonra yüklenmesini istiyorsa seç.",
            "Most mods need nothing here. With the switch on, the game shows a message and closes if the mod cannot load, instead of going on without it. Load after: only for a mod whose page says it must load after another one."));
    if (dlls.empty()) {
        ui::text2(tx("Kurulu DLL mod yok.", "No DLL mods are installed."));
    }
    for (const auto& d : dlls) {
        draw_dll_rules(dlls, d);
    }
    ui::end_card();
}

void draw_history(float height)
{
    static std::vector<mgr::PlaySession> sessions;
    static double next = 0;
    if (ImGui::GetTime() >= next) {
        sessions = mgr::read_session_history(*g.game_dir);
        next = ImGui::GetTime() + 2.0;
    }
    ui::begin_card("history", ImVec2(0, height));
    if (sessions.empty()) {
        draw_empty_state(tx("Henüz geçmiş yok", "No history yet"), tx("Oyun bu loader ile henüz açılmadı.", "The game has not been started with this loader yet."));
    }
    for (size_t i = 0; i < sessions.size(); ++i) {
        const mgr::SessionLog& s = sessions[i].log;
        ImGui::PushID((int)i);
        const auto loaded = mgr::loaded_mods(s, g.ini);
        ImGui::AlignTextToFramePadding(); // the date sits on the pills' centre line
        ImGui::TextUnformatted(s.started.c_str());
        ImGui::SameLine();
        if (s.crash) {
            ui::pill(tx("Çöktü", "Crashed"), ui::Tone::Red);
        } else if (!s.failed.empty() || !s.hook_failed.empty()) {
            ui::pill(tx("Hata", "Errors"), ui::Tone::Orange);
        } else {
            ui::pill(tx("Sorunsuz", "Clean"), ui::Tone::Green);
        }
        if (sessions[i].coop) {
            ImGui::SameLine();
            ui::pill(tx("Co-op"), ui::Tone::Info);
        }
        std::string line = std::to_string(loaded.size()) + tx_n(loaded.size(), " mod yüklendi", " mod loaded", " mods loaded");
        std::string names;
        for (const auto& name : loaded) {
            names += (names.empty() ? "" : ", ") + name;
        }
        if (!names.empty()) {
            line += ": " + names;
        }
        for (const auto& [name, code] : s.failed) {
            line += "\n" + name + tx(" yüklenemedi (hata ", " failed to load (error ") + code + ")";
        }
        if (s.crash) {
            line += "\n" + (s.crash->mod.empty() ? std::string(tx("Çökme: mod belirlenemedi, ", "Crash: no mod identified, ")) : tx("Çökme: ", "Crash: ") + s.crash->mod + ", ")
                + s.crash->module + "  " + mgr::crash_code_text(s.crash->code);
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
        ImGui::TextWrapped("%s", line.c_str());
        ImGui::PopStyleColor();
        ImGui::Separator();
        ImGui::PopID();
    }
    ui::end_card();
}
