// "Ayarlar" > "Profiller": save the switched-on mods under a name, bring them back, and move them between computers.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/coop.h"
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
bool g_to_coop = false; // the apply popup changes the co-op list

fs::path store_file()
{
    return g.library_file.parent_path() / L"profiles.ini";
}

// Writes the new list; the one on screen only changes when that worked.
bool commit(mgr::Profiles next)
{
    if (!mgr::save_profiles(next, store_file())) {
        g.message = tx("Profiller kaydedilemedi.", "Could not save the profiles.");
        return false;
    }
    g_profiles = std::move(next);
    return true;
}

void ask(Confirm what, const std::string& profile)
{
    rescan_mods(); // the popup counts what is on disk now
    g_dialog = {};
    g_to_coop = false;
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
    const COMDLG_FILTERSPEC filter[] = { { tx(L"Profil dosyası (.txt)", L"Profile file (.txt)"), L"*.txt" } };
    dlg->SetFileTypes(1, filter);
    dlg->SetDefaultExtension(L"txt");
    if (save) {
        dlg->SetFileName(tx(L"Elden Ring profilleri.txt", L"Elden Ring profiles.txt"));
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
    const fs::path file = pick_file(true, tx(L"Profilleri dışa aktar", L"Export profiles"));
    if (file.empty()) {
        return;
    }
    g.message = mgr::export_profiles(*g_profiles, g.library, file) ? tx("Profiller, favoriler ve klasörler dışa aktarıldı.", "Profiles, favorites and folders exported.")
                                                                     : tx("Dosya yazılamadı.", "Could not write the file.");
}

void import_from_file()
{
    const fs::path file = pick_file(false, tx(L"Profil dosyasını içe aktar", L"Import profile file"));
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
    g.message = std::to_string(r.added) + tx_n((size_t)r.added, " profil eklendi, favoriler ve klasörler birleştirildi.", " profile added, favorites and folders merged.", " profiles added, favorites and folders merged.");
    if (r.renamed) {
        g.message += tx(" Adı kullanılan ", " ") + std::to_string(r.renamed) + tx_n((size_t)r.renamed, " profil numaralandırıldı.", " profile was renumbered because its name was taken.", " profiles were renumbered because their names were taken.");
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
        out += tx(" ve ", " and ") + std::to_string(names.size() - shown) + tx_n(names.size() - shown, " mod daha", " more mod", " more mods");
    }
    return out;
}

void draw_apply_text(const mgr::Profile& p)
{
    if (mgr::coop_installed(*g.game_dir)) {
        const char* const targets[] = { tx("Modlarım", "My mods"), tx("Co-op") };
        int target = g_to_coop ? 1 : 0;
        if (ui::segmented("profile_target", &target, targets, 2)) {
            g_to_coop = target == 1;
        }
    }
    const mgr::ProfilePlan plan = mgr::plan_profile(p, g_to_coop ? g.coop_mods : g.mods);
    ImGui::TextUnformatted((std::to_string(plan.turn_on.size()) + tx_n(plan.turn_on.size(), " mod açılacak, ", " mod will be turned on, ", " mods will be turned on, ") + std::to_string(plan.turn_off.size()) + tx_n(plan.turn_off.size(), " mod kapatılacak.", " mod will be turned off.", " mods will be turned off.")).c_str());
    if (plan.reorder) {
        ImGui::TextUnformatted(tx("Modların öncelik sırası da profildeki gibi olacak.", "Mod priority will also match the profile."));
    }
    if (!plan.missing.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::orange));
        ImGui::TextUnformatted((tx("Artık kurulu olmadığı için atlanacak: ", "Skipped because no longer installed: ") + name_list(plan.missing)).c_str());
        ImGui::PopStyleColor();
    }
    if (!plan.newer.empty()) {
        ui::text2((tx("Profil kaydedildikten sonra kurulan modlar kapalı olacak: ", "Mods installed after the profile was saved will be off: ") + name_list(plan.newer)).c_str());
    }
    if (g.running) {
        red_text(tx("Oyun açıkken profil uygulanamaz.", "Profiles cannot be applied while the game is running."));
    }
}

