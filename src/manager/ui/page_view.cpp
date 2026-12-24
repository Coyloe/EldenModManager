// The mod's picture and short description from its Nexus page, for a mod that has no 3D model to show. Kept on the disk
// (%APPDATA%\EldenModManager\pages), asked for again after a day. Not in the Nexus edition, which never goes online.
#include "manager/lang.h"
#include "app_state.h"
#include "manager/core/nexus.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <d3d11.h>
#include <future>
#include <imgui.h>

float anim_ease(double t0, float delay, float dur); // mod_view.cpp

namespace {

struct Page {
    std::optional<mgr::NexusPage> page;
    std::future<std::optional<mgr::NexusPage>> job;
    int drawn = -2;      // the last frame it was on screen
    double tried = -1e9; // when Nexus was last asked
    float shape = 16.0f / 9; // of its picture, width to height; what most are until it has been read
};
std::map<int, Page> g_pages;
std::atomic<bool> g_cancel { false };

struct Picture { // only the chosen mod's is on the graphics card
    int mod = 0;
    fs::path file;
    float side = 0;     // what it was read for; 0: read it
    bool failed = false; // no picture after all, or Windows lacks what it takes to open it
    std::future<std::optional<mgr::Image>> load;
    ID3D11ShaderResourceView* srv = nullptr;
    float w = 0, h = 0;
    double since = 0;
};
Picture g_pic;

void note_letters(const mgr::NexusPage& p)
{
    ui::need_glyphs(p.about.summary);
    ui::need_glyphs(p.about.author);
}

Page& page_of(int mod)
{
    Page& p = g_pages[mod];
    const int frame = ImGui::GetFrameCount();
    const fs::path dir = g.library_file.empty() ? fs::path() : g.library_file.parent_path() / L"pages";
    const bool picked = p.drawn < frame - 1;
    p.drawn = frame;
    if (p.job.valid() && p.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        if (auto fresh = p.job.get()) {
            note_letters(*fresh);
            if (g_pic.mod == mod && (!p.page || p.page->about.picture != fresh->about.picture)) {
                g_pic.side = 0; // another picture under the same name
                g_pic.failed = false;
            }
            p.page = std::move(fresh);
        }
    }
    if (picked && !dir.empty() && !p.job.valid()) {
        if (!p.page && (p.page = mgr::kept_nexus_page(dir, mod))) {
            note_letters(*p.page);
        }
        if ((!p.page || p.page->old) && ImGui::GetTime() - p.tried > 60) {
            p.tried = ImGui::GetTime();
            p.job = std::async(std::launch::async, [dir, mod]() -> std::optional<mgr::NexusPage> {
                try {
                    return mgr::refresh_nexus_page(dir, mod, g_cancel) ? mgr::kept_nexus_page(dir, mod) : std::nullopt;
                } catch (const std::exception&) {
                    return std::nullopt;
                }
            });
        }
    }
    return p;
}

void drop_texture()
{
    if (g_pic.srv) {
        g_pic.srv->Release();
        g_pic.srv = nullptr;
    }
}

void poll_picture(int mod, const fs::path& file, float width)
{
    if (g_pic.load.valid() && g_pic.load.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto image = g_pic.load.get();
        if (g_pic.mod == mod && g_pic.side > 0) { // else it is another mod's by now
            const bool first = !g_pic.srv;
            drop_texture();
            g_pic.srv = image ? make_texture(*image) : nullptr;
            g_pic.failed = !g_pic.srv;
            if (g_pic.srv) {
                g_pic.w = (float)image->width;
                g_pic.h = (float)image->height;
                g_pic.since = first ? ImGui::GetTime() : g_pic.since;
            }
        }
    }
    if (g_pic.mod != mod) {
        drop_texture();
        g_pic.mod = mod;
        g_pic.side = 0;
        g_pic.failed = false;
    }
    // Read at about the size it is drawn in: a large one squeezed by the graphics card would flicker with fine detail.
    const float side = std::ceil(width * 1.2f);
    const bool resized = (side > g_pic.side * 1.25f || side < g_pic.side * 0.75f) && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (!g_pic.load.valid() && !g_pic.failed && (g_pic.side <= 0 || resized)) {
        g_pic.side = side;
        g_pic.load = std::async(std::launch::async, [file, side]() -> std::optional<mgr::Image> {
            try {
                return mgr::load_image(file, (unsigned)side);
            } catch (const std::exception&) {
                return std::nullopt;
            }
        });
    }
}

// The picture is always shown whole: what the mod does is often at its edge. The box has its shape, but for a tall one, which stands in the middle.
void draw_box(ImVec2 p0, ImVec2 p1, const char* waiting)
{
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float r = ImGui::GetStyle().FrameRounding * 1.5f, w = p1.x - p0.x, h = p1.y - p0.y, u = ImGui::GetFontSize() / 17.0f;
    dl->AddRectFilled(p0, p1, ui::col::field, r);
    if (waiting) {
        const ImVec2 t = ImGui::CalcTextSize(waiting);
        dl->AddText(ImVec2(p0.x + (w - t.x) * 0.5f, p0.y + (h - t.y) * 0.5f), ui::col::text2, waiting);
    } else if (g_pic.srv) {
        const ImU32 tint = ui::with_alpha(IM_COL32_WHITE, anim_ease(g_pic.since, 0.0f, 0.2f));
        const float shape = g_pic.w / g_pic.h, iw = std::min(w, h * shape), ih = std::min(h, w / shape);
        const auto id = (ImTextureID)(intptr_t)g_pic.srv;
        if (w - iw < 2 * u && h - ih < 2 * u) { // the box was rounded to whole pixels
            dl->AddImageRounded(id, p0, p1, ImVec2(0, 0), ImVec2(1, 1), tint, r);
        } else {
            const ImVec2 q(std::floor(p0.x + (w - iw) * 0.5f), std::floor(p0.y + (h - ih) * 0.5f));
            dl->AddImage(id, q, ImVec2(q.x + iw, q.y + ih), ImVec2(0, 0), ImVec2(1, 1), tint);
        }
    }
    dl->AddRect(p0, p1, ui::with_alpha(ui::col::frame, 0.5f), r);
}

// text in at most `most` lines of width, the last one with an ellipsis when there is more.
std::string first_lines(const std::string& text, float width, int most, bool& more)
{
    ImFont* const font = ImGui::GetFont();
    const float scale = ImGui::GetFontSize() / font->FontSize;
    std::string out;
    const char *at = text.c_str(), *const end = at + text.size();
    more = false;
    for (int line = 1; at < end; ++line) {
        const char* stop = font->CalcWordWrapPositionA(scale, at, end, width);
        stop = std::max(stop, at + 1);
        out += line > 1 ? "\n" : "";
        if (line == most && stop < end) {
            more = true;
            return out + ui::cut(std::string(at, end), width);
        }
        out.append(at, stop);
        for (at = stop; at < end && *at == ' ';) {
            ++at;
        }
    }
    return out;
}

void draw_summary(const std::string& text)
{
    static std::string of, shown; // worked out again only when something changed
    static float of_width = 0, of_size = 0;
    static const void* of_font = nullptr;
    static int of_letters = 0;
    static bool more = false;
    const float width = ImGui::GetContentRegionAvail().x;
    ImFont* const font = ImGui::GetFont();
    if (of != text || of_width != width || of_size != ImGui::GetFontSize() || of_font != font || of_letters != font->Glyphs.Size) {
        of = text;
        of_width = width;
        of_size = ImGui::GetFontSize();
        of_font = font;
        of_letters = font->Glyphs.Size;
        shown = first_lines(text, width, 4, more);
    }
    ImGui::TextUnformatted(shown.c_str());
    if (more) {
        ui::item_tooltip(text.c_str());
    }
}

} // namespace

