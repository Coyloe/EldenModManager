#define IMGUI_DEFINE_MATH_OPERATORS
#include "theme.h"

#include <imgui_internal.h> // FindRenderedTextEnd, ImClamp

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>
#include <windows.h>

namespace ui {


static ImVec4 v4(ImU32 c)
{
    return ImGui::ColorConvertU32ToFloat4(c);
}

static std::vector<const ImGuiWindow*> g_framed; // popups that drew their own frame this frame

static void window_frame(ImGuiWindow* w)
{
    ImDrawList* dl = w->DrawList;
    // Whole pixels: the size often has a fraction, and the clip would cut the right and bottom lines off with it.
    const ImVec2 p1(std::round(w->Pos.x + w->Size.x), std::round(w->Pos.y + w->Size.y));
    dl->PushTextureID(ImGui::GetIO().Fonts->TexID);
    dl->PushClipRect(w->Pos, p1, false);
    frame_box(dl, w->Pos, p1, 1.0f, 0.55f, false);
    dl->PopClipRect();
    dl->PopTextureID();
}

static void frame_popups(ImGuiContext* ctx, ImGuiContextHook*)
{
    for (ImGuiWindow* w : ctx->Windows) {
        if ((w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) && w->Active && !w->Hidden
            && std::find(g_framed.begin(), g_framed.end(), w) == g_framed.end()) {
            window_frame(w);
        }
    }
    g_framed.clear();
}

void frame_window()
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    window_frame(w);
    g_framed.push_back(w);
}

void gradient_rect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 top, ImU32 bottom, float rounding)
{
    // Shades every vertex from top to bottom, alpha included (ImGui's own helper keeps the fill's alpha, so a
    // fading wash would come out solid); the anti-aliased edge keeps its own fade.
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(p0, p1, IM_COL32_WHITE, rounding);
    const ImVec4 a = v4(top), b = v4(bottom);
    const float span = std::fmax(1.0f, p1.y - p0.y);
    for (int i = first; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float t = ImClamp((v.pos.y - p0.y) / span, 0.0f, 1.0f);
        const float edge = (float)((v.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
        v.col = ImGui::ColorConvertFloat4ToU32(ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
            (a.w + (b.w - a.w) * t) * edge));
    }
}

void glow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 color, float strength, float rounding)
{
    if (strength <= 0.01f) {
        return;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const float grow[3] = { 2, 5, 9 };
    const float alpha[3] = { 34, 18, 8 };
    for (int i = 0; i < 3; ++i) {
        const float g = grow[i] * u;
        dl->AddRect(p0 - ImVec2(g, g), p1 + ImVec2(g, g), with_alpha(color, alpha[i] / 255.0f * strength), rounding + g, 0, g * 0.9f);
    }
}

ImU32 tone_color(Tone t)
{
    switch (t) {
    case Tone::Green: return col::green;
    case Tone::Red: return col::red;
    case Tone::Orange: return col::orange;
    case Tone::Info: return col::info;
    case Tone::Grey: return col::text2;
    }
    return col::text2;
}

void apply_theme(float scale)
{
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle(); // a second call (new text size) must not scale already scaled sizes
    ImVec4* c = s.Colors;
    ImGui::StyleColorsDark();
    c[ImGuiCol_WindowBg] = v4(col::window);
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = v4(col::card);
    c[ImGuiCol_Border] = v4(with_alpha(col::frame, 0.55f));
    c[ImGuiCol_Text] = v4(col::text);
    c[ImGuiCol_TextDisabled] = v4(col::text2);
    c[ImGuiCol_Button] = v4(col::control); // stock ImGui buttons; ours draw their own
    c[ImGuiCol_ButtonHovered] = v4(col::control_hot);
    c[ImGuiCol_ButtonActive] = v4(col::control_hot);
    c[ImGuiCol_FrameBg] = v4(col::field);
    c[ImGuiCol_FrameBgHovered] = v4(col::control_hot);
    c[ImGuiCol_FrameBgActive] = v4(col::control_hot);
    c[ImGuiCol_Header] = ImVec4(0, 0, 0, 0); // list rows paint their own selection
    c[ImGuiCol_HeaderHovered] = ImVec4(0, 0, 0, 0); // rows light themselves (row_hover, col::selection): one even tint
    c[ImGuiCol_HeaderActive] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_Separator] = v4(col::control);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = v4(col::control_hot);
    c[ImGuiCol_ScrollbarGrabHovered] = v4(mix(col::control_hot, col::text2, 0.3f));
    c[ImGuiCol_ScrollbarGrabActive] = v4(mix(col::control_hot, col::accent, 0.5f));
    c[ImGuiCol_SliderGrab] = v4(col::accent);
    c[ImGuiCol_SliderGrabActive] = v4(col::gold);
    c[ImGuiCol_TableHeaderBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TableBorderLight] = v4(col::control);
    c[ImGuiCol_TableBorderStrong] = v4(col::control);
    c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.62f);
    c[ImGuiCol_NavCursor] = v4(col::accent);
    c[ImGuiCol_CheckMark] = v4(col::accent);
    c[ImGuiCol_TextSelectedBg] = v4(with_alpha(col::accent, 0.32f));

    // Sharp corners: the game's menus are square, framed in thin lines.
    s.WindowRounding = 0;
    s.ChildRounding = 0;
    s.PopupRounding = 0;
    s.FrameRounding = 0;
    s.ScrollbarRounding = 0;
    s.GrabRounding = 0;
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 1;
    s.FrameBorderSize = 1;
    s.PopupBorderSize = 1;
    s.WindowPadding = ImVec2(24, 20);
    s.FramePadding = ImVec2(14, 8);
    s.ItemSpacing = ImVec2(8, 12);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.CellPadding = ImVec2(12, 10);
    s.ScrollbarSize = 10;
    s.DisabledAlpha = 0.4f;
    s.ScaleAllSizes(scale);

    static const ImGuiContext* hooked = nullptr;
    if (hooked != ImGui::GetCurrentContext()) {
        hooked = ImGui::GetCurrentContext();
        ImGuiContextHook hook;
        hook.Type = ImGuiContextHookType_EndFramePre;
        hook.Callback = frame_popups;
        ImGui::AddContextHook(ImGui::GetCurrentContext(), &hook);
    }
}

