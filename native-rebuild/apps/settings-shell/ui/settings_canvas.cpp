#include "apps/settings-shell/ui/settings_canvas.h"
#include <algorithm>
#include <array>
#include <cwchar>

namespace lume::remake {
void SettingsCanvas::Reset() {
    resetIcon_.Reset();
    brush.Reset();
    target.Reset();
    // The software renderer keeps its raster caches on the factory after the
    // last target is released. Text formats can outlive it and remain shared.
    factory_.Reset();
    toggles_.clear();
    segments_.clear();
    frameActive_ = false;
    haveScope_ = false;
}

void SettingsCanvas::BeginFrame(MotionValue::TimePoint now, bool animationsEnabled, std::uint64_t scope) {
    if (!haveScope_ || frameScope_ != scope) {
        toggles_.clear();
        segments_.clear();
    }
    haveScope_ = true;
    frameScope_ = scope;
    frameTime_ = now;
    frameActive_ = true;
    animationsEnabled_ = animationsEnabled;
    toggleIndex_ = 0;
    segmentIndex_ = 0;
    if (++frameSerial_ == 0) {
        toggles_.clear();
        segments_.clear();
        ++frameSerial_;
    }
    if (!animationsEnabled_) {
        for (auto& item : toggles_) {
            item.second.position.Snap(item.second.position.Target());
            item.second.color.Snap(item.second.color.Target());
        }
        for (auto& item : segments_)
            item.second.position.Snap(item.second.position.Target());
    }
}

void SettingsCanvas::EndFrame() {
    if (!frameActive_) return;
    for (auto item = toggles_.begin(); item != toggles_.end();) {
        if (item->second.seenFrame != frameSerial_) item = toggles_.erase(item);
        else ++item;
    }
    for (auto item = segments_.begin(); item != segments_.end();) {
        if (item->second.seenFrame != frameSerial_) item = segments_.erase(item);
        else ++item;
    }
    frameActive_ = false;
}

bool SettingsCanvas::HasAnimations(MotionValue::TimePoint now) const {
    if (!animationsEnabled_) return false;
    for (const auto& item : toggles_) {
        if (item.second.seenFrame == frameSerial_ &&
            (item.second.position.Active(now) || item.second.color.Active(now))) return true;
    }
    for (const auto& item : segments_) {
        if (item.second.seenFrame == frameSerial_ && item.second.position.Active(now)) return true;
    }
    return false;
}

bool SettingsCanvas::Initialize(const std::string& language) {
    textRenderingLanguage_ = language;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(writeFactory_.GetAddressOf())))) return false;
    writeFactory_.As(&writeFactory2_);
    familyName = SelectFontFamily(
        {L"SF Pro Text", L"Inter", L"Segoe UI Variable Text", L"Segoe UI"}, L"Segoe UI");
    displayFontFamily_ = SelectFontFamily(
        {L"SF Pro Display", L"SF Pro Text", L"Inter", L"Segoe UI"}, L"Segoe UI");
    iconFontFamily_ = SelectFontFamily(
        {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}, L"Segoe MDL2 Assets");
    return InitializeTextFormats();
}

bool SettingsCanvas::InitializePopup(const std::string& language, const SettingsCanvas* host) {
    if (!host || !host->body || language != host->textRenderingLanguage_) return Initialize(language);
    // The menu and settings window share one UI thread. Borrow only immutable
    // resources; a popup must never bind the host's target to its temporary DC.
    factory_ = host->factory_;
    textRenderingLanguage_ = language;
    body = host->body;
    detail = host->detail;
    semibold = host->semibold;
    hero = host->hero;
    centered = host->centered;
    note = host->note;
    noteCentered = host->noteCentered;
    accountGlyph = host->accountGlyph;
    wallpaperLabel = host->wallpaperLabel;
    previewAction = host->previewAction;
    return true;
}

void SettingsCanvas::SetLanguage(const std::string& language) {
    if (!writeFactory_ || textRenderingLanguage_ == language) return;
    SettingsCanvas replacement;
    replacement.factory_ = factory_;
    replacement.writeFactory_ = writeFactory_;
    replacement.writeFactory2_ = writeFactory2_;
    replacement.familyName = familyName;
    replacement.displayFontFamily_ = displayFontFamily_;
    replacement.iconFontFamily_ = iconFontFamily_;
    replacement.textRenderingLanguage_ = language;
    if (replacement.InitializeTextFormats()) {
        replacement.target = std::move(target);
        replacement.brush = std::move(brush);
        *this = std::move(replacement);
    }
}