void draw_page_card(const mgr::ModEntry& m)
{
    const int mod = mod_nexus_page(m);
    if (!mod) {
        return;
    }
    Page& p = page_of(mod);
    const bool waiting = !p.page && p.job.valid();
    if (!p.page && !waiting) {
        return; // no internet and nothing kept, or the page is gone
    }
    const float u = ImGui::GetFontSize() / 17.0f, w = std::floor(ImGui::GetContentRegionAvail().x);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    if (!waiting && !p.page->picture.empty()) {
        poll_picture(mod, p.page->picture, w);
        p.shape = g_pic.srv ? g_pic.w / g_pic.h : p.shape;
    }
    // A wide picture is as wide as the panel; a taller one stops at two thirds of the height, or the text would be out of sight.
    const float h = std::floor(std::min(w / p.shape, std::max(w / 1.5f, ImGui::GetWindowHeight() * 0.67f)));
    if (waiting || (!p.page->picture.empty() && !g_pic.failed)) {
        draw_box(p0, ImVec2(p0.x + w, p0.y + h), waiting ? tx("Modun sayfası alınıyor…", "Getting the mod's page…") : nullptr);
        ImGui::Dummy(ImVec2(w, h + 2 * u));
    }
    if (waiting) {
        return;
    }
    const mgr::NexusAbout& a = p.page->about;
    if (!a.summary.empty()) {
        draw_summary(a.summary);
    }
    // The small lines with the button beside them: under them it would push the rest of the panel further down.
    const char* const open = tx("Sayfayı aç", "Open page");
    const ImGuiStyle& st = ImGui::GetStyle();
    const bool button = !mod_has_update(m); // else the button to it is at the top already
    const float button_w = button ? ImGui::CalcTextSize(open).x + st.FramePadding.x * 2 : 0, text_w = w - (button ? button_w + st.ItemSpacing.x : 0);
    std::string by = a.author.empty() ? std::string() : tx("Yapan: ", "by ") + a.author;
    by += (by.empty() || a.category.empty() ? "" : "  ·  ") + a.category;
    const float top = ImGui::GetCursorPosY(), left = ImGui::GetCursorPosX();
    ImGui::PushFont(ui::small_font());
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(st.ItemSpacing.x, 3 * u));
    ImGui::BeginGroup();
    if (!by.empty()) {
        ui::text2_clipped(by, text_w);
    }
    if (!a.updated.empty()) {
        ui::text2((tx("Güncellenme: ", "Updated ") + a.updated).c_str());
    }
    if (a.adult) {
        ImGui::PushTextWrapPos(left + text_w);
        ui::text2(tx("Resim gizli: mod Nexus'ta yetişkin içeriği olarak işaretli.", "Picture hidden: the mod is marked as adult content on Nexus."));
        ImGui::PopTextWrapPos();
    }
    ImGui::EndGroup();
    ImGui::PopStyleVar();
    ImGui::PopFont();
    if (button) {
        const float text_h = ImGui::GetItemRectSize().y, h2 = ImGui::GetFrameHeight();
        ImGui::SetCursorPos(ImVec2(left + w - button_w, top + std::max(0.0f, (text_h - h2) * 0.5f)));
        ImGui::PushID("page");
        if (ui::button(open)) {
            open_mod_page(m, false);
        }
        ImGui::PopID();
        ImGui::SetCursorPos(ImVec2(left, top + std::max(text_h, h2)));
        ImGui::Dummy(ImVec2(0, 0));
    }
}

void release_page_picture()
{
    drop_texture();
    g_pic.side = 0; // read again when it is drawn next
}

void page_shutdown() { g_cancel = true; } // closing must not wait for a slow answer