static float g_next_width = 0; // set_next_button_width: the next button's width (0: fit the label)

void set_next_button_width(float w)
{
    g_next_width = w;
}

// Buttons. Primary: tarnished gold with dark text, a bright edge and a halo that rises on hover.
// Secondary: dark panel with a thin gold-grey frame that warms to gold on hover. Danger: the same in red.
static bool flat_button(const char* label, bool enabled, bool primary, ImU32 text)
{
    const ImVec2 pad = ImGui::GetStyle().FramePadding;
    const ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    const ImVec2 size(g_next_width > 0 ? g_next_width : ts.x + pad.x * 2, ts.y + pad.y * 2);
    g_next_width = 0;
    const ImVec2 pos0 = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    // InvisibleButton records no text baseline: without this, text on the same line sits higher than the button's label.
    ImGuiWindow* const window = ImGui::GetCurrentWindow();
    window->DC.CurrLineTextBaseOffset = ImMax(window->DC.CurrLineTextBaseOffset, pad.y);
    const bool clicked = ImGui::InvisibleButton(label, size);
    const bool hot = ImGui::IsItemHovered() && enabled;
    const bool held = ImGui::IsItemActive() && enabled;
    ImGui::EndDisabled();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = ease(ImGui::GetItemID() + 3, hot ? 1.0f : 0.0f, 25.0f, false); // hover light, 120 ms
    const float press = ease(ImGui::GetItemID() + 5, held ? 1.0f : 0.0f, 40.0f); // squish, ~80 ms; a disabled button never holds
    // Pressed: the face shrinks about 1px on each side and the label sits 1px lower; layout is untouched.
    const float inset = std::floor(ImGui::GetFontSize() * 0.06f + 0.5f) * press;
    const ImVec2 pos = pos0 + ImVec2(inset, inset);
    const ImVec2 p1 = pos0 + size - ImVec2(inset, inset);
    const float cut = std::floor(ImGui::GetFontSize() * 0.22f);
    const bool danger = !primary && text == col::red;
    if (!enabled) { // unlit whatever its kind: a dim frame, and grey text that can still be read
        const ImU32 tint = primary ? col::accent : danger ? col::red : col::frame;
        chamfer_rect(dl, pos, p1, cut, col::card_top, with_alpha(tint, 0.35f));
        text = danger ? mix(col::text2, col::red, 0.4f) : col::text2;
    } else if (primary) {
        glow(dl, pos, p1, col::accent, (0.25f + 0.75f * h) * (1.0f - 0.5f * press), 0);
        const ImU32 mid = held ? col::accent_press : mix(col::accent, col::accent_hot, 0.3f + 0.7f * h);
        const ImU32 edge = held ? col::accent_press : mix(col::accent_press, col::accent, 0.5f + 0.5f * h);
        const float cx = (pos.x + p1.x) * 0.5f;
        // Cut corners like every other button; two halves, brightest where they meet.
        const ImVec2 left[6] = { ImVec2(pos.x + cut, pos.y), ImVec2(cx, pos.y), ImVec2(cx, p1.y), ImVec2(pos.x + cut, p1.y), ImVec2(pos.x, p1.y - cut), ImVec2(pos.x, pos.y + cut) };
        const ImVec2 right[6] = { ImVec2(cx, pos.y), ImVec2(p1.x - cut, pos.y), ImVec2(p1.x, pos.y + cut), ImVec2(p1.x, p1.y - cut), ImVec2(p1.x - cut, p1.y), ImVec2(cx, p1.y) };
        const ImDrawListFlags flags = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill; // no soft seam in the middle; the frame below smooths the outside
        const int first = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(left, 6, mid);
        dl->AddConvexPolyFilled(right, 6, mid);
        for (int i = first; i < dl->VtxBuffer.Size; ++i) {
            ImDrawVert& v = dl->VtxBuffer[i];
            v.col = mix(mid, edge, ImClamp(std::fabs(v.pos.x - cx) / ImMax(1.0f, cx - pos.x), 0.0f, 1.0f));
        }
        dl->Flags = flags;
        if (animations) { // a slow glint crosses the face every five seconds, and again on hover
            const float cyc = std::fmod((float)ImGui::GetTime() + (float)(ImGui::GetItemID() & 7) * 0.7f, 5.0f);
            const float ph = hot ? std::fmod((float)ImGui::GetTime() * 1.6f, 1.6f) : cyc / 1.1f;
            if (ph >= 0.0f && ph <= 1.0f) {
                const float bw = (p1.x - pos.x) * 0.22f, sl = (p1.y - pos.y) * 0.6f;
                const float x0 = pos.x - bw * 2 + ((p1.x - pos.x) + bw * 4) * ph;
                const float fall = std::sin(ph * 3.14159f);
                dl->PushClipRect(ImVec2(pos.x + cut, pos.y), ImVec2(p1.x - cut, p1.y), true); // off the cut corners
                const ImVec2 quad[4] = { ImVec2(x0 + sl, pos.y), ImVec2(x0 + sl + bw, pos.y), ImVec2(x0 + bw, p1.y), ImVec2(x0, p1.y) };
                dl->AddConvexPolyFilled(quad, 4,
                    with_alpha(IM_COL32(255, 244, 210, 255), 0.30f * fall));
                dl->PopClipRect();
            }
        }
        dl->AddLine(ImVec2(pos.x + cut, pos.y + 0.5f), ImVec2(p1.x - cut, pos.y + 0.5f), with_alpha(col::gold, 0.55f)); // bright top edge
        chamfer_rect(dl, pos, p1, cut, 0, with_alpha(col::gold, 0.65f));
        text = col::accent_ink;
    } else if (danger) {
        chamfer_rect(dl, pos, p1, cut, with_alpha(col::red, held ? 0.24f : 0.08f + 0.12f * h), with_alpha(col::red, 0.40f + 0.35f * h));
    } else {
        const ImU32 fill = held ? col::control_press : mix(col::card_top, col::control_hot, h);
        chamfer_rect(dl, pos, p1, cut, fill, with_alpha(mix(col::frame, col::accent, h), 0.70f + 0.30f * h));
        text = mix(col::text, col::gold, h);
        if (h > 0.01f) { // a gold line grows out from the middle of the bottom edge
            const float mid = (pos.x + p1.x) * 0.5f, hw = (p1.x - pos.x) * 0.5f * h;
            dl->AddRectFilled(ImVec2(mid - hw, p1.y - 1.5f), ImVec2(mid + hw, p1.y), with_alpha(col::accent, 0.9f));
        }
    }
    // Click: a soft ring spreads from where the pointer pressed, inside the face, and fades (420 ms).
    ImGuiStorage* store = ImGui::GetStateStorage();
    const ImGuiID rid = ImGui::GetItemID();
    if (clicked && enabled) {
        const ImVec2 mp = ImGui::GetMousePos();
        store->SetFloat(rid + 60, (float)ImGui::GetTime());
        store->SetFloat(rid + 61, std::clamp(mp.x - pos0.x, 0.0f, size.x));
        store->SetFloat(rid + 62, std::clamp(mp.y - pos0.y, 0.0f, size.y));
    }
    const float rage = (float)ImGui::GetTime() - store->GetFloat(rid + 60, -10.0f);
    if (animations && rage >= 0.0f && rage < 0.42f) {
        const float e = rage / 0.42f, out = 1.0f - std::pow(1.0f - e, 3.0f), fade = (1.0f - e) * (1.0f - e);
        const ImVec2 c(pos0.x + store->GetFloat(rid + 61, 0), pos0.y + store->GetFloat(rid + 62, 0));
        const ImU32 tint = primary ? IM_COL32(255, 246, 215, 255) : col::accent_hot;
        dl->PushClipRect(pos, p1, true);
        dl->AddCircleFilled(c, size.x * 0.6f * out + 4, with_alpha(tint, (primary ? 0.22f : 0.16f) * fade), 32);
        dl->AddCircle(c, size.x * 0.6f * out + 4, with_alpha(tint, 0.55f * fade), 32, 1.5f);
        dl->PopClipRect();
    }
    const ImVec2 tp(std::floor(pos0.x + (size.x - ts.x) * 0.5f), pos0.y + pad.y + std::floor(press + 0.5f));
    dl->AddText(tp, text, label, ImGui::FindRenderedTextEnd(label));
    return clicked && enabled;
}

