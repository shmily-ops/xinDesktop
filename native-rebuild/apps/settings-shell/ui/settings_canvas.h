#pragma once
#include "apps/settings-shell/ui/motion.h"
#include <d2d1.h>
#include <dwrite_2.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <string>
#include <initializer_list>
#include <cstdint>
#include <unordered_map>

namespace lume::remake {
struct Palette {
    D2D1_COLOR_F sidebar = D2D1::ColorF(236.0f / 255.0f, 235.0f / 255.0f, 236.0f / 255.0f);
    D2D1_COLOR_F page = D2D1::ColorF(1.0f, 1.0f, 1.0f);
    D2D1_COLOR_F text = D2D1::ColorF(0x242428);
    D2D1_COLOR_F secondary = D2D1::ColorF(0x77777C);
    D2D1_COLOR_F tertiary = D2D1::ColorF(0x929297);
    D2D1_COLOR_F divider = D2D1::ColorF(0xD8D7DA);
    D2D1_COLOR_F search = D2D1::ColorF(0xE2E1E4);
    D2D1_COLOR_F selected = D2D1::ColorF(0x3478F6);
    D2D1_COLOR_F card = D2D1::ColorF(0xF7F7F8);
    D2D1_COLOR_F white = D2D1::ColorF(1.0f, 1.0f, 1.0f);
};

// One set of DPI-aware rendering resources per settings window. Pages borrow
// these resources for the current paint only, never holding a render target.
class SettingsCanvas final {
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
public:
    bool Initialize(const std::string& language);
    bool InitializePopup(const std::string& language, const SettingsCanvas* host);
    void SetLanguage(const std::string& language);
    const wchar_t* Family() const { return familyName.c_str(); }
    HRESULT EnsureRenderTarget(HWND hwnd, UINT dpi, HDC surface);
    ComPtr<ID2D1Bitmap> DecodeBitmap(IWICImagingFactory* factory, BYTE* bytes, DWORD size);
    void Reset();
    // A scope identifies the visible page. Newly visible controls snap to their
    // saved state. The host schedules paints only while HasAnimations is true.
    void BeginFrame(MotionValue::TimePoint now, bool animationsEnabled, std::uint64_t scope = 0);
    void EndFrame();
    bool HasAnimations(MotionValue::TimePoint now) const;
    void SetBrush(D2D1_COLOR_F color);
    void FillRect(float left, float top, float right, float bottom, D2D1_COLOR_F color);
    void FillRoundRect(float left, float top, float right, float bottom, float radius, D2D1_COLOR_F color);
    void DrawRoundRect(float left, float top, float right, float bottom, float radius, D2D1_COLOR_F color, float stroke = 1.0f);
    void IntroductionPanel(D2D1_RECT_F bounds);
    void FillEllipse(float x, float y, float rx, float ry, D2D1_COLOR_F color);
    void Text(const wchar_t* value, IDWriteTextFormat* format, float left, float top, float right, float bottom, D2D1_COLOR_F color);
    float TextWidth(const std::wstring& value, IDWriteTextFormat* format) const;
    void DrawChevron(float x, float y, bool left, bool enabled, const Palette& palette);
    void DrawResetIcon(float x, float y, D2D1_COLOR_F color);
    void Disclosure(float right, float center);
    void EditableValue(const wchar_t* text, float left, float right, float center);
    // Explicit nonzero IDs remain stable across layout and scrolling changes.
    // Existing callers use their draw order within the current scope.
    void Toggle(float right, float center, bool enabled, bool busy = false, std::uint64_t id = 0);
    void Segmented(float left, float top, float right, float bottom,
        std::initializer_list<const wchar_t*> labels, int selected, bool focused = false, std::uint64_t id = 0);
    void Divider(float left, float y, float right);
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteTextFormat> body;
    ComPtr<IDWriteTextFormat> guideBody;
    ComPtr<IDWriteTextFormat> semibold;
    ComPtr<IDWriteTextFormat> title;
    ComPtr<IDWriteTextFormat> hero;
    ComPtr<IDWriteTextFormat> note, noteCentered, button;
    ComPtr<IDWriteTextFormat> centered;
    ComPtr<IDWriteTextFormat> profileName;
    ComPtr<IDWriteTextFormat> accountGlyph;
    ComPtr<IDWriteTextFormat> detail;
    ComPtr<IDWriteTextFormat> wallpaperLabel, wallpaperHeart;
    ComPtr<IDWriteTextFormat> previewTitle, previewMeta, previewAction;
private:
    struct ControlId {
        std::uint64_t value;
        bool automatic;
        bool operator==(const ControlId& other) const {
            return value == other.value && automatic == other.automatic;
        }
    };
    struct ControlIdHash {
        std::size_t operator()(const ControlId& id) const {
            return std::hash<std::uint64_t>{}(id.value) ^
                (id.automatic ? static_cast<std::size_t>(0x9E3779B9u) : 0);
        }
    };
    struct ToggleMotion {
        MotionValue position, color;
        float paintedPosition = 0.f, paintedColor = 0.f;
        std::uint64_t seenFrame = 0;
    };
    struct SegmentedMotion {
        MotionValue position;
        float paintedPosition = 0.f;
        std::size_t count = 0;
        std::uint64_t seenFrame = 0;
    };
    std::wstring SelectFontFamily(std::initializer_list<const wchar_t*> candidates, const wchar_t* fallback) const;
    bool MakeTextFormat(float size, DWRITE_FONT_WEIGHT weight, ComPtr<IDWriteTextFormat>& output, const wchar_t* family = nullptr);
    bool InitializeTextFormats();
    IDWriteFontFallback* CreateChineseFontFallback();
    void ApplyTextRendering(const ComPtr<IDWriteTextFormat>&, const wchar_t*, DWRITE_FONT_WEIGHT, float);
    ComPtr<ID2D1Factory> factory_;
    ComPtr<ID2D1PathGeometry> resetIcon_;
    ComPtr<IDWriteFactory> writeFactory_;
    ComPtr<IDWriteFactory2> writeFactory2_;
    ComPtr<IDWriteFontFallback> cjkFallback_;
    std::string textRenderingLanguage_ = "zh-CN";
    std::wstring familyName, displayFontFamily_, iconFontFamily_;
    std::unordered_map<ControlId, ToggleMotion, ControlIdHash> toggles_;
    std::unordered_map<ControlId, SegmentedMotion, ControlIdHash> segments_;
    MotionValue::TimePoint frameTime_{};
    std::uint64_t frameScope_ = 0, frameSerial_ = 0, toggleIndex_ = 0, segmentIndex_ = 0;
    bool frameActive_ = false, haveScope_ = false, animationsEnabled_ = false;
};
}
