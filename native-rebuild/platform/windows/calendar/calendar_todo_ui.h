#pragma once
#include "platform/windows/calendar/calendar_layout.h"
#include "core/calendar/calendar_settings.h"
#include <windows.h>
#include <memory>
#include <optional>
#include <string>
#include <vector>
namespace lume::platform::windows::todo_ui {
constexpr UINT KeyMessage=WM_APP+530, FocusMessage=WM_APP+531, ActionMessage=WM_APP+539, MouseMessage=WM_APP+540;
constexpr UINT SurfaceChangedMessage=WM_APP+541;
// The opaque editor and its popups use the settings palette, independent of
// the text and highlight colors chosen for the desktop calendar.
constexpr COLORREF SheetPaper=RGB(255,255,255),SheetText=RGB(36,36,40),SheetAccent=RGB(52,120,246);
int Px(float value,unsigned dpi) noexcept;
std::wstring Wide(const std::string &);
std::string Utf8(const std::wstring &);
std::wstring Text(HWND);
bool Number(HWND,int minimum,int maximum,int &out);
bool Composing(HWND);
void Move(HWND,CalendarRect,unsigned dpi);
void Fence(const std::vector<HWND> &,HWND current,bool backwards);
struct Surface {
    explicit Surface(unsigned,const calendar::Preferences &,bool light=false);
    ~Surface();
    Surface(const Surface &)=delete;
    Surface &operator=(const Surface &)=delete;
    HWND Add(HWND parent,HWND keyTarget,const wchar_t *kind,const wchar_t *text,int id,DWORD style=0);
    void Attach(HWND,bool popoverShadow=false);
    // Flatten the native input tree into an opaque, antialiased panel. No
    // material lease or desktop capture is created for this presentation.
    // A sheet grows from its trigger's physical screen point. A picker
    // instead reveals from the edge nearest its button.
    void AttachOpaque(HWND,float cornerRadius=24.f,std::optional<POINT> origin={},HWND pickerTrigger=nullptr);
    void DismissPicker();
    void Show(HWND initialFocus);
    void Refresh();
    void Clear(HDC,RECT) const;
    void Background(HDC,RECT) const;
    void Label(HDC,const std::wstring &,CalendarRect,unsigned align=DT_LEFT,int size=12) const;
    enum class Appearance { Plain, Filled, Schedule, Swatch, Choice };
    void Button(const DRAWITEMSTRUCT &,bool selected=false,COLORREF swatch=CLR_INVALID,Appearance = Appearance::Plain,
                bool today=false,bool muted=false,int fontSize=13) const;
    void EditFrame(HDC,CalendarRect,bool focused=false) const;
    void Separator(HDC,float y,float width) const;
    LRESULT Color(HDC,HWND) const;
    bool Light() const noexcept {return light_;}
    unsigned dpi;
    COLORREF foreground,accent;
    HFONT font=nullptr;
    HBRUSH background=nullptr,editBackground=nullptr;
private:
    struct MaterialLayer;
    std::unique_ptr<MaterialLayer> material_;
    calendar::Preferences preferences_;
    bool light_=false;
    bool capturing_=false;
    bool opaque_=false;
    float opaqueRadius_=24.f;
    bool popoverShadow_=false;
    COLORREF matte_=RGB(0,0,0);
    ULONG_PTR graphicsToken_=0;
};
}