static bool enter_pressed()
{
    return ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
}

bool primary_button(const char* label, bool enabled)
{
    const bool clicked = flat_button(label, enabled, true, col::text);
    // Only in the dialog on top, and not with the key press that opened it.
    const ImGuiWindow* dialog = ImGui::GetCurrentWindow()->RootWindow;
    const bool on_top = (dialog->Flags & ImGuiWindowFlags_Modal) && !GImGui->OpenPopupStack.empty() && GImGui->OpenPopupStack.back().Window == dialog
        && !dialog->Appearing;
    return clicked || (enabled && on_top && enter_pressed() && !ImGui::GetIO().WantTextInput);
}

static bool list_has_keys(bool typing)
{
    const ImGuiIO& io = ImGui::GetIO();
    return (typing || !io.WantTextInput) && !io.KeyCtrl && !io.KeyAlt && !ImGui::IsAnyMouseDown()
        && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

int list_key(int current, int n, bool typing)
{
    if (n <= 0 || !list_has_keys(typing)) {
        return -1;
    }
    int to = -1;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
        to = current + 1;
    } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
        to = current < 0 ? n - 1 : current - 1;
    } else if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) {
        to = current + 8;
    } else if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) {
        to = current - 8;
    } else if (!typing && ImGui::IsKeyPressed(ImGuiKey_Home)) {
        to = 0;
    } else if (!typing && ImGui::IsKeyPressed(ImGuiKey_End)) {
        to = n - 1;
    } else {
        return -1;
    }
    return std::clamp(to, 0, n - 1);
}

bool list_enter()
{
    return list_has_keys(false) && enter_pressed();
}

bool button(const char* label, bool enabled)
{
    return flat_button(label, enabled, false, col::text);
}

bool danger_button(const char* label, bool enabled)
{
    return flat_button(label, enabled, false, col::red);
}

bool cancel_button(const char* label)
{
    const bool clicked = button(label);
    return clicked || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
}

bool arrow_button(const char* id, bool up, bool enabled)
{
    set_next_button_width(ImGui::GetFrameHeight());
    const bool clicked = button(id, enabled);
    const ImVec2 c = (ImGui::GetItemRectMin() + ImGui::GetItemRectMax()) * 0.5f;
    chevron(ImGui::GetWindowDrawList(), c, ImGui::GetFontSize() * 0.28f, up ? -1.5707963f : 1.5707963f, with_alpha(enabled ? col::text : col::text2, enabled ? 1.0f : 0.5f));
    return clicked;
}

