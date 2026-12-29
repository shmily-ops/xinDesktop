#pragma once
#include <d2d1.h>
#include <wrl/client.h>

namespace lume::remake::preview {
// Original Lume paths from ui/pages.js, converted to absolute Direct2D commands.
// Font Awesome Free 7.1.0 by Fonticons, Inc., CC BY 4.0.
// https://fontawesome.com/  https://creativecommons.org/licenses/by/4.0/
// See ui/assets/sources/wallpaper-detail-icons.md for source and attribution.
enum class Icon { Back, Download, Trash, Heart, Resolution, Size, Count };
inline Microsoft::WRL::ComPtr<ID2D1PathGeometry> Shape(ID2D1Factory* factory, Icon icon) {
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return {};
    auto move = [&](float x, float y) { sink->BeginFigure({x,y}, D2D1_FIGURE_BEGIN_FILLED); };
    auto line = [&](float x, float y) { sink->AddLine({x,y}); };
    auto curve = [&](float a,float b,float c,float d,float x,float y) { sink->AddBezier({{a,b},{c,d},{x,y}}); };
    auto arc = [&](float x,float y,float r) { sink->AddArc({{x,y},{r,r},0,D2D1_SWEEP_DIRECTION_CLOCKWISE,D2D1_ARC_SIZE_SMALL}); };
    auto close = [&] { sink->EndFigure(D2D1_FIGURE_END_CLOSED); };
    switch (icon) {
    case Icon::Back:
        move(9.4f, 233.4f);
        curve(-3.1f, 245.9f, -3.1f, 266.2f, 9.4f, 278.7f);
        line(169.4f, 438.7f);
        curve(181.9f, 451.2f, 202.2f, 451.2f, 214.7f, 438.7f);
        curve(227.2f, 426.2f, 227.2f, 405.9f, 214.7f, 393.4f);
        line(109.3f, 288);
        line(480, 288);
        curve(497.7f, 288, 512, 273.7f, 512, 256);
        curve(512, 238.3f, 497.7f, 224, 480, 224);
        line(109.3f, 224);
        line(214.7f, 118.6f);
        curve(227.2f, 106.1f, 227.2f, 85.8f, 214.7f, 73.3f);
        curve(202.2f, 60.8f, 181.9f, 60.8f, 169.4f, 73.3f);
        line(9.4f, 233.3f);
        close();
        break;
    case Icon::Download:
        move(256, 32);
        curve(256, 14.3f, 241.7f, 0, 224, 0);
        curve(206.3f, 0, 192, 14.3f, 192, 32);
        line(192, 242.7f);
        line(150.6f, 201.3f);
        curve(138.1f, 188.8f, 117.8f, 188.8f, 105.3f, 201.3f);
        curve(92.8f, 213.8f, 92.8f, 234.1f, 105.3f, 246.6f);
        line(201.3f, 342.6f);
        curve(213.8f, 355.1f, 234.1f, 355.1f, 246.6f, 342.6f);
        line(342.6f, 246.6f);
        curve(355.1f, 234.1f, 355.1f, 213.8f, 342.6f, 201.3f);
        curve(330.1f, 188.8f, 309.8f, 188.8f, 297.3f, 201.3f);
        line(256, 242.7f);
        line(256, 32);
        close();
        move(64, 320);
        curve(28.7f, 320, 0, 348.7f, 0, 384);
        line(0, 416);
        curve(0, 451.3f, 28.7f, 480, 64, 480);
        line(384, 480);
        curve(419.3f, 480, 448, 451.3f, 448, 416);
        line(448, 384);
        curve(448, 348.7f, 419.3f, 320, 384, 320);
        line(337.1f, 320);
        line(280.5f, 376.6f);
        curve(249.3f, 407.8f, 198.6f, 407.8f, 167.4f, 376.6f);
        line(110.9f, 320);
        line(64, 320);
        close();
        move(368, 376);
        arc(368, 424, 24);
        arc(368, 376, 24);
        close();
        break;
    case Icon::Trash:
        move(136.7f, 5.9f);
        curve(141.1f, -7.2f, 153.3f, -16, 167.1f, -16);
        line(281, -16);
        curve(294.8f, -16, 307, -7.2f, 311.4f, 5.9f);
        line(320, 32);
        line(416, 32);
        curve(433.7f, 32, 448, 46.3f, 448, 64);
        curve(448, 81.7f, 433.7f, 96, 416, 96);
        line(32, 96);
        curve(14.3f, 96, 0, 81.7f, 0, 64);
        curve(0, 46.3f, 14.3f, 32, 32, 32);
        line(128, 32);
        line(136.7f, 5.9f);
        close();
        move(32, 144);
        line(416, 144);
        line(416, 448);
        curve(416, 483.3f, 387.3f, 512, 352, 512);
        line(96, 512);
        curve(60.7f, 512, 32, 483.3f, 32, 448);
        line(32, 144);
        close();
        move(120, 208);
        curve(106.7f, 208, 96, 218.7f, 96, 232);
        line(96, 424);
        curve(96, 437.3f, 106.7f, 448, 120, 448);
        curve(133.3f, 448, 144, 437.3f, 144, 424);
        line(144, 232);
        curve(144, 218.7f, 133.3f, 208, 120, 208);
        close();
        move(224, 208);
        curve(210.7f, 208, 200, 218.7f, 200, 232);
        line(200, 424);
        curve(200, 437.3f, 210.7f, 448, 224, 448);
        curve(237.3f, 448, 248, 437.3f, 248, 424);
        line(248, 232);
        curve(248, 218.7f, 237.3f, 208, 224, 208);
        close();
        move(328, 208);
        curve(314.7f, 208, 304, 218.7f, 304, 232);
        line(304, 424);
        curve(304, 437.3f, 314.7f, 448, 328, 448);
        curve(341.3f, 448, 352, 437.3f, 352, 424);
        line(352, 232);
        curve(352, 218.7f, 341.3f, 208, 328, 208);
        close();
        break;
    case Icon::Heart:
        move(241, 87.1f);
        line(256, 107.8f);
        line(271, 87.1f);
        curve(296, 52.5f, 336.2f, 32, 378.9f, 32);
        curve(452.4f, 32, 512, 91.6f, 512, 165.1f);
        line(512, 167.7f);
        curve(512, 279.9f, 372.1f, 410.2f, 299.1f, 465.9f);
        curve(286.7f, 475.3f, 271.5f, 480, 256, 480);
        curve(240.5f, 480, 225.2f, 475.4f, 212.9f, 465.9f);
        curve(139.9f, 410.2f, 0, 279.9f, 0, 167.7f);
        line(0, 165.1f);
        curve(0, 91.6f, 59.6f, 32, 133.1f, 32);
        curve(175.8f, 32, 216, 52.5f, 241, 87.1f);
        close();
        break;
    case Icon::Resolution:
        move(128, 32);
        curve(128, 14.3f, 113.7f, 0, 96, 0);
        curve(78.3f, 0, 64, 14.3f, 64, 32);
        line(64, 64);
        line(32, 64);
        curve(14.3f, 64, 0, 78.3f, 0, 96);
        curve(0, 113.7f, 14.3f, 128, 32, 128);
        line(64, 128);
        line(64, 384);
        curve(64, 419.3f, 92.7f, 448, 128, 448);
        line(336, 448);
        line(336, 384);
        line(128, 384);
        line(128, 32);
        close();
        move(384, 480);
        curve(384, 497.7f, 398.3f, 512, 416, 512);
        curve(433.7f, 512, 448, 497.7f, 448, 480);
        line(448, 448);
        line(480, 448);
        curve(497.7f, 448, 512, 433.7f, 512, 416);
        curve(512, 398.3f, 497.7f, 384, 480, 384);
        line(448, 384);
        line(448, 128);
        curve(448, 92.7f, 419.3f, 64, 384, 64);
        line(176, 64);
        line(176, 128);
        line(384, 128);
        line(384, 480);
        close();
        break;
    case Icon::Size:
        move(64, 32);
        curve(28.7f, 32, 0, 60.7f, 0, 96);
        line(0, 260.1f);
        curve(18.1f, 247.4f, 40.2f, 240, 64, 240);
        line(384, 240);
        curve(407.8f, 240, 429.9f, 247.4f, 448, 260.1f);
        line(448, 96);
        curve(448, 60.7f, 419.3f, 32, 384, 32);
        line(64, 32);
        close();
        move(448, 352);
        curve(448, 316.7f, 419.3f, 288, 384, 288);
        line(64, 288);
        curve(28.7f, 288, 0, 316.7f, 0, 352);
        line(0, 416);
        curve(0, 451.3f, 28.7f, 480, 64, 480);
        line(384, 480);
        curve(419.3f, 480, 448, 451.3f, 448, 416);
        line(448, 352);
        close();
        move(224, 384);
        arc(288, 384, 32);
        arc(224, 384, 32);
        close();
        move(352, 352);
        arc(352, 416, 32);
        arc(352, 352, 32);
        close();
        break;
    default: return {};
    }
    if (FAILED(sink->Close())) return {};
    return path;
}
} // namespace lume::remake::preview
