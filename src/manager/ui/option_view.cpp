// "Hangisi kurulsun?": a package that holds several versions of the same files. A row per version with its picture and
// a switch; switching one on turns off those that bring the same files.
#include "manager/lang.h"
#include "app_state.h"
#include "host.h"
#include "theme.h"

#include <algorithm>
#include <chrono>
#include <d3d11.h>
#include <future>
#include <imgui.h>

ID3D11ShaderResourceView* make_texture(const mgr::Image& image)
{
    D3D11_TEXTURE2D_DESC d {};
    d.Width = image.width;
    d.Height = image.height;
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data { image.bgra.data(), image.width * 4, 0 };
    ID3D11Texture2D* t = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    ID3D11Device* dev = host_device();
    if (dev && SUCCEEDED(dev->CreateTexture2D(&d, &data, &t))) {
        dev->CreateShaderResourceView(t, nullptr, &srv);
        t->Release();
    }
    return srv;
}

namespace {

struct Picture {
    std::future<std::optional<mgr::Image>> load; // read on a worker: a package can hold large screenshots
    ID3D11ShaderResourceView* srv = nullptr;
    float w = 0, h = 0;
    bool asked = false;
};

struct Chooser {
    std::set<size_t> picked;
    std::vector<Picture> pictures;
} s_choose;

void poll_picture(Picture& p, const std::optional<fs::path>& file)
{
    if (!p.asked && file) {
        p.asked = true;
        p.load = std::async(std::launch::async, [file = *file]() -> std::optional<mgr::Image> {
            try {
                return mgr::load_image(file, 320);
            } catch (const std::exception&) { // no picture, then
                return std::nullopt;
            }
        });
    }
    if (p.load.valid() && p.load.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        if (const auto image = p.load.get(); image && image->width && image->height) {
            p.srv = make_texture(*image);
            p.w = (float)image->width;
            p.h = (float)image->height;
        }
    }
}

void begin_choice(const mgr::InstallPlan& p)
{
    release_option_pictures();
    s_choose.pictures = std::vector<Picture>(p.options.size());
    s_choose.picked.clear();
    for (size_t i = 0; i < p.options.size(); ++i) { // what clashes with nothing belongs to every version
        if (p.options[i].excludes.empty()) {
            s_choose.picked.insert(i);
        }
    }
    for (const auto& o : p.options) {
        ui::need_glyphs(o.name);
    }
}

void draw_rows(const mgr::InstallPlan& p, float height)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const bool any_picture = std::any_of(p.options.begin(), p.options.end(), [](const auto& o) { return o.picture.has_value(); });
    const float row = any_picture ? 84 * u : 44 * u, pic_w = any_picture ? 120 * u : 0, pad = 8 * u;
    ImGui::BeginChild("options", ImVec2(0, height));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));
    ImGuiListClipper clipper;
    clipper.Begin((int)p.options.size(), row);
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const mgr::InstallOption& o = p.options[i];
            Picture& pic = s_choose.pictures[i];
            poll_picture(pic, o.picture);
            ImGui::PushID(i);
            const bool on = s_choose.picked.count(i) != 0;
            const ImVec2 at = ImGui::GetCursorPos(), p0 = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x;
            ImGui::SetNextItemAllowOverlap();
            bool clicked = ImGui::InvisibleButton("row", ImVec2(w, row));
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p1(p0.x + w, p0.y + row - 2 * u);
            if (on || ImGui::IsItemHovered()) {
                dl->AddRectFilled(p0, p1, on ? ui::col::selection : ui::with_alpha(ui::col::text, 0.04f));
            }
            if (on) {
                dl->AddRectFilled(p0, ImVec2(p0.x + 2 * u, p1.y), ui::col::accent);
            }
            if (any_picture) {
                const ImVec2 a(p0.x + pad, p0.y + pad), b(a.x + pic_w, p1.y - pad);
                dl->AddRectFilled(a, b, ui::col::field);
                if (pic.srv) { // whole, centred: a cut picture could hide the difference
                    const float k = std::min((b.x - a.x) / pic.w, (b.y - a.y) / pic.h), iw = pic.w * k, ih = pic.h * k;
                    const ImVec2 q((a.x + b.x - iw) * 0.5f, (a.y + b.y - ih) * 0.5f);
                    dl->AddImage((ImTextureID)(intptr_t)pic.srv, q, ImVec2(q.x + iw, q.y + ih));
                }
                dl->AddRect(a, b, ui::with_alpha(ui::col::frame, 0.5f));
            }
            const float fh = ImGui::GetFrameHeight(), toggle_w = fh * 2;
            const float text_x = at.x + pad + (any_picture ? pic_w + 14 * u : 6 * u);
            ImGui::SetCursorPos(ImVec2(text_x, at.y + (row - 2 * u - ImGui::GetTextLineHeight()) * 0.5f));
            ui::text_clipped(o.name, w - (text_x - at.x) - toggle_w - 2 * pad);
            ImGui::SetCursorPos(ImVec2(at.x + w - toggle_w - pad, at.y + (row - 2 * u - fh * 0.82f) * 0.5f));
            clicked = ui::toggle("pick", on) || clicked;
            if (clicked) {
                if (on) {
                    s_choose.picked.erase(i);
                } else {
                    for (const size_t other : o.excludes) {
                        s_choose.picked.erase(other);
                    }
                    s_choose.picked.insert(i);
                }
            }
            ImGui::SetCursorPos(ImVec2(at.x, at.y + row));
            ImGui::PopID();
        }
    }
    clipper.End();
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

} // namespace

