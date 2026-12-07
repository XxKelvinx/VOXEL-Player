#include "cover_decode.hpp"

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <shlwapi.h>
#include <wincodec.h>

#include <algorithm>
#include <thread>

#ifdef VOXEL_PLAYER_LIBJXL
#  include <jxl/decode.h>
#  include <jxl/resizable_parallel_runner.h>
#endif

namespace vp {

using namespace lxvoxel::container;

namespace {

struct Com {   // COM for the calling thread, if it has none yet
    bool mine = false;
    Com() { mine = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~Com() { if (mine) CoUninitialize(); }
};

IWICImagingFactory* wic() {
    IWICImagingFactory* f = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
    return f;
}

bool decode_wic(const Cover& c, Picture& pic) {
    Com com;
    IWICImagingFactory* f = wic();
    if (!f) return false;
    IStream* st = SHCreateMemStream(c.data.data(), UINT(c.data.size()));
    IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICFormatConverter* cv = nullptr;
    bool ok = st && SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec))
        && SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(f->CreateFormatConverter(&cv))
        && SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom));
    UINT w = 0, h = 0;
    if (ok) ok = SUCCEEDED(cv->GetSize(&w, &h)) && w && h;
    if (ok) {
        pic.w = w; pic.h = h; pic.bgra.resize(size_t(w) * h * 4);
        ok = SUCCEEDED(cv->CopyPixels(nullptr, w * 4, UINT(pic.bgra.size()), pic.bgra.data()));
    }
    if (cv) cv->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    if (st) st->Release();
    f->Release();
    return ok;
}

#ifdef VOXEL_PLAYER_LIBJXL
bool decode_jxl(const Cover& c, Picture& pic) {
    JxlDecoder* dec = JxlDecoderCreate(nullptr);
    void* runner = JxlResizableParallelRunnerCreate(nullptr);
    if (!dec || !runner) { if (dec) JxlDecoderDestroy(dec); if (runner) JxlResizableParallelRunnerDestroy(runner); return false; }
    bool ok = JxlDecoderSubscribeEvents(dec, JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE) == JXL_DEC_SUCCESS
        && JxlDecoderSetParallelRunner(dec, JxlResizableParallelRunner, runner) == JXL_DEC_SUCCESS
        && JxlDecoderSetInput(dec, c.data.data(), c.data.size()) == JXL_DEC_SUCCESS;
    JxlDecoderCloseInput(dec);
    const JxlPixelFormat fmt{4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    std::vector<uint8_t> rgba;
    bool have = false;
    while (ok) {
        const JxlDecoderStatus s = JxlDecoderProcessInput(dec);
        if (s == JXL_DEC_BASIC_INFO) {
            JxlBasicInfo bi{};
            ok = JxlDecoderGetBasicInfo(dec, &bi) == JXL_DEC_SUCCESS && bi.xsize && bi.ysize && bi.xsize <= 16384 && bi.ysize <= 16384;
            if (ok) {
                pic.w = bi.xsize; pic.h = bi.ysize;
                const uint32_t threads = std::max(1u, std::thread::hardware_concurrency() > 1 ? std::thread::hardware_concurrency() - 1 : 1u);
                JxlResizableParallelRunnerSetThreads(runner, std::min<size_t>(threads, JxlResizableParallelRunnerSuggestThreads(bi.xsize, bi.ysize)));
            }
        } else if (s == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            size_t n = 0;
            ok = JxlDecoderImageOutBufferSize(dec, &fmt, &n) == JXL_DEC_SUCCESS && n == size_t(pic.w) * pic.h * 4;
            if (ok) { rgba.resize(n); ok = JxlDecoderSetImageOutBuffer(dec, &fmt, rgba.data(), n) == JXL_DEC_SUCCESS; }
        } else if (s == JXL_DEC_FULL_IMAGE) {
            have = true;   // first frame is enough
            break;
        } else if (s == JXL_DEC_SUCCESS) {
            break;
        } else {
            ok = false;
        }
    }
    JxlResizableParallelRunnerDestroy(runner);
    JxlDecoderDestroy(dec);
    if (!ok || !have) return false;
    pic.bgra.resize(rgba.size());
    for (size_t i = 0; i < rgba.size(); i += 4) {
        const uint32_t a = rgba[i + 3];
        pic.bgra[i] = uint8_t((rgba[i + 2] * a + 127) / 255);
        pic.bgra[i + 1] = uint8_t((rgba[i + 1] * a + 127) / 255);
        pic.bgra[i + 2] = uint8_t((rgba[i] * a + 127) / 255);
        pic.bgra[i + 3] = uint8_t(a);
    }
    return true;
}
#endif

} // namespace

bool jxl_builtin() {
#ifdef VOXEL_PLAYER_LIBJXL
    return true;
#else
    return false;
#endif
}

bool decode_cover(const Cover& c, Picture& out, std::wstring& how, std::wstring& why) {
    out = Picture{};
    // the .voxel format stores JPEG XL only
#ifdef VOXEL_PLAYER_LIBJXL
    how = L"libjxl";
    if (decode_jxl(c, out)) return true;
#endif
    how = L"WIC";
    if (decode_wic(c, out)) return true;
    out = Picture{};
    why = L"jxl";
    return false;
}

bool scale_picture(const Picture& in, uint32_t w, uint32_t h, Picture& out) {
    out = Picture{};
    if (in.empty() || !w || !h) return false;
    if (w == in.w && h == in.h) { out = in; return true; }
    Com com;
    IWICImagingFactory* f = wic();
    if (!f) return false;
    IWICBitmap* src = nullptr; IWICBitmapScaler* sc = nullptr;
    // HighQualityCubic: bicubic whose kernel widens with the reduction, so a large cover shrinks without
    // aliasing; also used for the rare cover smaller than its box (Fant is meant for shrinking only)
    const auto mode = static_cast<WICBitmapInterpolationMode>(4) /* WICBitmapInterpolationModeHighQualityCubic */;
    bool ok = SUCCEEDED(f->CreateBitmapFromMemory(in.w, in.h, GUID_WICPixelFormat32bppPBGRA, in.w * 4, UINT(in.bgra.size()),
                                                   const_cast<BYTE*>(in.bgra.data()), &src))
        && SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(src, w, h, mode));
    if (ok) {
        out.w = w; out.h = h; out.bgra.resize(size_t(w) * h * 4);
        ok = SUCCEEDED(sc->CopyPixels(nullptr, w * 4, UINT(out.bgra.size()), out.bgra.data()));
    }
    if (sc) sc->Release();
    if (src) src->Release();
    f->Release();
    if (!ok) out = Picture{};
    return ok;
}

} // namespace vp
