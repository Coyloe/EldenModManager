#define IMGUI_DEFINE_MATH_OPERATORS
#include "manager/lang.h"
#include "theme.h"

#include <imgui_internal.h> // current window flags, default font

#include <cmath>

// Text helpers: table headers, secondary text, clipped names, titles, labelled fields.
namespace ui {

// Moves the cursor so an item w wide sits in the middle of the rest of the line (a table column, under its header).
static void center_in_column(float w)
{
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::fmax(0.0f, std::floor((ImGui::GetContentRegionAvail().x - w) * 0.5f)));
}

ImVec2 dialog_padding()
{
    const float u = ImGui::GetFontSize() / 17.0f; // whole pixels: with a fraction ImGui's automatic size makes room for a scroll bar at some heights
    return ImVec2(std::floor(24 * u), std::floor(20 * u));
}

void chevron(ImDrawList* dl, ImVec2 c, float r, float angle, ImU32 color)
{
    const float cs = std::cos(angle) * r, sn = std::sin(angle) * r;
    const auto at = [&](float x, float y) { return ImVec2(c.x + x * cs - y * sn, c.y + x * sn + y * cs); };
    const ImVec2 pts[3] = { at(-0.5f, -1.0f), at(0.5f, 0.0f), at(-0.5f, 1.0f) };
    dl->AddPolyline(pts, 3, color, 0, std::fmax(1.3f, ImGui::GetFontSize() * 0.085f));
}

bool section_header(const char* id, const char* label, bool default_open)
{
    ImGui::PushFont(small_font());
    const float fs = ImGui::GetFontSize(), h = std::floor(fs * 1.7f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(ImMax(1.0f, ImGui::GetContentRegionAvail().x), h));
    const ImGuiID key = ImGui::GetItemID();
    ImGuiStorage* const st = ImGui::GetStateStorage();
    const bool open = (st->GetInt(key, default_open) != 0) != clicked;
    st->SetInt(key, open);
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    const ImU32 c = mix(col::text2, col::text, ease(key + 3, ImGui::IsItemHovered() ? 1.0f : 0.0f, 25.0f, false));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    chevron(dl, ImVec2(p.x + fs * 0.45f, p.y + h * 0.5f), fs * 0.3f, ease(key + 5, open ? 1.0f : 0.0f) * 1.5707963f, c);
    dl->AddText(ImVec2(p.x + fs * 1.3f, p.y + std::floor((h - fs) * 0.5f)), c, label);
    ImGui::PopFont();
    return open;
}

void row_label(const char* text, float column)
{
    const float x = ImGui::GetCursorPosX();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    ImGui::SameLine();
    ImGui::SetCursorPosX(x + column);
}

float label_column(std::initializer_list<const char*> labels)
{
    float w = 0;
    for (const char* l : labels) {
        w = std::fmax(w, ImGui::CalcTextSize(l).x);
    }
    return std::ceil(w + ImGui::GetFontSize());
}

// A framed track with a gem on it; the number stands beside it, so the gem never covers it.
bool slider_int(const char* id, int* v, int lo, int hi, float width)
{
    const float fs = ImGui::GetFontSize();
    ImGui::SetNextItemWidth(width - fs * 3.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, fs * 1.6f); // wide enough that every track has the same inset, whatever its range
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, IM_COL32(0, 0, 0, 0));
    const ImGuiID key = ImGui::GetID(id);
    const bool changed = ImGui::SliderInt(id, v, lo, hi, "");
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    if (!ImGui::TempInputIsActive(key)) {
        const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
        const float room = r1.x - r0.x - 4.0f, my = (r0.y + r1.y) * 0.5f; // ImGui's own geometry: 2px each side, then half a grab
        const float grab = ImMin(room, ImMax(room / (float)(hi - lo + 1), fs * 1.6f));
        const float x0 = r0.x + 2 + grab * 0.5f, x1 = r1.x - 2 - grab * 0.5f;
        const float x = x0 + (x1 - x0) * ImClamp((float)(*v - lo) / (float)(hi - lo), 0.0f, 1.0f);
        const float hot = ease(key + 3, ImGui::IsItemHovered() || ImGui::IsItemActive() ? 1.0f : 0.0f, 22.0f, false);
        const float a = ImGui::GetStyle().Alpha, th = std::fmax(1.0f, std::floor(fs / 17.0f));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddLine(ImVec2(x0, my), ImVec2(x1, my), with_alpha(col::frame, 0.5f * a), th);
        dl->AddLine(ImVec2(x0, my), ImVec2(x, my), with_alpha(col::accent, 0.9f * a), th);
        diamond(dl, ImVec2(x, my), fs * (0.36f + 0.05f * hot), with_alpha(mix(col::accent, col::gold, hot), a));
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%d", *v);
    return changed;
}

