#include "manager/core/manager_core.h"

#include <wincodec.h>
#include <wrl/client.h>

namespace mgr {

using Microsoft::WRL::ComPtr;

namespace {

// Balanced per call: works whether or not the caller already initialized COM on this thread.
struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComScope()
    {
        if (SUCCEEDED(hr)) {
            CoUninitialize();
        }
    }
};

ComPtr<IWICImagingFactory> wic()
{
    ComPtr<IWICImagingFactory> f;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
    return f;
}

std::optional<Image> read_source(IWICImagingFactory* f, IWICBitmapSource* src, unsigned max_side)
{
    UINT w = 0, h = 0;
    if (FAILED(src->GetSize(&w, &h)) || !w || !h) {
        return std::nullopt;
    }
    ComPtr<IWICBitmapSource> cur = src;
    if (w > max_side || h > max_side) {
        const double k = (double)max_side / (w > h ? w : h);
        const UINT nw = (UINT)(w * k + 0.5) ? (UINT)(w * k + 0.5) : 1, nh = (UINT)(h * k + 0.5) ? (UINT)(h * k + 0.5) : 1;
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(f->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(cur.Get(), nw, nh, WICBitmapInterpolationModeFant))) {
            return std::nullopt;
        }
        cur = scaler;
        w = nw;
        h = nh;
    }
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(f->CreateFormatConverter(&conv))
        || FAILED(conv->Initialize(cur.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
        return std::nullopt;
    }
    Image img { w, h, std::vector<uint8_t>((size_t)w * h * 4) };
    if (FAILED(conv->CopyPixels(nullptr, w * 4, (UINT)img.bgra.size(), img.bgra.data()))) {
        return std::nullopt;
    }
    return img;
}

bool write_png(IWICImagingFactory* f, const Image& img, const fs::path& file)
{
    ComPtr<IWICStream> s;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    return SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromFilename(file.c_str(), GENERIC_WRITE))
        && SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(s.Get(), WICBitmapEncoderNoCache))
        && SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr))
        && SUCCEEDED(frame->SetSize(img.width, img.height)) && SUCCEEDED(frame->SetPixelFormat(&fmt))
        && fmt == GUID_WICPixelFormat32bppBGRA
        && SUCCEEDED(frame->WritePixels(img.height, img.width * 4, (UINT)img.bgra.size(), (BYTE*)img.bgra.data()))
        && SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
}

std::wstring lower(std::wstring s)
{
    for (auto& c : s) {
        c = towlower(c);
    }
    return s;
}

} // namespace

std::optional<Image> load_image(const fs::path& file, unsigned max_side)
{
    ComScope com;
    auto f = wic();
    ComPtr<IWICBitmapDecoder> dec;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (!f || FAILED(f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))
        || FAILED(dec->GetFrame(0, &frame))) {
        return std::nullopt;
    }
    return read_source(f.Get(), frame.Get(), max_side);
}

std::optional<Image> image_from_hbitmap(HBITMAP bitmap, unsigned max_side)
{
    ComScope com;
    auto f = wic();
    ComPtr<IWICBitmap> bmp;
    // Clipboard bitmaps mostly carry alpha 0 everywhere: ignore it, or the picture would be invisible.
    if (!f || FAILED(f->CreateBitmapFromHBITMAP(bitmap, nullptr, WICBitmapIgnoreAlpha, &bmp))) {
        return std::nullopt;
    }
    return read_source(f.Get(), bmp.Get(), max_side);
}

bool save_png(const Image& image, const fs::path& dst)
{
    if (!image.width || !image.height || image.bgra.size() != (size_t)image.width * image.height * 4) {
        return false;
    }
    ComScope com;
    auto f = wic();
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    const fs::path tmp = dst.native() + L".tmp";
    const bool ok = f && write_png(f.Get(), image, tmp); // the stream is closed when write_png returns
    if (!ok || !MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

fs::path preview_path(const fs::path& previews_dir, const std::string& mod_name)
{
    return previews_dir / (wide(mod_name) + L".png");
}

std::optional<fs::path> pick_preview_image(const fs::path& root)
{
    std::optional<fs::path> best;
    bool best_named = false;
    uintmax_t best_size = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring ext = lower(it->path().extension().native());
        if (!it->is_regular_file(ec) || (ext != L".png" && ext != L".jpg" && ext != L".jpeg")) {
            continue;
        }
        const std::wstring stem = lower(it->path().stem().native());
        bool named = false;
        for (const wchar_t* key : { L"preview", L"cover", L"thumb", L"screenshot" }) {
            named = named || stem.find(key) != std::wstring::npos;
        }
        const uintmax_t size = it->file_size(ec);
        if (!best || named > best_named || (named == best_named && size > best_size)) {
            best = it->path();
            best_named = named;
            best_size = size;
        }
    }
    return best;
}

bool remove_preview(const fs::path& previews_dir, const std::string& mod_name, bool to_recycle_bin)
{
    const fs::path p = preview_path(previews_dir, mod_name);
    std::error_code ec;
    return !fs::exists(p, ec) || delete_paths({ p }, to_recycle_bin);
}

} // namespace mgr
