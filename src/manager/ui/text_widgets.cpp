#define IMGUI_DEFINE_MATH_OPERATORS
#include "lang.h"
#include "theme.h"

#include <cmath>

// Text helpers: table headers, secondary text, clipped names, titles, labelled fields.
namespace ui {

static ImU32 with_alpha(ImU32 c, float a)
{
    return (c & 0x00FFFFFF) | ((ImU32)(a * 255.0f) << IM_COL32_A_SHIFT);
}

// Moves the cursor so an item w wide sits in the middle of the rest of the line (a table column, under its header).
static void center_in_column(float w)
{
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::fmax(0.0f, std::floor((ImGui::GetContentRegionAvail().x - w) * 0.5f)));
}

void table_headers(unsigned centered)
{
    // Plain labels: ImGui's own header row highlights on hover and click although nothing sorts.
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int i = 0; i < ImGui::TableGetColumnCount(); ++i) {
        ImGui::TableSetColumnIndex(i);
        const char* name = ImGui::TableGetColumnName(i);
        if (centered >> i & 1) {
            center_in_column(ImGui::CalcTextSize(name).x);
        }
        ImGui::TextUnformatted(name);
    }
}

void text2_centered(const char* text)
{
    center_in_column(ImGui::CalcTextSize(text).x);
    text2(text);
}

void row_hover(bool selected)
{
    // The tint eases in and out (~120 ms) instead of snapping; the held row eases a little brighter.
    const float hv = ease(ImGui::GetItemID() + 13, ImGui::IsItemHovered() ? (ImGui::IsItemActive() ? 1.75f : 1.0f) : 0.0f, 25.0f, false);
    if (hv > 0.01f) {
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, with_alpha(col::text, 0.04f * hv));
    }
    // The picked row: a faint gold wash from the left edge, a thin bar and a diamond that grow in together.
    const float k = ease(ImGui::GetItemID() + 11, selected ? 1.0f : 0.0f, 16.0f);
    if (k > 0.01f) {
        const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float mid = (r0.y + r1.y) * 0.5f, half = (r1.y - r0.y) * 0.5f * k;
        dl->AddRectFilledMultiColor(ImVec2(r0.x, mid - half), ImVec2(r0.x + (r1.x - r0.x) * 0.7f, mid + half),
            with_alpha(col::accent, 0.13f * k), 0, 0, with_alpha(col::accent, 0.13f * k));
        dl->AddRectFilled(ImVec2(r0.x, mid - half), ImVec2(r0.x + 2, mid + half), with_alpha(col::accent, k));
        diamond(dl, ImVec2(r0.x + 2, mid), ImGui::GetFontSize() * 0.2f * k, with_alpha(col::accent_hot, k));
    }
}

void field(const char* label, const std::string& value)
{
    ImGui::PushFont(small_font());
    text2(label);
    ImGui::PopFont();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, 2));
}

void text2(const char* text)
{
    // TextDisabled is col::text2, except inside a lit pane, which tints it from its glass.
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

// text cut with an ellipsis to width; full text in a tooltip. secondary: grey.
static void clipped(const std::string& text, float width, bool secondary)
{
    auto draw = [&](const char* s) {
        if (secondary) {
            text2(s);
        } else {
            ImGui::TextUnformatted(s);
        }
    };
    if (ImGui::CalcTextSize(text.c_str()).x <= width) {
        draw(text.c_str());
        return;
    }
    const char* ell = "…";
    const float room = width - ImGui::CalcTextSize(ell).x;
    size_t n = text.size();
    while (n > 0 && ImGui::CalcTextSize(text.c_str(), text.c_str() + n).x > room) {
        do {
            --n;
        } while (n > 0 && (text[n] & 0xC0) == 0x80); // keep UTF-8 sequences whole
    }
    draw((text.substr(0, n) + ell).c_str());
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", text.c_str());
    }
}

void text_clipped(const std::string& text, float width)
{
    clipped(text, width, false);
}

void text2_clipped(const std::string& text, float width)
{
    clipped(text, width, true);
}

void title(const std::string& text, float wrap_x)
{
    ImGui::PushFont(title_font());
    ImGui::PushTextWrapPos(wrap_x); // long mod names wrap instead of running out of the panel
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
}

bool link_field(const char* label, const std::string& value)
{
    ImGui::PushFont(small_font());
    text2(label);
    ImGui::PopFont();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopTextWrapPos();
    const bool hot = ImGui::IsItemHovered();
    const bool clicked = hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (hot) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const ImVec2 r1 = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x, r1.y), r1, with_alpha(col::accent, 0.7f));
        ImGui::SetTooltip(tx("Klasörde göster", "Show in folder"));
    }
    // "Kopyala" says "Kopyalandı" for a moment after a click.
    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetID(label);
    const bool done = ImGui::GetTime() - st->GetFloat(key, -10.0f) < 1.5;
    ImGui::PushFont(small_font());
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetFontSize() * 0.6f, ImGui::GetFontSize() * 0.15f));
    ImGui::PushID(label);
    const bool copy = button(done ? tx("Kopyalandı##copy", "Copied##copy") : tx("Kopyala##copy", "Copy##copy"));
    ImGui::PopID();
    if (copy) {
        ImGui::SetClipboardText(value.c_str());
        st->SetFloat(key, (float)ImGui::GetTime());
    }
    ImGui::PopStyleVar();
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, 2));
    return clicked;
}

} // namespace ui
