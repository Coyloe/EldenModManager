#define IMGUI_DEFINE_MATH_OPERATORS
#include "theme.h"

#include <imgui_internal.h> // ImTextCharFromUtf8

#include <cfloat>
#include <cmath>

// Drawing helpers that carry the look: framed panels with corner brackets, chamfered shapes, tracked (letter-spaced)
// engraved lettering, and the emblem. The emblem is an original drawing (a ring around a golden tree with a wide
// canopy); tools/make_icon.py draws the same curves for assets/app.ico, keep the two in step.
namespace ui {

ImU32 with_alpha(ImU32 c, float a)
{
    return (c & 0x00FFFFFF) | ((ImU32)(ImClamp(a, 0.0f, 1.0f) * 255.0f) << IM_COL32_A_SHIFT); // alpha is set, not scaled
}

ImU32 mix(ImU32 a, ImU32 b, float t)
{
    const ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, 1));
}

static float unit()
{
    return ImGui::GetFontSize() / 17.0f;
}

void diamond(ImDrawList* dl, ImVec2 c, float r, ImU32 fill)
{
    dl->AddQuadFilled(c + ImVec2(0, -r), c + ImVec2(r, 0), c + ImVec2(0, r), c + ImVec2(-r, 0), fill);
}

// Rectangle with its four corners cut at 45 degrees.
static void chamfer_points(ImVec2 p0, ImVec2 p1, float cut, ImVec2 out[8])
{
    out[0] = ImVec2(p0.x + cut, p0.y);
    out[1] = ImVec2(p1.x - cut, p0.y);
    out[2] = ImVec2(p1.x, p0.y + cut);
    out[3] = ImVec2(p1.x, p1.y - cut);
    out[4] = ImVec2(p1.x - cut, p1.y);
    out[5] = ImVec2(p0.x + cut, p1.y);
    out[6] = ImVec2(p0.x, p1.y - cut);
    out[7] = ImVec2(p0.x, p0.y + cut);
}

void chamfer_rect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float cut, ImU32 fill, ImU32 line)
{
    ImVec2 pts[8];
    chamfer_points(p0, p1, cut, pts);
    if ((fill >> IM_COL32_A_SHIFT) != 0) {
        dl->AddConvexPolyFilled(pts, 8, fill);
    }
    if ((line >> IM_COL32_A_SHIFT) != 0) {
        dl->AddPolyline(pts, 8, line, ImDrawFlags_Closed, std::fmax(1.0f, std::floor(unit())));
    }
}

void frame_box(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float alpha, float light, bool fill)
{
    const float u = unit();
    const float w = std::fmax(1.0f, std::floor(u));
    if (fill) {
        gradient_rect(dl, p0, p1, with_alpha(col::card_top, 0.94f * alpha), with_alpha(col::card_foot, 0.94f * alpha), 0);
    }
    dl->AddRect(p0, p1, with_alpha(col::frame, (0.55f + 0.45f * light) * alpha), 0, 0, w);
    const float in = 3.0f * u;
    dl->AddRect(p0 + ImVec2(in, in), p1 - ImVec2(in, in), with_alpha(col::frame, 0.16f * alpha), 0, 0, 1.0f);
    // Corner brackets: short gold strokes on the frame's four corners.
    const float len = 9.0f * u, th = std::fmax(1.5f, 1.5f * u);
    const ImU32 c = with_alpha(mix(col::frame, col::accent, 0.35f + 0.65f * light), (0.55f + 0.45f * light) * alpha);
    const ImVec2 corners[4] = { p0, ImVec2(p1.x, p0.y), p1, ImVec2(p0.x, p1.y) };
    const ImVec2 sx[4] = { ImVec2(1, 0), ImVec2(-1, 0), ImVec2(-1, 0), ImVec2(1, 0) };
    const ImVec2 sy[4] = { ImVec2(0, 1), ImVec2(0, 1), ImVec2(0, -1), ImVec2(0, -1) };
    for (int i = 0; i < 4; ++i) {
        const ImVec2 o = corners[i] + (sx[i] + sy[i]) * (th * 0.5f);
        dl->AddLine(o - sx[i] * (th * 0.5f), o + sx[i] * len, c, th);
        dl->AddLine(o - sy[i] * (th * 0.5f), o + sy[i] * len, c, th);
    }
}