std::wstring SettingsCanvas::SelectFontFamily(std::initializer_list<const wchar_t*> candidates,
    const wchar_t* fallback) const {
    ComPtr<IDWriteFontCollection> collection;
    if (FAILED(writeFactory_->GetSystemFontCollection(collection.GetAddressOf(), FALSE)))
        return fallback;
    for (const wchar_t* candidate : candidates) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(collection->FindFamilyName(candidate, &index, &exists)) && exists)
            return candidate;
    }
    return fallback;
}

bool SettingsCanvas::MakeTextFormat(float size, DWRITE_FONT_WEIGHT weight, ComPtr<IDWriteTextFormat>& output,
    const wchar_t* family) {
    if (!family) family = familyName.c_str();
    const wchar_t* locale = textRenderingLanguage_ == "en" ? L"en-US" :
        textRenderingLanguage_ == "zh-TW" ? L"zh-TW" : L"zh-CN";
    if (FAILED(writeFactory_->CreateTextFormat(
        family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, size, locale, output.GetAddressOf()))) return false;
    output->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    output->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    ApplyTextRendering(output, family, weight, size);
    return true;
}

bool SettingsCanvas::InitializeTextFormats() {
    CreateChineseFontFallback();

    const auto bodyWeight = familyName == L"SF Pro Text"
        ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_MEDIUM;
    if (!MakeTextFormat(13.0f, bodyWeight, body) ||
        !MakeTextFormat(13.0f, DWRITE_FONT_WEIGHT_NORMAL, guideBody) ||
        !MakeTextFormat(13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, semibold) ||
        !MakeTextFormat(15.0f, DWRITE_FONT_WEIGHT_BOLD, title, displayFontFamily_.c_str()) ||
        !MakeTextFormat(22.0f, DWRITE_FONT_WEIGHT_BOLD, hero, displayFontFamily_.c_str()) ||
        !MakeTextFormat(11.0f, bodyWeight, note) ||
        !MakeTextFormat(11.0f, bodyWeight, noteCentered) ||
        !MakeTextFormat(13.0f, bodyWeight, button) ||
        !MakeTextFormat(13.0f, bodyWeight, centered) ||
        !MakeTextFormat(20.0f, DWRITE_FONT_WEIGHT_BOLD, profileName, displayFontFamily_.c_str()) ||
        !MakeTextFormat(12.0f, DWRITE_FONT_WEIGHT_NORMAL, accountGlyph, iconFontFamily_.c_str()) ||
        !MakeTextFormat(13.0f, bodyWeight, detail) ||
        !MakeTextFormat(11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, wallpaperLabel) ||
        !MakeTextFormat(11.f, DWRITE_FONT_WEIGHT_BOLD, previewTitle, displayFontFamily_.c_str()) ||
        !MakeTextFormat(8.5f, DWRITE_FONT_WEIGHT_MEDIUM, previewMeta) ||
        !MakeTextFormat(10.f, DWRITE_FONT_WEIGHT_MEDIUM, previewAction) ||
        !MakeTextFormat(17.f, DWRITE_FONT_WEIGHT_NORMAL, wallpaperHeart, iconFontFamily_.c_str())) return false;
    for (auto* format : {hero.Get(), noteCentered.Get(), button.Get(), centered.Get(), wallpaperLabel.Get(), wallpaperHeart.Get()})
        format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    noteCentered->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    note->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    note->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    guideBody->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    guideBody->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    guideBody->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,18.f,14.f);
    profileName->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    previewAction->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    accountGlyph->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    detail->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    ComPtr<IDWriteInlineObject> ellipsis;
    DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    for (auto* format : {detail.Get(), profileName.Get(), centered.Get(), title.Get(),
             semibold.Get(), hero.Get(), wallpaperLabel.Get(), previewTitle.Get()}) {
        if (SUCCEEDED(writeFactory_->CreateEllipsisTrimmingSign(format, ellipsis.ReleaseAndGetAddressOf())))
            format->SetTrimming(&trimming, ellipsis.Get());
    }
    return true;
}