// The app's own switch and Windows "Show animations" (Settings > Accessibility > Visual effects), read once per frame.
static bool animations_on()
{
    static int frame = -1;
    static BOOL on = TRUE;
    if (frame != ImGui::GetFrameCount()) {
        frame = ImGui::GetFrameCount();
        if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) {
            on = TRUE;
        }
    }
    return animations && on != FALSE;
}

// Eases a stored value toward target; ~180 ms to settle. Movement (moves = true) snaps when animations are off;
// colour-only easing keeps running, since it moves nothing.
float ease(ImGuiID key, float target, float rate, bool moves)
{
    ImGuiStorage* st = ImGui::GetStateStorage();
    if (moves && !animations_on()) {
        st->SetFloat(key, target);
        return target;
    }
    float t = st->GetFloat(key, target);
    t += (target - t) * (1.0f - std::exp(-ImGui::GetIO().DeltaTime * rate)); // same pace at any refresh rate
    if (std::fabs(target - t) < 0.002f) {
        t = target;
    }
    st->SetFloat(key, t);
    return t;
}

static double g_reveal_t0 = -100.0;

void reveal_restart()
{
    g_reveal_t0 = ImGui::GetTime();
}

float reveal(int index)
{
    if (!animations_on()) {
        return 1.0f;
    }
    const float u = std::clamp(((float)(ImGui::GetTime() - g_reveal_t0) - 0.12f - (index > 14 ? 14 : index) * 0.045f) / 0.35f, 0.0f, 1.0f);
    return 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
}

// A damped spring toward target (stiffness k, damping c), stepped in small slices so it behaves the same at any
// refresh rate. State lives in the window's storage under key and key + 1; returns the position, the speed in *vel.
float spring(ImGuiID key, float target, float k, float c, float* vel)
{
    ImGuiStorage* st = ImGui::GetStateStorage();
    float x = st->GetFloat(key, target), v = st->GetFloat(key + 1, 0.0f);
    if (!animations_on()) {
        x = target, v = 0.0f;
    } else {
        const float dt = std::fmin(ImGui::GetIO().DeltaTime, 0.05f);
        const int steps = (int)std::ceil(dt / 0.004f) < 1 ? 1 : (int)std::ceil(dt / 0.004f);
        const float h = dt / steps;
        for (int i = 0; i < steps; ++i) {
            v += (k * (target - x) - c * v) * h;
            x += v * h;
        }
        if (std::fabs(target - x) < 0.0006f && std::fabs(v) < 0.01f) {
            x = target, v = 0.0f;
        }
    }
    st->SetFloat(key, x);
    st->SetFloat(key + 1, v);
    if (vel) {
        *vel = v;
    }
    return x;
}

// Slot with pointed ends (a long hexagon: the cut is half the height), grown by g on every side.
static void slot_points(ImVec2 p0, ImVec2 p1, float g, ImVec2 out[6])
{
    const float mid = (p0.y + p1.y) * 0.5f, cut = (p1.y - p0.y) * 0.5f + g;
    out[0] = ImVec2(p0.x - g + cut, p0.y - g);
    out[1] = ImVec2(p1.x + g - cut, p0.y - g);
    out[2] = ImVec2(p1.x + g, mid);
    out[3] = ImVec2(p1.x + g - cut, p1.y + g);
    out[4] = ImVec2(p0.x - g + cut, p1.y + g);
    out[5] = ImVec2(p0.x - g, mid);
}

// The lit bar under the open tab, shared by every tab row. Its two ends are springs of different stiffness: the end
// it travels toward runs ahead, the other trails, so it stretches while it crosses and draws back in when it lands.
// A little light pours up from it. No flashes: brightness never changes with speed.
void stretch_bar(ImGuiID id, float x0t, float x1t, float y)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGuiStorage* st = ImGui::GetStateStorage();
    const float c = (x0t + x1t) * 0.5f, oldc = st->GetFloat(id + 26, c);
    if (std::fabs(c - oldc) > 0.5f) {
        st->SetFloat(id + 24, c > oldc ? 1.0f : -1.0f);
        st->SetFloat(id + 26, c);
    }
    const float dir = st->GetFloat(id + 24, 1.0f);
    const float x0 = spring(id + 20, x0t, dir > 0 ? 150.0f : 440.0f, dir > 0 ? 17.0f : 30.0f);
    const float x1 = spring(id + 22, x1t, dir > 0 ? 440.0f : 150.0f, dir > 0 ? 30.0f : 17.0f);
    const float b0 = x0 - 2 * u, b1 = std::fmax(x1 + 2 * u, b0 + 8 * u), mid = (b0 + b1) * 0.5f;
    const ImU32 lamp = with_alpha(col::accent, 0.12f);
    dl->AddRectFilledMultiColor(ImVec2(b0 - 14 * u, y - 30 * u), ImVec2(mid, y), 0, 0, lamp, 0);
    dl->AddRectFilledMultiColor(ImVec2(mid, y - 30 * u), ImVec2(b1 + 14 * u, y), 0, 0, 0, lamp);
    const float tp = std::fmin(14 * u, (b1 - b0) * 0.3f), y0 = y - 0.5f, y1 = y + 1.5f * std::fmax(1.0f, u);
    dl->AddRectFilledMultiColor(ImVec2(b0, y0), ImVec2(b0 + tp, y1), 0, col::accent, col::accent, 0);
    dl->AddRectFilled(ImVec2(b0 + tp, y0), ImVec2(b1 - tp, y1), col::accent);
    dl->AddRectFilledMultiColor(ImVec2(b1 - tp, y0), ImVec2(b1, y1), col::accent, 0, 0, col::accent);
    gradient_rect(dl, ImVec2(b0 + tp * 0.5f, y1), ImVec2(b1 - tp * 0.5f, y1 + 7 * u), with_alpha(col::accent, 0.14f), with_alpha(col::accent, 0.0f), 0);
}

