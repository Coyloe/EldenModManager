// "Kayda karakter ekle": a character of another save file, one on this PC or one from a downloaded package, goes into one of the
// user's own saves (core: save::import_slot). Files are read and written on a worker: 28 MB and twelve checksums each.
#include "manager/lang.h"
#include "app_state.h"
#include "theme.h"
#include "unroll.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <imgui.h>

namespace {

struct ReadSave {
    fs::path path;
    fs::file_time_type stamp;
    std::vector<uint8_t> bytes;
    std::string error;
    std::vector<save::Slot> slots;
    std::vector<std::vector<std::string>> needs; // per slot
};

template <class T> bool done(const std::future<T>& f)
{
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

struct Reader {
    std::future<ReadSave> job;
    ReadSave now;

    // True once now holds this file. Another one can be asked for while it is being read.
    bool get(const fs::path& path)
    {
        if (done(job)) {
            now = job.get();
            for (const auto& s : now.slots) {
                ui::need_glyphs(u8(s.name));
            }
        }
        if (now.path != path && !job.valid()) {
            job = std::async(std::launch::async, [path] {
                ReadSave r;
                std::error_code ec;
                r.path = path;
                r.stamp = fs::last_write_time(path, ec);
                r.bytes = save::read_bytes(path);
                r.error = save::validate_save(r.bytes);
                if (r.error.empty()) {
                    r.slots = save::parse_slots(r.bytes);
                    for (int i = 0; i < (int)r.slots.size(); ++i) {
                        r.needs.push_back(r.slots[i].active ? save::slot_needs(r.bytes, i) : std::vector<std::string> {});
                    }
                }
                return r;
            });
        }
        return now.path == path;
    }
};

Reader g_from, g_to;
size_t g_file = 0;       // of the package's save files
fs::path g_target;       // the user's save it goes into
int g_char = -1, g_slot = -1;
std::string g_error;
std::future<std::string> g_writing;

// The user's save of the same kind: a co-op character goes into the co-op save. Then the game's own, then any.
void choose_target(const fs::path& from)
{
    const auto like = [&](const wchar_t* ext) {
        return std::find_if(g.saves.begin(), g.saves.end(), [&](const save::SaveFile& s) { return _wcsicmp(s.path.extension().c_str(), ext) == 0; });
    };
    auto it = like(from.extension().c_str());
    it = it == g.saves.end() ? like(L".sl2") : it;
    g_target = it != g.saves.end() ? it->path : g.saves.empty() ? fs::path {} : g.saves[0].path;
    g_slot = -1;
}

void begin(const SaveImport& in)
{
    g_from.now = {};
    g_to.now = {};
    g_file = 0;
    g_char = -1;
    g_error.clear();
    rescan_saves();
    choose_target(in.files[0]);
}

void colored(ImU32 color, const std::string& text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(color));
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
}

std::string slot_label(int i)
{
    const save::Slot& s = g_to.now.slots[i];
    return tx("Slot ", "Slot ") + std::to_string(i + 1) + "  ·  " + (s.active ? u8(s.name) + tx("  ·  Level ") + std::to_string(s.level) : std::string(tx("boş", "empty")));
}

void draw_characters_of(const ReadSave& from, float w)
{
    const float u = ImGui::GetFontSize() / 17.0f, row = 46 * u, pad = 10 * u;
    const int n = (int)std::count_if(from.slots.begin(), from.slots.end(), [](const save::Slot& s) { return s.active; });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));
    ImGui::BeginChild("chars", ImVec2(w, row * (float)std::min(n, 5)));
    for (int i = 0; i < (int)from.slots.size(); ++i) {
        const save::Slot& s = from.slots[i];
        if (!s.active) {
            continue;
        }
        ImGui::PushID(i);
        const ImVec2 at = ImGui::GetCursorPos(), p0 = ImGui::GetCursorScreenPos();
        const float inner = ImGui::GetContentRegionAvail().x;
        if (i == g_char) {
            ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + inner, p0.y + row), ui::col::selection);
        }
        if (ImGui::Selectable("##row", false, s.intact ? 0 : ImGuiSelectableFlags_Disabled, ImVec2(inner, row))) {
            g_char = i;
            g_error.clear();
        }
        ui::row_hover(i == g_char);
        const char* const no = tx("Alınamaz", "Cannot be used");
        const float pill = s.intact ? 0 : ui::pill_width(no) + pad;
        const float line = ImGui::GetTextLineHeight(), sub = ui::small_font()->FontSize, top = at.y + (row - line - sub - 2 * u) * 0.5f;
        ImGui::SetCursorPos(ImVec2(at.x + pad, top));
        ui::text_clipped(u8(s.name), inner - 2 * pad - pill);
        ImGui::SetCursorPos(ImVec2(at.x + pad, top + line + 2 * u));
        ImGui::PushFont(ui::small_font());
        ui::text2_clipped(tx("Level ") + std::to_string(s.level) + "  ·  " + std::to_string(s.seconds / 3600) + tx(" sa ", " h ") + std::to_string(s.seconds / 60 % 60) + tx(" dk", " min"), inner - 2 * pad - pill);
        ImGui::PopFont();
        if (!s.intact) {
            ImGui::SetCursorPos(ImVec2(at.x + inner - pill, at.y + (row - ImGui::GetFrameHeight()) * 0.5f));
            ui::pill(no, ui::Tone::Orange);
            ui::item_tooltip(s.why.c_str());
        }
        ImGui::SetCursorPos(ImVec2(at.x, at.y + row));
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

