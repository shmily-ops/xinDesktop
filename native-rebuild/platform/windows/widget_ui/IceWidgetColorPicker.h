#ifndef LUME_WIDGET_COLOR_PICKER_H
#define LUME_WIDGET_COLOR_PICKER_H

#include <Windows.h>
#include <optional>

struct IceWidgetColor
{
	BYTE red;
	BYTE green;
	BYTE blue;
	BYTE alpha;
};

class IceWidgetColorPicker
{
public:
	// Per UI thread: false cancels, nullopt falls back to the native picker.
	using Presenter = std::optional<bool> (*)(HWND, IceWidgetColor&, COLORREF);
	static void SetPresenter(Presenter);
	// HSB components are in [0, 1]. Grayscale input preserves the caller's hue.
	static IceWidgetColor FromHSB(double hue, double saturation, double brightness, BYTE alpha);
	static void ToHSB(IceWidgetColor color, double& hue, double& saturation, double& brightness);

	// The first swatch shows defaultColor, normally the setting's default.
	static bool Show(HWND owner, IceWidgetColor& color, COLORREF defaultColor = RGB(44, 44, 46));
};

#endif
