#pragma once
#include <d2d1.h>

namespace lume::remake {
enum class GeneralIcon { Gear, Computer, Update, Star };
void DrawGeneralIcon(ID2D1RenderTarget* target, GeneralIcon icon, float left, float top, float size);
}
