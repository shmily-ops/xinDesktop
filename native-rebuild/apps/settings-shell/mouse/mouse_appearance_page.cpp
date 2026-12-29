#include "apps/settings-shell/mouse/mouse_appearance_page.h"
#include "apps/settings-shell/membership_badge.h"
#include "apps/settings-shell/ui/settings_rows.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <type_traits>

namespace lume::remake {
namespace {

constexpr std::array Themes{
    mouse::Theme::Midnight,
    mouse::Theme::DeskPet,
    mouse::Theme::Lightning,
    mouse::Theme::NeonTrail,
    mouse::Theme::NuclearGlow,
    mouse::Theme::CurvyChrome,
    mouse::Theme::Bubbles,
    mouse::Theme::Water,
    mouse::Theme::GreenGee,
    mouse::Theme::PurpleGlowing,
    mouse::Theme::HandDrawn,
    mouse::Theme::GlowingRgb,
    mouse::Theme::Obsidian,
    mouse::Theme::LightningPlasma,
    mouse::Theme::InternalCombustion,
    mouse::Theme::Hacker,
    mouse::Theme::BoldCartoonPixel,
    mouse::Theme::AnimatedDrawn
};
constexpr std::array ThemeNames{
    &labels::MouseAppearanceMidnight,
    &labels::DeskPet,
    &labels::MouseAppearanceLightning,
    &labels::MouseAppearanceNeonTrail,
    &labels::MouseAppearanceNuclearGlow,
    &labels::MouseAppearanceCurvyChrome,
    &labels::MouseAppearanceBubbles,
    &labels::MouseAppearanceWater,
    &labels::MouseAppearanceGreenGee,
    &labels::MouseAppearancePurpleGlowing,
    &labels::MouseAppearanceHandDrawn,
    &labels::MouseAppearanceGlowingRgb,
    &labels::MouseAppearanceObsidian,
    &labels::MouseAppearanceLightningPlasma,
    &labels::MouseAppearanceInternalCombustion,
    &labels::MouseAppearanceHacker,
    &labels::MouseAppearanceBoldCartoonPixel,
    &labels::MouseAppearanceAnimatedDrawn
};
static_assert(Themes.size() == MouseStyleCount && ThemeNames.size() == Themes.size());
static_assert(std::size(labels::MidnightSkins) == mouse::CatSkinCount);
static_assert(std::size(labels::MidnightToys) == mouse::CatToyCount);
constexpr unsigned SkinGrid = 4;
static_assert(SkinGrid * SkinGrid == mouse::CatSkinCount);

const labels::Text& ThemeDescription(mouse::Theme theme) {
    if (theme == mouse::Theme::Midnight) return labels::MouseAppearanceMidnightDescription;
    if (theme == mouse::Theme::DeskPet) return labels::DeskPetDescription;
    if (theme == mouse::Theme::AnimatedDrawn) return labels::MouseAppearanceAnimatedDrawnDescription;
    return labels::MouseAppearanceFullThemeDescription;
}
constexpr float StyleHeadingTop = 62.f;
constexpr float StylePanelTop = 92.f;
constexpr float PanelInset = 10.f;
constexpr float StyleCardsTop = StylePanelTop + PanelInset;
constexpr float Toolbar = 52.f;
constexpr int Columns = 3, VisibleRows = 2;
constexpr float CardGap = 7.f;
constexpr float PreviewWidth = 160.f;
constexpr float PreviewHeight = 150.f;
constexpr float PreviewCursorSize = 104.f;
constexpr int PreviewSourceCursorSize = 208;
constexpr int ResetKeyboardFocus = static_cast<int>(Themes.size());

std::wstring SizeReadout(int size) {
    return std::to_wstring(size) + L" px";
}

std::wstring (*const PointerSizeReadout)(int) = SizeReadout;

bool Contains(D2D1_RECT_F rect, float x, float y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

struct StyleGrid {
    float left, width, height, pitch, bottom, position, last;
    D2D1_RECT_F panel, clip;

    StyleGrid(PageBounds bounds, std::size_t count, float first = 0.f) {
        const int rows = static_cast<int>((count + Columns - 1) / Columns);
        const int visible = std::min(VisibleRows, rows);
        last = static_cast<float>(std::max(0, rows - VisibleRows));
        position = std::clamp(first, 0.f, last);
        left = bounds.left + PanelInset;
        const float right = bounds.right - PanelInset;
        width = std::max(1.f, (right - left - (Columns - 1) * CardGap) / Columns);
        const float image = std::min(std::max(0.f, width - 10.f) * .68f, 100.f);
        height = image + 43.f;
        pitch = height + CardGap;
        const float cardsBottom = StyleCardsTop + visible * pitch - (visible ? CardGap : 0.f);
        bottom = cardsBottom + PanelInset;
        panel = D2D1::RectF(bounds.left, StylePanelTop, bounds.right, bottom);
        clip = D2D1::RectF(left - 1.f, StyleCardsTop - 1.f, right + 1.f, cardsBottom + 1.f);
    }

    float SettingsTop() const { return bottom + 20.f; }

    D2D1_RECT_F Card(std::size_t index) const {
        const float x = left + static_cast<float>(index % Columns) * (width + CardGap);
        const float y = StyleCardsTop + (static_cast<float>(index / Columns) - position) * pitch;
        return D2D1::RectF(x, y, x + width, y + height);
    }
};

void CheckMark(SettingsCanvas& canvas, float x, float y, D2D1_COLOR_F color) {
    canvas.SetBrush(color);
    canvas.target->DrawLine({x - 3.7f, y}, {x - 1.1f, y + 2.7f}, canvas.brush.Get(), 1.55f);
    canvas.target->DrawLine({x - 1.5f, y + 3.1f}, {x + 3.8f, y - 3.2f}, canvas.brush.Get(), 1.55f);
}

void DownloadMark(SettingsCanvas& canvas, float x, float y, D2D1_COLOR_F color) {
    canvas.SetBrush(color);
    canvas.target->DrawLine({x, y - 6.f}, {x, y + 2.f}, canvas.brush.Get(), 1.5f);
    canvas.target->DrawLine({x - 3.5f, y - 1.f}, {x, y + 2.5f}, canvas.brush.Get(), 1.5f);
    canvas.target->DrawLine({x, y + 2.5f}, {x + 3.5f, y - 1.f}, canvas.brush.Get(), 1.5f);
    canvas.target->DrawLine({x - 5.5f, y + 3.f}, {x - 5.5f, y + 6.f}, canvas.brush.Get(), 1.4f);
    canvas.target->DrawLine({x - 5.5f, y + 6.f}, {x + 5.5f, y + 6.f}, canvas.brush.Get(), 1.4f);
    canvas.target->DrawLine({x + 5.5f, y + 6.f}, {x + 5.5f, y + 3.f}, canvas.brush.Get(), 1.4f);
}

} // namespace

void MouseAppearancePage::Build() {
    activeTheme_ = controller_.ActiveTheme();
    if (controller_.CompanionEnabled(mouse::Theme::Midnight)) pointerTheme_.reset();
    else pointerTheme_ = activeTheme_ == mouse::Theme::DeskPet ? controller_.SystemTheme() : activeTheme_;
    canReset_ = controller_.CanRestoreOriginal() || controller_.DownloadingTheme().has_value();
    const auto nextSize = controller_.PointerBaseSize();
    if (previewSize_ != nextSize) {
        previews_ = {};
    }
    previewSize_ = nextSize;

    rows_.Group(labels::MouseAppearanceSettings, [this] {
        return controller_.ResetSettings(activeTheme_);
    });
    controller_.RequestMidnightPreview();
    if (activeTheme_ && mouse::IsCompanion(*activeTheme_)) {
        const auto choices = [this](const auto& names) {
            std::vector<std::wstring> values;
            for (const auto& name : names) values.emplace_back(name.For(language_));
            return values;
        };
        const auto percent = [](int value) { return std::to_wstring(value) + L"%"; };
        if (activeTheme_ == mouse::Theme::DeskPet) {
            using Desk = mouse::DeskOptions;
            const auto& options = controller_.DeskSettings();
            const auto commit = [this](auto field) {
                return [this, field](int value) {
                    auto next = controller_.DeskSettings();
                    if constexpr (std::is_same_v<decltype(field), bool Desk::*>) next.*field = value != 0;
                    else next.*field = static_cast<unsigned>(value);
                    return controller_.SetDeskOptions(next);
                };
            };
            rows_.Choice(labels::MidnightSkin, choices(labels::MidnightSkins), static_cast<int>(options.skin), commit(&Desk::skin));
            rows_.Slider(labels::MidnightSize, labels::Empty, labels::Empty, Desk::MinSize, Desk::MaxSize, 1,
                static_cast<int>(options.size), commit(&Desk::size), PointerSizeReadout);
            rows_.Switch(labels::DeskFade, options.fade, commit(&Desk::fade));
            rows_.Switch(labels::DeskKeyNames, options.showKeyNames, commit(&Desk::showKeyNames),
                labels::DeskKeyNamesNote, true);
            rows_.Switch(labels::MidnightNap, options.naps, commit(&Desk::naps));
            rows_.Choice(labels::MidnightToy, choices(labels::MidnightToys),
                static_cast<int>(options.toy), commit(&Desk::toy));
            rows_.Switch(labels::DeskSwap, options.animateSwap, commit(&Desk::animateSwap));
            rows_.Switch(labels::DeskFullscreen, options.hideFullscreen, commit(&Desk::hideFullscreen));
            return;
        }
        using Options = mouse::MidnightOptions;
        const auto& options = controller_.Options();
        const auto commit = [this](auto field) {
            return [this, field](int value) {
                auto next = controller_.Options();
                if constexpr (std::is_same_v<decltype(field), bool Options::*>) next.*field = value != 0;
                else next.*field = static_cast<unsigned>(value);
                if (!controller_.SetMidnightOptions(next)) return false;
                RebuildAfterCommit();
                return true;
            };
        };
        rows_.Slider(labels::MidnightSize, labels::Empty, labels::Empty,
            mouse::MidnightMinimum, mouse::MidnightMaximum, 1, static_cast<int>(controller_.MidnightSize()),
            [this](int size) { return controller_.SetMidnightSize(static_cast<unsigned>(size)); }, PointerSizeReadout);
        rows_.Choice(labels::MidnightSkin, choices(labels::MidnightSkins),
            static_cast<int>(options.skin), commit(&Options::skin));
        rows_.Slider(labels::MidnightOpacity, labels::Empty, labels::Empty, 30, 100, 1,
            static_cast<int>(options.opacity), commit(&Options::opacity), percent);
        rows_.Switch(labels::MidnightHidePointer, options.hidePointer, commit(&Options::hidePointer));
        if (options.hidePointer) rows_.Switch(labels::MidnightDot, options.showDot, commit(&Options::showDot));
        rows_.Switch(labels::MidnightTyping, options.hideTyping, commit(&Options::hideTyping));
        rows_.Switch(labels::MidnightNap, options.naps, commit(&Options::naps));
        rows_.Choice(labels::MidnightToy, choices(labels::MidnightToys),
            static_cast<int>(options.toy), commit(&Options::toy));
        rows_.Switch(labels::MidnightSounds, options.sounds, commit(&Options::sounds));
        if (options.sounds) rows_.Slider(labels::MidnightVolume, labels::Empty, labels::Empty, 5, 100, 1,
            static_cast<int>(options.volume), commit(&Options::volume), percent);
        return;
    }
    rows_.Slider(labels::MouseAppearanceSize, labels::Empty, labels::Empty, 32, 256, 1,
        static_cast<int>(previewSize_),
        [this](int size) {
            const bool saved = controller_.SetPointerBaseSize(static_cast<unsigned>(size));
            if (saved) RebuildAfterCommit();
            return saved;
        }, PointerSizeReadout);
}

float MouseAppearancePage::GridPosition() const {
    // The guided examples are all on the first line. Leave the user's inner
    // scroll position untouched, including when a download refreshes the page.
    return guidePreview_ ? 0.f : position_.Value(MotionValue::Clock::now());
}

void MouseAppearancePage::LayoutRows(PageBounds bounds) {
    rows_.SetFirstHeading(StyleGrid(bounds, Themes.size()).SettingsTop());
}

float MouseAppearancePage::Bottom(PageBounds bounds) const {
    return StyleGrid(bounds, Themes.size()).SettingsTop() + rows_.Bottom() - rows_.FirstHeading();
}

D2D1_RECT_F MouseAppearancePage::GuideTarget(PageBounds bounds, GuideAnchor anchor) const {
    const StyleGrid grid(bounds, Themes.size(), GridPosition());
    if (anchor.group == 0 && anchor.row < Columns) {
        auto card = grid.Card(anchor.row);
        card.top -= bounds.scroll;
        card.bottom -= bounds.scroll;
        return card;
    }
    if (anchor.group != 1 || anchor.row != 0) return {};
    // The host asks before Paint, including on resize. Account for the new
    // gallery height before using the current theme's actual size row.
    bounds.scroll += rows_.FirstHeading() - grid.SettingsTop();
    const std::size_t sizeRow = activeTheme_ == mouse::Theme::DeskPet ? 1 : 0;
    return rows_.GuideTarget(bounds, {0, sizeRow});
}

bool MouseAppearancePage::Wheel(PageBounds bounds, float x, float y, float delta) {
    if (guidePreview_ || Dragging() || y < Toolbar || y >= bounds.height) return false;
    const StyleGrid grid(bounds, Themes.size());
    if (!Contains(grid.panel, x, y + bounds.scroll) || grid.last == 0.f) return false;
    const float next = std::clamp(position_.Target() - delta / WHEEL_DELTA, 0.f, grid.last);
    if (position_.Target() == next) return false;
    position_.Retarget(next, MotionValue::Clock::now(), MotionValue::Duration(animationsEnabled_ ? 145 : 0));
    return true;
}

void MouseAppearancePage::KeepVisible(PageBounds bounds, float& scroll) {
    float top = StyleHeadingTop, bottom = StyleHeadingTop + 20.f;
    if (keyboardFocus_ >= 0 && keyboardFocus_ < static_cast<int>(Themes.size())) {
        const int row = keyboardFocus_ / Columns;
        const auto first = std::clamp(position_.Target(),
            static_cast<float>(std::max(0, row - VisibleRows + 1)), static_cast<float>(row));
        position_.Retarget(first, MotionValue::Clock::now(), MotionValue::Duration(animationsEnabled_ ? 145 : 0));
        const auto card = StyleGrid(bounds, Themes.size(), first).Card(static_cast<std::size_t>(keyboardFocus_));
        top = card.top;
        bottom = card.bottom;
    }
    const float upper = std::max(0.f, top - Toolbar - 6.f);
    scroll = std::clamp(scroll, std::clamp(bottom + 8.f - bounds.height, 0.f, upper), upper);
}

Microsoft::WRL::ComPtr<ID2D1Bitmap> MouseAppearancePage::LoadPreview(
    SettingsCanvas& canvas, mouse::Theme theme, unsigned skin) const {
    ComPtr<ID2D1Bitmap> result;
    ComPtr<IWICImagingFactory> imaging;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(imaging.GetAddressOf()))) &&
        SUCCEEDED(imaging->CreateDecoderFromFilename(controller_.PreviewImagePath(theme).c_str(),
            nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf())) &&
        SUCCEEDED(decoder->GetFrame(0, frame.GetAddressOf()))) {
        IWICBitmapSource* image = frame.Get();
        ComPtr<IWICBitmapClipper> tile;
        if (mouse::IsCompanion(theme)) {
            // Crop before uploading to D2D. The two sheets can have different
            // cell sizes, and filtering must never sample the neighbouring cat.
            UINT width = 0, height = 0;
            if (skin >= mouse::CatSkinCount || FAILED(frame->GetSize(&width, &height)) ||
                !width || !height || width % SkinGrid || height % SkinGrid) return {};
            const auto w = static_cast<INT>(width / SkinGrid);
            const auto h = static_cast<INT>(height / SkinGrid);
            const WICRect cell{static_cast<INT>(skin % SkinGrid) * w,
                static_cast<INT>(skin / SkinGrid) * h, w, h};
            if (FAILED(imaging->CreateBitmapClipper(tile.GetAddressOf())) ||
                FAILED(tile->Initialize(frame.Get(), &cell))) return {};
            image = tile.Get();
        }
        if (SUCCEEDED(imaging->CreateFormatConverter(converter.GetAddressOf())) &&
            SUCCEEDED(converter->Initialize(image, GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(canvas.target->CreateBitmapFromWicBitmap(converter.Get(), nullptr,
                result.GetAddressOf())))
            return result;
    }
    if (mouse::IsCompanion(theme)) return {};
    const auto source = controller_.PreviewCursorPath(theme, previewSize_);
    if (source.empty()) return result;

    // The cursor files carry multiple embedded sizes. LoadCursorFromFileW
    // resolves to the current system cursor size, which is often 32 px, and
    // enlarging that handle makes the card preview visibly soft. Request the
    // largest embedded image and downsample it into the card instead.
    HCURSOR cursor = static_cast<HCURSOR>(LoadImageW(
        nullptr, source.c_str(), IMAGE_CURSOR, PreviewSourceCursorSize,
        PreviewSourceCursorSize, LR_LOADFROMFILE));
    if (!cursor) cursor = LoadCursorFromFileW(source.c_str());
    if (!cursor) return result;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) {
        DestroyCursor(cursor);
        return result;
    }

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(PreviewWidth);
    info.bmiHeader.biHeight = -static_cast<LONG>(PreviewHeight);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap || !pixels) {
        if (bitmap) DeleteObject(bitmap);
        DeleteDC(dc);
        DestroyCursor(cursor);
        return result;
    }

    const auto previous = SelectObject(dc, bitmap);
    RECT area{0, 0, static_cast<LONG>(PreviewWidth), static_cast<LONG>(PreviewHeight)};
    HBRUSH background = CreateSolidBrush(RGB(235, 238, 243));
    if (background) {
        FillRect(dc, &area, background);
        DeleteObject(background);
    }
    const int cursorSize = static_cast<int>(PreviewCursorSize);
    const int left = (static_cast<int>(PreviewWidth) - cursorSize) / 2;
    const int top = (static_cast<int>(PreviewHeight) - cursorSize) / 2;
    const bool drawn = DrawIconEx(dc, left, top, cursor, cursorSize, cursorSize, 0, nullptr, DI_NORMAL) != FALSE;
    GdiFlush();
    auto* bytes = static_cast<std::uint8_t*>(pixels);
    if (drawn) {
        constexpr auto pixelCount = static_cast<std::size_t>(PreviewWidth) * static_cast<std::size_t>(PreviewHeight);
        for (std::size_t i = 0; i < pixelCount; ++i) bytes[i * 4 + 3] = 0xFF;
        const auto properties = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        const HRESULT created = canvas.target->CreateBitmap(
            D2D1::SizeU(static_cast<UINT>(PreviewWidth), static_cast<UINT>(PreviewHeight)),
            pixels, static_cast<UINT>(PreviewWidth) * 4, properties, result.GetAddressOf());
        if (FAILED(created)) result.Reset();
    }

    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
    DestroyCursor(cursor);
    return result;
}

