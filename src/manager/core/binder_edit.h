#pragma once
// Writing containers again. rebuild_binder: a BND4 with some of its files changed; regulation.bin's tables and the msgbnd
// text tables share this layout (36-byte file headers, the files after them in header order). Pack: any container of the
// game's folders, with files added as well.
#include "manager/core/model_core.h"

#include <array>
#include <map>

namespace mdl {

struct BinderEntry {
    size_t header, offset, size;
    int32_t id;
    std::string name; // without its folder
};

std::vector<BinderEntry> binder_entries(const Bytes& bnd); // empty when not a BND4
// The layout rebuild_binder can write again.
bool binder_rebuildable(const Bytes& bnd, const std::vector<BinderEntry>& entries);
// Everything before the first file stays as it was; files stay 16-byte aligned. changed: entry index -> new contents.
Bytes rebuild_binder(const Bytes& bnd, const std::vector<BinderEntry>& entries, const std::map<size_t, Bytes>& changed);

// A container taken apart: a BND4 binder, or a TPF texture pack.
struct Pack {
    struct File {
        std::wstring name;                // as stored: the full path in a binder, the bare name in a texture pack
        int32_t id = -1;                  // binders only
        std::array<uint8_t, 4> kind {};   // binder: its flags; texture pack: format, type, mip levels, flags
        View data;                        // into the bytes the pack was opened from, or wherever the caller points it
    };
    bool textures = false;
    Bytes head; // the fixed start; the counts and places in it are filled in on writing
    std::vector<File> files;
};
// nullopt when it is neither, damaged, or has fields the game's own files do not have.
std::optional<Pack> open_pack(View data);
// Written the way the game's own files are. nullopt when it would be too big for one.
std::optional<Bytes> write_pack(const Pack& pack);
// Would write_pack give back exactly the bytes the pack was opened from?
bool same_layout(const Pack& pack, View original);

} // namespace mdl
