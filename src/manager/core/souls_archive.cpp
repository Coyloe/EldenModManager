// DCX, inflate, BND4, TPF and DDS (formats as documented by SoulsFormats; this is our own reader).
#include "manager/core/model_core.h"

#include <zstd.h>

#include <cstring>
#include <mutex>

namespace mdl {

namespace {

template <class T> bool get(View in, size_t off, T& out)
{
    if (off > in.size() || in.size() - off < sizeof(T)) {
        return false;
    }
    std::memcpy(&out, in.data() + off, sizeof(T));
    return true;
}

uint32_t be32(View in, size_t off)
{
    uint32_t v = 0;
    get(in, off, v);
    return _byteswap_ulong(v);
}

// --- inflate (RFC 1951), after zlib's contrib/puff ---
struct Huffman {
    short count[16];
    short symbol[288];
};

struct Inflater {
    View in;
    size_t pos = 0;
    uint32_t bitbuf = 0;
    int bitcnt = 0;
    bool bad = false;
    Bytes& out;
    size_t limit;

    int bits(int need)
    {
        uint64_t val = bitbuf;
        while (bitcnt < need) {
            if (pos >= in.size()) {
                bad = true;
                return 0;
            }
            val |= (uint64_t)in[pos++] << bitcnt;
            bitcnt += 8;
        }
        bitbuf = (uint32_t)(val >> need);
        bitcnt -= need;
        return (int)(val & ((1u << need) - 1));
    }

    int decode(const Huffman& h)
    {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16 && !bad; ++len) {
            code |= bits(1);
            const int count = h.count[len];
            if (code - count < first) {
                return h.symbol[index + (code - first)];
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }
};

// Returns 0 for a complete code, >0 incomplete, <0 over-subscribed.
int construct(Huffman& h, const short* length, int n)
{
    std::memset(h.count, 0, sizeof h.count);
    for (int s = 0; s < n; ++s) {
        h.count[length[s]]++;
    }
    if (h.count[0] == n) {
        return 0;
    }
    int left = 1;
    for (int len = 1; len < 16; ++len) {
        left = (left << 1) - h.count[len];
        if (left < 0) {
            return left;
        }
    }
    short offs[16] {};
    for (int len = 1; len < 15; ++len) {
        offs[len + 1] = offs[len] + h.count[len];
    }
    for (int s = 0; s < n; ++s) {
        if (length[s]) {
            h.symbol[offs[length[s]]++] = (short)s;
        }
    }
    return left;
}

bool codes(Inflater& s, const Huffman& lencode, const Huffman& distcode)
{
    static const short lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
        6145, 8193, 12289, 16385, 24577 };
    static const short dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    for (;;) {
        int sym = s.decode(lencode);
        if (sym < 0 || s.bad) {
            return false;
        }
        if (sym == 256) {
            return true;
        }
        if (sym < 256) {
            if (s.out.size() >= s.limit) {
                return false;
            }
            s.out.push_back((uint8_t)sym);
            continue;
        }
        sym -= 257;
        if (sym >= 29) {
            return false;
        }
        const size_t len = lbase[sym] + s.bits(lext[sym]);
        const int dsym = s.decode(distcode);
        if (dsym < 0 || dsym >= 30) {
            return false;
        }
        const size_t dist = dbase[dsym] + s.bits(dext[dsym]);
        if (s.bad || dist > s.out.size() || s.out.size() + len > s.limit) {
            return false;
        }
        for (size_t i = 0; i < len; ++i) {
            s.out.push_back(s.out[s.out.size() - dist]);
        }
    }
}

bool stored(Inflater& s)
{
    s.bitbuf = 0;
    s.bitcnt = 0;
    uint16_t len = 0, nlen = 0;
    if (!get(s.in, s.pos, len) || !get(s.in, s.pos + 2, nlen) || len != (uint16_t)~nlen) {
        return false;
    }
    s.pos += 4;
    if (s.in.size() - s.pos < len || s.out.size() + len > s.limit) {
        return false;
    }
    s.out.insert(s.out.end(), s.in.begin() + s.pos, s.in.begin() + s.pos + len);
    s.pos += len;
    return true;
}

bool fixed(Inflater& s)
{
    static Huffman lencode, distcode;
    static std::once_flag once;
    std::call_once(once, [] {
        short lengths[288];
        int i = 0;
        for (; i < 144; ++i) lengths[i] = 8;
        for (; i < 256; ++i) lengths[i] = 9;
        for (; i < 280; ++i) lengths[i] = 7;
        for (; i < 288; ++i) lengths[i] = 8;
        construct(lencode, lengths, 288);
        for (i = 0; i < 30; ++i) lengths[i] = 5;
        construct(distcode, lengths, 30);
    });
    return codes(s, lencode, distcode);
}

bool dynamic(Inflater& s)
{
    static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short lengths[320] {};
    const int nlen = s.bits(5) + 257, ndist = s.bits(5) + 1, ncode = s.bits(4) + 4;
    if (s.bad || nlen > 286 || ndist > 30) {
        return false;
    }
    for (int i = 0; i < ncode; ++i) {
        lengths[order[i]] = (short)s.bits(3);
    }
    Huffman lencode {}, distcode {};
    if (construct(lencode, lengths, 19) != 0) {
        return false;
    }
    for (int index = 0; index < nlen + ndist;) {
        int sym = s.decode(lencode);
        if (sym < 0 || s.bad) {
            return false;
        }
        if (sym < 16) {
            lengths[index++] = (short)sym;
            continue;
        }
        short len = 0;
        if (sym == 16) {
            if (index == 0) {
                return false;
            }
            len = lengths[index - 1];
            sym = 3 + s.bits(2);
        } else {
            sym = sym == 17 ? 3 + s.bits(3) : 11 + s.bits(7);
        }
        if (index + sym > nlen + ndist) {
            return false;
        }
        while (sym--) {
            lengths[index++] = len;
        }
    }
    if (lengths[256] == 0) {
        return false;
    }
    int err = construct(lencode, lengths, nlen);
    if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) {
        return false;
    }
    err = construct(distcode, lengths + nlen, ndist);
    if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1)) {
        return false;
    }
    return codes(s, lencode, distcode);
}

