// 3D view of a mod's armour, weapon and character models (detail panel).
// Drawn offscreen with the manager's own D3D11 device during the ImGui frame, then shown as an image.
#include "manager/lang.h"
#include "app_state.h"
#include "model_gpu.h"
#include "theme.h"
#include "unroll.h"

#include <atomic>
#include <memory>
#include <thread>

#include <algorithm>
#include <cmath>
#include <future>
#include <imgui.h>

namespace {

constexpr ModelCamera kFront { 3.14159265f, 0.15f, 1, 0, 0 }; // yaw pi: the model faces the camera

struct Loaded {
    std::optional<mdl::Model> model;
    std::string error;
};

struct State {
    std::string mod;               // models listed for this mod
    std::vector<fs::path> files;   // its part / chr binders
    int file = 0;
    fs::path shown;                // file whose mesh is on the GPU
    fs::path loading;
    std::future<Loaded> pending;
    std::vector<std::future<Loaded>> abandoned; // loads of a file no longer picked; dropped once done
    std::string error;
    ModelCamera cam = kFront;
} g_view;

int model_rank(const fs::path& p) // bodies first: the most of the model shows there
{
    static const wchar_t* order[] = { L"bd_", L"hd_", L"am_", L"lg_", L"wp_", L"c" };
    const std::wstring n = p.filename().wstring();
    for (int i = 0; i < 6; ++i) {
        if (_wcsnicmp(n.c_str(), order[i], wcslen(order[i])) == 0) {
            return i;
        }
    }
    return 6;
}

std::string model_label(const fs::path& p)
{
    const std::string part = mgr::describe_part(p);
    std::wstring stem = p.filename().wstring();
    stem = stem.substr(0, stem.find(L'.'));
    return part.empty() ? u8(stem) : part + "  (" + u8(stem) + ")";
}

void reset_camera()
{
    g_view.cam = kFront;
}

// Weapons are modelled hanging from the hand (head / blade towards -Y): turn them half round the view axis.
void stand_upright(mdl::Model& m)
{
    for (auto& v : m.vertices) {
        v.pos[0] = -v.pos[0], v.pos[1] = -v.pos[1];
        v.normal[0] = -v.normal[0], v.normal[1] = -v.normal[1];
    }
    for (int c = 0; c < 2; ++c) {
        const float lo = m.bbmin[c];
        m.bbmin[c] = -m.bbmax[c];
        m.bbmax[c] = -lo;
    }
}

void start_load(const fs::path& file)
{
    if (g_view.pending.valid()) {
        g_view.abandoned.push_back(std::move(g_view.pending));
    }
    g_view.loading = file;
    g_view.error.clear();
    const fs::path oodle = *g.game_dir / L"oo2core_6_win64.dll";
    g_view.pending = std::async(std::launch::async, [file, oodle] {
        Loaded r;
        r.model = mdl::load_model(file, oodle, &r.error);
        return r;
    });
}

void poll_load()
{
    auto ready = [](std::future<Loaded>& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
    std::erase_if(g_view.abandoned, ready);
    if (!g_view.pending.valid() || !ready(g_view.pending)) {
        return;
    }
    Loaded r = g_view.pending.get();
    g_view.shown = g_view.loading;
    g_view.loading.clear();
    model_gpu_free_mesh();
    if (r.model) {
        if (_wcsnicmp(g_view.shown.filename().c_str(), L"wp_", 3) == 0) {
            stand_upright(*r.model);
        }
        model_gpu_upload(*r.model);
        reset_camera();
    } else {
        g_view.error = r.error;
    }
}

} // namespace

namespace {

// The model files of a mod: parts\ and chr\ are listed, which on a cold disk (or with a virus scanner looking on) can
// take 200 ms, so a worker does it and the panel shows the model once the list is ready.
struct ScanJob {
    std::string name;
    std::atomic<bool> done { false };
    std::vector<fs::path> files;
};
std::shared_ptr<ScanJob> g_scan;

std::vector<fs::path> scan_models(mgr::ModKind kind, const fs::path& dir)
{
    std::vector<fs::path> files;
    std::error_code ec;
    for (const wchar_t* sub : { L"parts", L"chr" }) {
        if (kind != mgr::ModKind::Files || !fs::is_directory(dir / sub, ec)) {
            continue;
        }
        for (const auto& e : fs::directory_iterator(dir / sub, ec)) {
            std::wstring n = e.path().filename().wstring();
            std::transform(n.begin(), n.end(), n.begin(), towlower);
            const bool part = n.ends_with(L".partsbnd.dcx") && !n.ends_with(L"_l.partsbnd.dcx"); // _l: low-detail copy
            if (part || n.ends_with(L".chrbnd.dcx")) {
                files.push_back(e.path());
            }
        }
    }
    return files;
}

} // namespace

std::vector<fs::path> mod_models(const mgr::ModEntry& m)
{
    if (g_view.mod == m.name) {
        return g_view.files;
    }
    if (!g_scan || g_scan->name != m.name) {
        g_scan = std::make_shared<ScanJob>();
        g_scan->name = m.name;
        std::thread([job = g_scan, kind = m.kind, dir = m.path] {
            job->files = scan_models(kind, dir);
            job->done = true;
        }).detach();
    }
    if (!g_scan->done) {
        return {};
    }
    std::vector<fs::path> files = std::move(g_scan->files);
    g_scan.reset();
    std::stable_sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) { return model_rank(a) < model_rank(b); });
    release_model_view();
    g_view.mod = m.name;
    g_view.files = files;
    return files;
}

