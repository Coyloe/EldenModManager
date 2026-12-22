// Brand-mark easter egg: a little pixel scene over the window. A hooded maiden walks to a sword standing in the
// ground, pulls it free, dashes at an armoured knight and cuts him in two; the halves slide apart and crumble into
// golden ash. About 4.2 s; a click closes it at once. Sprites are drawn here, pixel by pixel.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "app_state.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <imgui.h>

namespace {

constexpr float kPi = 3.14159265f;
double g_start = -1; // ImGui time the scene began; -1: not playing

// 10 x 16. H hood, S skin, g gold mark, E closed eye, C cloak, D cloak fold, B boots.
const char* k_maiden[] = {
    "...HHHH...",
    "..HHHHHH..",
    ".HHSSSSHH.",
    ".HHgSSESH.",
    ".HHSSSSHH.",
    "..HHSSHH..",
    ".CCCHHCCC.",
    "CCCCCCCCCC",
    "CCCCCCCCCC",
    ".CCCCCCCC.",
    ".CCCCCCCC.",
    ".CCCDDCCC.",
    "CCCCDDCCCC",
    "CCCCDDCCCC",
    "CCCCCCCCCC",
    ".BB....BB.",
};

// 10 x 16. a dark plate, A plate, V visor slit, Y gold trim, R tattered cape.
const char* k_knight[] = {
    "...aAAa...",
    "..aAAAAa..",
    "..aVVVVa..",
    "..aAAAAa..",
    "...aAAa...",
    ".RAAYYAAR.",
    "RAAAAAAAAR",
    "RAaAAAAaAR",
    "RAaAYYAaAR",
    "RRaAAAAaRR",
    "R.aaAAaa.R",
    "R.aAAAAa.R",
    "..aA..Aa..",
    "..aA..Aa..",
    "..aA..Aa..",
    ".aaa..aaa.",
};
constexpr int k_w = 10, k_h = 16;

ImU32 color_of(char c, float a)
{
    const int al = (int)(255 * std::clamp(a, 0.0f, 1.0f));
    switch (c) {
    case 'H': return IM_COL32(0x4A, 0x35, 0x24, al);
    case 'S': return IM_COL32(0xE0, 0xB8, 0x96, al);
    case 'g': return IM_COL32(0xF0, 0xC0, 0x50, al);
    case 'E': return IM_COL32(0x3A, 0x2A, 0x20, al);
    case 'C': return IM_COL32(0x8C, 0x4E, 0x2A, al);
    case 'D': return IM_COL32(0x5E, 0x33, 0x1C, al);
    case 'B': return IM_COL32(0x2E, 0x22, 0x18, al);
    case 'a': return IM_COL32(0x3E, 0x3B, 0x38, al);
    case 'A': return IM_COL32(0x76, 0x71, 0x6B, al);
    case 'V': return IM_COL32(0x15, 0x11, 0x0D, al);
    case 'Y': return IM_COL32(0xB0, 0x8A, 0x3A, al);
    case 'R': return IM_COL32(0x3A, 0x2E, 0x22, al);
    default: return 0;
    }
}

float clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }
float smooth(float x) { x = clamp01(x); return x * x * (3 - 2 * x); }
float out_cubic(float x) { x = clamp01(x); return 1 - (1 - x) * (1 - x) * (1 - x); }

