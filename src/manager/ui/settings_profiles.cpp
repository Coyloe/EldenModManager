// "Ayarlar" > "Profiller": save the switched-on mods under a name, bring them back, and move them between computers.
#include "app_state.h"
#include "manager/core/profiles.h"
#include "mod_dialogs.h" // save_library
#include "settings.h"
#include "theme.h"

#include <algorithm>
#include <imgui.h>
#include <shobjidl.h>

namespace {

std::optional<mgr::Profiles> g_profiles; // profiles.ini; empty optional after loading = the file is unreadable
bool g_loaded = false;

enum class Confirm { Apply, Update, Rename, Delete };
struct Dialog {
    Confirm what = Confirm::Apply;
    std::string profile; // by name
    char text[256] {};
    std::string error;
    bool open = false; // show it this frame
} g_dialog;

fs::path store_file()
{
    return g.library_file.parent_path() / L"profiles.ini";
}

// Writes the new list; the one on screen only changes when that worked.
bool commit(mgr::Profiles next)
{
    if (!mgr::save_profiles(next, store_file())) {
        g.message = "Profiller kaydedilemedi.";
        return false;
    }
    g_profiles = std::move(next);
    return true;
}

void ask(Confirm what, const std::string& profile)
{
    rescan_mods(); // the popup counts what is on disk now
    g_dialog = {};
    g_dialog.what = what;
    g_dialog.profile = profile;
    strncpy_s(g_dialog.text, profile.c_str(), _TRUNCATE);
    g_dialog.open = true;
}

// "" when the dialog was cancelled.
fs::path pick_file(bool save, const wchar_t* title)
{
    fs::path out;
    IFileDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
        return out;
    }
    dlg->SetTitle(title);
    const COMDLG_FILTERSPEC filter[] = { { L"Profil dosyası (.txt)", L"*.txt" } };
    dlg->SetFileTypes(1, filter);
    dlg->SetDefaultExtension(L"txt");
    if (save) {
        dlg->SetFileName(L"Elden Ring profilleri.txt");
    }
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->Show(g.hwnd)) && SUCCEEDED(dlg->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            out = path;
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dlg->Release();
    return out;
}

void export_to_file()
{
    const fs::path file = pick_file(true, L"Profilleri dışa aktar");
    if (file.empty()) {
        return;
    }
    g.message = mgr::export_profiles(*g_profiles, g.library, file) ? "Profiller, favoriler ve klasörler dışa aktarıldı."
                                                                     : "Dosya yazılamadı.";
}

void import_from_file()
{
    const fs::path file = pick_file(false, L"Profil dosyasını içe aktar");
    if (file.empty()) {
        return;
    }
    mgr::Profiles profiles = *g_profiles;
    mgr::Library library = g.library;
    const mgr::ImportResult r = mgr::import_profiles(file, profiles, library);
    if (!r.error.empty()) {
        g.message = r.error;
        return;
    }
    if (!commit(std::move(profiles))) {
        return;
    }
    g.library = std::move(library);
    g.message = std::to_string(r.added) + " profil eklendi, favoriler ve klasörler birleştirildi.";
    if (r.renamed) {
        g.message += " Adı kullanılan " + std::to_string(r.renamed) + " profil numaralandırıldı.";
    }
    save_library(); // replaces the message if it fails
}

void red_text(const std::string& text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
}

std::string name_list(const std::vector<std::string>& names)
{
    constexpr size_t shown = 12;
    std::string out;
    for (size_t i = 0; i < names.size() && i < shown; ++i) {
        out += (i ? ", " : "") + names[i];
    }
    if (names.size() > shown) {
        out += " ve " + std::to_string(names.size() - shown) + " mod daha";
    }
    return out;
}

void draw_apply_text(const mgr::Profile& p)
{
    const mgr::ProfilePlan plan = mgr::plan_profile(p, g.mods);
    ImGui::TextUnformatted((std::to_string(plan.turn_on.size()) + " mod açılacak, " + std::to_string(plan.turn_off.size()) + " mod kapatılacak.").c_str());
    if (plan.reorder) {
        ImGui::TextUnformatted("Modların öncelik sırası da profildeki gibi olacak.");
    }
    if (!plan.missing.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ImGui::TextUnformatted(("Artık kurulu olmadığı için atlanacak: " + name_list(plan.missing)).c_str());
        ImGui::PopStyleColor();
    }
    if (!plan.newer.empty()) {
        ui::text2(("Profil kaydedildikten sonra kurulan modlar kapalı olacak: " + name_list(plan.newer)).c_str());
    }
    if (g.running) {
        red_text("Oyun açıkken profil uygulanamaz.");
    }
}

// Carries out the confirmed popup. Returns "" or why the popup stays open.
std::string carry_out(size_t i)
{
    mgr::Profiles next = *g_profiles;
    switch (g_dialog.what) {
    case Confirm::Apply: {
        if (mgr::is_game_running()) {
            return "Oyun açıkken profil uygulanamaz.";
        }
        const std::string error = mgr::apply_profile(*g.game_dir, next[i]);
        rescan_mods();
        g.message = error.empty() ? "\"" + next[i].name + "\" profili uygulandı." : error;
        return {};
    }
    case Confirm::Update:
        rescan_mods();
        mgr::update_profile(next[i], g.mods);
        break;
    case Confirm::Rename:
        if (std::string error = mgr::rename_profile(next, i, g_dialog.text); !error.empty()) {
            return error;
        }
        break;
    case Confirm::Delete:
        next.erase(next.begin() + i);
        break;
    }
    return commit(std::move(next)) ? "" : "Profiller kaydedilemedi.";
}