void MouseAppearancePage::LoadPreviews(SettingsCanvas& canvas, PageBounds bounds) {
    const StyleGrid grid(bounds, Themes.size(), GridPosition());
    for (std::size_t i = 0; i < Themes.size(); ++i) {
        const auto card = grid.Card(i);
        const bool visible = card.bottom > grid.clip.top && card.top < grid.clip.bottom &&
            card.bottom > bounds.scroll + Toolbar && card.top < bounds.scroll + bounds.height;
        if (!visible) {
            previews_[i].Reset();
            continue;
        }
        // Read the committed options independently of focus and running state.
        // A missing async download stays uncached until its completion repaint.
        const auto theme = Themes[i];
        const unsigned skin = theme == mouse::Theme::Midnight ? controller_.Options().skin :
            theme == mouse::Theme::DeskPet ? controller_.DeskSettings().skin : 0;
        if (!previews_[i] || previewSkins_[i] != skin) {
            previews_[i] = LoadPreview(canvas, theme, skin);
            previewSkins_[i] = skin;
        }
    }
}

bool MouseAppearancePage::Checked(mouse::Theme theme) const {
    return mouse::IsCompanion(theme) ? controller_.CompanionEnabled(theme) : pointerTheme_ == theme;
}

bool MouseAppearancePage::SelectStyle(mouse::Theme theme, bool toggle) {
    if (mouse::IsCompanion(theme) && !controller_.MemberAccess()) {
        if (memberRequired_) memberRequired_();
        return true;
    }
    if (toggle && mouse::IsCompanion(theme)) {
        if (!controller_.ToggleCompanion(theme)) return false;
    } else if (!controller_.SelectTheme(theme)) return false;
    Refresh(language_);
    return true;
}