void progress_bar(float done)
{
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1 = p0 + ImVec2(ImGui::GetContentRegionAvail().x, std::floor(ImGui::GetFontSize() * 0.6f));
    ImGui::Dummy(p1 - p0);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, col::field);
    gradient_rect(dl, p0, ImVec2(p0.x + (p1.x - p0.x) * ImClamp(done, 0.0f, 1.0f), p1.y), col::accent_hot, col::accent_press, 0);
    dl->AddRect(p0, p1, with_alpha(col::frame, 0.55f));
}

void bullet_text(const char* text)
{
    dot(Tone::Grey);
    ImGui::SameLine();
    ImGui::PushTextWrapPos(ImGui::GetCurrentWindowRead()->DC.TextWrapPos >= 0.0f ? ImGui::GetCurrentWindowRead()->DC.TextWrapPos : 0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
}

bool push_dialog_wrap()
{
    const ImGuiWindow* w = ImGui::GetCurrentWindowRead();
    if (!(w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) || w->DC.TextWrapPos >= 0.0f) {
        return false;
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetDefaultFont()->FontSize * (504.0f / 17.0f));
    return true;
}

void tooltip(const char* text)
{
    if (ImGui::BeginTooltip()) {
        const bool wrap = push_dialog_wrap();
        ImGui::TextUnformatted(text);
        if (wrap) {
            ImGui::PopTextWrapPos();
        }
        ImGui::EndTooltip();
    }
}

void item_tooltip(const char* text)
{
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        tooltip(text);
    }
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
        const bool table = ImGui::GetCurrentTable() != nullptr;
        if (table) {
            ImGui::TablePushBackgroundChannel(); // the wash crosses every column, not only the first
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float mid = (r0.y + r1.y) * 0.5f, half = (r1.y - r0.y) * 0.5f * k;
        dl->AddRectFilledMultiColor(ImVec2(r0.x, mid - half), ImVec2(r0.x + (r1.x - r0.x) * 0.7f, mid + half),
            with_alpha(col::accent, 0.13f * k), 0, 0, with_alpha(col::accent, 0.13f * k));
        dl->AddRectFilled(ImVec2(r0.x, mid - half), ImVec2(r0.x + 2, mid + half), with_alpha(col::accent, k));
        diamond(dl, ImVec2(r0.x + 2, mid), ImGui::GetFontSize() * 0.2f * k, with_alpha(col::accent_hot, k));
        if (table) {
            ImGui::TablePopBackgroundChannel();
        }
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
    const bool wrap = push_dialog_wrap(); // a long sentence must not stretch a dialog into one wide line
    ImGui::TextUnformatted(text);
    if (wrap) {
        ImGui::PopTextWrapPos();
    }
    ImGui::PopStyleColor();
}

std::string cut(const std::string& text, float width)
{
    if (ImGui::CalcTextSize(text.c_str()).x <= width) {
        return text;
    }
    const char* ell = "…";
    const float room = width - ImGui::CalcTextSize(ell).x;
    size_t n = text.size();
    while (n > 0 && ImGui::CalcTextSize(text.c_str(), text.c_str() + n).x > room) {
        do {
            --n;
        } while (n > 0 && (text[n] & 0xC0) == 0x80); // keep UTF-8 sequences whole
    }
    return text.substr(0, n) + ell;
}

// text cut with an ellipsis to width; full text in a tooltip. secondary: grey.
static void clipped(const std::string& text, float width, bool secondary)
{
    const std::string shown = cut(text, width);
    if (secondary) {
        text2(shown.c_str());
    } else {
        ImGui::TextUnformatted(shown.c_str());
    }
    if (shown != text && ImGui::IsItemHovered()) {
        tooltip(text.c_str());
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
    if (wrap_x != 0 || !push_dialog_wrap()) {
        ImGui::PushTextWrapPos(wrap_x); // long mod names wrap instead of running out of the panel
    }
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
