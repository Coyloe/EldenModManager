// "Çökmeyi bul": finds the mod that crashes the game by halving. Half of the suspects are switched off, the user plays,
// answers whether it crashed, and the suspects shrink to the half that holds the culprit. The state is kept in
// %APPDATA%\EldenModManager\crash_hunt.txt, so closing the manager mid-hunt never leaves mods switched off for good.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/merged_mod.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <imgui.h>
#include <sstream>

namespace {

enum Stage { Ready, Playing, Ask, Found };

struct Hunt {
    bool active = false;
    bool coop = false;         // the hunt switches the co-op list
    bool had_section = false;  // [disabled_coop] was there before a co-op hunt
    int stage = Ready;
    int round = 1;
    bool seen = false;         // the game was seen running in this round
    std::string log_before;    // g.log.started when the round began: a different one means a new session
    std::vector<std::string> original; // mods that were on before the hunt
    std::vector<std::string> suspects;
    std::vector<std::string> testing;  // the suspects that are on in this round
    std::string stuck;         // a mod that could not be switched back when the hunt ended
} h;

std::string key_of(const mgr::ModEntry& m)
{
    return (m.kind == mgr::ModKind::Dll ? "d:" : "f:") + m.name;
}

bool has(const std::vector<std::string>& v, const std::string& k)
{
    return std::find(v.begin(), v.end(), k) != v.end();
}

std::string name_of(const std::string& key)
{
    return key.substr(2);
}

fs::path state_file()
{
    return g.library_file.empty() ? fs::path() : g.library_file.parent_path() / L"crash_hunt.txt";
}

void save_state()
{
    const fs::path f = state_file();
    if (f.empty()) {
        return;
    }
    std::error_code ec;
    if (!h.active) {
        fs::remove(f, ec);
        return;
    }
    fs::create_directories(f.parent_path(), ec);
    std::ostringstream o;
    o << "coop\t" << h.coop << "\nsection\t" << h.had_section << "\nstage\t" << h.stage << "\nround\t" << h.round << "\nseen\t" << h.seen << "\nlog\t" << h.log_before << "\n";
    for (const auto& k : h.original) {
        o << "O\t" << k << "\n";
    }
    for (const auto& k : h.suspects) {
        o << "S\t" << k << "\n";
    }
    for (const auto& k : h.testing) {
        o << "T\t" << k << "\n";
    }
    mgr::write_text(f, o.str());
}

const std::vector<mgr::ModEntry>& hunted() { return h.coop ? g.coop_mods : g.mods; }

// One mod on or off, then the list is read again: a change can rename files and the entries are stale after it.
bool set_mod(const std::string& key, bool want)
{
    for (const auto& m : hunted()) {
        if (key_of(m) != key) {
            continue;
        }
        const bool ok = m.enabled == want || (h.coop ? mgr::set_coop_enabled : mgr::set_enabled)(*g.game_dir, m, want);
        if (!ok) {
            g.message = name_of(key) + tx(" değiştirilemedi (dosya kilitli olabilir).", " could not be changed (a file may be locked).");
        }
        rescan_mods();
        return ok;
    }
    return true; // no longer installed: nothing to switch
}

// Merged mods are set after the others: in co-op, switching one of its sources switches the merged mod too.
std::vector<std::pair<std::string, bool>> merged_mods() // key, on now
{
    std::vector<std::pair<std::string, bool>> out;
    for (const auto& m : hunted()) {
        if (mgr::is_merged_mod(m)) {
            out.push_back({ key_of(m), m.enabled });
        }
    }
    return out;
}

void apply_round()
{
    const size_t take = (h.suspects.size() + 1) / 2;
    h.testing.assign(h.suspects.begin(), h.suspects.begin() + take);
    const auto merged = merged_mods();
    for (const auto& k : h.suspects) {
        if (std::none_of(merged.begin(), merged.end(), [&](const auto& m) { return m.first == k; })) {
            set_mod(k, has(h.testing, k));
        }
    }
    for (const auto& [k, was] : merged) {
        set_mod(k, has(h.suspects, k) ? has(h.testing, k) : was);
    }
    h.stage = Ready;
    h.seen = false;
    save_state();
}

// Every mod that was on goes back on, except keep_off (the culprit, when the user asks for it).
bool finish(const std::string& keep_off)
{
    h.stuck.clear();
    const auto merged = merged_mods();
    for (const auto& k : h.original) {
        if (!set_mod(k, k != keep_off)) {
            h.stuck = name_of(k);
        }
    }
    for (const auto& [k, was] : merged) {
        if (!set_mod(k, has(h.original, k) && k != keep_off)) {
            h.stuck = name_of(k);
        }
    }
    if (!h.stuck.empty()) {
        return false; // the hunt and its saved state stay, so it can be tried again
    }
    // Co-op followed the normal list before the hunt: give that back (unless a mod is to stay off in co-op).
    if (h.coop && !h.had_section && keep_off.empty()) {
        mgr::remove_config_section(*g.game_dir, "disabled_coop");
        rescan_mods();
    }
    h = Hunt();
    save_state();
    return true;
}

int tries_left()
{
    return (int)std::ceil(std::log2((double)std::max<size_t>(h.suspects.size(), 1)));
}

void name_list(const char* label, const std::vector<std::string>& keys, bool want_in, ImU32 color)
{
    std::string s;
    int n = 0, shown = 0;
    for (const auto& k : h.suspects) {
        if (has(keys, k) != want_in) {
            continue;
        }
        ++n;
        if (shown < 6) {
            s += (shown ? ", " : "") + name_of(k);
            ++shown;
        }
    }
    if (n > shown) {
        s += " +" + std::to_string(n - shown);
    }
    if (n == 0) {
        return;
    }
    ImGui::PushFont(ui::small_font());
    ui::text2(label);
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(color));
    ImGui::TextWrapped("%s", s.c_str());
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, 4));
}