// Stable 0..1 noise per pixel.
float hash(int a, int b)
{
    unsigned h = (unsigned)a * 374761393u + (unsigned)b * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

void sprite(ImDrawList* dl, const char* const* rows, ImVec2 top_left, float px, float alpha, bool flip)
{
    for (int y = 0; y < k_h; ++y) {
        for (int x = 0; x < k_w; ++x) {
            const char c = rows[y][flip ? k_w - 1 - x : x];
            if (c == '.') {
                continue;
            }
            const ImVec2 p = top_left + ImVec2(x * px, y * px);
            dl->AddRectFilled(p, p + ImVec2(px, px), color_of(c, alpha));
        }
    }
}

// One square "pixel" turned by angle around its centre.
void quad(ImDrawList* dl, ImVec2 c, float px, float ang, ImU32 col)
{
    const float h = px * 0.5f, cs = std::cos(ang), sn = std::sin(ang);
    auto at = [&](float x, float y) { return ImVec2(c.x + x * cs - y * sn, c.y + x * sn + y * cs); };
    dl->AddQuadFilled(at(-h, -h), at(h, -h), at(h, h), at(-h, h), col);
}

// Sword from its grip: ang 0 points the blade straight up, positive turns it clockwise.
void sword(ImDrawList* dl, ImVec2 grip, float px, float ang, float alpha)
{
    const ImVec2 d(std::sin(ang), -std::cos(ang)), n(-d.y, d.x);
    const int al = (int)(255 * alpha);
    const ImU32 gold = IM_COL32(0xCF, 0xAC, 0x5E, al), brown = IM_COL32(0x4A, 0x30, 0x1C, al);
    const ImU32 steel = IM_COL32(0xD8, 0xD8, 0xDF, al), edge = IM_COL32(0x9A, 0x9A, 0xA6, al);
    quad(dl, grip - d * (px * 2), px, ang, gold);
    quad(dl, grip - d * px, px, ang, brown);
    quad(dl, grip, px, ang, brown);
    for (int i = -1; i <= 1; ++i) {
        quad(dl, grip + d * px + n * (px * i), px, ang, gold);
    }
    for (int i = 2; i <= 12; ++i) {
        quad(dl, grip + d * (px * i), px, ang, i == 12 ? edge : steel);
    }
}

} // namespace

void start_easter_egg()
{
    g_start = ImGui::GetTime();
}

