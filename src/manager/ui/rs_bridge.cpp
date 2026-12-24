// What the Rust screens may ask of the window: a small set of drawing calls and the settings. Nothing here decides
// anything; the screens' own logic is in ui_rs\.
#include "manager/lang.h"
#include "app_state.h"
#include "host.h"
#include "rs_bridge.h"
#include "settings.h"
#include "theme.h"

#include <imgui.h>
#include <shellapi.h>

namespace {

void open_path(const fs::path& p) // a folder opens itself, a file opens in its program
{
    if ((INT_PTR)ShellExecuteW(g.hwnd, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32) {
        g.message = tx("Açılamadı: ", "Could not open: ") + u8(p.native()) + tx(" (yolu Dosya Gezgini'nden elle açmayı dene).", " (try opening the path by hand in File Explorer).");
    }
}

} // namespace

extern "C" {

const char* emm_tx(const char* tr, const char* en) { return tx(tr, en); }

void emm_settings_get(EmmSettings* out)
{
    *out = { g.text_size, g.after_launch, g.confirm_delete, ui::animations, g.auto_backup, g.backup_keep, g.detail_width };
}

void emm_settings_set(const EmmSettings* v)
{
    const bool size_changed = g.text_size != v->text_size;
    g.text_size = v->text_size;
    g.after_launch = v->after_launch;
    g.confirm_delete = v->confirm_delete != 0;
    ui::animations = v->animations != 0;
    g.auto_backup = v->auto_backup != 0;
    g.backup_keep = v->backup_keep;
    g.detail_width = v->detail_width;
    if (size_changed) {
        set_text_scale(g.text_size / 100.0f);
    }
    save_settings();
}

void emm_guide_show(void) { guide_show(); }

void emm_begin_setting(const char* id, const char* name, const char* explanation) { begin_setting(id, name, explanation); }
void emm_end_card(void) { ui::end_card(); }
bool emm_segmented(const char* id, int32_t* current, const char* const* labels, int32_t count) { return ui::segmented(id, current, labels, count); }
bool emm_toggle(const char* id, bool on) { return ui::toggle(id, on); }
bool emm_button(const char* label) { return ui::button(label); }
bool emm_wrapped_button(const char* label, bool enabled)
{
    const ImGuiStyle& s = ImGui::GetStyle();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x; // read at the start of a row
    const float w = ImGui::CalcTextSize(label).x + s.FramePadding.x * 2;
    const float last = ImGui::GetItemRectMax().x;
    if (last + s.ItemSpacing.x + w <= right) {
        ImGui::SameLine();
    }
    return ui::button(label, enabled);
}

bool emm_danger_button(const char* label) { return ui::danger_button(label); }
bool emm_button_enabled(const char* label, bool enabled) { return ui::button(label, enabled); }

bool emm_input_text_hint(const char* id, const char* hint, char* buffer, int32_t size)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint(id, hint, buffer, (size_t)size);
    return ImGui::IsItemDeactivatedAfterEdit();
}

void emm_text_disabled(const char* text) { ImGui::TextDisabled("%s", text); }

void emm_text_wrapped(const char* text, bool red)
{
    ImGui::PushStyleColor(ImGuiCol_Text, red ? ui::col::red : ui::col::text2);
    const bool wrap = ui::push_dialog_wrap();
    ImGui::TextWrapped("%s", text);
    if (wrap) {
        ImGui::PopTextWrapPos();
    }
    ImGui::PopStyleColor();
}

void emm_push_id(int32_t id) { ImGui::PushID(id); }
void emm_pop_id(void) { ImGui::PopID(); }
void emm_align_text_to_frame(void) { ImGui::AlignTextToFramePadding(); }

void emm_title(const char* text, float wrap_font_units) { ui::title(text, ImGui::GetFontSize() * wrap_font_units); }
void emm_text(const char* text) { ImGui::TextUnformatted(text); }
void emm_text2(const char* text) { ui::text2(text); }

void emm_same_line(void) { ImGui::SameLine(); }
void emm_dummy(float width, float height) { ImGui::Dummy(ImVec2(width, height)); }
float emm_frame_height(void) { return ImGui::GetFrameHeight(); }
float emm_text_line_height(void) { return ImGui::GetTextLineHeight(); }
float emm_cursor_y(void) { return ImGui::GetCursorPosY(); }
void emm_set_cursor_y(float y) { ImGui::SetCursorPosY(y); }

void emm_open_popup(const char* id) { ImGui::OpenPopup(id); }

// A dialog in the middle of the window, no title bar. The padding is pushed whether or not it opens: emm_modal_end pops it.
bool emm_modal_begin(const char* id)
{
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui::dialog_padding());
    return ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
}

void emm_modal_end(bool opened)
{
    if (opened) {
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

void emm_close_popup(void) { ImGui::CloseCurrentPopup(); }
bool emm_escape_pressed(void) { return ImGui::IsKeyPressed(ImGuiKey_Escape); }

bool emm_folder_ready(int32_t which)
{
    std::error_code ec;
    switch (which) {
    case EMM_FOLDER_SAVE_BACKUPS: return !g.backups_root.empty();
    case EMM_FOLDER_GAME_SAVES: return fs::is_directory(g.save_root, ec);
    case EMM_FOLDER_LOADER_LOG: return g.game_dir && fs::is_regular_file(*g.game_dir / L"mod_loader_log.txt", ec);
    default: return g.game_dir.has_value();
    }
}

void emm_open_folder(int32_t which)
{
    std::error_code ec;
    switch (which) {
    case EMM_FOLDER_GAME: open_path(*g.game_dir); break;
    case EMM_FOLDER_MODS: open_mods_folder(); break;
    case EMM_FOLDER_SAVE_BACKUPS:
        fs::create_directories(g.backups_root, ec);
        open_path(g.backups_root);
        break;
    case EMM_FOLDER_GAME_SAVES: open_path(g.save_root); break;
    case EMM_FOLDER_LOADER_LOG: open_path(*g.game_dir / L"mod_loader_log.txt"); break;
    }
}

} // extern "C"
