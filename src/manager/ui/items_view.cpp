// "Eşya ver": search the item list (assets/items.tsv, RCDATA 202) and send a give request to the running game. The
// loader (src/item_give.cpp) picks up <game>\item_give\*.req once a character is loaded.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "lang.h"
#include "app_state.h"
#include "theme.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <fstream>

namespace {

struct Item {
    char kind; // W weapon, A armor, T talisman, G goods, S ash of war (assets/items.tsv)
    uint32_t id; // full id with the category prefix
    std::string name, lower;
};

std::vector<Item> g_items;
std::vector<size_t> g_found;
char g_query[128];
int g_qty = 1;
int g_picked = -1; // index into g_items
int g_filter = 0; // category chip: 0 = all, else index into kKinds
int g_kind_count[6]; // matches of the query per chip (0 = all), ignoring the chip itself
std::string g_sent; // last request, for the status line
uint32_t g_sent_id;
double g_sent_t0 = -10; // when the last request was written
double g_list_t0 = -10; // when the list last changed: its rows rise in again
bool g_scroll_to = false; // the keyboard moved the pick: bring it into view
struct Recent {
    size_t idx; // into g_items
    int qty;
};
std::vector<Recent> g_recent; // newest first, five at most

std::string lower(std::string s)
{
    for (char& c : s) {
        c = (char)tolower((unsigned char)c);
    }
    return s;
}

void load_items()
{
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(202), MAKEINTRESOURCEW(10)); // RT_RCDATA
    HGLOBAL data = res ? LoadResource(nullptr, res) : nullptr;
    const char* p = data ? (const char*)LockResource(data) : nullptr;
    if (!p) {
        return;
    }
    const std::string_view all(p, SizeofResource(nullptr, res));
    for (size_t at = 0; at < all.size();) {
        size_t end = all.find('\n', at);
        end = end == std::string_view::npos ? all.size() : end;
        const std::string_view line = all.substr(at, end - at);
        at = end + 1;
        const size_t t1 = line.find('\t'), t2 = line.find('\t', t1 + 1);
        if (t1 != 1 || t2 == std::string_view::npos) {
            continue;
        }
        static const std::pair<char, uint32_t> prefix[] = { { 'W', 0 }, { 'A', 0x10000000 }, { 'T', 0x20000000 },
            { 'G', 0x40000000 }, { 'S', 0x80000000 } };
        uint32_t base = 0;
        for (const auto& [k, v] : prefix) {
            base = k == line[0] ? v : base;
        }
        Item it { line[0], base + (uint32_t)std::stoul(std::string(line.substr(2, t2 - 2))), std::string(line.substr(t2 + 1)) };
        it.lower = lower(it.name);
        g_items.push_back(std::move(it));
    }
}

// Category chips: label and the kind letter it filters ('G' also stands for any unknown kind).
struct KindChip {
    const char *tr, *en;
    char kind;
};
constexpr KindChip kKinds[] = { { "Hepsi", "All", 0 }, { "Silah", "Weapons", 'W' }, { "Zırh", "Armor", 'A' }, { "Tılsım", "Talismans", 'T' }, { "Eşya", "Items", 'G' },
    { "Savaş Külü", "Ashes of War", 'S' } };

int chip_of(char k)
{
    for (int c = 1; c < 6; ++c) {
        if (kKinds[c].kind == k) {
            return c;
        }
    }
    return 4;
}

void search()
{
    g_list_t0 = ImGui::GetTime();
    g_found.clear();
    std::fill(std::begin(g_kind_count), std::end(g_kind_count), 0);
    const std::string q = lower(g_query);
    for (size_t i = 0; i < g_items.size(); ++i) {
        if (g_items[i].lower.find(q) != std::string::npos) {
            const int c = chip_of(g_items[i].kind);
            ++g_kind_count[0];
            ++g_kind_count[c];
            if (g_filter == 0 || g_filter == c) {
                g_found.push_back(i);
            }
        }
    }
    // Names that start with the query first, then the rest; each group keeps list order.
    std::stable_partition(g_found.begin(), g_found.end(), [&](size_t i) { return g_items[i].lower.rfind(q, 0) == 0; });
}

const char* kind_name(char k)
{
    switch (k) {
    case 'W': return tx("Silah", "Weapon");
    case 'A': return tx("Zırh", "Armor");
    case 'T': return tx("Tılsım", "Talisman");
    case 'S': return tx("Savaş Külü", "Ash of War");
    default: return tx("Eşya", "Item");
    }
}

fs::path request_dir()
{
    return *g.game_dir / L"item_give";
}

size_t pending_requests()
{
    std::error_code ec;
    size_t n = 0;
    for (const auto& e : fs::directory_iterator(request_dir(), ec)) {
        n += e.path().extension() == L".req";
    }
    return n;
}