bool mod_models_known(const mgr::ModEntry& m) { return g_view.mod == m.name; }

void draw_model_view(const mgr::ModEntry& m, float w, float h)
{
    const auto files = mod_models(m);
    if (files.empty() || !g.game_dir) {
        return;
    }
    g_view.file = std::clamp(g_view.file, 0, (int)files.size() - 1);
    const fs::path& want = files[g_view.file];
    if (g_view.shown != want && g_view.loading != want) {
        start_load(want);
    }
    poll_load();

    const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + w, p0.y + h);
    const float r = ImGui::GetStyle().FrameRounding * 1.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool ready = model_gpu_begin((unsigned)w, (unsigned)h);
    if (ready) {
        dl->AddImageRounded((ImTextureID)model_gpu_draw(g_view.cam), p0, p1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, r);
    } else {
        dl->AddRectFilled(p0, p1, ui::col::window, r);
    }
    ImGui::InvisibleButton("##model", ImVec2(w, h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
        g_view.cam.yaw += io.MouseDelta.x * 0.01f;
        g_view.cam.pitch = std::clamp(g_view.cam.pitch + io.MouseDelta.y * 0.01f, -1.4f, 1.4f);
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0)) {
        const float k = model_gpu_radius() * 2.6f / g_view.cam.zoom / h;
        g_view.cam.pan_x -= io.MouseDelta.x * k;
        g_view.cam.pan_y += io.MouseDelta.y * k;
    }
    if (ImGui::IsItemHovered()) {
        if (io.KeyCtrl) { // Ctrl + wheel zooms; the plain wheel keeps scrolling the panel past the model
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        }
        if (io.KeyCtrl && io.MouseWheel != 0) {
            g_view.cam.zoom = std::clamp(g_view.cam.zoom * std::pow(1.15f, io.MouseWheel), 0.3f, 12.f);
        }
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            reset_camera();
        }
    }

    ImGui::PushFont(ui::small_font());
    auto centered = [&](const char* text, ImU32 col) {
        const ImVec2 ts = ImGui::CalcTextSize(text, nullptr, false, w * 0.9f);
        dl->AddText(nullptr, 0, ImVec2(p0.x + (w - ts.x) * 0.5f, p0.y + (h - ts.y) * 0.5f), col, text, nullptr, w * 0.9f);
    };
    if (!g_view.loading.empty()) {
        centered(tx("Model yükleniyor…", "Loading model…"), ui::col::text2);
    } else if (!g_view.error.empty()) {
        centered(g_view.error.c_str(), ui::col::orange);
    } else if (!ready) {
        centered(tx("3D görünüm bu ekran kartında açılamadı.", "The 3D view could not be opened on this graphics card."), ui::col::orange);
    }
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) { // only while it is in use: it would cover the model
        // Wrapped to the view's width and set on a dark band along its foot, so it never runs past the edge.
        const char* hint = tx("Sürükle: döndür  ·  Sağ tık: kaydır  ·  Ctrl + tekerlek: yakınlaştır  ·  Çift tık: sıfırla", "Drag: rotate  ·  Right-click: move  ·  Ctrl + wheel: zoom  ·  Double-click: reset");
        const float pad = r + 6, wrap = w - pad * 2;
        const ImVec2 ts = ImGui::CalcTextSize(hint, nullptr, false, wrap);
        const float top = p1.y - ts.y - 12;
        dl->PushClipRect(p0, p1, true);
        dl->AddRectFilled(ImVec2(p0.x, top - 6), p1, ui::with_alpha(ui::col::card_foot, 0.75f), r, ImDrawFlags_RoundCornersBottom);
        dl->AddText(nullptr, 0, ImVec2(p0.x + pad, top), ui::col::text2, hint, nullptr, wrap);
        dl->PopClipRect();
    }

    if (files.size() > 1) {
        ImGui::SetNextItemWidth(w);
        if (ui::begin_combo("##part", model_label(want).c_str())) {
            for (int i = 0; i < (int)files.size(); ++i) {
                if (ImGui::Selectable(model_label(files[i]).c_str(), i == g_view.file)) {
                    g_view.file = i;
                }
            }
            ui::end_combo();
        }
    } else {
        ImGui::AlignTextToFramePadding();
        ui::text_clipped(model_label(want), w); // long names end in "…"; the full name on hover
    }
    draw_give_model(files, (size_t)g_view.file, w);
    ImGui::PopFont();
}

// Switching mods: the mesh goes, the shaders and target stay, and a model still loading is let go (never waited for):
// its finished result is simply dropped. A wait here froze the window for the length of a big Oodle decompress.
void release_model_view()
{
    auto keep = std::move(g_view.abandoned);
    if (g_view.pending.valid()) {
        keep.push_back(std::move(g_view.pending));
    }
    g_view = {};
    g_view.abandoned = std::move(keep);
    model_gpu_free_mesh();
}

// Closing: wait for the loads still running, then give every GPU object back before the device goes away.
void shutdown_model_view()
{
    for (auto& f : g_view.abandoned) {
        f.wait();
    }
    if (g_view.pending.valid()) {
        g_view.pending.wait();
    }
    g_view = {};
    model_gpu_release();
}