using OodleDecompress = intptr_t(__stdcall*)(const void*, intptr_t, void*, intptr_t, int, int, int, void*, intptr_t, void*, void*,
    void*, intptr_t, int);

OodleDecompress oodle(const fs::path& dll)
{
    static std::mutex m;
    static fs::path loaded;
    static OodleDecompress fn = nullptr;
    std::lock_guard lock(m);
    if (loaded != dll) { // the previous module stays loaded: game folders rarely change
        loaded = dll;
        HMODULE h = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        fn = h ? (OodleDecompress)(void*)GetProcAddress(h, "OodleLZ_Decompress") : nullptr;
    }
    return fn;
}

std::string from_utf16(View in, size_t off)
{
    std::wstring w;
    for (uint16_t c = 0; get(in, off, c) && c; off += 2) {
        w += (wchar_t)c;
    }
    return u8(w);
}

std::string from_sjis(View in, size_t off)
{
    std::string s;
    for (; off < in.size() && in[off]; ++off) {
        s += (char)in[off];
    }
    const int n = MultiByteToWideChar(932, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(932, 0, s.data(), (int)s.size(), w.data(), n);
    return u8(w);
}

bool is_dcx(View v)
{
    return v.size() >= 4 && std::memcmp(v.data(), "DCX\0", 4) == 0;
}

constexpr size_t kMaxSize = 1u << 30; // no part or texture is near 1 GB; a bigger size field is a damaged file

} // namespace

static bool zlib_header(View in)
{
    return in.size() >= 2 && (in[0] & 0x0f) == 8 && ((in[0] << 8) | in[1]) % 31 == 0 && !(in[1] & 0x20);
}

static bool inflate_block(Inflater& s, bool& last)
{
    last = s.bits(1) != 0;
    const int type = s.bits(2);
    return (type == 0 ? stored(s) : type == 1 ? fixed(s) : type == 2 ? dynamic(s) : false) && !s.bad;
}

std::optional<Bytes> inflate_zlib(View in, size_t expected_size)
{
    if (!zlib_header(in)) {
        return std::nullopt;
    }
    Bytes out;
    out.reserve(expected_size);
    Inflater s { in, 2, 0, 0, false, out, expected_size };
    for (bool last = false; !last;) {
        if (!inflate_block(s, last)) {
            return std::nullopt;
        }
    }
    if (out.size() != expected_size) {
        return std::nullopt;
    }
    return out;
}