// Written as .tmp, then renamed: the loader never reads a half-written request.
void send_request(const Item& it, int qty)
{
    static unsigned serial;
    const fs::path base = request_dir() / std::to_wstring(GetTickCount64() * 1000 + serial++ % 1000);
    fs::path tmp = base, req = base;
    tmp += L".tmp";
    req += L".req";
    {
        std::ofstream f(tmp);
        char line[32];
        snprintf(line, sizeof(line), "%08X %d\n", it.id, qty);
        f << line;
    }
    if (MoveFileExW(tmp.c_str(), req.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        g_sent = it.name + " x" + std::to_string(qty);
        g_sent_id = it.id;
        g_sent_t0 = ImGui::GetTime();
        const size_t idx = (size_t)(&it - g_items.data());
        g_recent.erase(std::remove_if(g_recent.begin(), g_recent.end(), [&](const Recent& r) { return r.idx == idx; }), g_recent.end());
        g_recent.insert(g_recent.begin(), Recent { idx, qty });
        if (g_recent.size() > 5) {
            g_recent.pop_back();
        }
    } else {
        g.message = tx("İstek yazılamadı: oyun klasörüne yazma izni yok.", "Could not write the request: the game folder is not writable.");
    }
}

// Why giving is off right now, "" when it can go.
std::string blocker()
{
    if (g.loader != mgr::LoaderState::Installed) {
        return tx("Mod loader kurulu değil ya da eski: önce loader'ı kur.", "The mod loader is missing or old: install the loader first.");
    }
    if (g.eac.state != mgr::EacState::Off) {
        return tx("Easy Anti-Cheat açık: loader oyunda çalışmaz. Önce EAC'yi kapat.", "Easy Anti-Cheat is on: the loader does not run in the game. Turn EAC off first.");
    }
    if (!g.running) {
        return tx("Oyun açık değil. Oyunu Başlat ile aç ve bir karakterle oyuna gir.", "The game is not running. Start it with Start Game and load a character.");
    }
    std::error_code ec;
    if (!fs::is_directory(request_dir(), ec)) {
        return tx("Oyundaki loader bu özelliği tanımıyor: oyunu yeni loader ile yeniden başlat.", "The loader in the running game does not support this: restart the game with the new loader.");
    }
    return "";
}

// The item a part model belongs to: same in-game name, armor or weapon by the file's prefix. Null for hair, faces,
// the bare body, characters and models the name table does not know.
const Item* item_for_model(const fs::path& file)
{
    const std::string name = mgr::equipment_name(file);
    if (name.empty()) {
        return nullptr;
    }
    const char kind = _wcsnicmp(file.filename().c_str(), L"wp_", 3) == 0 ? 'W' : 'A';
    for (const Item& it : g_items) {
        if (it.kind == kind && it.name == name) {
            return &it;
        }
    }
    return nullptr;
}


ImU32 with_alpha(ImU32 c, int a)
{
    return (c & 0x00FFFFFF) | ((ImU32)a << 24);
}

ImU32 kind_color(char k)
{
    switch (k) {
    case 'W': return ui::col::red;
    case 'A': return ui::col::info;
    case 'T': return ui::col::green;
    case 'S': return ui::col::orange;
    default: return ui::col::accent;
    }
}

// A value that starts at 0 the first time a key is seen and eases up to 1: something that has just appeared fades in.
float appear(ImGuiID key, float rate = 12.0f)
{
    ImGuiStorage* st = ImGui::GetStateStorage();
    if (st->GetFloat(key, -1.0f) < 0.0f) {
        st->SetFloat(key, 0.0f);
    }
    return ui::ease(key, 1.0f, rate);
}

// Small line icons in one stroke weight, drawn around c; s is half the box they live in.
void kind_icon(ImDrawList* dl, ImVec2 c, float s, char kind, ImU32 col, float th)
{
    const float k = s / 12.0f;
    const auto P = [&](float x, float y) { return ImVec2(c.x + x * k, c.y + y * k); };
    switch (kind) {
    case 'W': // sword: blade, guard, grip
        dl->AddTriangleFilled(P(-2.2f, -7), P(2.2f, -7), P(0, -12), col);
        dl->AddLine(P(0, -7), P(0, 5), col, th);
        dl->AddLine(P(-5.5f, 3), P(5.5f, 3), col, th);
        dl->AddLine(P(0, 5), P(0, 10), col, th);
        break;
    case 'A': { // shield
        const ImVec2 pts[5] = { P(-8, -8), P(8, -8), P(8, 2), P(0, 11), P(-8, 2) };
        dl->AddPolyline(pts, 5, col, ImDrawFlags_Closed, th);
        dl->AddLine(P(-8, -3), P(8, -3), col, th * 0.7f);
        break;
    }
    case 'T': // ring with a stone
        dl->AddCircle(P(0, 3), 7.0f * k, col, 22, th);
        ui::diamond(dl, P(0, -8), 3.4f * k, col);
        break;
    case 'S': // flame
        dl->PathClear();
        dl->PathLineTo(P(0, -11));
        dl->PathBezierCubicCurveTo(P(8, -3), P(9.5f, 5), P(0, 11), 14);
        dl->PathBezierCubicCurveTo(P(-9.5f, 5), P(-8, -3), P(0, -11), 14);
        dl->PathStroke(col, ImDrawFlags_Closed, th);
        dl->AddLine(P(0, 1), P(0, 6), col, th * 0.8f);
        break;
    default: // flask
        dl->AddCircle(P(0, 4), 6.5f * k, col, 22, th);
        dl->AddLine(P(-3, -1.5f), P(-3, -8), col, th);
        dl->AddLine(P(3, -1.5f), P(3, -8), col, th);
        dl->AddLine(P(-5, -8), P(5, -8), col, th);
        break;
    }
}

// The picked item's emblem: a ring of ticks that turns slowly, two nested diamonds, the kind's icon in the middle.
// pop (0.5 .. 1.1) scales it: it settles on a spring each time a new item is picked.
void medallion(ImDrawList* dl, ImVec2 c, float R, char kind, float pop, float alpha)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    const ImU32 kc = kind_color(kind);
    const float t = ui::animations ? (float)ImGui::GetTime() : 0.0f;
    const float r = R * pop;
    for (int i = 0; i < 48; ++i) {
        const float a = i * 6.2831853f / 48.0f + t * 0.10f;
        const bool major = i % 6 == 0;
        const float r0 = r * (major ? 0.86f : 0.92f), r1 = r * 0.99f;
        dl->AddLine(ImVec2(c.x + std::cos(a) * r0, c.y + std::sin(a) * r0), ImVec2(c.x + std::cos(a) * r1, c.y + std::sin(a) * r1),
            ui::with_alpha(major ? ui::col::accent : ui::col::frame, (major ? 0.55f : 0.30f) * alpha), 1.0f);
    }
    const auto quad = [&](float rad, ImU32 col, float th) {
        dl->AddQuad(ImVec2(c.x, c.y - rad), ImVec2(c.x + rad, c.y), ImVec2(c.x, c.y + rad), ImVec2(c.x - rad, c.y), col, th);
    };
    for (int i = 0; i < 3; ++i) { // light behind the stone
        ui::diamond(dl, c, r * (0.62f + 0.07f * i), ui::with_alpha(kc, (0.07f - 0.02f * i) * alpha));
    }
    ui::diamond(dl, c, r * 0.60f, ui::with_alpha(IM_COL32(0x08, 0x08, 0x07, 255), 0.95f * alpha));
    ui::diamond(dl, c, r * 0.60f, ui::with_alpha(kc, (0.14f + 0.05f * std::sin(t * 1.7f)) * alpha)); // the stone breathes
    quad(r * 0.60f, ui::with_alpha(kc, 0.80f * alpha), std::fmax(1.0f, u));
    quad(r * 0.72f, ui::with_alpha(ui::col::frame, 0.70f * alpha), 1.0f);
    kind_icon(dl, c, r * 0.30f, kind, ui::with_alpha(ui::mix(kc, ui::col::gold, 0.35f), alpha), std::fmax(1.5f, 1.6f * u));
}

