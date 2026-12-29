#pragma once
#include <windows.h>
#include <string>
#include <vector>
namespace lume::platform::windows::menu_bar_native {
struct Caption { std::wstring text; unsigned position = 0; bool enabled = true; };
std::vector<Caption> Captions(HWND target);
bool Track(HWND menuOwner, HWND target, unsigned position, POINT anchor, bool dispatch);
LRESULT Message(UINT, WPARAM, LPARAM, bool& handled);
}