void draw_easter_egg()
{
    if (g_start < 0) {
        return;
    }
    const float t = (float)(ImGui::GetTime() - g_start);
    const float end = 4.2f;
    if (t > end || (t > 0.2f && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
        g_start = -1;
        return;
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const float px = std::floor(6 * u);
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImDrawList* dl = ImGui::GetForegroundDrawList();

    const float scene_a = smooth(t / 0.35f) * (1 - smooth((t - (end - 0.45f)) / 0.45f));
    dl->AddRectFilled(ImVec2(0, 0), disp, IM_COL32(0x08, 0x06, 0x04, (int)(215 * scene_a)));
    const float ground = std::floor(disp.y * 0.5f + k_h * px * 0.5f);
    const float cx = disp.x * 0.5f;
    dl->AddRectFilledMultiColor(ImVec2(cx - 260 * u, ground), ImVec2(cx, ground + 1.5f * u),
        IM_COL32(0xCF, 0xAC, 0x5E, 0), IM_COL32(0xCF, 0xAC, 0x5E, (int)(110 * scene_a)),
        IM_COL32(0xCF, 0xAC, 0x5E, (int)(110 * scene_a)), IM_COL32(0xCF, 0xAC, 0x5E, 0));
    dl->AddRectFilledMultiColor(ImVec2(cx, ground), ImVec2(cx + 260 * u, ground + 1.5f * u),
        IM_COL32(0xCF, 0xAC, 0x5E, (int)(110 * scene_a)), IM_COL32(0xCF, 0xAC, 0x5E, 0),
        IM_COL32(0xCF, 0xAC, 0x5E, 0), IM_COL32(0xCF, 0xAC, 0x5E, (int)(110 * scene_a)));

    // Where things stand: the maiden starts left, the sword stands in the ground left of centre, the knight waits right.
    const float sprite_w = k_w * px, top = ground - k_h * px;
    const float maiden_start = cx - 230 * u, sword_x = cx - 70 * u, knight_x = cx + 110 * u;
    const float at_sword = sword_x - sprite_w + px; // her hand (right edge) at the sword
    const float at_knight = knight_x - sprite_w - 26 * u;

    float mx = maiden_start;
    if (t < 1.25f) {
        mx = maiden_start + (at_sword - maiden_start) * smooth((t - 0.4f) / 0.85f);
    } else if (t < 1.55f) {
        mx = at_sword;
    } else {
        mx = at_sword + (at_knight - at_sword) * out_cubic((t - 1.55f) / 0.35f);
    }
    const bool walking = t > 0.4f && t < 1.25f;
    const float bob = walking ? std::floor(std::fabs(std::sin(t * 18.0f)) * 1.5f) * px * 0.5f : 0.0f;
    sprite(dl, k_maiden, ImVec2(std::floor(mx), top - bob), px, scene_a, false);

    // The sword: standing in the ground, pulled up and raised (1.25 - 1.55), carried, then the overhead cut (1.95 - 2.12).
    const ImVec2 hand(std::floor(mx) + sprite_w - px * 0.5f, top + px * 8.5f);
    if (t < 1.25f) {
        sword(dl, ImVec2(sword_x, ground - px * 9.5f), px, kPi, scene_a); // blade down, tip in the earth
    } else {
        float ang;
        if (t < 1.55f) {
            ang = kPi + (-0.35f - kPi) * out_cubic((t - 1.25f) / 0.3f);
        } else if (t < 1.95f) {
            ang = -0.35f;
        } else {
            ang = -0.35f + (2.55f + 0.35f) * out_cubic((t - 1.95f) / 0.17f);
        }
        sword(dl, hand, px, ang, scene_a);
    }

    // The knight: whole until the cut, then two halves sliding apart and crumbling into rising golden ash.
    const float cut = 2.05f;
    const float split = cut + 0.1f;
    if (t < split) {
        const float shake = t > 1.9f ? std::sin(t * 90.0f) * px * 0.3f : 0.0f;
        sprite(dl, k_knight, ImVec2(knight_x + shake, top), px, scene_a, true);
    } else {
        const float s = t - split;
        const float apart = out_cubic(s / 0.45f) * 14 * u;
        for (int y = 0; y < k_h; ++y) {
            for (int x = 0; x < k_w; ++x) {
                const char c = k_knight[y][k_w - 1 - x];
                if (c == '.') {
                    continue;
                }
                const bool left = x < k_w / 2;
                const float tilt = (left ? -1.0f : 1.0f) * out_cubic(s / 0.6f) * 0.08f;
                const float hx = x * px - k_w * px * 0.5f, hy = (k_h - y) * px; // from the feet's middle
                ImVec2 p(knight_x + k_w * px * 0.5f + hx + (left ? -apart : apart) + hy * tilt, top + y * px + std::fabs(hx) * tilt * 0.2f);
                // each pixel starts to crumble at its own moment, the top first, then drifts up and fades
                const float delay = 0.35f + (1.0f - (float)y / k_h) * 0.45f + hash(x, y) * 0.35f;
                const float f = clamp01((s - delay) / 0.9f);
                float a = scene_a * (1 - f);
                ImU32 col = color_of(c, a);
                if (f > 0) {
                    p += ImVec2((hash(y, x) - 0.5f) * 60 * u * f, -f * f * (40 + 80 * hash(x + 7, y)) * u);
                    const float glow = std::min(1.0f, f * 3);
                    const ImVec4 base = ImGui::ColorConvertU32ToFloat4(col);
                    col = ImGui::ColorConvertFloat4ToU32(ImVec4(base.x + (0.94f - base.x) * glow, base.y + (0.75f - base.y) * glow,
                        base.z + (0.32f - base.z) * glow, a));
                }
                const float size = px * (1 - f * 0.6f);
                dl->AddRectFilled(p, p + ImVec2(size, size), col);
            }
        }
    }

    // The cut itself: a thin white-gold line down the knight's middle that flashes and fades.
    if (t > cut - 0.03f && t < cut + 0.35f) {
        const float k = 1 - clamp01((t - cut) / 0.35f);
        const float x = knight_x + k_w * px * 0.5f;
        dl->AddRectFilled(ImVec2(x - 1.5f * u, top - px * 2), ImVec2(x + 1.5f * u, ground + px),
            IM_COL32(0xFF, 0xF1, 0xC8, (int)(255 * k * scene_a)));
        ui::glow(dl, ImVec2(x - 2 * u, top - px * 2), ImVec2(x + 2 * u, ground + px), ui::col::accent, 1.2f * k * scene_a, 2 * u);
    }
}