bool MouseAppearancePage::ResetDefaults() {
    if (!canReset_ || !controller_.RestoreOriginal()) return false;
    Refresh(language_);
    return true;
}

bool MouseAppearancePage::Hit(PageBounds bounds, float x, float y) const {
    if (y < Toolbar || y >= bounds.height) return false;
    const float contentY = y + bounds.scroll;
    if (HitGroupReset(bounds.right - 2.f, StyleHeadingTop, language_, x, contentY)) return true;
    const StyleGrid grid(bounds, Themes.size(), GridPosition());
    if (Contains(grid.clip, x, contentY))
        for (std::size_t i = 0; i < Themes.size(); ++i)
            if (Contains(grid.Card(i), x, contentY)) return true;
    bounds.scroll += rows_.FirstHeading() - grid.SettingsTop();
    return SettingsPage::Hit(bounds, x, y);
}

bool MouseAppearancePage::Click(HWND hwnd, PageBounds bounds, float x, float y) {
    if (y < Toolbar || y >= bounds.height) return false;
    LayoutRows(bounds);
    keyboard_ = false;
    keyboardFocus_ = -1;
    const float contentY = y + bounds.scroll;
    if (HitGroupReset(bounds.right - 2.f, StyleHeadingTop, language_, x, contentY)) {
        if (canReset_) ResetDefaults();
        return true;
    }
    const StyleGrid grid(bounds, Themes.size(), GridPosition());
    if (Contains(grid.clip, x, contentY)) {
        for (std::size_t i = 0; i < Themes.size(); ++i) {
            const auto card = grid.Card(i);
            if (Contains(card, x, contentY))
                return SelectStyle(Themes[i], x >= card.right - 32.f && contentY >= card.bottom - 26.f);
        }
    }
    return SettingsPage::Click(hwnd, bounds, x, y);
}