void release_option_pictures()
{
    for (Picture& p : s_choose.pictures) {
        if (p.srv) {
            p.srv->Release();
            p.srv = nullptr;
        }
        p.asked = false; // read again if the window is still open; a running read is waited for by its future
    }
}

std::optional<std::set<size_t>> draw_option_chooser()
{
    std::optional<std::set<size_t>> answer;
    if (!g.choosing.empty() && !ImGui::IsPopupOpen("choose_option") && g.pending.empty()) {
        begin_choice(g.choosing.front().plan);
        ImGui::OpenPopup("choose_option");
    }
    const float u = ImGui::GetFontSize() / 17.0f;
    const ImVec2 screen = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(640 * u, screen.x - 24), std::min(520 * u, screen.y - 24)), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("choose_option", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        if (g.choosing.empty()) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return answer;
        }
        const mgr::InstallPlan& p = g.choosing.front().plan;
        ui::title(std::string(tx("Hangisi kurulsun?", "Which version?")));
        ImGui::PushTextWrapPos(0);
        ui::text2((quote_open() + p.name + quote_close() + tx(" birden fazla seçenek içeriyor. Aynı dosyaları değiştiren seçeneklerden yalnız biri açık kalabilir.",
            " holds several options. Only one of those that change the same files can be on.")).c_str());
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 2 * u));
        const float buttons = ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().ItemSpacing.y + 2 * u;
        draw_rows(p, std::max(60 * u, ImGui::GetContentRegionAvail().y - buttons));
        ImGui::Dummy(ImVec2(0, 2 * u));
        const bool install = ui::primary_button(tx("Kur", "Install"), !s_choose.picked.empty() && !g.running);
        ImGui::SameLine();
        const bool cancel = ui::cancel_button(tx("Vazgeç", "Cancel"));
        if (g.running) {
            ImGui::SameLine();
            ui::text2(tx("Oyun açıkken mod kurulamaz.", "Mods cannot be installed while the game is running."));
        }
        if (install || cancel) {
            answer = install ? s_choose.picked : std::set<size_t> {};
            for (Picture& pic : s_choose.pictures) { // the package may be deleted next: no read may still hold a file
                if (pic.load.valid()) {
                    pic.load.wait();
                }
            }
            release_option_pictures();
            s_choose.pictures.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return answer;
}
