#pragma once
// Packs data into a DCX container the way the file it replaces was packed.
#include "manager/core/model_core.h"

namespace mdl {

// header: the first 0x4c bytes of the original file; only its two sizes change. KRAK needs the game's own
// oo2core_6_win64.dll (oodle_dll), ZSTD does not. nullopt for any other kind, or when packing fails.
std::optional<Bytes> dcx_compress(View header, View data, const fs::path& oodle_dll);

} // namespace mdl