IDWriteFontFallback* SettingsCanvas::CreateChineseFontFallback() {
    if (!writeFactory2_ || textRenderingLanguage_ == "en") return nullptr;
    ComPtr<IDWriteFontFallbackBuilder> builder;
    if (FAILED(writeFactory2_->CreateFontFallbackBuilder(builder.GetAddressOf()))) return nullptr;

    constexpr std::array<DWRITE_UNICODE_RANGE, 6> hanRanges{{
        {0x3000, 0x303F}, {0x3400, 0x4DBF}, {0x4E00, 0x9FFF},
        {0xF900, 0xFAFF}, {0xFF00, 0xFF65}, {0xFFE0, 0xFFEF},
    }};
    const bool useTraditional = textRenderingLanguage_ == "zh-TW";
    const wchar_t* targetFamilyNames[3] = {
        useTraditional ? L"PingFang TC" : L"PingFang SC",
        useTraditional ? L"Noto Sans TC" : L"Noto Sans SC",
        useTraditional ? L"Microsoft JhengHei UI" : L"Microsoft YaHei UI",
    };
    if (FAILED(builder->AddMapping(
            hanRanges.data(), static_cast<UINT32>(hanRanges.size()), targetFamilyNames,
            static_cast<UINT32>(std::size(targetFamilyNames)), nullptr, nullptr, nullptr, 1.0f))) {
        return nullptr;
    }
    ComPtr<IDWriteFontFallback> systemFallback;
    if (SUCCEEDED(writeFactory2_->GetSystemFontFallback(systemFallback.GetAddressOf())))
        builder->AddMappings(systemFallback.Get());
    if (FAILED(builder->CreateFontFallback(cjkFallback_.ReleaseAndGetAddressOf()))) return nullptr;
    return cjkFallback_.Get();
}

void SettingsCanvas::ApplyTextRendering(const ComPtr<IDWriteTextFormat>& formatBase, const wchar_t* name, DWRITE_FONT_WEIGHT weight, float size) {
    if (!formatBase) return;
    ComPtr<IDWriteTextFormat1> format;
    if (FAILED(formatBase.As(&format))) return;
    if (cjkFallback_) format->SetFontFallback(cjkFallback_.Get());

    // Keep CJK glyphs on the primary UI font's baseline. This avoids the
    // vertical drift caused by system-selected fallback font metrics.
    if (textRenderingLanguage_ == "en") return;
    ComPtr<IDWriteFontCollection> collection;
    if (FAILED(writeFactory_->GetSystemFontCollection(collection.GetAddressOf()))) return;
    UINT32 familyIndex = 0;
    BOOL exists = FALSE;
    if (FAILED(collection->FindFamilyName(name, &familyIndex, &exists)) || !exists)
        return;
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteFont> font;
    DWRITE_FONT_METRICS metrics{};
    if (FAILED(collection->GetFontFamily(familyIndex, family.GetAddressOf())) ||
        FAILED(family->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL,
            DWRITE_FONT_STYLE_NORMAL, font.GetAddressOf()))) return;
    font->GetMetrics(&metrics);
    if (metrics.designUnitsPerEm == 0) return;
    const float em = size / static_cast<float>(metrics.designUnitsPerEm);
    const float lineHeight = static_cast<float>(
        metrics.ascent + metrics.descent + metrics.lineGap) * em;
    format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, lineHeight,
        static_cast<float>(metrics.ascent) * em);
}