// A short rule with a gem in the middle, fading out toward both ends.
void rule(float width, float u)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float y = p.y + 6 * u, mid = p.x + width * 0.5f;
    dl->AddRectFilledMultiColor(ImVec2(p.x, y), ImVec2(mid - 8 * u, y + 1), 0, ui::with_alpha(ui::col::frame, 0.6f), ui::with_alpha(ui::col::frame, 0.6f), 0);
    dl->AddRectFilledMultiColor(ImVec2(mid + 8 * u, y), ImVec2(p.x + width, y + 1), ui::with_alpha(ui::col::frame, 0.6f), 0, 0, ui::with_alpha(ui::col::frame, 0.6f));
    ui::diamond(dl, ImVec2(mid, y + 0.5f), 3 * u, ui::with_alpha(ui::col::accent, 0.8f));
    ImGui::Dummy(ImVec2(width, 12 * u));
}

// Wrapped text with a little air between the lines (the face's own line height is tight). Draws at the cursor and
// moves past it; with draw = false it only measures. Returns the height.
float paragraph(const char* text, float width, ImU32 color, float leading, bool draw = true)
{
    ImFont* f = ImGui::GetFont();
    const float fs = ImGui::GetFontSize(), scale = fs / f->FontSize;
    const char* end = text + strlen(text);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float y = p.y;
    for (const char* s = text; s < end;) {
        const char* e = f->CalcWordWrapPositionA(scale, s, end, width);
        e = e > s ? e : s + 1;
        const char* t = e;
        while (t > s && t[-1] == ' ') {
            --t;
        }
        if (draw) {
            dl->AddText(f, fs, ImVec2(p.x, y), color, s, t);
        }
        y += fs + leading;
        for (s = e; s < end && *s == ' ';) {
            ++s;
        }
    }
    const float h = y - p.y - leading;
    if (draw) {
        ImGui::Dummy(ImVec2(width, h));
    }
    return h;
}

// A line of status: a gem in the state's colour, then wrapped text; it fades in whenever its words change.
void status_line(ImU32 color, const std::string& text, float u)
{
    const float a = appear(ImGui::GetID(text.c_str()));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ui::diamond(dl, ImVec2(p.x + 5 * u, p.y + ImGui::GetFontSize() * 0.55f), 3.4f * u, ui::with_alpha(color, a));
    ImGui::SetCursorScreenPos(ImVec2(p.x + 18 * u, p.y));
    const bool tinted = color == ui::col::green || color == ui::col::orange;
    paragraph(text.c_str(), w - 18 * u, ui::with_alpha(tinted ? color : ui::col::text, a), 5 * u);
}

// "- 12 +": one cut-corner box. Hold a side to repeat; the wheel works over the number. The number rolls to its
// new value instead of snapping, whatever changed it.
void stepper(int* v, int lo, int hi, float width, float u)
{
    const float fh = ImGui::GetFrameHeight();
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + width, p0.y + fh);
    const ImGuiID key = ImGui::GetID("##stepper");
    ImGuiStorage* st = ImGui::GetStateStorage();
    ImGui::PushID((int)key);
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    ImGui::SetCursorScreenPos(p0);
    const bool dec = ImGui::InvisibleButton("dec", ImVec2(fh, fh));
    const bool dec_hot = ImGui::IsItemHovered(), dec_held = ImGui::IsItemActive();
    const ImGuiID dec_id = ImGui::GetItemID();
    ImGui::SetCursorScreenPos(ImVec2(p1.x - fh, p0.y));
    const bool inc = ImGui::InvisibleButton("inc", ImVec2(fh, fh));
    const bool inc_hot = ImGui::IsItemHovered(), inc_held = ImGui::IsItemActive();
    const ImGuiID inc_id = ImGui::GetItemID();
    ImGui::PopItemFlag();
    ImGui::SetCursorScreenPos(ImVec2(p0.x + fh, p0.y));
    ImGui::InvisibleButton("mid", ImVec2(std::fmax(1.0f, width - fh * 2), fh));
    const float wheel = ImGui::IsItemHovered() ? ImGui::GetIO().MouseWheel : 0.0f;
    ImGui::PopID();

    *v = std::clamp(*v - (dec ? 1 : 0) + (inc ? 1 : 0) + (wheel > 0 ? 1 : wheel < 0 ? -1 : 0), lo, hi);
    const int shown = (int)st->GetFloat(key + 4, (float)*v);
    if (shown != *v) { // changed here or elsewhere: the old number rolls out
        st->SetFloat(key + 1, (float)shown);
        st->SetFloat(key + 2, (float)ImGui::GetTime());
        st->SetFloat(key + 3, *v > shown ? 1.0f : -1.0f);
    }
    st->SetFloat(key + 4, (float)*v);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float dh = ui::ease(dec_id + 31, dec_hot && *v > lo ? 1.0f : 0.0f, 22.0f, false);
    const float ih = ui::ease(inc_id + 31, inc_hot && *v < hi ? 1.0f : 0.0f, 22.0f, false);
    ui::chamfer_rect(dl, p0, p1, 5 * u, with_alpha(ui::col::card_foot, 255), with_alpha(ui::col::frame, 150));
    dl->AddRectFilled(p0 + ImVec2(1, 1), ImVec2(p0.x + fh, p1.y - 1), ui::with_alpha(ui::col::accent, 0.13f * dh));
    dl->AddRectFilled(ImVec2(p1.x - fh, p0.y + 1), p1 - ImVec2(1, 1), ui::with_alpha(ui::col::accent, 0.13f * ih));
    dl->AddLine(ImVec2(p0.x + fh, p0.y + 5 * u), ImVec2(p0.x + fh, p1.y - 5 * u), ui::with_alpha(ui::col::frame, 0.35f), 1.0f);
    dl->AddLine(ImVec2(p1.x - fh, p0.y + 5 * u), ImVec2(p1.x - fh, p1.y - 5 * u), ui::with_alpha(ui::col::frame, 0.35f), 1.0f);
    const float my = (p0.y + p1.y) * 0.5f;
    const auto sign = [&](float cx, bool plus, float hot, bool held, bool ok) {
        const float s = 5.5f * u * (held ? 0.82f : 1.0f);
        const ImU32 c = ui::with_alpha(ui::mix(ui::col::text2, ui::col::accent_hot, hot), ok ? 1.0f : 0.3f);
        dl->AddLine(ImVec2(cx - s, my), ImVec2(cx + s, my), c, std::fmax(1.5f, 1.6f * u));
        if (plus) {
            dl->AddLine(ImVec2(cx, my - s), ImVec2(cx, my + s), c, std::fmax(1.5f, 1.6f * u));
        }
    };
    sign(p0.x + fh * 0.5f, false, dh, dec_held, *v > lo);
    sign(p1.x - fh * 0.5f, true, ih, inc_held, *v < hi);

    // The number, rolling: the old one leaves upward (or downward) while the new one comes in from the other side.
    ImFont* f = ui::title_font();
    const float age = (float)ImGui::GetTime() - st->GetFloat(key + 2, -10.0f);
    const float e = ui::animations ? std::clamp(age / 0.16f, 0.0f, 1.0f) : 1.0f;
    const float eo = 1.0f - (1.0f - e) * (1.0f - e) * (1.0f - e);
    const float dir = st->GetFloat(key + 3, 1.0f), travel = fh * 0.6f;
    dl->PushClipRect(ImVec2(p0.x + fh + 1, p0.y + 1), ImVec2(p1.x - fh - 1, p1.y - 1), true);
    const auto draw_num = [&](int n, float dy, float alpha) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d", n);
        const ImVec2 ts = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, buf);
        dl->AddText(f, f->FontSize, ImVec2((p0.x + p1.x - ts.x) * 0.5f, my - ts.y * 0.5f + dy), ui::with_alpha(ui::col::gold, alpha), buf);
    };
    if (e < 1.0f) {
        draw_num((int)st->GetFloat(key + 1, (float)*v), -dir * travel * eo, 1.0f - eo);
        draw_num(*v, dir * travel * (1.0f - eo), eo);
    } else {
        draw_num(*v, 0, 1.0f);
    }
    dl->PopClipRect();
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(ImVec2(width, fh));
}