// Carries out the confirmed popup. Returns "" or why the popup stays open.
std::string carry_out(size_t i)
{
    mgr::Profiles next = *g_profiles;
    switch (g_dialog.what) {
    case Confirm::Apply: {
        if (mgr::is_game_running()) {
            return tx("Oyun açıkken profil uygulanamaz.", "Profiles cannot be applied while the game is running.");
        }
        const std::string error = mgr::apply_profile(*g.game_dir, next[i], g_to_coop);
        rescan_mods();
        g.message = error.empty() ? quote_open() + next[i].name + tx("\" profili uygulandı.", "\" profile applied.") : error;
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
    return commit(std::move(next)) ? "" : tx("Profiller kaydedilemedi.", "Could not save the profiles.");
}

void draw_dialog()
{
    Dialog& d = g_dialog;
    if (d.open) {
        d.open = false;
        ImGui::OpenPopup("profile_dialog");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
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
        const std::string verb = d.what == Confirm::Apply ? tx("", "Apply ") : d.what == Confirm::Update ? tx("", "Update ") : tx("", "Delete ");
        const std::string quoted = verb + quote_open() + d.profile;
        bool ok = false;
        if (d.what == Confirm::Rename) {
            ui::title(std::string(tx("Profili yeniden adlandır", "Rename profile")), ImGui::GetCursorPosX() + w);
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::SetNextItemWidth(w);
            ok = ImGui::InputTextWithHint("##name", tx("Profil adı", "Profile name"), d.text, sizeof(d.text), ImGuiInputTextFlags_EnterReturnsTrue);
        } else {
            ui::title(quoted + (d.what == Confirm::Apply ? tx("\" profili uygulansın mı?", "\"?")
                                   : d.what == Confirm::Update ? tx("\" profili güncellensin mi?", "\"?")
                                                               : tx("\" profili silinsin mi?", "\"?")),
                ImGui::GetCursorPosX() + w);
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        if (d.what == Confirm::Apply) {
            draw_apply_text(*it);
        } else if (d.what == Confirm::Update) {
            ui::text2(tx("Profilde kayıtlı modlar ve sıraları, şu anki durumla değiştirilir.", "The mods and order saved in the profile are replaced with the current ones."));
        } else if (d.what == Confirm::Delete) {
            ui::text2(tx("Yalnızca profil silinir; modlar olduğu gibi kalır.", "Only the profile is deleted; the mods stay as they are."));
        }
        if (!d.error.empty()) {
            red_text(d.error);
        }
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4));
        switch (d.what) {
        case Confirm::Apply: ok = ui::primary_button(tx("Uygula", "Apply"), !g.running); break;
        case Confirm::Update: ok = ui::primary_button(tx("Güncelle", "Update")); break;
        case Confirm::Rename: ok = ui::primary_button(tx("Kaydet", "Save")) || ok; break;
        case Confirm::Delete: ok = ui::danger_button(tx("Sil", "Delete")); break;
        }
        ImGui::SameLine();
        const bool cancel = ui::button(tx("Vazgeç", "Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape);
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
    begin_setting("profile_new", tx("Şu anki durumu profil olarak kaydet", "Save the current setup as a profile"), tx("Hangi modların açık olduğunu ve öncelik sıralarını bir ad altında saklar.", "Stores which mods are on and their priority order under a name."));
    ImGui::SetNextItemWidth(std::min(ImGui::GetFontSize() * 20, ImGui::GetContentRegionAvail().x));
    const bool entered = ImGui::InputTextWithHint("##profile_name", tx("Profil adı", "Profile name"), name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ui::button(tx("Kaydet", "Save")) || entered) {
        rescan_mods();
        mgr::Profiles next = *g_profiles;
        error = mgr::add_profile(next, name, g.mods);
        if (error.empty() && commit(std::move(next))) {
            g.message = tx("Profil kaydedildi.", "Profile saved.");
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
        begin_setting("profile_broken", tx("Profiller okunamadı", "Could not read the profiles"), tx("Dosya bozuk görünüyor. Üzerine yazılmaması için profiller kapatıldı:", "The file looks damaged. Profiles are turned off so it is not overwritten:"));
        ui::text2_clipped(u8(store_file().native()), ImGui::GetContentRegionAvail().x);
        if (ui::button(tx("Yeniden dene", "Try again"))) {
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
        begin_setting(id.c_str(), p.name.c_str(), (std::to_string(on) + tx_n((size_t)on, " mod açık", " mod on", " mods on")).c_str());
        if (mgr::profile_matches(p, g.mods)) {
            ui::pill(tx("Şu anki durum", "Current setup"), ui::Tone::Green);
        }
        if (ui::button(tx("Uygula", "Apply"), !g.running)) {
            ask(Confirm::Apply, p.name);
        }
        ImGui::SameLine();
        if (ui::button(tx("Güncelle", "Update"))) {
            ask(Confirm::Update, p.name);
        }
        ImGui::SameLine();
        if (ui::button(tx("Yeniden adlandır", "Rename"))) {
            ask(Confirm::Rename, p.name);
        }
        ImGui::SameLine();
        if (ui::danger_button(tx("Sil", "Delete"))) {
            ask(Confirm::Delete, p.name);
        }
        ui::end_card();
        ImGui::PopID();
    }

    begin_setting("profile_file", tx("Dışa ve içe aktar", "Export and import"),
        tx("Profilleri, favorileri ve klasörleri tek bir metin dosyasında taşır. İçe aktarmak var olanları silmez.", "Moves profiles, favorites and folders in a single text file. Importing does not delete what you have."));
    if (ui::button(tx("Dışa aktar", "Export"))) {
        export_to_file();
    }
    ImGui::SameLine();
    if (ui::button(tx("İçe aktar", "Import"))) {
        import_from_file();
    }
    ui::end_card();

    draw_dialog();
}