HRESULT SettingsCanvas::EnsureRenderTarget(HWND hwnd, UINT dpi, HDC surface) {
    if (!factory_) {
        const auto created = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf());
        if (FAILED(created)) return created;
    }
    RECT client{};
    GetClientRect(hwnd, &client);
    const UINT width = static_cast<UINT>(std::max<LONG>(1, client.right - client.left));
    const UINT height = static_cast<UINT>(std::max<LONG>(1, client.bottom - client.top));
    if (target) {
        const auto size = target->GetPixelSize();
        if (size.width == width && size.height == height) return S_OK;
        if (surface) {
            ComPtr<ID2D1DCRenderTarget> dc;
            return SUCCEEDED(target.As(&dc)) ? dc->BindDC(surface, &client) : E_NOINTERFACE;
        }
        ComPtr<ID2D1HwndRenderTarget> window;
        return SUCCEEDED(target.As(&window)) ? window->Resize(D2D1::SizeU(width, height)) : E_NOINTERFACE;
    }
    // The settings window only repaints on input or changes. Keep its lifetime
    // independent of the GPU device used by desktop materials.
    auto targetProperties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
            surface ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE),
        static_cast<float>(dpi), static_cast<float>(dpi));
    HRESULT result;
    if (surface) {
        ComPtr<ID2D1DCRenderTarget> dc;
        result = factory_->CreateDCRenderTarget(&targetProperties, &dc);
        if (SUCCEEDED(result)) result = dc->BindDC(surface, &client);
        target = std::move(dc);
    } else {
        const auto props = D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(width, height));
        ComPtr<ID2D1HwndRenderTarget> window;
        result = factory_->CreateHwndRenderTarget(targetProperties, props, &window);
        if (FAILED(result)) {
            targetProperties.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
            result = factory_->CreateHwndRenderTarget(targetProperties, props, &window);
        }
        target = std::move(window);
    }
    if (SUCCEEDED(result)) {
        target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        result = target->CreateSolidColorBrush(Palette{}.text, brush.GetAddressOf());
    }
    if (FAILED(result)) Reset();
    return result;
}

Microsoft::WRL::ComPtr<ID2D1Bitmap> SettingsCanvas::DecodeBitmap(IWICImagingFactory* factory, BYTE* bytes, DWORD size) {
    if (!target || !factory || !bytes || !size) return {};
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<ID2D1Bitmap> bitmap;
    if (FAILED(factory->CreateStream(stream.GetAddressOf())) ||
        FAILED(stream->InitializeFromMemory(bytes, size)) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad,
            decoder.GetAddressOf())) ||
        FAILED(decoder->GetFrame(0, frame.GetAddressOf())) ||
        FAILED(factory->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)) ||
        FAILED(target->CreateBitmapFromWicBitmap(converter.Get(), nullptr, bitmap.GetAddressOf()))) return {};
    return bitmap;
}

void SettingsCanvas::SetBrush(D2D1_COLOR_F color) {
    brush->SetColor(color);
}

void SettingsCanvas::FillRect(float left, float top, float right, float bottom, D2D1_COLOR_F color) {
    SetBrush(color);
    target->FillRectangle(D2D1::RectF(left, top, right, bottom), brush.Get());
}

void SettingsCanvas::FillRoundRect(float left, float top, float right, float bottom, float radius, D2D1_COLOR_F color) {
    SetBrush(color);
    const auto bounds = D2D1::RectF(left, top, right, bottom);
    target->FillRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), brush.Get());
}

void SettingsCanvas::DrawRoundRect(float left, float top, float right, float bottom, float radius,
    D2D1_COLOR_F color, float stroke) {
    SetBrush(color);
    const auto bounds = D2D1::RectF(left, top, right, bottom);
    target->DrawRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), brush.Get(), stroke);
}

void SettingsCanvas::FillEllipse(float centerX, float centerY, float radiusX, float radiusY, D2D1_COLOR_F color) {
    SetBrush(color);
    target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(centerX, centerY), radiusX, radiusY), brush.Get());
}

float SettingsCanvas::TextWidth(const std::wstring& value, IDWriteTextFormat* format) const {
    ComPtr<IDWriteTextLayout> layout;
    DWRITE_TEXT_METRICS metrics{};
    if (!writeFactory_ || FAILED(writeFactory_->CreateTextLayout(value.c_str(), static_cast<UINT32>(value.size()),
        format, 4096.f, 64.f, &layout)) || FAILED(layout->GetMetrics(&metrics))) return 0.f;
    return metrics.width;
}

void SettingsCanvas::IntroductionPanel(D2D1_RECT_F r) {
    FillRoundRect(r.left,r.top+2,r.right,r.bottom+2,22,D2D1::ColorF(0x344266,.12f));
    FillRoundRect(r.left,r.top,r.right,r.bottom,22,D2D1::ColorF(0xF4F4F7,.94f));
    DrawRoundRect(r.left+.5f,r.top+.5f,r.right-.5f,r.bottom-.5f,21.5f,D2D1::ColorF(0xFFFFFF,.85f));
}