// A quick amount: a small cut-corner tag, gold when it is the current amount.
bool qty_chip(const char* label, bool active, float u)
{
    ImGui::PushFont(ui::small_font());
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const ImVec2 size(ts.x + 20 * u, ImGui::GetFrameHeight() * 0.78f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1 = p0 + size;
    const bool clicked = ImGui::InvisibleButton(label, size);
    const float hot = ui::ease(ImGui::GetItemID() + 11, ImGui::IsItemHovered() ? 1.0f : 0.0f, 22.0f, false);
    const float on = ui::ease(ImGui::GetItemID() + 12, active ? 1.0f : 0.0f, 20.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ui::chamfer_rect(dl, p0, p1, 4 * u, ui::with_alpha(ui::col::accent, 0.16f * on + 0.05f * hot),
        ui::with_alpha(ui::mix(ui::col::frame, ui::col::accent, std::fmax(on, hot * 0.6f)), 0.35f + 0.6f * on));
    dl->AddText(ImVec2(p0.x + (size.x - ts.x) * 0.5f, p0.y + (size.y - ts.y) * 0.5f), ui::mix(ui::col::text2, ui::col::accent_hot, std::fmax(on, hot * 0.7f)), label);
    ImGui::PopFont();
    return clicked;
}

// The category row of the list: a title and its count each, and a gold line under the open one that glides to the next
// on a spring. Returns true when another was picked.
bool category_bar(float u)
{
    const float fh = ImGui::GetFrameHeight();
    const float avail = ImGui::GetContentRegionAvail().x;
    ImFont* sf = ui::small_font();
    const float gap = 20 * u, cgap = 6 * u;
    float lw[6], cw[6], total = -gap;
    char cnt[6][16];
    for (int c = 0; c < 6; ++c) {
        snprintf(cnt[c], sizeof(cnt[c]), "%d", g_kind_count[c]);
        lw[c] = ImGui::CalcTextSize(tx(kKinds[c].tr, kKinds[c].en)).x;
        cw[c] = sf->CalcTextSizeA(sf->FontSize, FLT_MAX, 0, cnt[c]).x;
        total += lw[c] + cgap + cw[c] + gap;
    }
    const bool counts = total <= avail; // too narrow: the titles go without their counts
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImGuiID id = ImGui::GetID("##cats");
    bool changed = false;
    float x = p0.x, ux = p0.x, uw = 0;
    const float ty = p0.y + (fh - ImGui::GetFontSize()) * 0.5f;
    for (int c = 0; c < 6; ++c) {
        const float w = lw[c] + (counts ? cgap + cw[c] : 0);
        ImGui::SetCursorScreenPos(ImVec2(x - 6 * u, p0.y));
        ImGui::PushID(c);
        const bool clicked = ImGui::InvisibleButton("cat", ImVec2(w + 12 * u, fh));
        const bool hot = ImGui::IsItemHovered();
        const ImGuiID hid = ImGui::GetItemID();
        ImGui::PopID();
        if (hot) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        const bool active = g_filter == c;
        const float lit = std::fmax(ui::ease(hid + 1, active ? 1.0f : 0.0f, 16.0f), ui::ease(hid + 2, hot ? 1.0f : 0.0f, 22.0f, false));
        dl->AddText(ImVec2(x, ty - 1.2f * u * lit), ui::mix(ui::col::text2, active ? ui::col::gold : ui::col::text, lit), tx(kKinds[c].tr, kKinds[c].en));
        if (counts) {
            dl->AddText(sf, sf->FontSize, ImVec2(x + lw[c] + cgap, ty + (ImGui::GetFontSize() - sf->FontSize) * 0.5f),
                ui::with_alpha(ui::mix(ui::col::text2, ui::col::accent, lit), 0.55f + 0.35f * lit), cnt[c]);
        }
        if (active) {
            ux = x;
            uw = w;
        }
        if (clicked && !active) {
            g_filter = c;
            changed = true;
        }
        x += w + gap;
    }
    // How many were found, at the right end when there is room.
    char found[32];
    snprintf(found, sizeof(found), tx("%zu eşya", "%zu items"), g_found.size());
    const float fw = sf->CalcTextSizeA(sf->FontSize, FLT_MAX, 0, found).x;
    if (x + 12 * u < p0.x + avail - fw) {
        dl->AddText(sf, sf->FontSize, ImVec2(p0.x + avail - fw, ty + (ImGui::GetFontSize() - sf->FontSize) * 0.5f), ui::col::text2, found);
    }
    // The rail and the gliding bar: the end it travels toward runs ahead, the other trails.
    const float y = p0.y + fh + 2 * u;
    dl->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + avail, y), ui::with_alpha(ui::col::frame, 0.35f), 1.0f);
    ui::stretch_bar(id, ux, ux + uw, y);
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(ImVec2(avail, fh + 4 * u));
    return changed;
}

