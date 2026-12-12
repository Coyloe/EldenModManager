// 3D viewer readers: inflate, DCX, BND4, TPF/DDS and FLVER on small files built here.
#include "check.h"
#include "manager/core/model_core.h"

#include <cstring>

using namespace mdl;

namespace {

uint32_t adler32(View d)
{
    uint32_t a = 1, b = 0;
    for (uint8_t c : d) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    return b << 16 | a;
}

struct Buf {
    Bytes b;
    size_t size() const { return b.size(); }
    template <class T> void put(size_t off, T v)
    {
        if (b.size() < off + sizeof(T)) b.resize(off + sizeof(T));
        std::memcpy(b.data() + off, &v, sizeof(T));
    }
    void raw(size_t off, const void* p, size_t n)
    {
        if (b.size() < off + n) b.resize(off + n);
        std::memcpy(b.data() + off, p, n);
    }
    size_t utf16(const wchar_t* s) // appends, returns its offset
    {
        const size_t off = b.size();
        raw(off, s, (wcslen(s) + 1) * 2);
        return off;
    }
    void align(size_t n) { b.resize((b.size() + n - 1) / n * n); }
};

Bytes zlib_stored(View d) // one stored block, enough for test files under 64 KB
{
    Bytes z { 0x78, 0x01, 0x01, (uint8_t)d.size(), (uint8_t)(d.size() >> 8), (uint8_t)~d.size(), (uint8_t)(~d.size() >> 8) };
    z.insert(z.end(), d.begin(), d.end());
    const uint32_t a = adler32(d);
    for (int s = 24; s >= 0; s -= 8) z.push_back((uint8_t)(a >> s));
    return z;
}

Bytes dcx_dflt(View d)
{
    const Bytes z = zlib_stored(d);
    Buf o;
    o.raw(0, "DCX\0", 4);
    o.raw(0x18, "DCS\0", 4);
    o.put(0x1c, _byteswap_ulong((uint32_t)d.size()));
    o.put(0x20, _byteswap_ulong((uint32_t)z.size()));
    o.raw(0x24, "DCP\0DFLT", 8);
    o.raw(0x44, "DCA\0", 4);
    o.raw(0x4c, z.data(), z.size());
    return o.b;
}

// BND4 as Elden Ring writes it: format 0x2E (IDs, names, compression fields), UTF-16 names.
Bytes bnd4(const std::vector<std::pair<const wchar_t*, Bytes>>& files)
{
    Buf o;
    o.raw(0, "BND4", 4);
    o.put<uint8_t>(0x0a, 1);
    o.put<int32_t>(0x0c, (int32_t)files.size());
    o.put<int64_t>(0x10, 0x40);
    o.put<int64_t>(0x20, 0x24);
    o.put<uint8_t>(0x30, 1);
    o.put<uint8_t>(0x31, 0x74); // bit-reversed 0x2E
    o.b.resize(0x40 + files.size() * 0x24);
    for (size_t i = 0; i < files.size(); ++i) {
        const size_t h = 0x40 + i * 0x24;
        o.put<uint8_t>(h, 0x40);
        o.put<int32_t>(h + 4, -1);
        o.put<int64_t>(h + 8, (int64_t)files[i].second.size());
        o.put<int64_t>(h + 16, (int64_t)files[i].second.size());
        o.put<int32_t>(h + 0x1c, (int32_t)i);
        o.put<uint32_t>(h + 0x20, (uint32_t)o.utf16(files[i].first));
    }
    for (size_t i = 0; i < files.size(); ++i) {
        o.align(16);
        o.put<uint32_t>(0x40 + i * 0x24 + 0x18, (uint32_t)o.size());
        o.raw(o.size(), files[i].second.data(), files[i].second.size());
    }
    return o.b;
}

Bytes dds_dxt1_4x4()
{
    Buf d;
    d.raw(0, "DDS ", 4);
    d.put<uint32_t>(12, 4);
    d.put<uint32_t>(16, 4);
    d.put<uint32_t>(28, 1);
    d.raw(84, "DXT1", 4);
    d.put<uint64_t>(128, 0x00000000F800F800ull); // one red block
    return d.b;
}

Bytes tpf(const wchar_t* name, const Bytes& dds)
{
    Buf t;
    t.raw(0, "TPF\0", 4);
    t.put<int32_t>(8, 1);
    t.put<uint8_t>(14, 1); // UTF-16 names
    t.b.resize(36);
    t.put<uint32_t>(28, (uint32_t)t.utf16(name));
    t.align(16);
    t.put<uint32_t>(16, (uint32_t)t.size());
    t.put<int32_t>(20, (int32_t)dds.size());
    t.raw(t.size(), dds.data(), dds.size());
    return t.b;
}

// One triangle (LOD 0) plus a LOD 1 face set that must be skipped; material asks for "Body_A.tif" as albedo.
Bytes flver_triangle()
{
    Buf f;
    f.raw(0, "FLVER\0L\0", 8);
    f.put<int32_t>(0x08, 0x2001a);
    f.put<int32_t>(0x18, 1); // materials
    f.put<int32_t>(0x20, 1); // meshes
    f.put<int32_t>(0x24, 1); // vertex buffers
    f.put<uint8_t>(0x49, 1); // unicode
    f.put<int32_t>(0x50, 2); // face sets
    f.put<int32_t>(0x54, 1); // layouts
    f.put<int32_t>(0x58, 1); // textures
    f.b.resize(0x160);
    const size_t mat = 0x80, mesh = 0xa0, fs = 0xd0, vb = 0x110, layout = 0x130, tex = 0x140;
    f.put<int32_t>(mat + 8, 1);
    f.put<int32_t>(mesh + 0x20, 2);
    f.put<int32_t>(mesh + 0x28, 1);
    f.put<int32_t>(fs + 0x20, 0x01000000); // LOD 1
    for (size_t s : { fs, fs + 0x20 }) {
        f.put<int32_t>(s + 8, 3);
        f.put<int32_t>(s + 0x18, 16);
    }
    f.put<int32_t>(vb + 8, 20);
    f.put<int32_t>(vb + 12, 3);
    f.put<int32_t>(layout, 3);
    const size_t members = f.size();
    const int32_t m[3][3] = { { 0, 2, 0 }, { 12, 0x11, 3 }, { 16, 0x15, 5 } }; // offset, type, semantic
    for (int i = 0; i < 3; ++i) {
        f.put<int32_t>(members + i * 0x14 + 4, m[i][0]);
        f.put<int32_t>(members + i * 0x14 + 8, m[i][1]);
        f.put<int32_t>(members + i * 0x14 + 12, m[i][2]);
    }
    f.put<int32_t>(layout + 12, (int32_t)members);
    const size_t lists = f.size();
    f.put<int32_t>(lists, 0);
    f.put<int32_t>(lists + 4, 1);
    f.put<int32_t>(lists + 8, 0);
    f.put<int32_t>(mesh + 0x24, (int32_t)lists);
    f.put<int32_t>(mesh + 0x2c, (int32_t)lists + 8);
    f.put<int32_t>(tex, (int32_t)f.utf16(L"N:\\GR\\parts\\Body_A.tif"));
    f.put<int32_t>(tex + 4, (int32_t)f.utf16(L"C_AMSN__snp_Texture2D_2_AlbedoMap_0"));
    f.align(16);
    const size_t data = f.size();
    f.put<int32_t>(0x0c, (int32_t)data);
    const float pos[3][3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    for (int v = 0; v < 3; ++v) {
        f.raw(data + v * 20, pos[v], 12);
        const uint8_t n[4] = { 127, 127, 254, 0 };
        f.raw(data + v * 20 + 12, n, 4);
        f.put<int16_t>(data + v * 20 + 16, 1024); // 0.5 at the 2048 scale of version 0x2000F+
        f.put<int16_t>(data + v * 20 + 18, 2048);
    }
    const size_t idx = data + 60;
    for (uint16_t i = 0; i < 3; ++i) f.put<uint16_t>(idx + i * 2, i);
    for (uint16_t i = 0; i < 3; ++i) f.put<uint16_t>(idx + 6 + i * 2, 0);
    f.put<int32_t>(fs + 12, (int32_t)(idx - data));
    f.put<int32_t>(fs + 0x20 + 12, (int32_t)(idx + 6 - data));
    return f.b;
}

void test_inflate_stored_fixed_and_dynamic_blocks()
{
    const Bytes stored { 0x78, 0x01, 0x01, 0x07, 0x00, 0xf8, 0xff, 0x73, 0x74, 0x6f, 0x72, 0x65, 0x64, 0x21, 0x0b, 0xef, 0x02, 0xb3 };
    auto s = inflate_zlib(stored, 7);
    CHECK(s && std::string(s->begin(), s->end()) == "stored!");
    const Bytes fixed { 0x78, 0xda, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x40, 0x27, 0x01, 0x68, 0x03, 0x08, 0xb1 };
    auto f = inflate_zlib(fixed, 23);
    CHECK(f && std::string(f->begin(), f->end()) == "hello hello hello hello");
    // 400 random bytes from "aaaaaaaabbbbccd" (Python zlib level 9): a dynamic Huffman block; checked by its Adler-32.
    const Bytes dyn { 0x78, 0xda, 0x4d, 0x50, 0x01, 0x12, 0x80, 0x30, 0x08, 0x7a, 0xab, 0xc2, 0xff, 0xdf, 0x90, 0x80, 0xde, 0x5a, 0x35, 0x2f,
        0x50, 0x41, 0xab, 0xaa, 0xab, 0xd0, 0x0a, 0x9c, 0x3b, 0xe7, 0xa0, 0xee, 0xf9, 0x0c, 0x20, 0xf0, 0x3c, 0x47, 0xe8, 0x36, 0xa2, 0x38,
        0x74, 0x53, 0x29, 0x70, 0xaa, 0x60, 0x9a, 0x4a, 0xaf, 0x2a, 0xba, 0x1c, 0xdd, 0x20, 0xae, 0x91, 0x09, 0x0b, 0x58, 0x27, 0x85, 0x6b,
        0xa2, 0xd3, 0xcc, 0x91, 0x58, 0x88, 0x83, 0x20, 0x92, 0x7c, 0x4e, 0x6d, 0x75, 0xed, 0x89, 0x1a, 0x11, 0xfb, 0x23, 0x80, 0x7e, 0xdc,
        0x6f, 0xb6, 0xb5, 0x6d, 0xb7, 0xe7, 0x31, 0x66, 0xae, 0x4f, 0x9d, 0x8e, 0xbc, 0xd1, 0x3f, 0x9e, 0x4c, 0x1e, 0x54, 0xd5, 0xc8, 0x08,
        0x73, 0xe4, 0x69, 0x87, 0xde, 0x59, 0x33, 0x13, 0xde, 0x3a, 0x85, 0x50, 0x29, 0xd4, 0x0a, 0xf4, 0xaa, 0x65, 0xb6, 0x82, 0xdd, 0x75,
        0x54, 0xeb, 0x03, 0x78, 0xdc, 0x98, 0x8e };
    auto d = inflate_zlib(dyn, 400);
    CHECK(d && adler32(*d) == 0x78dc988e);
    CHECK(!inflate_zlib(dyn, 399));                                  // longer than announced: refused
    CHECK(!inflate_zlib(View(dyn).first(dyn.size() / 2), 400));      // cut short
}

void test_bnd4_lists_files_with_utf16_names()
{
    const Bytes b = bnd4({ { L"N:\\GR\\a.flver", Bytes { 1, 2, 3 } }, { L"N:\\GR\\b.tpf", Bytes { 4 } } });
    auto files = read_bnd4(b);
    CHECK(files.size() == 2);
    CHECK(files.size() == 2 && files[0].name == "N:\\GR\\a.flver" && files[0].data.size() == 3 && files[0].data[2] == 3);
    CHECK(files.size() == 2 && files[1].name == "N:\\GR\\b.tpf" && files[1].data[0] == 4);
    Bytes cut(b.begin(), b.end() - 1);
    CHECK(read_bnd4(cut).empty()); // a file running past the end
}

void test_tpf_and_dds()
{
    const Bytes t = tpf(L"Body_A", dds_dxt1_4x4());
    auto e = read_tpf(t);
    CHECK(e.size() == 1 && e[0].name == "Body_A");
    auto tex = e.empty() ? std::nullopt : decode_dds(e[0].dds, {});
    CHECK(tex && tex->width == 4 && tex->dxgi == 71 && tex->mips.size() == 1 && tex->mips[0].pitch == 8 && tex->pixels.size() == 8);
    Bytes odd = dds_dxt1_4x4();
    odd[84] = 'Q'; // unknown format
    CHECK(!decode_dds(odd, {}));
    CHECK(decode_dds(dcx_dflt(dds_dxt1_4x4()), {}).has_value()); // TPF data may itself be DCX
}

void test_flver_reads_lod0_triangle_and_albedo_name()
{
    auto m = read_flver(flver_triangle());
    CHECK(m.has_value());
    if (!m) return;
    CHECK(m->indices.size() == 3 && m->vertices.size() == 3 && m->parts.size() == 1);
    CHECK(m->vertices[1].pos[0] == 1.f && m->vertices[2].pos[1] == 1.f);
    CHECK(m->vertices[0].normal[2] == 1.f && m->vertices[0].normal[0] == 0.f);
    CHECK(m->vertices[0].uv[0] == 0.5f && m->vertices[0].uv[1] == 1.f);
    CHECK(m->parts.size() == 1 && m->parts[0].albedo_name == "body_a");
    CHECK(m->bbmax[1] == 1.f);
    Bytes cut = flver_triangle();
    cut.resize(0x100);
    CHECK(!read_flver(cut)); // header promises more than the file has
    Bytes hidden = flver_triangle();
    const size_t data = (size_t)*(const int32_t*)(hidden.data() + 0x0c);
    std::memset(hidden.data() + data, 0, 12 * 1);
    std::memset(hidden.data() + data + 20, 0, 12);
    std::memset(hidden.data() + data + 40, 0, 12);
    CHECK(!read_flver(hidden)); // a mesh a mod collapsed to a point has nothing to draw
}

void test_load_model_from_dcx_binder_with_texture()
{
    const fs::path dir = fresh_dir(L"model_load");
    const Bytes binder = bnd4({ { L"N:\\GR\\parts\\AM_M_9999.tpf", tpf(L"Body_A", dds_dxt1_4x4()) },
        { L"N:\\GR\\parts\\AM_M_9999.flver", flver_triangle() } });
    const Bytes file = dcx_dflt(binder);
    std::ofstream(dir / L"am_m_9999.partsbnd.dcx", std::ios::binary).write((const char*)file.data(), (std::streamsize)file.size());
    std::string err;
    auto m = load_model(dir / L"am_m_9999.partsbnd.dcx", dir / L"no_oodle.dll", &err);
    CHECK(m && err.empty());
    CHECK(m && m->textures.size() == 1 && m->parts[0].texture == 0 && m->textures[0].dxgi == 71);
    touch(dir / L"junk.partsbnd.dcx", "not a dcx");
    CHECK(!load_model(dir / L"junk.partsbnd.dcx", {}, &err) && !err.empty());
}

} // namespace

void run_model_tests()
{
    test_inflate_stored_fixed_and_dynamic_blocks();
    test_bnd4_lists_files_with_utf16_names();
    test_tpf_and_dds();
    test_flver_reads_lod0_triangle_and_albedo_name();
    test_load_model_from_dcx_binder_with_texture();
    // Manual check on a real mod file: set ER_MODEL_SAMPLE=<file> and ER_OODLE=<oo2core_6_win64.dll>.
    if (const char* sample = getenv("ER_MODEL_SAMPLE")) {
        std::string err;
        const char* oo = getenv("ER_OODLE");
        auto m = load_model(sample, oo ? oo : "", &err);
        printf("sample: %s  verts %zu  tris %zu  parts %zu  textures %zu  %s\n", sample, m ? m->vertices.size() : 0,
            m ? m->indices.size() / 3 : 0, m ? m->parts.size() : 0, m ? m->textures.size() : 0, err.c_str());
        for (size_t i = 0; m && i < m->parts.size(); ++i) {
            printf("  part %zu: %u tris, albedo '%s' -> %d\n", i, m->parts[i].index_count / 3, m->parts[i].albedo_name.c_str(), m->parts[i].texture);
        }
        for (const auto& t : m ? m->textures : std::vector<Texture> {}) {
            printf("  texture %s %ux%u dxgi %u mips %zu\n", t.name.c_str(), t.width, t.height, t.dxgi, t.mips.size());
        }
    }
}