// Cards answer the cursor without a click: while it is over one, its frame warms, a soft gold light follows the
// cursor inside it, and the stretch of edge nearest the cursor glows.
static void cursor_light(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float k)
{
    if (k < 0.01f) {
        return;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const ImVec2 m = ImGui::GetIO().MousePos;
    // One smooth radial falloff (a fan shaded from the middle out), no rings, no edge lines.
    const int n = 48;
    const float r = 260 * u;
    const ImU32 c0 = with_alpha(col::accent, 0.055f * k), c1 = with_alpha(col::accent, 0.0f);
    const ImVec2 uv = ImGui::GetDrawListSharedData()->TexUvWhitePixel;
    dl->PushClipRect(p0, p1, true);
    dl->PrimReserve(n * 3, n + 1);
    const ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(m, uv, c0);
    for (int i = 0; i < n; ++i) {
        const float a = i * 6.2831853f / n;
        dl->PrimWriteVtx(ImVec2(m.x + std::cos(a) * r, m.y + std::sin(a) * r), uv, c1);
    }
    for (int i = 0; i < n; ++i) {
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i));
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (i + 1) % n));
    }
    dl->PopClipRect();
}

// The switch: an engraved slot with pointed ends and a cut gem that rides in it on a spring. The gem turns a quarter
// as it travels (diamond, square, diamond) and its facets catch the light as they go; behind it the slot fills with
// molten gold, which a flash runs along each time it is lit. Off, the gem is dull bone and the slot is empty.
bool toggle(const char* id, bool on, bool enabled)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const float fh = ImGui::GetFrameHeight();
    const float h = fh * 0.82f, w = fh * 1.55f; // the hit area keeps the row height; the slot is slimmer
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hot = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    const bool seen = ImGui::IsItemVisible();
    ImGui::EndDisabled();
    const ImGuiID key = ImGui::GetItemID();
    ImGuiStorage* st = ImGui::GetStateStorage();
    float speed = 0.0f;
    const float x = spring(key + 40, on ? 1.0f : 0.0f, 480.0f, 29.0f, &speed); // travel and turn, a small overshoot
    const float t = ease(key, on ? 1.0f : 0.0f, 14.0f);                         // colour and light follow
    const float hl = ease(key + 3, hot && enabled ? 1.0f : 0.0f, 22.0f, false);
    const float pr = ease(key + 4, held && enabled ? 1.0f : 0.0f, 30.0f, false);
    if (clicked && enabled) {
        st->SetFloat(key + 50, (float)ImGui::GetTime());
        st->SetFloat(key + 51, on ? 0.0f : 1.0f); // 1: it was just lit
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float a = (enabled ? 1.0f : 0.4f) * ImGui::GetStyle().Alpha; // a faded row fades its switch too
    const float sh = fh * 0.56f; // slot height
    const ImVec2 s0(pos.x, pos.y + (h - sh) * 0.5f), s1(s0.x + w, s0.y + sh);
    ImVec2 pts[6];

    // The light, ring and sparks reach past the switch: a table column (narrower than the switch) must not cut them.
    // Sideways only; up and down they still stop where the list or panel stops.
    const ImVec2 clip0 = dl->GetClipRectMin(), clip1 = dl->GetClipRectMax();
    const float reach = seen ? fh * 2.0f : 0.0f;
    dl->PushClipRect(ImVec2(clip0.x - reach, clip0.y), ImVec2(clip1.x + reach, clip1.y), false);

    // Light around the slot while it is lit.
    const float gl = (0.35f + 0.55f * hl) * t * a;
    if (gl > 0.01f) {
        const float grow[3] = { 2, 5, 9 }, alpha[3] = { 34, 18, 8 };
        for (int i = 0; i < 3; ++i) {
            slot_points(s0, s1, grow[i] * u, pts);
            dl->AddPolyline(pts, 6, with_alpha(col::accent, alpha[i] / 255.0f * gl), ImDrawFlags_Closed, grow[i] * u * 0.9f);
        }
    }

    // The well: dark, a little darker along its upper edge.
    slot_points(s0, s1, 0, pts);
    dl->AddConvexPolyFilled(pts, 6, with_alpha(mix(IM_COL32(0x06, 0x06, 0x05, 255), col::control, hl * 0.5f), a));
    dl->AddRectFilledMultiColor(ImVec2(s0.x + sh * 0.5f, s0.y + 1), ImVec2(s1.x - sh * 0.5f, s0.y + sh * 0.38f),
        with_alpha(IM_COL32(0, 0, 0, 255), 0.55f * a), with_alpha(IM_COL32(0, 0, 0, 255), 0.55f * a), 0, 0);

    // Geometry of the gem.
    const float travel0 = s0.x + sh * 0.5f * 1.12f, travel1 = s1.x - sh * 0.5f * 1.12f;
    const float kx = std::clamp(x, -0.1f, 1.1f);
    const float cx = travel0 + (travel1 - travel0) * kx;
    const float cy = (s0.y + s1.y) * 0.5f;

    // Molten gold from the left end up to the gem.
    if (cx > s0.x + 2.0f) {
        ImVec2 in[6];
        slot_points(s0 + ImVec2(1.5f, 1.5f), s1 - ImVec2(1.5f, 1.5f), 0, in);
        dl->PushClipRect(s0, ImVec2(cx, s1.y), true);
        dl->AddConvexPolyFilled(in, 6, with_alpha(mix(col::accent_press, col::accent, 0.55f + 0.45f * t), a));
        dl->PushClipRect(ImVec2(s0.x + sh * 0.5f, s0.y), ImVec2(s1.x - sh * 0.5f, s1.y), true); // light stays off the pointed ends
        dl->AddRectFilledMultiColor(ImVec2(s0.x, s0.y + 1.5f), ImVec2(s1.x, cy), with_alpha(IM_COL32(0xFF, 0xF1, 0xC8, 255), 0.0f),
            with_alpha(IM_COL32(0xFF, 0xF1, 0xC8, 255), 0.0f), with_alpha(IM_COL32(0xFF, 0xF1, 0xC8, 255), 0.30f * a),
            with_alpha(IM_COL32(0xFF, 0xF1, 0xC8, 255), 0.30f * a)); // light pools toward the middle line
        // A slow shimmer drifting through the gold while it is on.
        if (animations_on() && t > 0.5f) {
            const float run = s1.x - s0.x + sh * 2.0f;
            const float sx = s0.x - sh + std::fmod((float)ImGui::GetTime() * 0.5f, 1.0f) * run;
            dl->AddRectFilledMultiColor(ImVec2(sx - sh * 0.9f, s0.y), ImVec2(sx, s1.y), 0, with_alpha(IM_COL32(255, 244, 205, 255), 0.22f * a),
                with_alpha(IM_COL32(255, 244, 205, 255), 0.22f * a), 0);
            dl->AddRectFilledMultiColor(ImVec2(sx, s0.y), ImVec2(sx + sh * 0.9f, s1.y), with_alpha(IM_COL32(255, 244, 205, 255), 0.22f * a), 0, 0,
                with_alpha(IM_COL32(255, 244, 205, 255), 0.22f * a));
        }
        // The flash that runs along the slot when it is lit.
        const float age0 = (float)ImGui::GetTime() - st->GetFloat(key + 50, -10.0f);
        if (animations_on() && age0 >= 0.0f && age0 < 0.4f && st->GetFloat(key + 51, 0.0f) > 0.5f) {
            const float e = 1.0f - std::pow(1.0f - age0 / 0.4f, 3.0f);
            const float fx = s0.x + (cx - s0.x + sh) * e - sh * 0.5f;
            const float fa = (1.0f - age0 / 0.4f) * 0.75f * a;
            dl->AddRectFilledMultiColor(ImVec2(fx - sh * 1.4f, s0.y), ImVec2(fx, s1.y), 0, with_alpha(IM_COL32(255, 248, 220, 255), fa),
                with_alpha(IM_COL32(255, 248, 220, 255), fa), 0);
        }
        dl->PopClipRect();
        dl->PopClipRect();
    }

    // Slot edge: a hairline, with a second, fainter one inside (the way the panels are cut).
    slot_points(s0, s1, 0, pts);
    dl->AddPolyline(pts, 6, with_alpha(mix(col::frame, col::gold, std::fmax(t * 0.85f, hl * 0.7f)), (0.80f - 0.1f * t) * a), ImDrawFlags_Closed, std::fmax(1.0f, std::floor(u)));
    slot_points(s0 + ImVec2(2.5f, 2.5f), s1 - ImVec2(2.5f, 2.5f), 0, pts);
    dl->AddPolyline(pts, 6, with_alpha(col::frame, 0.14f * (1.0f - t) * a), ImDrawFlags_Closed, 1.0f);

    // The gem: a square turned a quarter over its travel; each facet is lit by its direction to a light at upper left.
    const float R = sh * 0.5f * 1.22f * (1.0f + 0.10f * hl) * (1.0f - 0.07f * pr);
    const float sx = 1.0f + std::fmin(std::fabs(speed) * 0.05f, 0.30f); // stretches along its path while it moves
    const float turn = x * 1.5707963f;
    ImVec2 v[4];
    for (int i = 0; i < 4; ++i) {
        const float ang = turn + (i - 1) * 1.5707963f;
        v[i] = ImVec2(cx + std::cos(ang) * R * sx, cy + std::sin(ang) * R);
    }
    const ImVec2 drop(0.0f, 2.0f * u);
    dl->AddQuadFilled(v[0] + drop, v[1] + drop, v[2] + drop, v[3] + drop, with_alpha(IM_COL32(0, 0, 0, 255), 0.45f * a));
    const ImU32 off_lo = IM_COL32(0x33, 0x30, 0x27, 255), off_hi = IM_COL32(0xA2, 0x9B, 0x84, 255);
    const ImU32 on_lo = IM_COL32(0x86, 0x6A, 0x2C, 255), on_hi = IM_COL32(0xFF, 0xEF, 0xC0, 255);
    for (int i = 0; i < 4; ++i) {
        const float face = turn + (i - 1) * 1.5707963f + 0.7853982f; // direction of this facet's middle
        const float b = 0.5f + 0.5f * std::cos(face + 2.3561945f);   // 1 when it faces the light
        const ImU32 c = mix(mix(off_lo, off_hi, b), mix(on_lo, on_hi, b), t);
        dl->AddTriangleFilled(ImVec2(cx, cy), v[i], v[(i + 1) % 4], with_alpha(c, a));
    }
    dl->AddQuad(v[0], v[1], v[2], v[3], with_alpha(mix(IM_COL32(0x15, 0x13, 0x0F, 255), col::gold, 0.25f + 0.55f * t), 0.9f * a), 1.0f);
    if (t > 0.02f) { // the core ignites
        diamond(dl, ImVec2(cx, cy), R * 0.24f * t, with_alpha(IM_COL32(0xFF, 0xFA, 0xE6, 255), 0.95f * t * a));
    }

    // Click: a ring spreads from the gem; lighting it also throws a few sparks.
    const float age = (float)ImGui::GetTime() - st->GetFloat(key + 50, -10.0f);
    if (animations_on() && age >= 0.0f && age < 0.55f) {
        const float e = age / 0.55f, out = 1.0f - std::pow(1.0f - e, 3.0f), fade = (1.0f - e) * (1.0f - e);
        const float rr = R * (1.0f + 0.9f * out);
        dl->AddQuad(ImVec2(cx, cy - rr), ImVec2(cx + rr, cy), ImVec2(cx, cy + rr), ImVec2(cx - rr, cy), with_alpha(col::accent_hot, 0.6f * fade * a), 1.4f);
        if (st->GetFloat(key + 51, 0.0f) > 0.5f) {
            for (int i = 0; i < 7; ++i) {
                const float dir = -1.5707963f + (i - 3) * 0.42f + 0.11f * std::sin(i * 12.9898f);
                const float dist = R * (0.9f + (1.6f + 0.5f * std::fabs(std::sin(i * 4.1f))) * out);
                diamond(dl, ImVec2(cx + std::cos(dir) * dist, cy + std::sin(dir) * dist), (1.5f + 0.5f * (i % 3)) * u * (1.0f - e * 0.7f),
                    with_alpha(col::accent_hot, 0.9f * fade * a));
            }
        }
    }
    dl->PopClipRect();
    return clicked && enabled;
}