void wrapped2(const std::string& text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::text2));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

} // namespace

bool crash_hunt_active()
{
    return h.active;
}

void crash_hunt_resume()
{
    const fs::path f = state_file();
    std::error_code ec;
    if (f.empty() || !fs::exists(f, ec)) {
        return;
    }
    std::ifstream in(f, std::ios::binary);
    Hunt r;
    for (std::string line; std::getline(in, line);) {
        const size_t t = line.find('\t');
        if (t == std::string::npos) {
            continue;
        }
        const std::string tag = line.substr(0, t), val = line.substr(t + 1);
        if (tag == "coop") {
            r.coop = val == "1";
        } else if (tag == "section") {
            r.had_section = val == "1";
        } else if (tag == "stage") {
            r.stage = std::clamp(atoi(val.c_str()), 0, 3);
        } else if (tag == "round") {
            r.round = std::max(1, atoi(val.c_str()));
        } else if (tag == "seen") {
            r.seen = val == "1";
        } else if (tag == "log") {
            r.log_before = val;
        } else if (tag == "O") {
            r.original.push_back(val);
        } else if (tag == "S") {
            r.suspects.push_back(val);
        } else if (tag == "T") {
            r.testing.push_back(val);
        }
    }
    if (r.original.empty() || r.suspects.empty()) {
        fs::remove(f, ec);
        return;
    }
    r.active = true;
    h = r;
}