// Hex code of an item's id, as the loader sees it.
std::string code_of(uint32_t id)
{
    char b[16];
    snprintf(b, sizeof(b), "%08X", id);
    return b;
}

void pick_first()
{
    g_picked = g_found.empty() ? -1 : (int)g_found[0];
}

// Moves the pick up or down the found list by d rows (keyboard), bringing it into view.
void step_pick(int d)
{
    if (g_found.empty()) {
        return;
    }
    int at = -1;
    for (size_t r = 0; r < g_found.size(); ++r) {
        if ((int)g_found[r] == g_picked) {
            at = (int)r;
            break;
        }
    }
    at = std::clamp(at < 0 ? (d > 0 ? 0 : (int)g_found.size() - 1) : at + d, 0, (int)g_found.size() - 1);
    g_picked = (int)g_found[at];
    g_scroll_to = true;
}

} // namespace

void draw_give_model(const std::vector<fs::path>& model_files, size_t shown, float width)
{
    if (g_items.empty()) {
        load_items();
        search();
    }
    const Item* it = item_for_model(model_files[shown]);
    std::vector<const Item*> all; // one of each item the mod's models belong to (a whole armor set at once)
    for (const auto& file : model_files) {
        const Item* x = item_for_model(file);
        if (x && std::find(all.begin(), all.end(), x) == all.end()) {
            all.push_back(x);
        }
    }
    const std::string off = blocker();
    const std::string why = it ? off : tx("Bu modelin eşya listesinde karşılığı yok.", "This model has no matching entry in the item list.");
    static fs::path sent_all_for; // the mod (its first model) the last "give all" was for
    const bool many = all.size() > 1;
    const float each = many ? (width - ImGui::GetStyle().ItemSpacing.x) * 0.5f : width;
    ui::set_next_button_width(each);
    if (ui::primary_button(tx("Karaktere ver", "Give to character"), why.empty())) {
        send_request(*it, 1);
        sent_all_for.clear();
    }
    if (many) {
        ImGui::SameLine();
        const std::string label = tx("Hepsini ver (", "Give all (") + std::to_string(all.size()) + ")###give_all";
        ui::set_next_button_width(each);
        if (ui::button(label.c_str(), off.empty())) {
            for (const Item* x : all) {
                send_request(*x, 1);
            }
            g_sent = std::to_string(all.size()) + tx(" eşya", " items");
            g_sent_id = 0;
            sent_all_for = model_files.front();
        }
    }
    const bool gave_all = off.empty() && sent_all_for == model_files.front() && g_sent_id == 0;
    if (gave_all || (why.empty() && it && g_sent_id == it->id)) {
        const bool waiting = pending_requests() > 0;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(waiting ? ui::col::text2 : ui::col::green));
        ImGui::TextWrapped("%s", waiting ? tx("İstek bekliyor: karakter yüklenince verilecek.", "Request waiting: it will be given when the character loads.")
                : gave_all ? tx("Hepsi verildi. Envanterine bak.", "All given. Check your inventory.") : tx("Verildi. Envanterine bak.", "Given. Check your inventory."));
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    } else if (!why.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
        ui::text2(why.c_str());
        ImGui::PopTextWrapPos();
    }
}

namespace {

// Left: search, the categories and the list of what was found.
void items_list(float width, float height)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    ui::begin_card("items_list", ImVec2(width, height));
    const ImGuiStyle& st = ImGui::GetStyle();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string why = blocker();