// Moves the cursor so an item w wide sits in the middle of the rest of the line (a table column, under its header).
static void center_in_column(float w)
{
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::fmax(0.0f, std::floor((ImGui::GetContentRegionAvail().x - w) * 0.5f)));
}

float pill_width(const char* text)
{
    ImFont* f = small_font();
    return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, text).x + f->FontSize * 1.2f;
}

void pill(const char* text, Tone tone, bool centered)
{
    ImGui::PushFont(small_font());
    const ImU32 c = tone_color(tone);
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const ImVec2 pad(ts.y * 0.6f, ts.y * 0.2f);
    const ImVec2 size = ts + pad * 2;
    if (centered) {
        center_in_column(size.x);
    }
    // Centre the capsule on the current line height.
    const float line = ImGui::GetFrameHeight();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 at(pos.x, std::floor(pos.y + (line - size.y) * 0.5f));
    ImGuiWindow* const window = ImGui::GetCurrentWindow(); // text on the same line sits level with the tag, as with buttons
    window->DC.CurrLineTextBaseOffset = ImMax(window->DC.CurrLineTextBaseOffset, ImGui::GetStyle().FramePadding.y);
    ImGui::Dummy(ImVec2(size.x, line));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float fade = ImGui::GetStyle().Alpha; // a faded row fades its tags too
    chamfer_rect(dl, at, at + size, size.y * 0.28f, with_alpha(c, 0.10f * fade), with_alpha(c, 0.45f * fade)); // cut-corner tag
    // Centred on the capital letters as drawn, not on the line box: this serif sits high in its line.
    ImFont* f = ImGui::GetFont();
    const ImFontGlyph* cap = f->FindGlyph('H');
    const float ink_mid = cap ? (cap->Y0 + cap->Y1) * 0.5f * (ImGui::GetFontSize() / f->FontSize) : ts.y * 0.5f;
    dl->AddText(ImVec2(at.x + pad.x, std::floor(at.y + size.y * 0.5f - ink_mid + 0.5f)), with_alpha(c, fade), text);
    ImGui::PopFont();
}