void crash_hunt_start(bool coop)
{
    if (!g.game_dir || g.running) {
        g.message = tx("Önce oyunu kapat.", "Close the game first.");
        return;
    }
    if (g.loader != mgr::LoaderState::Installed) {
        g.message = tx("Loader kurulu değil: modlar yüklenmediği için çökme aranamaz.", "The loader is not installed: mods do not load, so there is no crash to search for.");
        return;
    }
    if (g.eac.state == mgr::EacState::On) {
        g.message = tx("Easy Anti-Cheat açık: modlar yüklenmez. Önce EAC'yi kapat.", "Easy Anti-Cheat is on: mods do not load. Turn EAC off first.");
        return;
    }
    Hunt n;
    n.coop = coop;
    n.had_section = g.ini.count("disabled_coop") > 0;
    for (const auto& m : coop ? g.coop_mods : g.mods) {
        if (m.enabled) {
            n.original.push_back(key_of(m));
        }
    }
    if (n.original.size() < 2) {
        g.message = tx("Çökmeyi aramak için en az 2 mod açık olmalı.", "At least 2 mods must be on to search for a crash.");
        return;
    }
    n.suspects = n.original;
    n.active = true;
    h = n;
    apply_round();
}

// The game's end moves the hunt on: the round is over and the user is asked how it went.
void crash_hunt_poll()
{
    if (!h.active || h.stage != Playing) {
        return;
    }
    if (g.running && !h.seen) {
        h.seen = true;
        save_state(); // the manager may be closed before the game is
    } else if (!g.running && h.seen) {
        rescan_mods(); // reads the log the game just wrote
        h.stage = Ask;
        save_state();
    }
}

