// The mod settings editor: a plain text box over the mod's own .ini / .toml, comments and all.
#include "manager/lang.h"
#include "app_state.h"
#include "theme.h"

#include <imgui.h>
#include <shellapi.h>

namespace {

struct Editor {
    fs::path file;
    std::vector<char> text; // fixed size while open: ImGui edits it in place
    std::string error;
    bool open = false; // show it this frame
} g_editor;

void open_editor(const fs::path& file)
{
    const auto text = mgr::read_config_text(file);
    if (!text) { // UTF-16 or very large: Notepad handles those
        ShellExecuteW(g.hwnd, L"open", L"notepad.exe", (L"\"" + file.native() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        return;
    }
    g_editor.file = file;
    g_editor.text.assign(text->begin(), text->end());
    g_editor.text.resize(text->size() + (64u << 10), '\0'); // room to type
    g_editor.error.clear();
    g_editor.open = true;
}

} // namespace

void draw_config_buttons(const mgr::ModEntry& m)
{
    // Looked up once a second, not every frame: a mod may write its file on the first game start.
    static fs::path last;
    static std::vector<fs::path> files;
    static double checked = 0;
    if (m.path != last || ImGui::GetTime() - checked > 1.0) {
        last = m.path;
        checked = ImGui::GetTime();
        files = mgr::mod_config_files(m);
    }
    for (const auto& file : files) {
        const std::string label = tx("Ayarlar: ", "Settings: ") + u8(file.filename().native());
        ImGui::PushID(u8(file.native()).c_str());
        if (ui::button(label.c_str())) {
            open_editor(file);
        }
        ImGui::PopID();
    }
}

void draw_config_editor()
{
    if (g_editor.open) {
        ImGui::OpenPopup("modconfig");
        g_editor.open = false;
    }
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(screen.x * 0.5f, screen.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(screen.x * 0.7f, screen.y * 0.8f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("modconfig", nullptr, ImGuiWindowFlags_NoTitleBar)) {
        return;
    }
    ui::title(u8(g_editor.file.filename().native()));
    ImGui::PushTextWrapPos(0);
    ui::text2(tx("Modun kendi ayar dosyası. İlk kaydedişte eski hali .bak olarak saklanır; değişiklik oyunu yeniden açınca geçerli olur.",
        "The mod's own settings file. The first save keeps the old one as .bak; changes apply when the game starts again."));
    ImGui::PopTextWrapPos();
    const float footer = ImGui::GetFrameHeightWithSpacing() + (g_editor.error.empty() ? 0.0f : ImGui::CalcTextSize(g_editor.error.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x).y + ImGui::GetStyle().ItemSpacing.y);
    ImGui::InputTextMultiline("##config", g_editor.text.data(), g_editor.text.size(), ImVec2(-FLT_MIN, -footer), ImGuiInputTextFlags_AllowTabInput);
    if (!g_editor.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::col::red));
        ImGui::TextWrapped("%s", g_editor.error.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::AlignTextToFramePadding(); // the note after the buttons sits on their centre line
    if (ui::primary_button(tx("Kaydet", "Save"), !g.running)) {
        g_editor.error = mgr::write_config_text(g_editor.file, g_editor.text.data());
        if (g_editor.error.empty()) {
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ui::button(tx("Vazgeç", "Cancel")) || (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::GetIO().WantTextInput)) { // while typing, Escape only leaves the text
        ImGui::CloseCurrentPopup();
    }
    if (g.running) {
        ImGui::SameLine();
        ui::text2(tx("Oyun açıkken kaydedilemez.", "Cannot save while the game is running."));
    }
    ImGui::EndPopup();
}