void SettingsCanvas::Text(const wchar_t* text, IDWriteTextFormat* format, float left, float top,
    float right, float bottom, D2D1_COLOR_F color) {
    if (!text || right <= left || bottom <= top) return;
    SetBrush(color);
    target->DrawTextW(text, static_cast<UINT32>(std::wcslen(text)), format,
        D2D1::RectF(left, top, right, bottom), brush.Get(),
        D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT,
        DWRITE_MEASURING_MODE_NATURAL);
}

void SettingsCanvas::DrawChevron(float centerX, float centerY, bool left, bool enabled, const Palette& palette) {
    const float direction = left ? 1.0f : -1.0f;
    SetBrush(enabled ? palette.secondary : palette.tertiary);
    target->DrawLine(D2D1::Point2F(centerX + 2.5f * direction, centerY - 6.0f),
        D2D1::Point2F(centerX - 2.5f * direction, centerY), brush.Get(), 1.7f);
    target->DrawLine(D2D1::Point2F(centerX - 2.5f * direction, centerY),
        D2D1::Point2F(centerX + 2.5f * direction, centerY + 6.0f), brush.Get(), 1.7f);
}

void SettingsCanvas::DrawResetIcon(float x, float y, D2D1_COLOR_F color) {
    // One scalable outline for every heading, independent of installed symbol fonts.
    if (!resetIcon_) {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory_->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return;
        sink->BeginFigure({-3.85f, 2.f}, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment({-4.2f, -1.1f}, {4.35f, 4.35f}, 0,
            D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->BeginFigure({-4.4f, -4.25f}, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLine({-4.4f, -1.f});
        sink->AddLine({-1.15f, -1.f});
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (FAILED(sink->Close())) return;
        resetIcon_ = std::move(path);
    }
    D2D1_MATRIX_3X2_F previous;
    target->GetTransform(&previous);
    target->SetTransform(D2D1::Matrix3x2F::Translation(x, y) * previous);
    SetBrush(color);
    target->DrawGeometry(resetIcon_.Get(), brush.Get(), 1.15f);
    target->SetTransform(previous);
}

void SettingsCanvas::EditableValue(const wchar_t* value, float left, float right, float center) {
    const Palette palette;
    Text(value, detail.Get(), left + 110, center - 14, right - 34, center + 14, palette.secondary);
    const float x = right - 17;
    SetBrush(palette.secondary);
    const D2D1_POINT_2F points[]{{x-5.5f,center+5.5f}, {x-4.8f,center+2}, {x+2.8f,center-5.6f},
        {x+5.6f,center-2.8f}, {x-2,center+4.8f}, {x-5.5f,center+5.5f}};
    for (int i = 1; i < 6; ++i) target->DrawLine(points[i-1], points[i], brush.Get(), 1.25f);
    target->DrawLine({x+1,center-3.8f}, {x+3.8f,center-1}, brush.Get(), 1.15f);
}

void SettingsCanvas::Disclosure(float right, float center) {
    const auto tip = D2D1::Point2F(right - 10.5f, center);
    SetBrush(D2D1::ColorF(0x000000, 0.25f));
    for (const float offset : {-4.5f, 4.5f})
        target->DrawLine(D2D1::Point2F(right - 15, center + offset), tip, brush.Get(), 1.5f);
}

void SettingsCanvas::Toggle(float right, float center, bool enabled, bool busy, std::uint64_t id) {
    float position = enabled ? 1.0f : 0.0f;
    float color = enabled && !busy ? 1.0f : 0.0f;
    if (frameActive_) {
        const ControlId key{id ? id : ++toggleIndex_, id == 0};
        auto& motion = toggles_[key];
        motion.seenFrame = frameSerial_;
        if (animationsEnabled_) {
            // A synchronous settings write can delay this paint. Reverse from
            // the last drawn frame, keeping unseen elapsed motion off screen.
            if (motion.position.Initialized() && motion.position.Target() != position)
                motion.position.Snap(motion.paintedPosition);
            if (motion.color.Initialized() && motion.color.Target() != color)
                motion.color.Snap(motion.paintedColor);
            motion.position.Retarget(position, frameTime_, std::chrono::milliseconds(180));
            motion.color.Retarget(color, frameTime_, std::chrono::milliseconds(180));
        } else {
            motion.position.Snap(position);
            motion.color.Snap(color);
        }
        position = motion.position.Value(frameTime_);
        color = motion.color.Value(frameTime_);
        motion.paintedPosition = position;
        motion.paintedColor = color;
    }
    const auto off = D2D1::ColorF(0xDCDCDC);
    const auto on = D2D1::ColorF(0x007AFF);
    constexpr float trackWidth = 40.0f;
    constexpr float trackHeight = 22.0f;
    constexpr float thumbRadius = 8.0f;
    const float trackLeft = right - 10.0f - trackWidth;
    FillRoundRect(trackLeft, center - trackHeight / 2, right - 10.0f,
        center + trackHeight / 2, trackHeight / 2,
        D2D1::ColorF(off.r + (on.r - off.r) * color,
            off.g + (on.g - off.g) * color, off.b + (on.b - off.b) * color));
    const float knob = trackLeft + trackHeight / 2 +
        (trackWidth - trackHeight) * position;
    FillEllipse(knob, center, thumbRadius, thumbRadius, Palette{}.white);
}

void SettingsCanvas::Segmented(float left, float top, float right, float bottom,
    std::initializer_list<const wchar_t*> labels, int selected, bool focused, std::uint64_t id) {
    const auto count = labels.size();
    const float gap = 4.f;
    if (!count || right - left <= gap * static_cast<float>(count - 1) || bottom <= top) return;
    selected = std::clamp(selected, 0, static_cast<int>(count - 1));
    float position = static_cast<float>(selected);
    if (frameActive_) {
        const ControlId key{id ? id : ++segmentIndex_, id == 0};
        auto& motion = segments_[key];
        motion.seenFrame = frameSerial_;
        if (!animationsEnabled_ || motion.count != count) {
            motion.position.Snap(position);
        } else {
            if (motion.position.Initialized() && motion.position.Target() != position)
                motion.position.Snap(motion.paintedPosition);
            motion.position.Retarget(position, frameTime_, std::chrono::milliseconds(210));
        }
        motion.count = count;
        position = motion.position.Value(frameTime_);
        motion.paintedPosition = position;
    }
    const Palette palette;
    const float width = (right - left - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
    const float step = width + gap;
    const float selectionLeft = left + step * position;
    const float selectionRight = selectionLeft + width;
    const float radius = std::min((bottom - top) / 2.f, width / 2.f);
    FillRoundRect(selectionLeft, top, selectionRight, bottom, radius, D2D1::ColorF(0x2399FA));
    if (width > 2.f && bottom - top > 2.f)
        DrawRoundRect(selectionLeft + 1.f, top + 1.f, selectionRight - 1.f, bottom - 1.f,
            std::max(0.f, radius - 1.f), D2D1::ColorF(0xFFFFFF, .28f));
    if (focused)
        DrawRoundRect(selectionLeft - 2.f, top - 2.f, selectionRight + 2.f, bottom + 2.f,
            radius + 2.f, palette.selected, 1.5f);
    const auto drawLabels = [&](D2D1_COLOR_F color) {
        std::size_t index = 0;
        for (const auto* label : labels) {
            const float labelLeft = left + static_cast<float>(index) * step;
            Text(label, centered.Get(), labelLeft, top, labelLeft + width, bottom, color);
            ++index;
        }
    };
    drawLabels(palette.secondary);
    // Keep text outside the selection readable throughout the slide. The same
    // rounded shape as the blue background masks the white text at its edges.
    const auto selectionShape = D2D1::RoundedRect(
        D2D1::RectF(selectionLeft, top, selectionRight, bottom), radius, radius);
    ComPtr<ID2D1RoundedRectangleGeometry> textMask;
    if (SUCCEEDED(factory_->CreateRoundedRectangleGeometry(&selectionShape, textMask.GetAddressOf()))) {
        const auto layer = D2D1::LayerParameters(D2D1::RectF(left, top, right, bottom), textMask.Get());
        target->PushLayer(&layer, nullptr);
        drawLabels(palette.white);
        target->PopLayer();
    }
}

void SettingsCanvas::Divider(float left, float y, float right) {
    FillRect(left + 10, y - 0.5f, right - 10, y + 0.5f, D2D1::ColorF(0x000000, 0.08f));
}
}