void dot(Tone tone)
{
    const float d = ImGui::GetTextLineHeight() * 0.42f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(d, ImGui::GetTextLineHeight()));
    // A small cut gem: diamond, not circle.
    const ImVec2 c(pos.x + d * 0.5f, pos.y + ImGui::GetTextLineHeight() * 0.5f);
    const float r = d * 0.62f;
    ImGui::GetWindowDrawList()->AddQuadFilled(c + ImVec2(0, -r), c + ImVec2(r, 0), c + ImVec2(0, r), c + ImVec2(-r, 0), tone_color(tone));
}

// Count capsule drawn after a tab label; returns its width (0 when there is nothing to show).
static float badge_width(int n, char* buf, size_t len)
{
    if (n <= 0) {
        return 0;
    }
    snprintf(buf, len, "%d", n);
    ImFont* f = small_font();
    const float ts = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, buf).x;
    return std::fmax(ts + f->FontSize * 0.8f, f->FontSize * 1.35f);
}

static float tab_bar() { return std::fmax(2.0f, std::floor(ImGui::GetFontSize() * 0.18f)); }

float segmented_height() { return ImGui::GetFrameHeight() * 1.2f; }

float beside_tabs_y()
{
    return std::floor((segmented_height() - tab_bar() - ImGui::GetFontSize()) * 0.5f) - ImGui::GetStyle().FramePadding.y;
}