void draw_crash_hunt()
{
    crash_hunt_poll();
    if (!h.active) {
        return;
    }
    if (!ImGui::IsPopupOpen("crash_hunt")) {
        ImGui::OpenPopup("crash_hunt");
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(560 * u, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("crash_hunt", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(h.stage == Found ? tx("Çökmenin sebebi bulundu", "Cause of the crash found") : tx("Çökmeyi bul", "Find crash"));
        ImGui::PopFont();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
        const bool busy = g.running;
        if (h.stage == Ready) {
            wrapped2(tx("Şüpheli modların yarısı kapatıldı. Oyunu başlat, çökmeye yol açan şeyi yapmaya çalış (ya da birkaç dakika oyna), sonra oyunu kapat.", "Half of the suspect mods were turned off. Start the game, try to do what caused the crash (or play for a few minutes), then close the game."));
            ImGui::Dummy(ImVec2(0, 6 * u));
            name_list(tx("AÇIK", "ON"), h.testing, true, ui::col::green);
            name_list(tx("KAPALI", "OFF"), h.testing, false, ui::col::red);
            wrapped2(tx("Tur ", "Round ") + std::to_string(h.round) + tx("  ·  kalan şüpheli ", "  ·  suspects left: ") + std::to_string(h.suspects.size())
                + tx(" mod  ·  en fazla ", "  ·  tries at most: ") + std::to_string(tries_left()) + tx(" deneme", ""));
            ImGui::Dummy(ImVec2(0, 4));
            if (ui::primary_button(h.coop ? tx("Co-op ile başlat", "Start with co-op") : launch_label(), !busy && !launch_waiting() && !coop_updating())) {
                h.coop ? launch_coop_clicked() : launch_clicked();
                h.log_before = g.log.started;
                h.stage = Playing;
                h.seen = false;
                save_state();
            }
            ImGui::SameLine();
            if (ui::button(tx("Vazgeç, eski haline getir", "Cancel and restore"), !busy)) {
                finish("");
            }
        } else if (h.stage == Playing) {
            wrapped2(g.running ? tx("Oyun çalışıyor. Çökmeyi dene; oyun kapanınca sonucu soracağım.", "The game is running. Try to make it crash; I will ask for the result when it closes.")
                               : tx("Oyunun açılması bekleniyor…", "Waiting for the game to open…"));
            ImGui::Dummy(ImVec2(0, 4));
            if (!g.running && ui::button(tx("Oyun açılmadı, geri dön", "The game did not open, go back"))) {
                h.stage = Ready;
                save_state();
            }
        } else if (h.stage == Ask) {
            const bool fresh = g.log.present && g.log.started != h.log_before;
            const bool crashed = fresh && g.log.crash;
            if (crashed) {
                wrapped2(tx("Günlükte bu turdan bir çökme kaydı var.", "The log has a crash record from this round."));
            } else if (fresh) {
                wrapped2(tx("Günlükte bu tur için çökme kaydı yok.", "The log has no crash record for this round."));
            } else {
                wrapped2(tx("Bu tur için günlükte yeni bir oturum görünmüyor; oyun hiç açılmamış olabilir.", "There is no new session in the log for this round; the game may never have opened."));
            }
            ImGui::Dummy(ImVec2(0, 4 * u));
            ImGui::TextUnformatted(tx("Bu turda oyun çöktü mü?", "Did the game crash this round?"));
            ImGui::Dummy(ImVec2(0, 4));
            bool crash_answer = false, ok_answer = false;
            if (crashed ? ui::primary_button(tx("Evet, çöktü", "Yes, it crashed")) : ui::button(tx("Evet, çöktü", "Yes, it crashed"))) {
                crash_answer = true;
            }
            ImGui::SameLine();
            if ((fresh && !crashed) ? ui::primary_button(tx("Hayır, çökmedi", "No, it did not")) : ui::button(tx("Hayır, çökmedi", "No, it did not"))) {
                ok_answer = true;
            }
            ImGui::SameLine();
            if (ui::button(tx("Bu turu tekrarla", "Repeat this round"))) {
                h.stage = Ready;
                save_state();
            }
            if (crash_answer) {
                h.suspects = h.testing; // the culprit is among the mods that were on
            } else if (ok_answer) {
                std::vector<std::string> rest;
                for (const auto& k : h.suspects) {
                    if (!has(h.testing, k)) {
                        rest.push_back(k);
                    }
                }
                h.suspects = rest; // the culprit is among the mods that were off
            }
            if (crash_answer || ok_answer) {
                ++h.round;
                if (h.suspects.size() <= 1) {
                    h.stage = Found;
                    save_state();
                } else {
                    apply_round();
                }
            }
        } else if (h.stage == Found) {
            const std::string who = h.suspects.empty() ? "" : name_of(h.suspects.front());
            ImGui::PushFont(ui::title_font());
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::accent));
            ImGui::TextUnformatted(who.c_str());
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(0, 4 * u));
            wrapped2(tx("Çökme büyük olasılıkla bu moddan. Emin olmak için yalnızca bu modu açıp dene. Oyun hiçbir turda "
                     "çökmediyse sorun birden fazla modun birlikte çalışmasından da olabilir.", "The crash most likely comes from this mod. To be sure, turn on only this mod and test. If the game never crashed in any round, the problem may also be several mods running together."));
            ImGui::Dummy(ImVec2(0, 4));
            if (ui::primary_button(tx("Bu modu kapalı bırak", "Keep this mod off"), !busy)) {
                if (finish(h.suspects.empty() ? "" : h.suspects.front())) {
                    g.message = who + tx(" kapatıldı, diğer modlar eski haline döndü.", " was turned off, the other mods are back as they were.");
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::SameLine();
            if (ui::button(tx("Hepsini eski haline getir", "Restore everything"), !busy)) {
                if (finish("")) {
                    g.message = tx("Modlar eski haline döndü.", "Mods are back as they were.");
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        if (h.active && !h.stuck.empty()) {
            ImGui::Dummy(ImVec2(0, 8 * u));
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
            ImGui::TextWrapped("%s", (h.stuck + tx(" eski haline döndürülemedi (dosya kilitli olabilir). Onu kullanan programı kapatıp tekrar dene.",
                " could not be restored (a file may be locked). Close the program using it and try again.")).c_str());
            ImGui::PopStyleColor();
            if (ui::button(tx("Yine de aramayı bitir", "End the search anyway"), !busy)) {
                h = Hunt();
                save_state();
            }
        }
        ImGui::PopTextWrapPos();
        if (!h.active) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
