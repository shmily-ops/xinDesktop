#pragma once
#include "apps/settings-shell/ui/settings_canvas.h"
#include "platform/windows/wallpaper/static_image.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>

namespace lume::remake::panel_art {
namespace images = platform::windows::wallpaper;
using Microsoft::WRL::ComPtr;
using D2D1::ColorF;

// Use the same uninstalled Quicksand Bold shipped for the clock. Build one
// outline per popup for the shared title treatment.
template<std::size_t N>
ComPtr<ID2D1TransformedGeometry> Wordmark(SettingsCanvas& canvas,const char (&word)[N]) {
    std::wstring module(32768,L'\0');
    const auto length = GetModuleFileNameW(nullptr,module.data(),static_cast<DWORD>(module.size()));
    if (!length || length >= module.size()) return {};
    module.resize(length);
    const auto font = std::filesystem::path(module).parent_path()/L"ui/assets/fonts/Quicksand.otf";
    ComPtr<IDWriteFactory> write;
    ComPtr<IDWriteFontFile> file;
    ComPtr<IDWriteFontFace> face;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(write.GetAddressOf()))) ||
        FAILED(write->CreateFontFileReference(font.c_str(),nullptr,&file))) return {};
    BOOL supported = FALSE;
    DWRITE_FONT_FILE_TYPE type{};
    DWRITE_FONT_FACE_TYPE faceType{};
    UINT32 count = 0;
    IDWriteFontFile* files[]{file.Get()};
    if (FAILED(file->Analyze(&supported,&type,&faceType,&count)) || !supported || !count ||
        FAILED(write->CreateFontFace(faceType,1,files,0,DWRITE_FONT_SIMULATIONS_NONE,&face))) return {};
    UINT32 letters[N-1]{};
    for(std::size_t i=0;i<N-1;++i) letters[i]=static_cast<UINT32>(word[i]);
    UINT16 glyphs[std::size(letters)]{};
    DWRITE_GLYPH_METRICS metrics[std::size(letters)]{};
    DWRITE_FONT_METRICS fontMetrics{};
    face->GetMetrics(&fontMetrics);
    if (!fontMetrics.designUnitsPerEm || FAILED(face->GetGlyphIndices(letters,std::size(letters),glyphs)) ||
        FAILED(face->GetDesignGlyphMetrics(glyphs,std::size(letters),metrics))) return {};
    float advances[std::size(letters)]{};
    for (unsigned i=0; i<std::size(letters); ++i)
        advances[i] = metrics[i].advanceWidth * 40.f / fontMetrics.designUnitsPerEm - 1.25f;
    ComPtr<ID2D1Factory> factory;
    canvas.target->GetFactory(&factory);
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> pen;
    D2D1_RECT_F bounds{};
    if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&pen)) ||
        FAILED(face->GetGlyphRunOutline(40.f,glyphs,advances,nullptr,std::size(letters),FALSE,FALSE,pen.Get())) ||
        FAILED(pen->Close()) || FAILED(path->GetBounds(nullptr,&bounds)) ||
        bounds.right <= bounds.left || bounds.bottom <= bounds.top) return {};
    const float size = std::min(186.f/(bounds.right-bounds.left),37.f/(bounds.bottom-bounds.top));
    const auto placement = D2D1::Matrix3x2F::Scale(size,size) *
        D2D1::Matrix3x2F::Translation(16.f-bounds.left*size,42.f-(bounds.top+bounds.bottom)*.5f*size);
    ComPtr<ID2D1TransformedGeometry> result;
    if (FAILED(factory->CreateTransformedGeometry(path.Get(),placement,&result))) return {};
    return result;
}

inline ComPtr<ID2D1Bitmap> Bitmap(SettingsCanvas& c, const images::StaticImage& image) {
    if (!image.width || !image.height) return {};
    const auto format = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    ComPtr<ID2D1Bitmap> bitmap;
    if (FAILED(c.target->CreateBitmap(D2D1::SizeU(image.width,image.height), image.pixels.data(),
            image.width * 4, format, &bitmap))) return {};
    return bitmap;
}

inline ComPtr<ID2D1BitmapBrush> CoverBrush(SettingsCanvas& c, const images::StaticImage& image, D2D1_RECT_F rect) {
    const auto bitmap = Bitmap(c,image);
    ComPtr<ID2D1BitmapBrush> brush;
    if (!bitmap || FAILED(c.target->CreateBitmapBrush(bitmap.Get(),&brush))) return {};
    const float fit = std::max((rect.right-rect.left)/image.width,(rect.bottom-rect.top)/image.height);
    brush->SetTransform(D2D1::Matrix3x2F::Scale(fit,fit) * D2D1::Matrix3x2F::Translation(
        (rect.left+rect.right-image.width*fit)*.5f,(rect.top+rect.bottom-image.height*fit)*.5f));
    return brush;
}

inline std::shared_ptr<const images::StaticImage> BundledCover(unsigned resourceId) {
    const auto module = GetModuleHandleW(nullptr);
    const auto resource = FindResourceW(module,MAKEINTRESOURCEW(resourceId),RT_RCDATA);
    if (!resource) return {};
    const auto size = static_cast<std::size_t>(SizeofResource(module,resource));
    const auto bytes = static_cast<const char*>(LockResource(LoadResource(module,resource)));
    if (!bytes || !size) return {};
    images::StaticImageSource data;
    data.bytes = size;
    data.read = [bytes,size](std::uint64_t offset,char* dest,std::size_t length,std::size_t& read) {
        read = 0;
        if (offset > size) return false;
        read = std::min(length,size-static_cast<std::size_t>(offset));
        if (read) std::memcpy(dest,bytes+offset,read);
        return true;
    };
    // Only the four small JPEG resources are decoded here, at most
    // once per popup. The normal loader handles all disk and HTTP work.
    auto decoded = std::make_shared<images::StaticImage>();
    std::string error;
    if (images::LoadStaticImage({},&data,480,480,false,nullptr,*decoded,error) == images::StaticImageLoad::Loaded)
        return decoded;
    return {};
}

inline void Paint(SettingsCanvas& c,ID2D1Geometry* mark,ID2D1BitmapBrush* image,bool lightBackground) {
    if (image) {
        c.target->DrawGeometry(mark,image,1.1f);
        c.target->FillGeometry(mark,image);
    }
    const UINT32 ink=lightBackground?0x182039:0xffffff;
    c.SetBrush(ColorF(ink,image ? .31f : 1.f));
    c.target->DrawGeometry(mark,c.brush.Get(),1.1f);
    c.SetBrush(ColorF(ink,image ? (lightBackground?.22f:.44f) : 1.f));
    c.target->FillGeometry(mark,c.brush.Get());
}
} // namespace lume::remake::panel_art
