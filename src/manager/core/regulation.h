#pragma once
// regulation.bin, the game's table of item, enemy and effect values: AES-256-CBC (the IV is the first 16 bytes) around a
// zstd DCX around a BND4 of .param tables. Mod files are untrusted input: every offset is bounds-checked.
#include "manager/core/model_core.h"

struct Regulation {
    mdl::Bytes iv;           // 16 bytes, reused on write
    mdl::Bytes dcx_header;   // 0x4c bytes, only the two sizes change on write
    int window_log = 0;      // of the original zstd frame; the written one never asks for more
    mdl::Bytes bnd;          // the unpacked binder
    std::string version;     // 8 digits, e.g. "11730034"
};

// nullopt with the reason in error.
std::optional<Regulation> read_regulation(const fs::path& file, std::string& error);
// Writes beside the target first, so a failure never leaves a half file. Empty on success, else the reason.
std::string write_regulation(const fs::path& file, const Regulation& reg);

// Only the version, from the start of the file: cheap enough to ask for every mod. "" when it is no regulation.bin.
std::string regulation_version(const fs::path& file);
// "11730034" -> "1.17.3", as the game shows it; "?" when it is no version.
std::string data_version_name(const std::string& version);
