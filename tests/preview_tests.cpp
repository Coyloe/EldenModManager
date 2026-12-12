// Mod preview images: WIC decode/scale/PNG write, picking a package's image, install and remove (spec/SPEC-delta-v4.md §2).
#include "check.h"

#include <wincodec.h>
#include <wrl/client.h>

using namespace mgr;
using Microsoft::WRL::ComPtr;

static Image solid(unsigned w, unsigned h)
{
    Image img { w, h, std::vector<uint8_t>((size_t)w * h * 4, 0) };
    for (size_t i = 0; i < img.bgra.size(); i += 4) {
        img.bgra[i + 2] = 200; // red
        img.bgra[i + 3] = 255;
    }
    return img;
}

// A real JPEG made with the WIC encoder, so decoding is tested on JPEG data and not on a PNG with a .jpg name.
static void write_jpg(const fs::path& dst, unsigned w, unsigned h)
{
    fs::create_directories(dst.parent_path());
    const Image img = solid(w, h);
    ComPtr<IWICImagingFactory> f;
    ComPtr<IWICStream> s;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))));
    f->CreateStream(&s);
    s->InitializeFromFilename(dst.c_str(), GENERIC_WRITE);
    f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc);
    enc->Initialize(s.Get(), WICBitmapEncoderNoCache);
    enc->CreateNewFrame(&frame, nullptr);
    frame->Initialize(nullptr);
    frame->SetSize(w, h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    frame->SetPixelFormat(&fmt);
    std::vector<uint8_t> bgr((size_t)w * h * 3, 120);
    frame->WritePixels(h, w * 3, (UINT)bgr.size(), bgr.data());
    frame->Commit();
    CHECK(SUCCEEDED(enc->Commit()));
}

static void test_png_round_trip_scales_to_max_side()
{
    const fs::path dir = fresh_dir(L"preview_png");
    CHECK(save_png(solid(2000, 1000), dir / L"big.png"));
    const auto img = load_image(dir / L"big.png");
    CHECK(img && img->width == 1024 && img->height == 512 && img->bgra.size() == 1024u * 512 * 4);
    CHECK(img && img->bgra[2] == 200 && img->bgra[3] == 255);
    const auto thumb = load_image(dir / L"big.png", 100);
    CHECK(thumb && thumb->width == 100 && thumb->height == 50);
}

static void test_jpg_decodes_without_upscaling()
{
    const fs::path dir = fresh_dir(L"preview_jpg");
    write_jpg(dir / L"shot.jpg", 64, 32);
    const auto img = load_image(dir / L"shot.jpg");
    CHECK(img && img->width == 64 && img->height == 32);
    CHECK(img && save_png(*img, dir / L"out.png") && load_image(dir / L"out.png"));
    touch(dir / L"broken.png", "not an image");
    CHECK(!load_image(dir / L"broken.png"));
    CHECK(!save_png(Image {}, dir / L"empty.png") && !fs::exists(dir / L"empty.png"));
}

static void test_pick_prefers_named_image_then_largest()
{
    const fs::path dir = fresh_dir(L"preview_pick");
    CHECK(!pick_preview_image(dir));
    touch(dir / L"readme.txt", "a much longer file than any image here, but not an image at all..........................");
    CHECK(!pick_preview_image(dir));
    CHECK(save_png(solid(300, 300), dir / L"textures\\big.png"));
    CHECK(save_png(solid(10, 10), dir / L"small.png"));
    CHECK(pick_preview_image(dir) == dir / L"textures\\big.png");
    write_jpg(dir / L"z_shots\\My_Cover.JPG", 8, 8); // found last: the name must win over the bigger image found first
    CHECK(pick_preview_image(dir) == dir / L"z_shots\\My_Cover.JPG");
}

static void test_install_saves_preview_once_and_remove_deletes_it()
{
    const fs::path root = fresh_dir(L"preview_install");
    const fs::path game = root / L"game";
    const fs::path previews = root / L"previews";
    touch(game / L"eldenring.exe");
    touch(root / L"Pretty\\parts\\a.dcx");
    write_jpg(root / L"Pretty\\screenshot.jpg", 40, 20);
    CHECK(run_install(game, plan_install(game, root / L"Pretty"), previews));
    const auto img = load_image(preview_path(previews, "Pretty"));
    CHECK(img && img->width == 40);
    CHECK(fs::exists(game / L"mods\\Pretty\\screenshot.jpg")); // the package itself is copied as it is

    CHECK(save_png(solid(5, 5), preview_path(previews, "Pretty"))); // the user's own pick
    CHECK(run_install(game, plan_install(game, root / L"Pretty"), previews));
    const auto kept = load_image(preview_path(previews, "Pretty"));
    CHECK(kept && kept->width == 5);

    touch(root / L"src\\Zipped\\parts\\b.dcx");
    write_jpg(root / L"src\\Zipped\\images\\cover.jpg", 16, 16);
    const fs::path zip = root / L"Zipped.zip";
    const std::wstring cmd = L"tar.exe -a -cf \"" + zip.native() + L"\" -C \"" + (root / L"src").native() + L"\" Zipped";
    CHECK(_wsystem(cmd.c_str()) == 0);
    CHECK(run_install(game, plan_install(game, zip), previews));
    CHECK(fs::exists(preview_path(previews, "Zipped")));

    touch(root / L"Plain\\parts\\c.dcx");
    CHECK(run_install(game, plan_install(game, root / L"Plain"), previews));
    CHECK(!fs::exists(preview_path(previews, "Plain")));

    CHECK(remove_preview(previews, "Pretty", false) && !fs::exists(preview_path(previews, "Pretty")));
    CHECK(remove_preview(previews, "Plain", false)); // nothing to remove is fine
}

void run_preview_tests()
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    test_png_round_trip_scales_to_max_side();
    test_jpg_decodes_without_upscaling();
    test_pick_prefers_named_image_then_largest();
    test_install_saves_preview_once_and_remove_deletes_it();
}