bool MouseAppearancePage::Drag(HWND hwnd, PageBounds bounds, float x, float y, bool finish) {
    LayoutRows(bounds);
    const bool handled = SettingsPage::Drag(hwnd, bounds, x, y, finish);
    if (finish && handled) Refresh(language_);
    return handled;
}

bool MouseAppearancePage::Key(HWND hwnd, PageBounds bounds, WPARAM key, float& scroll) {
    LayoutRows(bounds);
    keyboard_ = true;
    const bool reverse = key == VK_TAB && GetKeyState(VK_SHIFT) < 0;
    if (keyboardFocus_ >= 0) {
        if (key == VK_TAB) {
            if ((reverse && keyboardFocus_ == 0) ||
                (!reverse && keyboardFocus_ == ResetKeyboardFocus)) {
                keyboardFocus_ = -1;
                return SettingsPage::Key(hwnd, bounds, key, scroll);
            }
            keyboardFocus_ += reverse ? -1 : 1;
            KeepVisible(bounds, scroll);
            return true;
        }
        if (key == VK_ESCAPE) {
            keyboardFocus_ = -1;
            keyboard_ = false;
            return true;
        }
        if (key == VK_LEFT || key == VK_RIGHT) {
            if (keyboardFocus_ == ResetKeyboardFocus) {
                keyboardFocus_ = key == VK_LEFT ? static_cast<int>(Themes.size()) - 1 : 0;
            } else if ((key == VK_LEFT && keyboardFocus_ % Columns > 0) ||
                (key == VK_RIGHT && keyboardFocus_ % Columns < Columns - 1 &&
                    keyboardFocus_ + 1 < static_cast<int>(Themes.size()))) {
                keyboardFocus_ += key == VK_LEFT ? -1 : 1;
            }
            KeepVisible(bounds, scroll);
            return true;
        }
        if (key == VK_UP || key == VK_DOWN) {
            if (keyboardFocus_ == ResetKeyboardFocus) {
                if (key == VK_DOWN) keyboardFocus_ = 0;
            } else if (key == VK_UP && keyboardFocus_ >= Columns) {
                keyboardFocus_ -= Columns;
            } else if (key == VK_DOWN &&
                (keyboardFocus_ / Columns + 1) * Columns < static_cast<int>(Themes.size())) {
                keyboardFocus_ = std::min(keyboardFocus_ + Columns, static_cast<int>(Themes.size()) - 1);
            } else if (key == VK_UP) {
                keyboardFocus_ = ResetKeyboardFocus;
            } else {
                keyboardFocus_ = -1;
                return SettingsPage::Key(hwnd, bounds, VK_DOWN, scroll);
            }
            KeepVisible(bounds, scroll);
            return true;
        }
        if (key == VK_RETURN || key == VK_SPACE) {
            if (keyboardFocus_ == ResetKeyboardFocus) {
                if (canReset_) ResetDefaults();
            } else {
                SelectStyle(Themes[static_cast<std::size_t>(keyboardFocus_)], key == VK_SPACE);
            }
            return true;
        }
        return false;
    }
    if (key == VK_TAB && rows_.AtTabBoundary(reverse)) {
        keyboard_ = true;
        keyboardFocus_ = reverse ? ResetKeyboardFocus : 0;
        KeepVisible(bounds, scroll);
        return true;
    }
    if (key == VK_UP && rows_.AtTabBoundary(true)) {
        keyboard_ = true;
        keyboardFocus_ = ResetKeyboardFocus;
        KeepVisible(bounds, scroll);
        return true;
    }
    return SettingsPage::Key(hwnd, bounds, key, scroll);
}