void draw_dialog()
{
    Dialog& d = g_dialog;
    if (d.open) {
        d.open = false;
        ImGui::OpenPopup("profile_dialog");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    if (ImGui::BeginPopupModal("profile_dialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        const float w = ImGui::GetFontSize() * 30;
        const auto it = std::find_if(g_profiles->begin(), g_profiles->end(), [&](const mgr::Profile& p) { return p.name == d.profile; });
        if (it == g_profiles->end()) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            ImGui::PopStyleVar();
            return;
        }
        const size_t i = it - g_profiles->begin();
        const std::string quoted = "\"" + d.profile + "\"";
        bool ok = false;
        if (d.what == Confirm::Rename) {
            ui::title(std::string("Profili yeniden adlandır"), w);
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::SetNextItemWidth(w);
            ok = ImGui::InputTextWithHint("##name", "Profil adı", d.text, sizeof(d.text), ImGuiInputTextFlags_EnterReturnsTrue);
        } else {
            ui::title(quoted + (d.what == Confirm::Apply ? " profili uygulansın mı?"
                                   : d.what == Confirm::Update ? " profili güncellensin mi?"
                                                               : " profili silinsin mi?"),
                w);
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        if (d.what == Confirm::Apply) {
            draw_apply_text(*it);
        } else if (d.what == Confirm::Update) {
            ui::text2("Profilde kayıtlı modlar ve sıraları, şu anki durumla değiştirilir.");
        } else if (d.what == Confirm::Delete) {
            ui::text2("Yalnızca profil silinir; modlar olduğu gibi kalır.");
        }
        if (!d.error.empty()) {
            red_text(d.error);
        }
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4));
        switch (d.what) {
        case Confirm::Apply: ok = ui::primary_button("Uygula", !g.running); break;
        case Confirm::Update: ok = ui::primary_button("Güncelle"); break;
        case Confirm::Rename: ok = ui::primary_button("Kaydet") || ok; break;
        case Confirm::Delete: ok = ui::danger_button("Sil"); break;
        }
        ImGui::SameLine();
        const bool cancel = ui::button("Vazgeç") || ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (ok) {
            d.error = carry_out(i); // may replace the list: it is not used after this
        }
        if (cancel || (ok && d.error.empty())) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

void draw_new_profile()
{
    static char name[256];
    static std::string error;
    begin_setting("profile_new", "Şu anki durumu profil olarak kaydet", "Hangi modların açık olduğunu ve öncelik sıralarını bir ad altında saklar.");
    ImGui::SetNextItemWidth(std::min(ImGui::GetFontSize() * 20, ImGui::GetContentRegionAvail().x));
    const bool entered = ImGui::InputTextWithHint("##profile_name", "Profil adı", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ui::primary_button("Kaydet") || entered) {
        rescan_mods();
        mgr::Profiles next = *g_profiles;
        error = mgr::add_profile(next, name, g.mods);
        if (error.empty() && commit(std::move(next))) {
            g.message = "Profil kaydedildi.";
            name[0] = '\0';
        }
    }
    if (!error.empty()) {
        red_text(error);
    }
    ui::end_card();
}

} // namespace

void reload_profiles()
{
    g_loaded = false;
}

void draw_settings_profiles()
{
    if (!g_loaded) {
        g_loaded = true;
        g_profiles = mgr::load_profiles(store_file());
    }
    if (!g_profiles) { // never write over a file that could not be read
        begin_setting("profile_broken", "Profiller okunamadı", "Dosya bozuk görünüyor. Üzerine yazılmaması için profiller kapatıldı:");
        ui::text2_clipped(u8(store_file().native()), ImGui::GetContentRegionAvail().x);
        if (ui::button("Yeniden dene")) {
            g_loaded = false;
        }
        ui::end_card();
        return;
    }

    draw_new_profile();

    for (size_t i = 0; i < g_profiles->size(); ++i) {
        const mgr::Profile& p = (*g_profiles)[i];
        const auto on = std::count_if(p.mods.begin(), p.mods.end(), [](const mgr::ProfileMod& m) { return m.enabled; });
        const std::string id = "profile_item_" + std::to_string(i);
        ImGui::PushID(id.c_str());
        begin_setting(id.c_str(), p.name.c_str(), (std::to_string(on) + " mod açık").c_str());
        if (mgr::profile_matches(p, g.mods)) {
            ui::pill("Şu anki durum", ui::Tone::Green);
        }
        if (ui::primary_button("Uygula", !g.running)) {
            ask(Confirm::Apply, p.name);
        }
        ImGui::SameLine();
        if (ui::button("Güncelle")) {
            ask(Confirm::Update, p.name);
        }
        ImGui::SameLine();
        if (ui::button("Yeniden adlandır")) {
            ask(Confirm::Rename, p.name);
        }
        ImGui::SameLine();
        if (ui::danger_button("Sil")) {
            ask(Confirm::Delete, p.name);
        }
        ui::end_card();
        ImGui::PopID();
    }

    begin_setting("profile_file", "Dışa ve içe aktar",
        "Profilleri, favorileri ve klasörleri tek bir metin dosyasında taşır. İçe aktarmak var olanları silmez.");
    if (ui::button("Dışa aktar")) {
        export_to_file();
    }
    ImGui::SameLine();
    if (ui::button("İçe aktar")) {
        import_from_file();
    }
    ui::end_card();

    draw_dialog();
}