    // Search: a magnifier on the left, a clear mark on the right, and a gold line growing along the foot while typing.
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(38 * u, st.FramePadding.y));
    ImGui::SetNextItemWidth(-FLT_MIN);
    const ImVec2 f0 = ImGui::GetCursorScreenPos();
    if (want_search_focus) {
        want_search_focus = false;
        ImGui::SetKeyboardFocusHere();
    }
    if (ImGui::InputTextWithHint("##q", tx("Eşya ara: Astrologer Gloves, Smithing Stone…", "Search items: Astrologer Gloves, Smithing Stone…"), g_query, sizeof(g_query))) {
        search();
        pick_first();
    }
    const bool typing = ImGui::IsItemActive();
    const ImVec2 f1 = ImGui::GetItemRectMax();
    const ImGuiID fid = ImGui::GetItemID();
    ImGui::PopStyleVar();
    if (typing) {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
            step_pick(1);
        } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
            step_pick(-1);
        } else if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) {
            step_pick(8);
        } else if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) {
            step_pick(-8);
        } else if ((ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) && why.empty() && g_picked >= 0) {
            send_request(g_items[g_picked], g_qty);
        }
    }
    const float fa = ui::ease(fid + 31, typing ? 1.0f : 0.0f, 16.0f, false);
    const ImVec2 mc(f0.x + 19 * u, (f0.y + f1.y) * 0.5f - 1.5f * u);
    const ImU32 mcol = ui::mix(ui::col::text2, ui::col::accent_hot, fa);
    dl->AddCircle(mc, 5.2f * u, mcol, 20, std::fmax(1.4f, 1.5f * u));
    dl->AddLine(mc + ImVec2(3.8f, 3.8f) * u, mc + ImVec2(8.4f, 8.4f) * u, mcol, std::fmax(1.5f, 1.7f * u));
    if (fa > 0.01f) {
        const float cx = (f0.x + f1.x) * 0.5f, half = (f1.x - f0.x) * 0.5f * fa;
        dl->AddRectFilledMultiColor(ImVec2(cx - half, f1.y - 2), ImVec2(cx, f1.y), 0, ui::with_alpha(ui::col::accent, 0.9f * fa), ui::with_alpha(ui::col::accent, 0.9f * fa), 0);
        dl->AddRectFilledMultiColor(ImVec2(cx, f1.y - 2), ImVec2(cx + half, f1.y), ui::with_alpha(ui::col::accent, 0.9f * fa), 0, 0, ui::with_alpha(ui::col::accent, 0.9f * fa));
    }
    if (g_query[0]) {
        const ImVec2 xc(f1.x - 18 * u, (f0.y + f1.y) * 0.5f);
        const bool over = ImGui::IsMouseHoveringRect(xc - ImVec2(12, 12) * u, xc + ImVec2(12, 12) * u);
        const float xh = ui::ease(fid + 32, over ? 1.0f : 0.0f, 22.0f, false);
        const ImU32 xcol = ui::mix(ui::col::text2, ui::col::accent_hot, xh);
        dl->AddLine(xc - ImVec2(4, 4) * u, xc + ImVec2(4, 4) * u, xcol, std::fmax(1.4f, 1.5f * u));
        dl->AddLine(xc + ImVec2(-4, 4) * u, xc + ImVec2(4, -4) * u, xcol, std::fmax(1.4f, 1.5f * u));
        if (over) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                g_query[0] = 0;
                search();
                pick_first();
            }
        }
    }
    ImGui::Dummy(ImVec2(0, 6 * u));

    if (category_bar(u)) {
        search();
        pick_first();
    }
    ImGui::Dummy(ImVec2(0, 2 * u));

    // The list. Rows rise in one after another whenever the list changes.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(st.ItemSpacing.x, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("item_list", ImVec2(0, 0), false);
    ImDrawList* ldl = ImGui::GetWindowDrawList();
    const double now = ImGui::GetTime();
    if (g_found.empty()) {
        const char* msg = g_items.empty() ? tx("Eşya listesi yüklenemedi.", "Could not load the item list.") : tx("Aramana uyan eşya yok.", "No items match your search.");
        const char* hint = g_items.empty() ? "" : tx("Yazımı kontrol et ya da başka bir kategori seç.", "Check the spelling or pick another category.");
        const float w = ImGui::GetContentRegionAvail().x;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ui::diamond(ldl, ImVec2(at.x + w * 0.5f, at.y + 40 * u), 7 * u, ui::with_alpha(ui::col::frame, 0.5f));
        ui::diamond(ldl, ImVec2(at.x + w * 0.5f, at.y + 40 * u), 3 * u, ui::with_alpha(ui::col::accent, 0.7f));
        ImGui::SetCursorPos(ImVec2((w - ImGui::CalcTextSize(msg).x) * 0.5f, ImGui::GetCursorPosY() + 62 * u));
        ImGui::TextUnformatted(msg);
        ImGui::PushFont(ui::small_font());
        ImGui::SetCursorPosX((w - ImGui::CalcTextSize(hint).x) * 0.5f);
        ui::text2(hint);
        ImGui::PopFont();
    }
    const float row_h = 40 * u;
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
    int sel_row = -1;
    if (g_scroll_to) {
        for (size_t r = 0; r < g_found.size(); ++r) {
            if ((int)g_found[r] == g_picked) {
                sel_row = (int)r;
                break;
            }
        }
    }
    ImGuiListClipper clip;
    clip.Begin((int)g_found.size(), row_h);
    if (sel_row >= 0) {
        clip.IncludeItemByIndex(sel_row);
    }
    ImFont* sf = ui::small_font();
    while (clip.Step()) {
        for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
            const int i = (int)g_found[r];
            const Item& it = g_items[i];
            const bool sel = g_picked == i;
            ImGui::PushID(i);
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            if (r == sel_row) {
                ImGui::SetScrollHereY(0.5f);
                g_scroll_to = false;
            }
            if (ImGui::Selectable("##row", false, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, row_h))) {
                g_picked = i;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && why.empty()) {
                    send_request(it, g_qty);
                }
            }
            const ImVec2 p1(p0.x + ImGui::GetItemRectSize().x, p0.y + row_h);
            const float hot = ui::ease(ImGui::GetItemID() + 21, ImGui::IsItemHovered() ? 1.0f : 0.0f, 25.0f, false);
            const float on = ui::ease(ImGui::GetItemID() + 22, sel ? 1.0f : 0.0f, 16.0f);
            const float enter = ui::animations ? std::clamp((float)(now - g_list_t0) / 0.26f - std::min(r, 14) * 0.07f, 0.0f, 1.0f) : 1.0f;
            const float e = 1.0f - (1.0f - enter) * (1.0f - enter) * (1.0f - enter);
            const float dx = (1.0f - e) * 14 * u;
            const float mid = (p0.y + p1.y) * 0.5f;
            if (hot > 0.001f) {
                ldl->AddRectFilledMultiColor(ImVec2(p0.x, p0.y + 1), ImVec2(p0.x + (p1.x - p0.x) * 0.85f, p1.y - 1), ui::with_alpha(ui::col::text, 0.05f * hot * e), 0, 0, ui::with_alpha(ui::col::text, 0.05f * hot * e));
            }
            if (on > 0.001f) {
                const float half = (row_h * 0.5f - 1) * on;
                ldl->AddRectFilledMultiColor(ImVec2(p0.x, mid - half), ImVec2(p0.x + (p1.x - p0.x) * 0.7f, mid + half), ui::with_alpha(ui::col::accent, 0.14f * on), 0, 0, ui::with_alpha(ui::col::accent, 0.14f * on));
                ldl->AddRectFilled(ImVec2(p0.x, mid - half), ImVec2(p0.x + 2, mid + half), ui::with_alpha(ui::col::accent, on));
                ui::diamond(ldl, ImVec2(p0.x + 2, mid), 4 * u * on, ui::with_alpha(ui::col::accent_hot, on));
            }
            ldl->AddLine(ImVec2(p0.x + 12 * u, p1.y - 0.5f), ImVec2(p1.x - 12 * u, p1.y - 0.5f), ui::with_alpha(ui::col::frame, 0.10f * e), 1.0f);
            // Icon, name, kind.
            const ImU32 kc = kind_color(it.kind);
            kind_icon(ldl, ImVec2(p0.x + 26 * u + dx, mid), 8.5f * u, it.kind, ui::with_alpha(ui::mix(ui::col::text2, kc, 0.55f + 0.45f * std::fmax(on, hot)), e * (0.75f + 0.25f * on)), std::fmax(1.2f, 1.3f * u));
            const char* kn = kind_name(it.kind);
            const float kw = sf->CalcTextSizeA(sf->FontSize, FLT_MAX, 0, kn).x;
            ldl->AddText(sf, sf->FontSize, ImVec2(p1.x - 16 * u - kw + dx, mid - sf->FontSize * 0.5f), ui::with_alpha(ui::mix(ui::col::text2, kc, 0.5f * std::fmax(on, hot)), e * 0.9f), kn);
            const float nx = p0.x + 48 * u + dx;
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * e);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::mix(ui::col::text, ui::col::gold, on)));
            ImGui::SetCursorScreenPos(ImVec2(nx, mid - ImGui::GetTextLineHeight() * 0.5f));
            ui::text_clipped(it.name, p1.x - 24 * u - kw - nx);
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
            ImGui::PopID();
        }
    }
    ImGui::PopStyleColor(3);
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ui::end_card();
}

