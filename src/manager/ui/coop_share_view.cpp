// Co-op tab, "Friends": the invite code, checking a friend's code, and copying the save between normal and co-op.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/coop_share.h"
#include "manager/core/save_core.h"
#include "settings.h"
#include "theme.h"

#include <imgui.h>

#include <algorithm>

namespace {

std::optional<mgr::CoopProfile> g_friend;
std::vector<mgr::CoopDifference> g_diff;
mgr::CoopValues g_new_settings; // the friend's settings that differ from mine

std::vector<save::SaveFile> g_files; // the account's saves, re-read once a second
double g_files_next = 0;
bool g_ask_copy = false, g_to_coop = true;
std::string g_copy_ext; // co-op's save ending

mgr::CoopProfile mine() { return mgr::local_coop_profile(*g.game_dir, g.coop_mods, g.game_version); }

std::string g_checked; // the state of this PC the differences were worked out for

// Everything local the comparison looks at, cheap enough to look at once a second.
std::string local_state()
{
    std::string s = g.game_version;
    const auto stamp = [&](const fs::path& f) {
        std::error_code ec;
        const auto t = fs::last_write_time(f, ec);
        s += '|' + (ec ? std::string("-") : std::to_string(t.time_since_epoch().count()));
    };
    stamp(mgr::coop_settings_path(*g.game_dir));
    stamp(*g.game_dir / L"SeamlessCoop" / L"ersc.dll");
    stamp(*g.game_dir / L"regulation.bin");
    for (const auto& m : g.coop_mods) {
        if (m.enabled) {
            s += '|' + m.name + '/' + std::to_string((int)m.kind) + '/' + std::to_string(m.file_count);
            stamp(m.path);
            stamp(m.path / L"regulation.bin");
        }
    }
    return s;
}

void check(const mgr::CoopProfile& theirs)
{
    g_checked = local_state();
    const mgr::CoopProfile me = mine();
    g_friend = theirs;
    g_diff = mgr::compare_coop(me, theirs);
    g_new_settings.clear();
    for (const auto& [key, value] : theirs.settings) {
        const auto it = me.settings.find(key);
        if (it == me.settings.end() || it->second != value) {
            g_new_settings[key] = value;
        }
    }
}

std::string difference_text(const mgr::CoopDifference& d)
{
    using D = mgr::CoopDifference;
    switch (d.kind) {
    case D::Game: {
        const auto known = [](const std::string& v) { return v.empty() ? std::string(tx("bilinmiyor", "unknown")) : v; };
        return tx("Oyun sürümü farklı: sende ", "Different game version: you have ") + known(g.game_version) + tx(", arkadaşında ", ", your friend has ") + known(g_friend->game);
    }
    case D::Coop: return tx("Seamless Co-op sürümü farklı. İkiniz de güncelleyin.", "Different Seamless Co-op version. Both of you should update.");
    case D::Regulation: return tx("Eşya ve düşman değerleriniz farklı (regulation.bin dosyası). Genelde ikinizde de aynı modlar açık olunca düzelir.", "Your item and enemy values differ (the file regulation.bin). This usually goes away once you both have the same mods on.");
    case D::OnlyMine: return tx("Yalnız sende açık: ", "Only you have this on: ") + d.mod;
    case D::OnlyTheirs: return tx("Yalnız arkadaşında açık: ", "Only your friend has this on: ") + d.mod;
    case D::ModDiffers: return tx("Dosyaları farklı: ", "Different files: ") + d.mod;
    }
    return "";
}

void draw_invite_card()
{
    begin_setting("coop_invite", tx("Arkadaşını davet et", "Invite a friend"),
        tx("Kodda şifren, oyun kuralları, zorluk, sürümler ve co-op'ta açık modların adları var. Yalnız birlikte oynayacağın kişilere gönder.",
            "The code holds your password, game rules, difficulty, versions and the names of your co-op mods. Send it only to people you play with."));
    if (ui::button(tx("Davet kodunu kopyala", "Copy invite code"))) {
        const std::string unsaved = coop_store(); // the code holds what is on screen
        const mgr::CoopProfile p = unsaved.empty() ? mine() : mgr::CoopProfile {};
        if (!unsaved.empty()) {
            g.message = unsaved;
        } else if (!p.settings.count("cooppassword")) {
            g.message = tx("Önce Ayarlar'da bir co-op şifresi yaz.", "Type a co-op password in Settings first.");
        } else {
            ImGui::SetClipboardText(mgr::encode_invite(p).c_str());
            g.message = tx("Davet kodu panoya kopyalandı.", "Invite code copied.");
        }
    }
    ui::end_card();
}

void draw_check_card()
{
    begin_setting("coop_check", tx("Arkadaşının kodunu kontrol et", "Check a friend's code"),
        tx("Kodu kopyala, sonra yapıştır. Farklar burada listelenir; hiçbir şey kendiliğinden değişmez.",
            "Copy their code, then paste it here. Differences are listed; nothing changes on its own."));
    if (ui::button(tx("Kodu yapıştır", "Paste code"))) {
        const char* clip = ImGui::GetClipboardText();
        if (const auto p = mgr::decode_invite(clip ? clip : "")) {
            check(*p);
        } else {
            g_friend.reset();
            g.message = tx("Panoda davet kodu yok.", "There is no invite code on the clipboard.");
        }
    }
    if (g_friend) {
        static double next = 0;
        if (ImGui::GetTime() >= next) {
            next = ImGui::GetTime() + 1.0;
            if (local_state() != g_checked) { // a mod or a setting changed here since the code was pasted
                check(mgr::CoopProfile(*g_friend));
            }
        }
        ImGui::Spacing();
        if (g_diff.empty()) {
            ui::pill(tx("Sürümler ve modlar uyuşuyor", "Versions and mods match"), ui::Tone::Green);
        }
        for (const auto& d : g_diff) {
            ui::bullet_text(difference_text(d).c_str());
        }
        if (g_new_settings.empty()) {
            ui::text2(tx("Şifre, kurallar ve zorluk aynı.", "Password, rules and difficulty are the same."));
        } else {
            ui::text2((tx("Farklı ayar sayısı: ", "Settings that differ: ") + std::to_string(g_new_settings.size())).c_str());
            if (ui::button(tx("Ayarlarını uygula", "Apply their settings"), !g.running)) {
                std::string error = coop_store();
                if (error.empty() && !mgr::write_coop_settings(*g.game_dir, g_new_settings)) {
                    error = tx("Co-op ayarları yazılamadı.", "Could not write the co-op settings.");
                }
                coop_reload();
                if (error.empty()) {
                    g_new_settings.clear();
                }
                g.message = error.empty() ? tx("Arkadaşının co-op ayarları uygulandı.", "Your friend's co-op settings were applied.") : error;
            }
        }
    }
    ui::end_card();
}

const save::SaveFile* save_of(const std::string& ext)
{
    for (const auto& s : g_files) { // newest first, one account
        if (s.steam_id == g_files.front().steam_id && _stricmp(u8(s.path.extension().native()).c_str(), ("." + ext).c_str()) == 0) {
            return &s;
        }
    }
    return nullptr;
}

void draw_copy_modal()
{
    if (g_ask_copy) {
        ImGui::OpenPopup("copy_save");
        g_ask_copy = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    if (ImGui::BeginPopupModal("copy_save", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const save::SaveFile* from = save_of(g_to_coop ? std::string("sl2") : g_copy_ext);
        ImGui::PushFont(ui::title_font());
        ImGui::TextUnformatted(g_to_coop ? tx("Normal kayıt co-op'a kopyalansın mı?", "Copy your normal save to co-op?")
                                         : tx("Co-op kaydı normale kopyalansın mı?", "Copy your co-op save to normal?"));
        ImGui::PopFont();
        ui::text2((tx("Steam hesabı: ", "Steam account: ") + (from ? u8(from->steam_id) : std::string("—"))).c_str());
        ui::text2(tx("Hedefteki kayıt değiştirilir; önce yedeği alınır.", "The save at the target is replaced; it is backed up first."));
        if (!g_to_coop) {
            ui::text2(tx("Dikkat: co-op'ta mod eşyası aldıysan, bu kayıtla çevrimiçi oynamak ban sebebi olabilir.",
                "Warning: if you got modded items in co-op, playing online with this save can get you banned."));
        }
        ImGui::Dummy(ImVec2(0, 4));
        if (ui::primary_button(tx("Kopyala", "Copy"), from && !g.running)) {
            const std::string err = save::copy_save(g.backups_root, *from, g_to_coop ? g_copy_ext : std::string("sl2"));
            g.message = err.empty() ? tx("Kayıt kopyalandı.", "Save copied.") : err;
            g_files_next = 0;
            rescan_saves();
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

void draw_copy_card()
{
    if (ImGui::GetTime() >= g_files_next) {
        g_files = save::find_saves(g.save_root);
        g_copy_ext = mgr::read_coop_settings(*g.game_dir)["save_file_extension"];
        if (!mgr::coop_save_extension_ok(g_copy_ext)) {
            g_copy_ext = "co2";
        }
        g_files_next = ImGui::GetTime() + 1.0;
    }
    begin_setting("coop_copy", tx("Karakterini taşı", "Move your character"),
        tx("Co-op kendi kayıt dosyasını kullanır. Kayıt dosyasının tamamı kopyalanır (bütün karakterler).",
            "Co-op uses its own save file. The whole save file is copied (every character)."));
    const bool has_normal = !g_files.empty() && save_of("sl2"), has_coop = !g_files.empty() && save_of(g_copy_ext);
    if (ui::button(tx("Normal → Co-op", "Normal → Co-op"), has_normal && !g.running)) {
        g_to_coop = true;
        g_ask_copy = true;
    }
    ImGui::SameLine();
    if (ui::button(tx("Co-op → Normal", "Co-op → Normal"), has_coop && !g.running)) {
        g_to_coop = false;
        g_ask_copy = true;
    }
    if (g.running) {
        ui::text2(tx("Oyun açıkken kayıt kopyalanamaz.", "Saves cannot be copied while the game is running."));
    }
    draw_copy_modal();
    ui::end_card();
}

} // namespace

void draw_coop_friends(float height)
{
    static bool scrolls = false;
    ImGui::BeginChild("coop_friends", ImVec2(page_scroll_width(scrolls), height));
    scrolls = ImGui::GetScrollMaxY() > 0;
    draw_invite_card();
    draw_check_card();
    draw_copy_card();
    ImGui::EndChild();
}