void MouseAppearancePage::Cancel(HWND hwnd) {
    keyboardFocus_ = -1;
    keyboard_ = false;
    SettingsPage::Cancel(hwnd);
}

void MouseAppearancePage::Paint(SettingsCanvas& canvas, PageBounds bounds, bool focused) {
    LayoutRows(bounds);
    SettingsPage::Paint(canvas, bounds, focused && keyboardFocus_ < 0);
    const Palette palette;
    const auto now = MotionValue::Clock::now();
    PaintGroupHeading(canvas, labels::MouseAppearanceGroup, bounds.left + 12.f, bounds.right - 2.f,
        StyleHeadingTop, language_, true, focused && keyboard_ && keyboardFocus_ == ResetKeyboardFocus, canReset_);
    LoadPreviews(canvas, bounds);

    const StyleGrid grid(bounds, Themes.size(), GridPosition());
    canvas.FillRoundRect(grid.panel.left, grid.panel.top, grid.panel.right, grid.panel.bottom,
        12.f, palette.card);
    canvas.target->PushAxisAlignedClip(grid.clip, D2D1_ANTIALIAS_MODE_ALIASED);
    for (std::size_t i = 0; i < Themes.size(); ++i) {
        const auto card = grid.Card(i);
        if (card.bottom <= grid.clip.top || card.top >= grid.clip.bottom ||
            card.bottom <= bounds.scroll + Toolbar || card.top >= bounds.scroll + bounds.height) continue;
        const float x = card.left, y = card.top;
        const float height = card.bottom - card.top;
        const float bottom = y + height;
        const float imageHeight = height - 43.f;
        const float imageLeft = x + 5.f, imageTop = y + 5.f;
        const float imageRight = card.right - 5.f, imageBottom = imageTop + imageHeight;
        const bool selected = Checked(Themes[i]);
        auto& motion = selectionMotion_[i];
        motion.Retarget(selected ? 1.f : 0.f, now, MotionValue::Duration(animationsEnabled_ ? 160 : 0));
        const float checked = motion.Value(now);

        canvas.FillRoundRect(x, y, card.right, bottom, 11.f, palette.white);
        canvas.FillRoundRect(imageLeft, imageTop, imageRight, imageBottom, 9.f, D2D1::ColorF(0xEBEEF3));
        if (previews_[i]) {
            const auto previewSize = previews_[i]->GetSize();
            const float scale = std::min((imageRight - imageLeft) / previewSize.width,
                (imageBottom - imageTop) / previewSize.height);
            const float drawWidth = previewSize.width * scale;
            const float drawHeight = previewSize.height * scale;
            const float drawLeft = imageLeft + ((imageRight - imageLeft) - drawWidth) / 2.f;
            const float drawTop = imageTop + ((imageBottom - imageTop) - drawHeight) / 2.f;
            auto destination = D2D1::RectF(drawLeft, drawTop, drawLeft + drawWidth, drawTop + drawHeight);
            if (mouse::IsCompanion(Themes[i])) {
                // Include the host's scroll and page translation when snapping to device pixels.
                D2D1_MATRIX_3X2_F transform;
                canvas.target->GetTransform(&transform);
                float dpiX, dpiY;
                canvas.target->GetDpi(&dpiX, &dpiY);
                const auto snap = [](float dip, float offset, float dpi) {
                    return std::round((dip + offset) * dpi / 96.f) * 96.f / dpi - offset;
                };
                destination = D2D1::RectF(snap(destination.left, transform._31, dpiX),
                    snap(destination.top, transform._32, dpiY), snap(destination.right, transform._31, dpiX),
                    snap(destination.bottom, transform._32, dpiY));
            }
            canvas.target->DrawBitmap(previews_[i].Get(), destination);
        }
        if (mouse::IsCompanion(Themes[i])) membership::Badge(canvas, imageLeft + 5.f, imageTop + 5.f);

        const auto name = ThemeNames[i]->For(language_);
        const auto description = ThemeDescription(Themes[i]).For(language_);
        const bool queued = controller_.QueuedCompanion() == Themes[i];
        const bool downloading = controller_.DownloadingTheme() == Themes[i] || queued;
        const float cx = card.right - 16.f, cy = bottom - 11.f;
        // Keep the status on the detail line so long titles can use the full card width.
        canvas.Text(name, canvas.body.Get(), x + 8.f, bottom - 36.f, card.right - 6.f, bottom - 19.f, palette.text);
        canvas.Text(description, canvas.note.Get(), x + 8.f, bottom - 18.f,
            cx - (downloading ? 25.f : 12.f), bottom, palette.secondary);
        if (downloading) {
            const auto progress = queued ? std::wstring(L"…") : std::to_wstring(controller_.DownloadPercent()) + L"%";
            canvas.Text(progress.c_str(), canvas.noteCentered.Get(),
                cx - 23.f, cy - 9.f, cx + 10.f, cy + 9.f, palette.selected);
        } else if (!controller_.ThemeAvailable(Themes[i]) && !selected &&
            (!mouse::IsCompanion(Themes[i]) || controller_.MemberAccess())) {
            DownloadMark(canvas, cx, cy, palette.selected);
        } else if (checked < 1.f) {
            auto ring = palette.divider;
            ring.a = 1.f - checked;
            canvas.SetBrush(ring);
            canvas.target->DrawEllipse(D2D1::Ellipse({cx, cy}, 6.5f, 6.5f), canvas.brush.Get(), 1.1f);
        }
        if (checked > 0.f) {
            auto tint = palette.selected;
            tint.a = checked;
            const float radius = 4.f + 3.4f * checked;
            canvas.FillEllipse(cx, cy, radius, radius, tint);
            auto checkColor = palette.white;
            checkColor.a = checked;
            CheckMark(canvas, cx, cy, checkColor);
            // Ticks show the pointer and the desk pet. The border identifies whose
            // controls are displayed in the shared settings group below.
            if (activeTheme_ == Themes[i])
                canvas.DrawRoundRect(x, y, card.right, bottom, 11.f, tint, 1.7f);
        }
        if (focused && keyboard_ && keyboardFocus_ == static_cast<int>(i))
            canvas.DrawRoundRect(x + 2.f, y + 2.f, card.right - 2.f, bottom - 2.f,
                9.f, palette.secondary, 1.2f);
    }
    canvas.target->PopAxisAlignedClip();
    if (grid.last > 0.f) {
        const float length = grid.clip.bottom - grid.clip.top;
        const float thumb = std::max(15.f, length * VisibleRows / (grid.last + VisibleRows));
        const float top = grid.clip.top + (length - thumb) * grid.position / grid.last;
        canvas.FillRoundRect(bounds.right - 6.f, top, bounds.right - 3.f, top + thumb, 1.5f,
            D2D1::ColorF(0x000000, .22f));
    }

}