// Right: the picked item, how many, and the button that gives it.
void items_detail(float height)
{
    const float u = ImGui::GetFontSize() / 17.0f;
    ui::begin_card("item_detail", ImVec2(0, height));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = ImGui::GetContentRegionAvail().x;
    const std::string why = blocker();
    const double now = ImGui::GetTime();
    const Item* it = g_picked >= 0 ? &g_items[g_picked] : nullptr;
    const char* warn = tx("Yalnızca çevrimdışı oyna: verilen eşyalarla çevrimiçi oynamak ban sebebi olabilir.", "Play offline only: playing online with given items can get you banned.");

    if (!it) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float mark = ImGui::GetFontSize() * 3.2f; // as draw_empty_state draws it on the other tabs
        ImGui::SetCursorScreenPos(ImVec2(at.x + (w - mark) * 0.5f, at.y + 40 * u));
        ui::app_mark(mark, 0.4f);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + 124 * u));
        ImGui::PushFont(ui::title_font());
        const char* t = tx("Bir eşya seç", "Pick an item");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (w - ImGui::CalcTextSize(t).x) * 0.5f);
        ImGui::TextUnformatted(t);
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, 4 * u));
        paragraph(tx("Soldaki listeden seç, adedi ayarla ve Karaktere ver'e bas. Çift tıklarsan hemen verilir; ok tuşları da çalışır.", "Pick from the list on the left, set the amount and press Give to character. Double-click gives it right away; the arrow keys work too."), w, ui::col::text2, 5 * u);
        ImGui::Dummy(ImVec2(0, 14 * u));
        if (!why.empty()) {
            status_line(ui::col::orange, why, u);
        }
        ImGui::PushFont(ui::small_font());
        ImGui::SetCursorPosY(std::fmax(ImGui::GetCursorPosY(), ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - paragraph(warn, w, 0, 4 * u, false)));
        paragraph(warn, w, ui::col::text2, 4 * u);
        ImGui::PopFont();
        ui::end_card();
        return;
    }

    // A new pick: the content rises in and the emblem settles on a spring.
    static int last_pick = -1;
    static double pick_t0 = -10;
    const ImGuiID pk = ImGui::GetID("pick_pop");
    ImGuiStorage* st = ImGui::GetStateStorage();
    if (last_pick != g_picked) {
        last_pick = g_picked;
        pick_t0 = now;
        st->SetFloat(pk, 0.55f);
        st->SetFloat(pk + 1, 0.0f);
    }
    const float pop = ui::spring(pk, 1.0f, 240.0f, 17.0f);
    const float ent = ui::animations ? std::clamp((float)(now - pick_t0) / 0.24f, 0.0f, 1.0f) : 1.0f;
    const float e = 1.0f - (1.0f - ent) * (1.0f - ent) * (1.0f - ent);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * e);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (1.0f - e) * 8 * u);

    // Header: emblem, kind, name, code.
    const ImU32 kc = kind_color(it->kind);
    const float medal = 76 * u;
    const ImVec2 hp = ImGui::GetCursorScreenPos();
    medallion(dl, ImVec2(hp.x + medal * 0.5f, hp.y + medal * 0.5f), medal * 0.5f, it->kind, pop, e);
    ImGui::SetCursorScreenPos(ImVec2(hp.x, hp.y + 6 * u));
    ImGui::Indent(medal + 14 * u);
    {
        ImFont* sf = ui::small_font();
        const std::string cap = upper_tr(kind_name(it->kind));
        ui::tracked_text(dl, sf, sf->FontSize * 0.92f, ImGui::GetCursorScreenPos(), ui::with_alpha(kc, e), cap.c_str(), 1.8f * u);
        ImGui::Dummy(ImVec2(1, sf->FontSize + 4 * u));
        ui::title(it->name, ImGui::GetCursorPosX() + w - medal - 14 * u);
        ImGui::PushFont(sf);
        ui::text2((tx("Kod  ", "Code  ") + code_of(it->id)).c_str());
        ImGui::PopFont();
    }
    ImGui::Unindent(medal + 14 * u);
    ImGui::SetCursorScreenPos(ImVec2(hp.x, std::fmax(ImGui::GetCursorScreenPos().y, hp.y + medal) + 8 * u));
    rule(w, u);

    // Amount.
    {
        stepper(&g_qty, 1, 99, std::fmin(w, 190 * u), u);
        ImGui::Dummy(ImVec2(0, 4 * u));
        static const int presets[] = { 1, 5, 10, 50, 99 };
        for (int k = 0; k < 5; ++k) {
            char lab[8];
            snprintf(lab, sizeof(lab), "×%d", presets[k]);
            if (k) {
                ImGui::SameLine(0, 6 * u);
            }
            if (qty_chip(lab, g_qty == presets[k], u)) {
                g_qty = presets[k];
            }
        }
    }
    ImGui::Dummy(ImVec2(0, 10 * u));

    // The button, and a ring and a sweep over it when a request has just gone out.
    ui::set_next_button_width(w);
    const bool give = ui::primary_button(tx("Karaktere ver", "Give to character"), why.empty());
    const ImVec2 b0 = ImGui::GetItemRectMin(), b1 = ImGui::GetItemRectMax();
    if (give) {
        send_request(*it, g_qty);
    }
    const float age = (float)(now - g_sent_t0);
    if (ui::animations && age >= 0.0f && age < 0.7f && g_sent_id == it->id) {
        const float k = age / 0.7f, out = 1.0f - std::pow(1.0f - k, 3.0f), fade = (1.0f - k) * (1.0f - k);
        dl->AddRect(b0 - ImVec2(1, 1) * (out * 12 * u), b1 + ImVec2(1, 1) * (out * 12 * u), ui::with_alpha(ui::col::accent_hot, 0.7f * fade), 0, 0, 1.5f);
        dl->PushClipRect(b0, b1, true);
        const float sx = b0.x + (b1.x - b0.x + 60 * u) * out - 60 * u;
        dl->AddRectFilledMultiColor(ImVec2(sx, b0.y), ImVec2(sx + 30 * u, b1.y), 0, ui::with_alpha(IM_COL32_WHITE, 0.45f * fade), ui::with_alpha(IM_COL32_WHITE, 0.45f * fade), 0);
        dl->AddRectFilledMultiColor(ImVec2(sx + 30 * u, b0.y), ImVec2(sx + 60 * u, b1.y), ui::with_alpha(IM_COL32_WHITE, 0.45f * fade), 0, 0, ui::with_alpha(IM_COL32_WHITE, 0.45f * fade));
        dl->PopClipRect();
    }
    ImGui::Dummy(ImVec2(0, 8 * u));

    // Status: why it is off, or what is waiting or was sent.
    const size_t waiting = why.empty() ? pending_requests() : 0;
    if (!why.empty()) {
        status_line(ui::col::orange, why, u);
    } else if (waiting) {
        char t[96];
        snprintf(t, sizeof(t), tx("%zu istek bekliyor: karakter yüklenince verilecek.", "%zu request(s) waiting: they will be given when the character loads."), waiting);
        status_line(ui::col::info, t, u);
    } else if (!g_sent.empty()) {
        status_line(ui::col::green, tx("Verildi: ", "Given: ") + g_sent + tx(". Envanterine bak.", ". Check your inventory."), u);
    }

    // Recently given: tap one to pick it again. Only as many as fit above the warning at the foot.
    ImGui::PushFont(ui::small_font());
    const float warn_h = paragraph(warn, w, 0, 4 * u, false);
    ImGui::PopFont();
    const float rh = 26 * u, head_h = ui::small_font()->FontSize + 6 * u + 8 * u;
    const float room = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - ImGui::GetCursorPosY() - warn_h - 14 * u;
    const size_t fit = room > head_h ? std::min<size_t>(3, (size_t)((room - head_h) / rh)) : 0;
    if (fit > 0 && !g_recent.empty()) {
        ImGui::Dummy(ImVec2(0, 8 * u));
        ImFont* sf = ui::small_font();
        ui::tracked_text(dl, sf, sf->FontSize * 0.92f, ImGui::GetCursorScreenPos(), ui::col::text2, tx("SON VERİLENLER", "RECENTLY GIVEN"), 1.8f * u);
        ImGui::Dummy(ImVec2(1, sf->FontSize + 6 * u));
        for (size_t k = 0; k < g_recent.size() && k < fit; ++k) {
            const Recent& rc = g_recent[k];
            const Item& ri = g_items[rc.idx];
            const ImVec2 q0 = ImGui::GetCursorScreenPos();
            ImGui::PushID((int)k);
            if (ImGui::InvisibleButton("recent", ImVec2(w, rh))) {
                g_picked = (int)rc.idx;
            }
            const bool over = ImGui::IsItemHovered();
            const float hv = ui::ease(ImGui::GetItemID() + 21, over ? 1.0f : 0.0f, 22.0f, false);
            ImGui::PopID();
            if (over) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            const float my = q0.y + rh * 0.5f;
            dl->AddRectFilledMultiColor(ImVec2(q0.x, q0.y), ImVec2(q0.x + w, q0.y + rh), ui::with_alpha(ui::col::text, 0.05f * hv), 0, 0, ui::with_alpha(ui::col::text, 0.05f * hv));
            kind_icon(dl, ImVec2(q0.x + 12 * u, my), 6.5f * u, ri.kind, ui::with_alpha(ui::mix(ui::col::text2, kind_color(ri.kind), 0.4f + 0.5f * hv), 0.9f), std::fmax(1.1f, 1.2f * u));
            char q[12];
            snprintf(q, sizeof(q), "×%d", rc.qty);
            const float qw = ImGui::CalcTextSize(q).x;
            dl->AddText(ImVec2(q0.x + w - qw - 6 * u, my - ImGui::GetFontSize() * 0.5f), ui::col::text2, q);
            ImGui::SetCursorScreenPos(ImVec2(q0.x + 28 * u, my - ImGui::GetTextLineHeight() * 0.5f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ui::mix(ui::col::text, ui::col::gold, hv)));
            ui::text_clipped(ri.name, w - 28 * u - qw - 14 * u);
            ImGui::PopStyleColor();
            ImGui::SetCursorScreenPos(ImVec2(q0.x, q0.y + rh));
        }
    }
    ImGui::PopStyleVar(); // content alpha

    // The warning sits at the foot of the panel.
    ImGui::PushFont(ui::small_font());
    ImGui::SetCursorPosY(std::fmax(ImGui::GetCursorPosY() + 10 * u, ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - warn_h));
    paragraph(warn, w, ui::col::text2, 4 * u);
    ImGui::PopFont();
    ui::end_card();
}

} // namespace

void draw_items(float height)
{
    if (g_items.empty()) {
        load_items();
        search();
    }
    draw_split(height, items_list, items_detail);
}