bool segmented(const char* id, int* current, const char* const* labels, int count, const int* badges)
{
    ImGui::PushID(id);
    const ImGuiStyle& s = ImGui::GetStyle();
    const float gap = s.ItemInnerSpacing.x;
    char buf[16];
    float seg_w = 0;
    for (int i = 0; i < count; ++i) {
        const float bw = badges ? badge_width(badges[i], buf, sizeof(buf)) : 0;
        seg_w = std::fmax(seg_w, ImGui::CalcTextSize(labels[i]).x + (bw > 0 ? gap + bw : 0) + s.FramePadding.x * 2.4f);
    }
    const float h = segmented_height();
    const float bar = tab_bar();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float total = seg_w * count;
    dl->AddLine(ImVec2(pos.x, pos.y + h - 0.5f), ImVec2(pos.x + total, pos.y + h - 0.5f), col::control); // the tab rail

    // The amber underline sits exactly under the picked label's word and slides (and stretches) to a new tab;
    // its position, in tabs, lives in ImGui's storage.
    auto word = [&](int i, float* x0, float* w) {
        const float bw = badges ? badge_width(badges[i], buf, sizeof(buf)) : 0;
        const float tw = ImGui::CalcTextSize(labels[i]).x;
        *x0 = pos.x + seg_w * i + std::floor((seg_w - tw - (bw > 0 ? gap + bw : 0)) * 0.5f);
        *w = tw;
    };
    float ax, aw;
    word(*current, &ax, &aw);
    stretch_bar(ImGui::GetID("bar"), ax, ax + aw, pos.y + h - bar * 0.5f);

    bool changed = false;
    ImFont* sf = small_font();
    for (int i = 0; i < count; ++i) {
        const ImVec2 p(pos.x + seg_w * i, pos.y);
        ImGui::SetCursorScreenPos(p);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("seg", ImVec2(seg_w, h)) && *current != i) {
            *current = i;
            changed = true;
        }
        const bool hot = ImGui::IsItemHovered();
        ImGui::PopID();
        const ImGuiID tid = ImGui::GetID("lit") + (ImGuiID)(i * 7 + 1);
        const float lit = ease(tid, i == *current ? 1.0f : 0.0f, 22.0f, false); // text colour crossfade, ~130 ms
        const float hv = ease(tid + 3, hot ? 0.6f : 0.0f, 25.0f, false);
        const float closeness = lit;
        const float bw = badges ? badge_width(badges[i], buf, sizeof(buf)) : 0;
        const ImVec2 ts = ImGui::CalcTextSize(labels[i]);
        const float content = ts.x + (bw > 0 ? gap + bw : 0);
        const ImVec2 tp(std::floor(p.x + (seg_w - content) * 0.5f), std::floor(p.y + (h - bar - ts.y) * 0.5f));
        dl->AddText(tp, mix(col::text2, col::text, std::fmax(closeness, hv)), labels[i]);
        if (bw > 0) {
            const float bh = sf->FontSize * 1.3f;
            const ImVec2 bp(tp.x + ts.x + gap, std::floor(tp.y + (ts.y - bh) * 0.5f));
            chamfer_rect(dl, bp, bp + ImVec2(bw, bh), bh * 0.25f, mix(col::control, col::accent, 0.12f + 0.3f * closeness), 0);
            const float tw = sf->CalcTextSizeA(sf->FontSize, FLT_MAX, 0, buf).x;
            dl->AddText(sf, sf->FontSize, bp + ImVec2((bw - tw) * 0.5f, (bh - sf->FontSize) * 0.5f), col::text, buf);
        }
    }
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(total, h));
    ImGui::PopID();
    return changed;
}

// First-appearance fade for cards and panes (~200 ms, smoothstep); 1 when animations are off or already shown.
static float fade_in(ImGuiID key)
{
    ImGuiStorage* st = ImGui::GetStateStorage();
    float t = st->GetFloat(key, 0.0f);
    if (t >= 1.0f) {
        return 1.0f;
    }
    t = animations_on() ? std::fmin(1.0f, t + std::fmin(ImGui::GetIO().DeltaTime, 0.05f) / 0.2f) : 1.0f;
    st->SetFloat(key, t);
    return t * t * (3.0f - 2.0f * t);
}

static void begin_child(const char* id, ImVec2 size, bool auto_height)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 16) * (ImGui::GetFontSize() / 16.0f));
    ImGui::BeginChild(id, size, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders | (auto_height ? ImGuiChildFlags_AutoResizeY : 0));
}

void begin_card(const char* id, ImVec2 size, bool auto_height)
{
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * fade_in(ImGui::GetID(id) + 9));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, v4(with_alpha(col::card, 0.90f)));
    const ImVec4 border = ImGui::GetStyleColorVec4(ImGuiCol_Border);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0)); // the card's own frame is drawn by end_card
    begin_child(id, size, auto_height);
    ImGui::PushStyleColor(ImGuiCol_Border, border); // the fields inside keep theirs
}

void end_card()
{
    // The frame goes on last, over the child's edge (the child clips to its inner rect, so widen the clip first).
    const ImVec2 p0 = ImGui::GetWindowPos(), p1 = p0 + ImGui::GetWindowSize();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImRect outer = ImGui::GetCurrentWindow()->ParentWindow->ClipRect; // never past the parent's own edge
    dl->PushClipRect(ImMax(p0 - ImVec2(3, 3), outer.Min), ImMin(p1 + ImVec2(3, 3), outer.Max), false);
    const float near_k = ease(ImGui::GetID("##cursor_light"), ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) ? 1.0f : 0.0f, 9.0f, false);
    frame_box(dl, p0, p1, ImGui::GetStyle().Alpha, 0.45f * near_k, false);
    cursor_light(dl, p0, p1, near_k * ImGui::GetStyle().Alpha);
    dl->PopClipRect();
    ImGui::PopStyleColor();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void begin_pane(const char* id, ImVec2 size, Tone tone)
{
    // A framed panel; a lit state shows as a 2px strip in its colour along the top and a faint wash of that colour
    // falling from it, both easing in (260 ms) when the state changes. The frame warms with the light.
    const bool lit = tone != Tone::Grey && tone != Tone::Info;
    const ImGuiID key = ImGui::GetID(id);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1 = p0 + ImVec2(size.x > 0 ? size.x : ImGui::GetContentRegionAvail().x, size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float fa = fade_in(key + 9);
    const float k = ease(key + 7, lit ? 1.0f : 0.0f, 11.5f, false);
    frame_box(dl, p0, p1, fa, 0.35f * k);
    if (k > 0.01f) {
        const ImU32 c = tone_color(tone);
        gradient_rect(dl, p0, ImVec2(p1.x, p0.y + (p1.y - p0.y) * 0.6f), with_alpha(c, 0.07f * k * fa), with_alpha(c, 0.0f), 0);
        dl->AddRectFilled(ImVec2(p0.x + 12, p0.y), ImVec2(p1.x - 12, p0.y + 2), with_alpha(c, k * fa));
    }

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * fa);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, v4(col::text2));
    begin_child(id, size, false);
}

void end_pane()
{
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
}

} // namespace ui