void MouseAppearancePage::ReleaseGraphics() {
    previews_ = {};
    previewSkins_ = {};
    selectionMotion_ = {};
    position_.Snap(0.f);
}

bool MouseAppearancePage::HasAnimations(MotionValue::TimePoint now) const {
    return animationsEnabled_ && (position_.Active(now) ||
        std::any_of(selectionMotion_.begin(), selectionMotion_.end(),
            [now](const MotionValue& motion) { return motion.Active(now); }));
}

void MouseAppearancePage::SnapAnimations() {
    position_.Snap(position_.Target());
    for (std::size_t i = 0; i < selectionMotion_.size(); ++i) {
        const bool selected = Checked(Themes[i]);
        selectionMotion_[i].Snap(selected ? 1.f : 0.f);
    }
}

void MouseAppearancePage::SetAnimationsEnabled(bool enabled) {
    animationsEnabled_ = enabled;
    if (!enabled) SnapAnimations();
}

labels::Text MouseAppearancePage::Error() const {
    switch (controller_.LastError()) {
    case mouse::Error::CursorFilesUnavailable:
        return labels::MouseAppearanceAssetsUnavailable;
    case mouse::Error::DownloadFailed:
        return labels::MouseAppearanceDownloadFailed;
    case mouse::Error::RestorePointUnavailable:
    case mouse::Error::CursorRegistryUnavailable:
        return labels::MouseAppearanceSaveFailed;
    case mouse::Error::ApplyFailed:
    case mouse::Error::RefreshFailed:
        return labels::MouseAppearanceApplyFailed;
    case mouse::Error::RestoreFailed:
        return labels::MouseAppearanceRestoreFailed;
    case mouse::Error::None:
        return SettingsPage::Error();
    }
    return SettingsPage::Error();
}

} // namespace lume::remake
