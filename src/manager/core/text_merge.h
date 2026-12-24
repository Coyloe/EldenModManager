#pragma once
// Merges several mods' copies of one text file (msg\<language>\*.msgbnd.dcx, a binder of .fmg tables) onto the game's
// own, text by text: a mod's change is whatever differs from the game's file. The earlier mod wins a clash.
#include "manager/core/regulation_merge.h"

// "field" of a clash about a text; the window shows it in the user's language.
inline constexpr char k_text_field[] = "#text";

struct TextSource {
    size_t mod; // index into names and result.changes
    fs::path file;
};

// game: the game's own file, still packed. sources: winner first. Adds changes and clashes to result only on success;
// nullopt with the reason in error. Texts a mod lacks are never removed: it was usually made before they were added.
std::optional<mdl::Bytes> merge_texts(const mdl::Bytes& game, const std::vector<TextSource>& sources, const std::vector<std::string>& names,
    const std::string& language, const fs::path& oodle_dll, MergeResult& result, std::string& error);
