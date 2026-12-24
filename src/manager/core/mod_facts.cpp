#include "manager/core/mod_facts.h"

#include "manager/lang.h"

#include <algorithm>
#include <map>

namespace mgr {

const char* piece_name(Piece p)
{
    switch (p) {
    case Piece::GameValues: return tx("Oyun değerleri", "Game values");
    case Piece::PlayerAnimations: return tx("Oyuncu animasyonları", "Player animations");
    case Piece::PlayerMoves: return tx("Oyuncu hareketleri", "Player moves");
    case Piece::PlayerBody: return tx("Oyuncu modeli", "Player model");
    case Piece::Weapons: return tx("Silahlar", "Weapons");
    case Piece::Armor: return tx("Zırh ve görünüm", "Armor and looks");
    case Piece::Characters: return tx("Düşmanlar ve karakterler", "Enemies and characters");
    case Piece::Texts: return tx("Yazılar", "Texts");
    case Piece::Menus: return tx("Menü ve simgeler", "Menus and icons");
    case Piece::Maps: return tx("Haritalar", "Maps");
    case Piece::Objects: return tx("Nesneler ve yapılar", "Objects and buildings");
    case Piece::Events: return tx("Olaylar ve görevler", "Events and quests");
    case Piece::Dialogue: return tx("Karakter konuşmaları", "NPC dialogue");
    case Piece::Behavior: return tx("Düşman davranışı", "Enemy behavior");
    case Piece::Effects: return tx("Görsel efektler", "Visual effects");
    case Piece::Sound: return tx("Ses ve müzik", "Sound and music");
    case Piece::Videos: return tx("Videolar", "Videos");
    case Piece::Light: return tx("Işık ve görüntü", "Light and graphics");
    case Piece::Faces: return tx("Yüzler", "Faces");
    case Piece::Cutscenes: return tx("Ara sahneler", "Cutscenes");
    case Piece::Other: break;
    }
    return tx("Diğer dosyalar", "Other files");
}

std::optional<Piece> piece_of(const fs::path& rel)
{
    const std::wstring all = normalize_rel(rel.native()); // lower case, backslashes
    const size_t cut = all.find(L'\\'), last = all.rfind(L'\\');
    const std::wstring top = cut == std::wstring::npos ? L"" : all.substr(0, cut), name = last == std::wstring::npos ? all : all.substr(last + 1);
    for (const wchar_t* end : { L".disabled", L".txt", L".md", L".url", L".pdf", L".rtf", L".html", L".png", L".jpg", L".jpeg", L".webp", L".gif", L".bak", L"desktop.ini", L"thumbs.db" }) {
        if (name.ends_with(end)) {
            return std::nullopt;
        }
    }
    if (top.empty()) {
        return name == L"regulation.bin" ? Piece::GameValues : Piece::Other;
    }
    if (top == L"chr") {
        return !name.starts_with(L"c0000") ? Piece::Characters : name.find(L".anibnd") != std::wstring::npos ? Piece::PlayerAnimations
            : name.find(L".behbnd") != std::wstring::npos                                                   ? Piece::PlayerMoves
                                                                                                            : Piece::PlayerBody;
    }
    if (top == L"parts") {
        return name.starts_with(L"wp_") ? Piece::Weapons : Piece::Armor;
    }
    if (top == L"script") {
        return name.find(L".talkesdbnd") != std::wstring::npos ? Piece::Dialogue : Piece::Behavior;
    }
    static const std::pair<const wchar_t*, Piece> folders[] = { { L"action", Piece::PlayerMoves }, { L"msg", Piece::Texts }, { L"menu", Piece::Menus },
        { L"font", Piece::Menus }, { L"map", Piece::Maps }, { L"asset", Piece::Objects }, { L"event", Piece::Events }, { L"sfx", Piece::Effects },
        { L"sd", Piece::Sound }, { L"sound", Piece::Sound }, { L"movie", Piece::Videos }, { L"param", Piece::Light }, { L"shader", Piece::Light },
        { L"facegen", Piece::Faces }, { L"cutscene", Piece::Cutscenes }, { L"remo", Piece::Cutscenes } };
    for (const auto& [folder, piece] : folders) {
        if (top == folder) {
            return piece;
        }
    }
    return Piece::Other;
}

std::vector<PieceCount> count_pieces(const std::vector<fs::path>& files)
{
    std::map<Piece, size_t> n;
    for (const auto& f : files) {
        if (const auto p = piece_of(f)) {
            ++n[*p];
        }
    }
    std::vector<PieceCount> out;
    for (const auto& [piece, count] : n) {
        out.push_back({ piece, count });
    }
    const auto rank = [](const PieceCount& c) { return c.piece == Piece::GameValues ? 0 : c.piece == Piece::Other ? 2 : 1; };
    std::stable_sort(out.begin(), out.end(), [&](const PieceCount& a, const PieceCount& b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a.files > b.files;
    });
    return out;
}

ModFacts mod_facts(const fs::path& game_dir, const ModEntry& mod, const std::vector<fs::path>& parts)
{
    ModFacts out;
    std::vector<fs::path> files, from { mod.path };
    from.insert(from.end(), parts.begin(), parts.end());
    for (const auto& p : from) {
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) {
            const auto size = fs::file_size(p, ec);
            out.bytes += ec ? 0 : size;
            continue;
        }
        ec.clear();
        for (fs::recursive_directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code one; // a file that vanishes meanwhile does not end the walk
            if (it->is_regular_file(one)) {
                const auto size = it->file_size(one);
                out.bytes += one ? 0 : size;
                files.push_back(it->path().lexically_relative(p));
            }
        }
    }
    if (mod.kind == ModKind::Files) {
        out.pieces = count_pieces(files);
    }
    const auto sessions = read_session_history(game_dir); // newest first
    out.sessions = sessions.size();
    for (const auto& s : sessions) {
        const auto& names = mod.kind == ModKind::Files ? s.log.files : s.log.loaded;
        if (names.count(mod.name)) {
            out.loaded = s.log.started.substr(0, 16); // without the seconds
            break;
        }
    }
    return out;
}

} // namespace mgr