std::optional<Bytes> inflate_start(View in, size_t size)
{
    if (!zlib_header(in)) {
        return std::nullopt;
    }
    Bytes out;
    Inflater s { in, 2, 0, 0, false, out, size + 0xffff }; // room for the longest stored block
    for (bool last = false; !last && out.size() < size && inflate_block(s, last);) {
    }
    if (out.size() < size) {
        return std::nullopt;
    }
    out.resize(size);
    return out;
}

std::optional<Bytes> dcx_decompress(View in, const fs::path& oodle_dll)
{
    if (in.size() < 0x4c || !is_dcx(in) || std::memcmp(in.data() + 0x18, "DCS\0", 4) != 0) {
        return std::nullopt;
    }
    const size_t raw = be32(in, 0x1c), packed = be32(in, 0x20);
    if (raw > kMaxSize || packed > in.size() - 0x4c) {
        return std::nullopt;
    }
    const View data = in.subspan(0x4c, packed);
    if (std::memcmp(in.data() + 0x28, "DFLT", 4) == 0) {
        return inflate_zlib(data, raw);
    }
    if (std::memcmp(in.data() + 0x28, "ZSTD", 4) == 0) {
        Bytes out(raw);
        const size_t n = ZSTD_decompress(out.data(), out.size(), data.data(), data.size());
        if (ZSTD_isError(n) || n != raw) {
            return std::nullopt;
        }
        return out;
    }
    if (std::memcmp(in.data() + 0x28, "KRAK", 4) != 0) {
        return std::nullopt;
    }
    OodleDecompress fn = oodle(oodle_dll);
    if (!fn) {
        return std::nullopt;
    }
    Bytes out(raw);
    if (fn(data.data(), (intptr_t)data.size(), out.data(), (intptr_t)raw, 1, 0, 0, nullptr, 0, nullptr, nullptr, nullptr, 0, 3) != (intptr_t)raw) {
        return std::nullopt;
    }
    return out;
}

uint8_t binder_format(View bnd)
{
    const uint8_t raw = bnd[0x31];
    const bool bit_big_endian = bnd[0x0a] == 0;
    if (bit_big_endian || ((raw & 1) && !(raw & 0x80))) {
        return raw;
    }
    uint8_t fmt = 0;
    for (int b = 0; b < 8; ++b) {
        fmt |= ((raw >> b) & 1) << (7 - b);
    }
    return fmt;
}

std::vector<BinderFile> read_bnd4(View in)
{
    std::vector<BinderFile> files;
    int32_t count = 0;
    int64_t header_size = 0;
    if (in.size() < 0x40 || std::memcmp(in.data(), "BND4", 4) != 0 || in[0x09] || !get(in, 0x0c, count) || !get(in, 0x20, header_size) || count < 0 ||
        count > 100000 || header_size <= 0 || header_size > 0x100) {
        return files; // big-endian binders are console files
    }
    const bool unicode = in[0x30] != 0;
    const uint8_t fmt = binder_format(in);
    for (int32_t i = 0; i < count; ++i) {
        size_t p = 0x40 + (size_t)i * (size_t)header_size + 8;
        int64_t size = 0;
        if (!get(in, p, size)) {
            return {};
        }
        p += 8 + ((fmt & 0x20) ? 8 : 0);
        uint64_t off = 0;
        if (fmt & 0x10) {
            get(in, p, off);
            p += 8;
        } else {
            uint32_t o32 = 0;
            get(in, p, o32);
            off = o32;
            p += 4;
        }
        p += (fmt & 0x02) ? 4 : 0;
        uint32_t name_off = 0;
        if ((fmt & 0x0c) && !get(in, p, name_off)) {
            return {};
        }
        if (size < 0 || off > in.size() || (uint64_t)size > in.size() - off) {
            return {};
        }
        std::string name = !(fmt & 0x0c) ? "" : unicode ? from_utf16(in, name_off) : from_sjis(in, name_off);
        files.push_back({ std::move(name), in.subspan((size_t)off, (size_t)size) });
    }
    return files;
}

