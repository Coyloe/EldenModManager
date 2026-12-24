// FLVER2 meshes (layout as documented by SoulsFormats; our own reader) and model loading from part/chr binders.
#include "manager/lang.h"
#include "manager/core/model_core.h"

#include <algorithm>
#include <cfloat>
#include <cstring>
#include <fstream>

namespace mdl {

namespace {

template <class T> T at(View in, size_t off, bool& ok)
{
    T v {};
    if (off > in.size() || in.size() - off < sizeof(T)) {
        ok = false;
        return v;
    }
    std::memcpy(&v, in.data() + off, sizeof(T));
    return v;
}

std::string name_at(View in, size_t off, bool unicode)
{
    std::wstring w;
    if (unicode) {
        for (; off + 2 <= in.size(); off += 2) {
            uint16_t c;
            std::memcpy(&c, in.data() + off, 2);
            if (!c) break;
            w += (wchar_t)c;
        }
    } else {
        for (; off < in.size() && in[off]; ++off) w += (wchar_t)in[off]; // ASCII paths
    }
    return u8(w);
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
    return s;
}

// "N:\...\10H_Cloth_d.tif" -> "10h_cloth_d", the name the texture has inside the TPF.
std::string stem(const std::string& path)
{
    std::string s = path.substr(path.find_last_of("\\/") + 1);
    return lower(s.substr(0, s.rfind('.')));
}

bool ends_with(const std::string& s, const char* tail)
{
    const size_t n = strlen(tail);
    return s.size() >= n && lower(s.substr(s.size() - n)) == tail;
}

// Zero-area triangle: what is left of a mesh a mod collapsed to hide it.
bool degenerate(const Vertex& a, const Vertex& b, const Vertex& c)
{
    const float u[3] = { b.pos[0] - a.pos[0], b.pos[1] - a.pos[1], b.pos[2] - a.pos[2] };
    const float v[3] = { c.pos[0] - a.pos[0], c.pos[1] - a.pos[1], c.pos[2] - a.pos[2] };
    const float x = u[1] * v[2] - u[2] * v[1], y = u[2] * v[0] - u[0] * v[2], z = u[0] * v[1] - u[1] * v[0];
    return x * x + y * y + z * z < 1e-14f; // 1e-7 m² of area: far below any real triangle
}

constexpr uint32_t kSkipFaceSet = 0x01000000 | 0x02000000 | 0x80000000 | 0x40000000; // LOD 1/2, motion blur, edge compressed

} // namespace

std::optional<Model> read_flver(View in)
{
    bool ok = true;
    if (in.size() < 0x80 || std::memcmp(in.data(), "FLVER\0L\0", 8) != 0) {
        return std::nullopt; // "B\0" = big-endian console file
    }
    const int32_t version = at<int32_t>(in, 0x08, ok), data_off = at<int32_t>(in, 0x0c, ok);
    const int32_t n_dummy = at<int32_t>(in, 0x14, ok), n_mat = at<int32_t>(in, 0x18, ok), n_bone = at<int32_t>(in, 0x1c, ok);
    const int32_t n_mesh = at<int32_t>(in, 0x20, ok), n_vb = at<int32_t>(in, 0x24, ok);
    const uint8_t header_index_size = in[0x48];
    const bool unicode = in[0x49] != 0;
    const int32_t n_fs = at<int32_t>(in, 0x50, ok), n_layout = at<int32_t>(in, 0x54, ok), n_tex = at<int32_t>(in, 0x58, ok);
    for (int32_t n : { n_dummy, n_mat, n_bone, n_mesh, n_vb, n_fs, n_layout, n_tex }) {
        ok = ok && n >= 0 && n < 100000;
    }
    if (!ok || data_off < 0 || (size_t)data_off > in.size()) {
        return std::nullopt;
    }
    Model m;

    const size_t mats = 0x80 + (size_t)n_dummy * 0x40, bones = mats + (size_t)n_mat * 0x20, meshes = bones + (size_t)n_bone * 0x80;
    const size_t facesets = meshes + (size_t)n_mesh * 0x30, vbs = facesets + (size_t)n_fs * 0x20, layouts = vbs + (size_t)n_vb * 0x20;
    const size_t textures = layouts + (size_t)n_layout * 0x10;
    const float uv_scale = version >= 0x2000f ? 2048.f : 1024.f;

    for (int32_t mi = 0; mi < n_mesh && ok; ++mi) {
        const size_t p = meshes + (size_t)mi * 0x30;
        const int32_t mat = at<int32_t>(in, p + 4, ok);
        const int32_t fs_count = at<int32_t>(in, p + 0x20, ok), fs_off = at<int32_t>(in, p + 0x24, ok);
        const int32_t vb_count = at<int32_t>(in, p + 0x28, ok), vb_off = at<int32_t>(in, p + 0x2c, ok);
        if (!ok || vb_count <= 0 || vb_count > 16 || fs_count < 0 || fs_count > 64) {
            continue;
        }
        // A mesh's vertices are split over several buffers (position in one, UVs in another); all have the same count.
        const size_t base = m.vertices.size();
        int32_t vcount = -1;
        for (int32_t k = 0; k < vb_count && ok; ++k) {
            const int32_t vb = at<int32_t>(in, (size_t)vb_off + 4 * (size_t)k, ok);
            if (vb < 0 || vb >= n_vb) {
                ok = false;
                break;
            }
            const size_t q = vbs + (size_t)vb * 0x20;
            const int32_t layout = at<int32_t>(in, q + 4, ok), vsize = at<int32_t>(in, q + 8, ok), count = at<int32_t>(in, q + 12, ok);
            const int64_t buf = (int64_t)at<int32_t>(in, q + 0x1c, ok) + data_off;
            if (!ok || layout < 0 || layout >= n_layout || vsize <= 0 || count < 0 || count > 4000000 || (vcount >= 0 && count != vcount) ||
                buf < 0 || (uint64_t)buf + (uint64_t)vsize * (uint64_t)count > in.size()) {
                ok = false;
                break;
            }
            if (vcount < 0) {
                vcount = count;
                m.vertices.resize(base + (size_t)count, Vertex { { 0, 0, 0 }, { 0, 1, 0 }, { 0, 0 } });
            }
            const size_t l = layouts + (size_t)layout * 0x10;
            const int32_t members = at<int32_t>(in, l, ok), moff = at<int32_t>(in, l + 12, ok);
            for (int32_t e = 0; e < members && e < 64 && ok; ++e) {
                const size_t mm = (size_t)moff + (size_t)e * 0x14;
                const int32_t soff = at<int32_t>(in, mm + 4, ok), type = at<int32_t>(in, mm + 8, ok);
                const int32_t sem = at<int32_t>(in, mm + 12, ok), index = at<int32_t>(in, mm + 16, ok);
                const int32_t width = (type == 2 || type == 3) ? 12 : type == 1 ? 8 : 4; // bytes read below
                if (!ok || soff < 0 || soff + width > vsize) {
                    continue;
                }
                for (int32_t v = 0; v < count; ++v) {
                    const size_t src = (size_t)buf + (size_t)v * vsize + soff; // inside the buffer checked above
                    Vertex& out = m.vertices[base + v];
                    if (sem == 0 && (type == 2 || type == 3)) {
                        std::memcpy(out.pos, in.data() + src, 12);
                    } else if (sem == 3 && type == 2) {
                        std::memcpy(out.normal, in.data() + src, 12);
                    } else if (sem == 3 && (type == 0x10 || type == 0x11 || type == 0x13 || type == 0x2f)) {
                        for (int c = 0; c < 3; ++c) out.normal[c] = (in[src + c] - 127) / 127.f;
                    } else if (sem == 5 && index == 0 && (type == 0x15 || type == 0x16)) {
                        int16_t uv[2];
                        std::memcpy(uv, in.data() + src, 4);
                        out.uv[0] = uv[0] / uv_scale;
                        out.uv[1] = uv[1] / uv_scale;
                    } else if (sem == 5 && index == 0 && type == 1) {
                        std::memcpy(out.uv, in.data() + src, 8);
                    }
                }
            }
        }
        if (!ok || vcount <= 0) {
            m.vertices.resize(base);
            ok = true;
            continue;
        }

        Part part;
        part.first_index = (uint32_t)m.indices.size();
        for (int32_t k = 0; k < fs_count && ok; ++k) {
            const int32_t fs = at<int32_t>(in, (size_t)fs_off + 4 * (size_t)k, ok);
            if (fs < 0 || fs >= n_fs) {
                break;
            }
            const size_t q = facesets + (size_t)fs * 0x20;
            const uint32_t flags = at<uint32_t>(in, q, ok);
            const bool strip = at<uint8_t>(in, q + 4, ok) != 0;
            const int32_t icount = at<int32_t>(in, q + 8, ok);
            const int64_t ioff = (int64_t)at<int32_t>(in, q + 12, ok) + data_off;
            int32_t isize = version > 0x20005 ? at<int32_t>(in, q + 0x18, ok) : 0;
            isize = isize ? isize : header_index_size;
            // shortcut: triangle strips are skipped (Elden Ring PC models use lists); convert them if a mod needs it.
            if (!ok || (flags & kSkipFaceSet) || strip || (isize != 16 && isize != 32) || icount < 0 || ioff < 0 ||
                (uint64_t)ioff + (uint64_t)icount * (isize / 8) > in.size()) {
                continue;
            }
            for (int32_t t = 0; t + 2 < icount; t += 3) {
                uint32_t tri[3];
                for (int c = 0; c < 3; ++c) {
                    const size_t src = (size_t)ioff + (size_t)(t + c) * (isize / 8);
                    uint32_t idx = 0;
                    std::memcpy(&idx, in.data() + src, isize / 8);
                    tri[c] = idx;
                }
                if (tri[0] < (uint32_t)vcount && tri[1] < (uint32_t)vcount && tri[2] < (uint32_t)vcount &&
                    !degenerate(m.vertices[base + tri[0]], m.vertices[base + tri[1]], m.vertices[base + tri[2]])) {
                    for (uint32_t idx : tri) m.indices.push_back((uint32_t)base + idx);
                }
            }
        }
        part.index_count = (uint32_t)m.indices.size() - part.first_index;
        if (mat >= 0 && mat < n_mat) { // first albedo/diffuse texture with a path
            const size_t q = mats + (size_t)mat * 0x20;
            const int32_t tcount = at<int32_t>(in, q + 8, ok), tfirst = at<int32_t>(in, q + 12, ok);
            for (int32_t t = tfirst; ok && t >= 0 && t < tfirst + tcount && t < n_tex; ++t) {
                const size_t tq = textures + (size_t)t * 0x20;
                const std::string path = name_at(in, (size_t)at<int32_t>(in, tq, ok), unicode);
                const std::string type = lower(name_at(in, (size_t)at<int32_t>(in, tq + 4, ok), unicode));
                if (!path.empty() && (type.find("albedo") != std::string::npos || type.find("diffuse") != std::string::npos)) {
                    part.albedo_name = stem(path);
                    break;
                }
            }
        }
        if (part.index_count) {
            m.parts.push_back(std::move(part));
        }
        ok = true; // a damaged mesh is skipped, the rest still shows
    }
    if (m.indices.empty()) {
        return std::nullopt;
    }
    // The header box also counts meshes a mod hid by scaling them to nothing: frame only what is drawn.
    for (int c = 0; c < 3; ++c) {
        m.bbmin[c] = FLT_MAX;
        m.bbmax[c] = -FLT_MAX;
    }
    for (uint32_t i : m.indices) {
        for (int c = 0; c < 3; ++c) {
            m.bbmin[c] = std::min(m.bbmin[c], m.vertices[i].pos[c]);
            m.bbmax[c] = std::max(m.bbmax[c], m.vertices[i].pos[c]);
        }
    }
    return m;
}

std::optional<Model> load_model(const fs::path& file, const fs::path& oodle_dll, std::string* error)
{
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return std::nullopt;
    };
    auto read = [&](const fs::path& p) -> std::optional<Bytes> {
        std::ifstream f(p, std::ios::binary);
        Bytes raw((std::istreambuf_iterator<char>(f)), {});
        if (raw.empty()) return std::nullopt;
        if (raw.size() >= 4 && std::memcmp(raw.data(), "DCX\0", 4) == 0) return dcx_decompress(raw, oodle_dll);
        return raw;
    };
    auto binder = read(file);
    if (!binder) {
        return fail(tx("Dosya açılamadı (sıkıştırma çözülemedi).", "Could not open the file (decompression failed)."));
    }
    std::vector<Bytes> tex_binders; // keeps the texbnd buffer alive for the TPF views below
    auto files = read_bnd4(*binder);
    const std::string name = lower(u8(file.filename().native())); // .string() throws on letters outside the Windows code page
    if (ends_with(name, ".chrbnd.dcx")) {
        fs::path texbnd = file;
        texbnd.replace_filename(file.filename().wstring().substr(0, file.filename().wstring().size() - 11) + L".texbnd.dcx");
        if (auto t = read(texbnd)) {
            tex_binders.push_back(std::move(*t));
            for (auto& f : read_bnd4(tex_binders.back())) files.push_back(f);
        }
    }
    std::optional<Model> model;
    std::vector<TpfEntry> tpf;
    for (const auto& f : files) {
        if (!model && ends_with(f.name, ".flver")) {
            model = read_flver(f.data);
        } else if (ends_with(f.name, ".tpf")) {
            for (auto& e : read_tpf(f.data)) tpf.push_back(e);
        }
    }
    if (!model) {
        return fail(files.empty() ? tx("Tanınmayan dosya biçimi.", "Unrecognized file format.") : tx("İçinde okunabilir bir model yok.", "There is no readable model in it."));
    }
    for (auto& part : model->parts) {
        if (part.albedo_name.empty()) continue;
        for (size_t i = 0; i < model->textures.size(); ++i) {
            if (lower(model->textures[i].name) == part.albedo_name) part.texture = (int)i;
        }
        if (part.texture >= 0) continue;
        for (const auto& e : tpf) {
            if (lower(e.name) != part.albedo_name) continue;
            if (auto t = decode_dds(e.dds, oodle_dll)) {
                t->name = e.name;
                part.texture = (int)model->textures.size();
                model->textures.push_back(std::move(*t));
            }
            break;
        }
    }
    return model;
}

} // namespace mdl
