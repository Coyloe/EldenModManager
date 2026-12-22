#include "unroll.h"
#include "theme.h"

#include <imgui_internal.h> // IsWindowAppearing state, ImDrawList command buffers

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

bool anim_on(); // mod_view.cpp

namespace ui {

namespace {

struct Popup {
    double opened = 0, closed = -10;
    int seen = -2;               // last frame it was on screen
    bool open = false;
    int vtx = 0;                 // first vertex of the content: rows fade in, the panel only unrolls
    ImDrawList* shot = nullptr;  // the last open frame, replayed while rolling up
    ImVec2 min, max;
};
std::map<ImGuiID, Popup> g_popups;
std::vector<ImGuiID> g_stack; // menus nest

// The list as it last looked, rolled up to y = edge. Drawn over everything: the real window is already gone.
void replay(const ImDrawList& shot, float edge)
{
    ImDrawList* out = ImGui::GetForegroundDrawList();
    for (const ImDrawCmd& cmd : shot.CmdBuffer) {
        if (cmd.UserCallback || !cmd.ElemCount || cmd.ClipRect.y >= edge) {
            continue;
        }
        out->PushClipRect(ImVec2(cmd.ClipRect.x, cmd.ClipRect.y), ImVec2(cmd.ClipRect.z, std::min(cmd.ClipRect.w, edge)));
        out->PushTextureID(cmd.TextureId);
        for (unsigned done = 0; done < cmd.ElemCount;) {
            const unsigned n = std::min(cmd.ElemCount - done, 30000u);
            out->PrimReserve((int)n, (int)n);
            for (unsigned i = 0; i < n; ++i) {
                const ImDrawVert& v = shot.VtxBuffer[cmd.VtxOffset + shot.IdxBuffer[cmd.IdxOffset + done + i]];
                out->PrimWriteIdx((ImDrawIdx)out->_VtxCurrentIdx);
                out->PrimWriteVtx(v.pos, v.uv, v.col);
            }
            done += n;
        }
        out->PopTextureID();
        out->PopClipRect();
    }
}

bool shown(ImGuiID key)
{
    Popup& p = g_popups[key];
    const int frame = ImGui::GetFrameCount();
    if (!p.open || p.seen < frame - 1 || ImGui::IsWindowAppearing()) {
        p.opened = ImGui::GetTime();
    }
    p.open = true;
    p.seen = frame;
    p.vtx = ImGui::GetWindowDrawList()->VtxBuffer.Size;
    g_stack.push_back(key);
    return true;
}

bool missing(ImGuiID key)
{
    const auto it = g_popups.find(key);
    if (it == g_popups.end()) {
        return false;
    }
    Popup& p = it->second;
    if (p.open) {
        p.open = false;
        if (p.seen >= ImGui::GetFrameCount() - 1) {
            p.closed = ImGui::GetTime();
        }
    }
    const float t = (float)(ImGui::GetTime() - p.closed) / k_unroll_close;
    if (p.shot && anim_on() && t < 1.0f) {
        const float edge = p.min.y + (p.max.y - p.min.y) * unroll_ease(1.0f - t, false);
        replay(*p.shot, edge);
        unroll_edge(p.min.x, p.max.x, edge, 1.0f - t);
    }
    return false;
}

// Inside the popup, after its content: keep a copy for the closing, then fade the rows and clip to the rolled length.
void finish()
{
    Popup& p = g_popups[g_stack.back()];
    g_stack.pop_back();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    p.min = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    p.max = ImVec2(p.min.x + size.x, p.min.y + size.y);
    const int content_end = dl->VtxBuffer.Size;
    frame_window(); // now, so the kept copy and the unrolling carry the frame
    if (p.shot) {
        IM_DELETE(p.shot);
    }
    p.shot = dl->CloneOutput();

    const float t = (float)(ImGui::GetTime() - p.opened);
    if (!anim_on() || t >= k_unroll_open + 0.2f) {
        return;
    }
    const float top = p.min.y + ImGui::GetStyle().WindowPadding.y, row = ImGui::GetTextLineHeightWithSpacing();
    for (int i = p.vtx; i < content_end; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float n = std::clamp(std::floor((v.pos.y - top) / row), 0.0f, 8.0f); // long lists: the tail comes together
        const float a = std::clamp((t - 0.025f * n) / 0.12f, 0.0f, 1.0f);
        const ImU32 alpha = (ImU32)(((v.col >> IM_COL32_A_SHIFT) & 0xFF) * a);
        v.col = (v.col & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
    }
    const float open = std::min(1.0f, t / k_unroll_open);
    if (open < 1.0f) {
        const float edge = p.min.y + (p.max.y - p.min.y) * unroll_ease(open, true);
        for (ImDrawCmd& cmd : dl->CmdBuffer) {
            cmd.ClipRect.w = std::min(cmd.ClipRect.w, edge);
        }
        unroll_edge(p.min.x, p.max.x, edge, 1.0f - open * open);
    }
}

} // namespace

float unroll_ease(float p, bool opening)
{
    p = std::clamp(p, 0.0f, 1.0f);
    const float q = 1.0f - p;
    return opening ? 1.0f - q * q * q * q * q : p * p * p; // both: fast at first, then settling
}

void unroll_edge(float x0, float x1, float y, float alpha)
{
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float mid = (x0 + x1) * 0.5f;
    const ImU32 lit = with_alpha(col::accent, std::clamp(alpha, 0.0f, 1.0f)), end = with_alpha(col::accent, 0.0f);
    dl->AddRectFilledMultiColor(ImVec2(x0, y - 1), ImVec2(mid, y + 1), end, lit, lit, end); // brightest in the middle
    dl->AddRectFilledMultiColor(ImVec2(mid, y - 1), ImVec2(x1, y + 1), lit, end, end, lit);
}

bool begin_combo(const char* label, const char* preview)
{
    const ImGuiID key = ImGui::GetID(label);
    // The stock arrow is a grey box with a solid triangle: a thin arrow in the field instead, and the text stops before it.
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos(), pad = ImGui::GetStyle().FramePadding;
    const float w = ImGui::CalcItemWidth(), h = ImGui::GetFrameHeight(), fs = ImGui::GetFontSize();
    std::string text = preview;
    const float room = w - pad.x * 2 - fs;
    if (ImGui::CalcTextSize(text.c_str()).x > room) {
        while (!text.empty() && ImGui::CalcTextSize((text + "…").c_str()).x > room) {
            do {
                text.pop_back();
            } while (!text.empty() && (text.back() & 0xC0) == 0x80); // UTF-8 letters stay whole
            while (!text.empty() && (unsigned char)text.back() >= 0xC0) {
                text.pop_back();
            }
        }
        text += "…";
    }
    const bool visible = ImGui::IsRectVisible(p, ImVec2(p.x + w, p.y + h));
    const ImU32 arrow = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const bool open = ImGui::BeginCombo(label, text.c_str(), ImGuiComboFlags_NoArrowButton);
    if (visible) {
        chevron(dl, ImVec2(p.x + w - pad.x - fs * 0.3f, p.y + h * 0.5f), fs * 0.3f, 1.5707963f, arrow);
    }
    return open ? shown(key) : missing(key);
}

void end_combo()
{
    finish();
    ImGui::EndCombo();
}

bool begin_popup(const char* id)
{
    const ImGuiID key = ImGui::GetID(id);
    return ImGui::BeginPopup(id) ? shown(key) : missing(key);
}

bool begin_popup_context_item(const char* id)
{
    const ImGuiID key = ImGui::GetID(id);
    return ImGui::BeginPopupContextItem(id) ? shown(key) : missing(key);
}

void end_popup()
{
    finish();
    ImGui::EndPopup();
}

bool begin_menu(const char* label)
{
    const ImGuiID key = ImGui::GetID(label);
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float fs = ImGui::GetFontSize();
    const bool open = ImGui::BeginMenu(label);
    // ImGui ends the row with a solid triangle (its last six vertices): hidden, a thin arrow stands in its place.
    if (dl->VtxBuffer.Size >= 6) {
        ImVec2 c(0, 0);
        for (int i = dl->VtxBuffer.Size - 6; i < dl->VtxBuffer.Size; ++i) {
            c.x += dl->VtxBuffer[i].pos.x / 6, c.y += dl->VtxBuffer[i].pos.y / 6;
            dl->VtxBuffer[i].col &= ~IM_COL32_A_MASK;
        }
        chevron(dl, c, fs * 0.28f, 0, col::text2);
    }
    return open ? shown(key) : missing(key);
}

void end_menu()
{
    finish();
    ImGui::EndMenu();
}

} // namespace ui
