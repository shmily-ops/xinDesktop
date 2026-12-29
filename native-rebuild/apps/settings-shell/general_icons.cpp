#include "apps/settings-shell/general_icons.h"
#include <wrl/client.h>
#include <initializer_list>

namespace lume::remake {
using Microsoft::WRL::ComPtr;
using namespace D2D1;

namespace {
constexpr auto Center = D2D1_POINT_2F{50, 50};

void Gear(ID2D1GeometrySink* sink) {
    sink->BeginFigure(Point2F(40.6f, 27.3f), D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 0; i < 8; ++i) {
        const auto rotation = Matrix3x2F::Rotation(45.0f * static_cast<float>(i), Center);
        const auto point = [&](float x, float y) { return rotation.TransformPoint(Point2F(x, y)); };
        sink->AddLine(point(43, 21.8f));
        sink->AddQuadraticBezier(QuadraticBezierSegment(point(43.8f, 19), point(46.5f, 19)));
        sink->AddLine(point(53.5f, 19));
        sink->AddQuadraticBezier(QuadraticBezierSegment(point(56.2f, 19), point(57, 21.8f)));
        sink->AddLine(point(59.4f, 27.3f));
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    // The inner contour reveals the gradient underneath the gear.
    sink->BeginFigure(Point2F(40, 50), D2D1_FIGURE_BEGIN_FILLED);
    for (float x : {60.0f, 40.0f})
        sink->AddArc(ArcSegment(Point2F(x, 50), SizeF(10, 10), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
}

void DrawSymbol(ID2D1RenderTarget* target, GeneralIcon icon, ID2D1Brush* white, ID2D1Brush* background) {
    if (icon == GeneralIcon::Computer) {
        target->FillRoundedRectangle(RoundedRect(RectF(19, 24, 81, 67), 7, 7), white);
        target->FillRoundedRectangle(RoundedRect(RectF(24, 29, 76, 56), 2, 2), background);
        target->FillRectangle(RectF(44, 66, 56, 74), white);
        target->FillRoundedRectangle(RoundedRect(RectF(40, 72, 60, 76), 2, 2), white);
        return;
    }
    if (icon == GeneralIcon::Update) {
        target->DrawEllipse(Ellipse(Center, 26, 26), white, 5);
        target->DrawEllipse(Ellipse(Center, 8, 8), white, 4);
        for (int i = 0; i < 18; ++i) {
            const auto rotation = Matrix3x2F::Rotation(20.0f * static_cast<float>(i) + 10, Center);
            target->DrawLine(rotation.TransformPoint(Point2F(50, 18)), rotation.TransformPoint(Point2F(50, 24)), white, 4);
            if (i % 6 == 1)
                target->DrawLine(rotation.TransformPoint(Point2F(50, 57)), rotation.TransformPoint(Point2F(50, 75)), white, 4);
        }
        target->FillEllipse(Ellipse(Point2F(70, 29), 15, 15), background);
        target->FillEllipse(Ellipse(Point2F(70, 29), 10.5f, 10.5f), white);
        return;
    }
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    target->GetFactory(factory.GetAddressOf());
    if (FAILED(factory->CreatePathGeometry(path.GetAddressOf())) || FAILED(path->Open(sink.GetAddressOf()))) return;
    if (icon == GeneralIcon::Gear) {
        Gear(sink.Get());
        if (SUCCEEDED(sink->Close())) target->FillGeometry(path.Get(), white);
    } else {
        sink->BeginFigure(Point2F(50, 23), D2D1_FIGURE_BEGIN_HOLLOW);
        for (int i = 1; i < 10; ++i) {
            const auto rotation = Matrix3x2F::Rotation(36.0f * static_cast<float>(i), Center);
            sink->AddLine(rotation.TransformPoint(Point2F(50, i % 2 ? 35.5f : 23.0f)));
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) target->DrawGeometry(path.Get(), white, 4);
    }
}
}

void DrawGeneralIcon(ID2D1RenderTarget* target, GeneralIcon icon, float left, float top, float size) {
    if (!target || size <= 0) return;
    const bool orange = icon == GeneralIcon::Star;
    const D2D1_GRADIENT_STOP colors[] = {
        {0, ColorF(orange ? 0xFFAE0D : 0xA6A6AC)}, {1, ColorF(orange ? 0xFF9500 : 0x8E8E93)}};
    ComPtr<ID2D1GradientStopCollection> stops;
    ComPtr<ID2D1LinearGradientBrush> background;
    ComPtr<ID2D1SolidColorBrush> white;
    if (FAILED(target->CreateGradientStopCollection(colors, 2, stops.GetAddressOf())) ||
        FAILED(target->CreateLinearGradientBrush(LinearGradientBrushProperties(Point2F(0, 0), Point2F(0, 100)),
            stops.Get(), background.GetAddressOf())) ||
        FAILED(target->CreateSolidColorBrush(ColorF(ColorF::White), white.GetAddressOf()))) return;
    Matrix3x2F previous;
    target->GetTransform(&previous);
    target->SetTransform(Matrix3x2F::Scale(size / 100, size / 100) * Matrix3x2F::Translation(left, top) * previous);
    target->FillRoundedRectangle(RoundedRect(RectF(0, 0, 100, 100), 24, 24), background.Get());
    DrawSymbol(target, icon, white.Get(), background.Get());
    target->SetTransform(previous);
}
}