// Where it goes: the user's save, when there are several, and the slot. True when both files are read and a slot is chosen.
bool draw_target(float w)
{
    const char* const save_text = tx("Kayıt", "Save"), * const slot_text = tx("Slot");
    const float column = ui::label_column({ save_text, slot_text });
    const auto own = std::find_if(g.saves.begin(), g.saves.end(), [](const save::SaveFile& s) { return s.path == g_target; });
    if (own == g.saves.end()) {
        colored(ui::col::orange, tx("Senin bir kaydın yok. Oyunu bir kez başlatıp ana menüye gel, kapat ve tekrar dene.", "You have no save of your own yet. Start the game once, go to its main menu, close it and try again."));
        return false;
    }
    ui::row_label(save_text, column);
    ImGui::SetNextItemWidth(w - column);
    if (ui::begin_combo("##into", save_label(*own).c_str())) {
        for (const auto& s : g.saves) {
            if (ImGui::Selectable(save_label(s).c_str(), s.path == g_target)) {
                g_target = s.path;
                g_slot = -1;
                g_error.clear();
            }
        }
        ui::end_combo();
    }
    const bool ready = g_to.get(g_target);
    if (ready && !g_to.now.error.empty()) {
        colored(ui::col::red, g_to.now.error);
        return false;
    }
    if (ready && g_slot < 0) { // the first free one
        const auto& slots = g_to.now.slots;
        const auto free = std::find_if(slots.begin(), slots.end(), [](const save::Slot& s) { return !s.active; });
        g_slot = free == slots.end() ? 0 : (int)(free - slots.begin());
    }
    ui::row_label(slot_text, column);
    ImGui::SetNextItemWidth(w - column);
    if (ui::begin_combo("##slot", ready ? slot_label(g_slot).c_str() : tx("Okunuyor…", "Reading…"))) {
        for (int i = 0; ready && i < save::k_slots; ++i) {
            if (ImGui::Selectable(slot_label(i).c_str(), i == g_slot)) {
                g_slot = i;
                g_error.clear();
            }
        }
        ui::end_combo();
    }
    return ready;
}

void start_writing()
{
    const auto own = std::find_if(g.saves.begin(), g.saves.end(), [](const save::SaveFile& s) { return s.path == g_target; });
    std::error_code ec;
    if (own == g.saves.end() || fs::last_write_time(g_target, ec) != g_to.now.stamp) {
        g_error = tx("Kaydın pencere açıkken değişti (oyun kaydetmiş olabilir); yeniden okundu, tekrar dene.", "Your save changed while this window was open (the game may have saved). It was read again; try once more.");
        g_to.now = {};
        g_slot = -1;
        return;
    }
    g_error.clear();
    g_writing = std::async(std::launch::async, [bytes = g_to.now.bytes, &from = g_from.now.bytes, own = *own, backups = g.backups_root, a = g_char, b = g_slot]() mutable {
        const std::string e = save::import_slot(bytes, from, a, b);
        return e.empty() ? save::save_edits(backups, own, bytes) : e;
    });
}

} // namespace

bool is_save_file(const fs::path& p)
{
    return _wcsicmp(p.extension().c_str(), L".sl2") == 0 || _wcsicmp(p.extension().c_str(), L".co2") == 0;
}