std::vector<TpfEntry> read_tpf(View in)
{
    std::vector<TpfEntry> out;
    int32_t count = 0;
    if (in.size() < 16 || std::memcmp(in.data(), "TPF\0", 4) != 0 || !get(in, 8, count) || count < 0 || count > 10000 || in[12] != 0) {
        return out; // platform 0 = PC
    }
    const bool utf16 = in[14] == 1;
    size_t p = 16;
    for (int32_t i = 0; i < count; ++i) {
        uint32_t off = 0, name_off = 0;
        int32_t size = 0, has_floats = 0;
        if (!get(in, p, off) || !get(in, p + 4, size) || !get(in, p + 12, name_off) || !get(in, p + 16, has_floats)) {
            return {};
        }
        p += 20;
        if (has_floats == 1) {
            int32_t n = 0;
            if (!get(in, p + 4, n) || n < 0 || n > 1000) {
                return {};
            }
            p += 8 + 4 * (size_t)n;
        }
        if (size < 0 || off > in.size() || (size_t)size > in.size() - off) {
            return {};
        }
        out.push_back({ utf16 ? from_utf16(in, name_off) : from_sjis(in, name_off), in.subspan(off, (size_t)size) });
    }
    return out;
}

std::optional<Texture> decode_dds(View dds, const fs::path& oodle_dll)
{
    if (is_dcx(dds)) {
        auto inner = dcx_decompress(dds, oodle_dll);
        return inner && !is_dcx(*inner) ? decode_dds(*inner, oodle_dll) : std::nullopt;
    }
    uint32_t h = 0, w = 0, mips = 0, fourcc = 0, bits = 0, rmask = 0;
    if (dds.size() < 128 || std::memcmp(dds.data(), "DDS ", 4) != 0 || !get(dds, 12, h) || !get(dds, 16, w) || !get(dds, 28, mips) ||
        !get(dds, 84, fourcc) || !get(dds, 88, bits) || !get(dds, 92, rmask) || !w || !h || w > 16384 || h > 16384) {
        return std::nullopt;
    }
    auto cc = [](const char* s) { return (uint32_t)s[0] | (uint32_t)s[1] << 8 | (uint32_t)s[2] << 16 | (uint32_t)s[3] << 24; };
    uint32_t fmt = 0;
    size_t data = 128;
    if (fourcc == cc("DX10")) {
        if (!get(dds, 128, fmt)) {
            return std::nullopt;
        }
        data = 148;
        if (dds.size() < data) {
            return std::nullopt;
        }
    } else if (fourcc == cc("DXT1")) fmt = 71;
    else if (fourcc == cc("DXT3")) fmt = 74;
    else if (fourcc == cc("DXT5")) fmt = 77;
    else if (fourcc == cc("ATI1") || fourcc == cc("BC4U")) fmt = 80;
    else if (fourcc == cc("ATI2") || fourcc == cc("BC5U")) fmt = 83;
    else if (fourcc == 0 && bits == 32) fmt = rmask == 0x00ff0000 ? 87 : 28;
    switch (fmt) { // sRGB -> UNORM
    case 72: fmt = 71; break;
    case 75: fmt = 74; break;
    case 78: fmt = 77; break;
    case 99: fmt = 98; break;
    case 29: fmt = 28; break;
    case 91: fmt = 87; break;
    }
    uint32_t block; // bytes per 4x4 block, 0 = 4 bytes per pixel
    switch (fmt) {
    case 71: case 80: case 81: block = 8; break;
    case 74: case 77: case 83: case 84: case 95: case 96: case 98: block = 16; break;
    case 28: case 87: block = 0; break;
    default: return std::nullopt;
    }
    Texture t;
    t.width = w;
    t.height = h;
    t.dxgi = fmt;
    t.pixels.assign(dds.begin() + data, dds.end());
    size_t off = 0;
    for (uint32_t i = 0; i < std::max(mips, 1u) && i < 16; ++i) {
        const uint32_t mw = std::max(w >> i, 1u), mh = std::max(h >> i, 1u);
        const uint32_t pitch = block ? std::max((mw + 3) / 4, 1u) * block : mw * 4;
        const size_t size = (size_t)pitch * (block ? std::max((mh + 3) / 4, 1u) : mh);
        if (off + size > t.pixels.size()) {
            break;
        }
        t.mips.push_back({ off, pitch });
        off += size;
    }
    if (t.mips.empty()) {
        return std::nullopt;
    }
    t.pixels.resize(off);
    return t;
}

} // namespace mdl