float tracked_width(ImFont* f, float size, const char* text, float spacing)
{
    float w = 0;
    for (const char* p = text; *p;) {
        unsigned c;
        const char* q = p;
        p += ImTextCharFromUtf8(&c, p, nullptr);
        w += f->CalcTextSizeA(size, FLT_MAX, 0, q, p).x + spacing;
    }
    return std::fmax(0.0f, w - spacing);
}

void tracked_text(ImDrawList* dl, ImFont* f, float size, ImVec2 pos, ImU32 color, const char* text, float spacing)
{
    for (const char* p = text; *p;) {
        unsigned c;
        const char* q = p;
        p += ImTextCharFromUtf8(&c, p, nullptr);
        dl->AddText(f, size, pos, color, q, p);
        pos.x += f->CalcTextSizeA(size, FLT_MAX, 0, q, p).x + spacing;
    }
}

// The emblem's curves in a -1..1 square (y down). Mirrored on x. Each is 4 bezier points and a stroke width.
struct Curve {
    float x[4], y[4], w;
};
static const Curve kTree[] = {
    { { 0, 0, 0, 0 }, { 0.66f, 0.40f, 0.20f, -0.10f }, 0.085f },               // trunk
    { { 0, 0, 0, 0 }, { -0.10f, -0.28f, -0.44f, -0.58f }, 0.040f },             // crown stem
    { { -0.58f, -0.40f, 0.40f, 0.58f }, { -0.10f, -0.66f, -0.66f, -0.10f }, 0.075f }, // canopy
    { { 0, -0.14f, -0.34f, -0.50f }, { 0.16f, 0.04f, 0.00f, -0.12f }, 0.050f },     // outer branch (left, mirrored)
    { { 0, -0.06f, -0.17f, -0.27f }, { -0.02f, -0.20f, -0.30f, -0.42f }, 0.045f },  // inner branch (left, mirrored)
    { { 0, -0.10f, -0.22f, -0.36f }, { 0.66f, 0.72f, 0.74f, 0.68f }, 0.050f },      // root (left, mirrored)
};

static ImVec2 pt(ImVec2 c, float r, const Curve& k, int i, float sign)
{
    return ImVec2(c.x + sign * k.x[i] * r, c.y + k.y[i] * r);
}

static void stroke_tree(ImDrawList* dl, ImVec2 c, float r, ImU32 color, float widen)
{
    for (int i = 0; i < (int)std::size(kTree); ++i) {
        const Curve& k = kTree[i];
        const float th = std::fmax(1.0f, k.w * r * widen);
        for (float sign : { 1.0f, -1.0f }) {
            if (i < 3 && sign < 0) {
                continue; // trunk, stem and canopy are symmetric: once
            }
            dl->AddBezierCubic(pt(c, r, k, 0, sign), pt(c, r, k, 1, sign), pt(c, r, k, 2, sign), pt(c, r, k, 3, sign), color, th, 24);
        }
    }
}

void app_mark(float size, float alpha)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 c = p + ImVec2(size, size) * 0.5f;
    const float r = size * 0.5f;
    // Disc, double ring, then the tree: a wide soft stroke under a sharp one gives the inner glow.
    dl->AddCircleFilled(c, r * 0.90f, with_alpha(col::card_foot, alpha), 48);
    dl->AddCircle(c, r * 0.90f, with_alpha(col::gold, alpha), 64, std::fmax(1.2f, r * 0.075f));
    dl->AddCircle(c, r * 0.78f, with_alpha(col::accent_press, 0.75f * alpha), 64, std::fmax(1.0f, r * 0.03f));
    stroke_tree(dl, c, r, with_alpha(col::accent, 0.20f * alpha), 2.6f);
    stroke_tree(dl, c, r, with_alpha(col::gold, alpha), 1.0f);
    diamond(dl, c + ImVec2(0, -r * 0.90f), std::fmax(1.5f, r * 0.07f), with_alpha(col::gold, alpha));
}

} // namespace ui