void draw_save_import()
{
    if (!g.imports.empty() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        begin(g.imports.front());
        ImGui::OpenPopup("save_import");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("save_import", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        return;
    }
    if (g.imports.empty()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const SaveImport& in = g.imports.front();
    const float w = ImGui::GetFontSize() * 30, left = ImGui::GetCursorPosX();
    const auto file_name = [&](size_t i) { // inside its package, whose folders tell several apart
        return u8((in.plan.temp.empty() ? in.files[i].filename() : in.files[i].lexically_relative(in.plan.temp)).native());
    };
    bool close = false;
    if (done(g_writing)) {
        g_error = g_writing.get();
        if (g_error.empty()) {
            g.message = u8(g_from.now.slots[g_char].name) + tx(" eklendi: slot ", " was added: slot ") + std::to_string(g_slot + 1)
                + tx(". Kaydın önceki hâli \"düzenleme öncesi\" olarak yedeklendi.", ". The save as it was is kept as the backup \"before edit\".");
            show_character(g_target, g_slot);
            close = true;
        } else {
            g_to.now = {}; // read again: it may have been written to
        }
    }
    const bool writing = g_writing.valid();
    ui::title(tx("Kayda karakter ekle", "Bring in a character"), left + w);
    ImGui::PushTextWrapPos(left + w);
    ImGui::Dummy(ImVec2(w, 0));
    ImGui::BeginDisabled(writing);
    if (in.files.size() == 1) {
        ui::text2_clipped(file_name(0), w);
    } else {
        ImGui::SetNextItemWidth(w);
        if (ui::begin_combo("##file", ui::cut(file_name(g_file), w - ImGui::GetFrameHeight() * 2).c_str())) {
            for (size_t i = 0; i < in.files.size(); ++i) {
                ImGui::PushID((int)i);
                if (ImGui::Selectable(file_name(i).c_str(), i == g_file)) {
                    if (in.files[i].extension() != in.files[g_file].extension()) {
                        choose_target(in.files[i]);
                    }
                    g_file = i;
                    g_char = -1;
                    g_error.clear();
                }
                ImGui::PopID();
            }
            ui::end_combo();
        }
    }
    ImGui::Dummy(ImVec2(0, 2));
    bool can = false;
    if (!g_from.get(in.files[g_file])) {
        ui::text2(tx("Okunuyor…", "Reading…"));
    } else if (const ReadSave& from = g_from.now; !from.error.empty()) {
        colored(ui::col::red, from.error);
    } else if (std::none_of(from.slots.begin(), from.slots.end(), [](const save::Slot& s) { return s.active; })) {
        ui::text2(tx("Bu dosyada karakter yok.", "There is no character in this file."));
    } else {
        for (int i = 0; g_char < 0 && i < (int)from.slots.size(); ++i) {
            g_char = from.slots[i].intact ? i : -1;
        }
        draw_characters_of(from, w);
        ImGui::Dummy(ImVec2(0, 4));
        can = draw_target(w) && g_char >= 0;
        ImGui::Dummy(ImVec2(0, 2));
        if (can && g_to.now.slots[g_slot].active) {
            colored(ui::col::orange, tx("Bu slottaki karakterin üzerine yazılır.", "The character in this slot will be overwritten."));
        }
        if (g_char >= 0 && !from.needs[g_char].empty()) {
            std::string needs;
            for (const auto& n : from.needs[g_char]) {
                needs += (needs.empty() ? "" : ", ") + n;
            }
            ui::text2((tx("Bu karakter şununla kaydedilmiş: ", "This character was saved with: ") + needs + tx(". Sende yoksa oyun onu açmayabilir.", ". If you do not own it, the game may not open the character.")).c_str());
        }
        colored(ui::col::orange, tx("Yalnız çevrimdışı ya da Seamless Co-op ile oyna: indirilmiş kayıtla EAC açıkken oynayıp ban yediğini yazan oyuncular var.",
            "Play it only offline or with Seamless Co-op: players report bans after using a downloaded save with EAC on."));
        ui::text2(tx("Kaydın önce \"düzenleme öncesi\" olarak yedeklenir.", "Your save is first backed up as \"before edit\"."));
    }
    ImGui::EndDisabled();
    if (g.running) {
        colored(ui::col::orange, tx("Oyun açıkken kayıt düzenlenemez.", "Saves cannot be edited while the game is running."));
    }
    if (!g_error.empty()) {
        colored(ui::col::red, g_error);
    }
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, 4));
    const bool over = can && g_to.now.slots[g_slot].active;
    const char* const go = writing ? tx("Ekleniyor…", "Adding…") : over ? tx("Üzerine yaz", "Overwrite") : tx("Ekle", "Add");
    can = can && !g.running && !writing;
    if (over ? ui::danger_button(go, can) : ui::primary_button(go, can)) {
        start_writing();
    }
    ImGui::SameLine();
    if (ui::cancel_button(tx("Vazgeç", "Cancel")) && !writing) {
        close = true;
    }
    if (close) {
        if (g_from.job.valid()) {
            g_from.job.wait(); // it reads a file of the folder that goes now
        }
        mgr::discard_install(in.plan);
        g_from.now = {};
        g_to.now = {};
        g.imports.erase(g.imports.begin());
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}
