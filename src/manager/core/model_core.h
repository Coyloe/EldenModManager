#pragma once
// Reads FromSoftware model files for the 3D viewer: DCX (zlib or Oodle Kraken), BND4 binders, TPF/DDS textures and
// FLVER2 meshes. Read-only; every offset in the files is bounds-checked since mod files are untrusted input.
#include "loader.h"

#include <optional>
#include <span>

namespace mdl {

using Bytes = std::vector<uint8_t>;
using View = std::span<const uint8_t>;

// zlib stream (2-byte header + deflate) with a known output size; nullopt when damaged or larger than expected.
std::optional<Bytes> inflate_zlib(View in, size_t expected_size);
// Only the first bytes of such a stream; in may be cut off behind them.
std::optional<Bytes> inflate_start(View in, size_t size);
// "DCX\0" container: DFLT and ZSTD are unpacked here, KRAK needs the game's own oo2core_6_win64.dll (oodle_dll).
std::optional<Bytes> dcx_decompress(View in, const fs::path& oodle_dll);

struct BinderFile {
    std::string name; // UTF-8, as stored (often a full N:\GR\... path)
    View data;        // into the binder's buffer
};
std::vector<BinderFile> read_bnd4(View in); // empty when not a BND4
uint8_t binder_format(View bnd);            // which fields its file headers have; bnd: at least 0x40 bytes of one

struct Texture {
    struct Mip {
        size_t offset;
        uint32_t pitch; // bytes per row of blocks (BC) or pixels
    };
    std::string name;
    uint32_t width = 0, height = 0;
    uint32_t dxgi = 0; // DXGI_FORMAT, sRGB variants mapped to UNORM (the window's back buffer is not sRGB)
    Bytes pixels;      // whole mip chain
    std::vector<Mip> mips; // only the mips that fit in pixels
};
struct TpfEntry {
    std::string name;
    View dds;
};
std::vector<TpfEntry> read_tpf(View in);
// A DDS file (or a DCX holding one); nullopt for formats the viewer cannot sample.
std::optional<Texture> decode_dds(View dds, const fs::path& oodle_dll);

struct Vertex {
    float pos[3];
    float normal[3];
    float uv[2];
};
struct Part {
    uint32_t first_index = 0, index_count = 0;
    int texture = -1;        // into Model::textures, -1 = untextured
    std::string albedo_name; // TPF name the material asks for ("" when none)
};
struct Model {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices; // triangle list
    std::vector<Part> parts;
    float bbmin[3] {}, bbmax[3] {};
    std::vector<Texture> textures;
};
// FLVER2 (Elden Ring, version 0x2001x): LOD 0 triangles of every mesh, positions, normals and the first UV.
std::optional<Model> read_flver(View in);

// A .partsbnd.dcx / .chrbnd.dcx (plus a .texbnd.dcx beside a chrbnd): mesh + albedo textures. error says why not.
std::optional<Model> load_model(const fs::path& file, const fs::path& oodle_dll, std::string* error);

} // namespace mdl
