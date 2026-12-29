#pragma once
#include "apps/settings-shell/ui/settings_canvas.h"
#include "platform/windows/material/offscreen_liquid_glass.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace lume::remake::preview {
// Both the poster and the video are opaque BGRA. Borrow only during paint.
struct Frame {
    const std::uint32_t* pixels = nullptr;
    unsigned width = 0, height = 0;
    std::shared_ptr<const void> identity;
};

class Glass {
public:
    void PaintPanel(SettingsCanvas& c, Frame frame, D2D1_RECT_F pane, D2D1_RECT_F body, ID2D1Geometry* outline) {
        using D2D1::ColorF;
        for (int i=1; i<=10; ++i)
            c.FillRoundRect(body.left-i,body.top+4-i,body.right+i,body.bottom+4+i,19.f+i,
                ColorF(0x080512,.045f-.004f*i));
        const bool texture=frame.pixels && Update(c,frame,pane,body,19.f,true);
        if (texture) c.target->FillGeometry(outline,brush_.Get());
        c.SetBrush(ColorF(0x202838,texture?.42f:.96f));
        c.target->FillGeometry(outline,c.brush.Get());
        c.SetBrush(ColorF(0xFFFFFF,.28f));
        c.target->DrawGeometry(outline,c.brush.Get(),.85f);
    }

    void Paint(SettingsCanvas& c, Frame frame, D2D1_RECT_F pane, D2D1_RECT_F bar,
        const LumeStudioSettings& settings) {
        using D2D1::ColorF;
        if (PaintLiquid(c, frame, pane, bar, settings)) return;
        const float radius = (bar.bottom - bar.top) * .5f;
        const auto shape = D2D1::RoundedRect(bar, radius, radius);
        for (int i = 1; i <= 9; ++i)
            c.FillRoundRect(bar.left-i,bar.top+4-i,bar.right+i,bar.bottom+4+i,radius+i,
                ColorF(0x080512,.036f-.0036f*i));
        if (frame.pixels && Update(c, frame, pane, bar, radius))
            c.target->FillRoundedRectangle(shape, brush_.Get());
        else
            c.FillRoundRect(bar.left,bar.top,bar.right,bar.bottom,radius,ColorF(0x30313D,.72f));
        c.DrawRoundRect(bar.left,bar.top,bar.right,bar.bottom,radius,ColorF(0x080510,.22f),1.2f);
        c.DrawRoundRect(bar.left+.5f,bar.top+.5f,bar.right-.5f,bar.bottom-.5f,radius-.5f,
            ColorF(0xFFFFFF,.24f),.8f);
    }

private:
    bool PaintLiquid(SettingsCanvas& c, const Frame& frame, D2D1_RECT_F pane, D2D1_RECT_F bar,
        const LumeStudioSettings& settings) {
        namespace material = platform::windows::material;
        if (!frame.pixels || !frame.width || !frame.height || liquidFailed_) return false;
        float dpiX = 96.f, dpiY = 96.f;
        c.target->GetDpi(&dpiX, &dpiY);
        const float key[]{pane.right-pane.left,pane.bottom-pane.top,
            bar.left,bar.top,bar.right,bar.bottom,dpiX,dpiY,
            static_cast<float>(frame.width),static_cast<float>(frame.height)};
        const bool cached = frame.identity && liquidSource_ == frame.identity &&
            std::memcmp(key,liquidKey_,sizeof(key)) == 0 &&
            std::memcmp(&settings,&liquidSettings_,sizeof(settings)) == 0;
        if (!cached || !liquidBitmap_) {
            if (!liquid_) liquid_ = std::make_unique<material::OffscreenLiquidGlass>();
            if (!liquid_->Render(frame.pixels,frame.width,frame.height,key[0],key[1],
                {bar.left,bar.top,bar.right,bar.bottom},dpiX/96.f,settings,liquidFrame_)) {
                liquidFailed_ = true;
                liquid_.reset();
                liquidFrame_ = {};
                liquidBitmap_.Reset();
                liquidSource_.reset();
                return false;
            }
            const auto size = D2D1::SizeU(liquidFrame_.width,liquidFrame_.height);
            if (!liquidBitmap_ || liquidBitmap_->GetPixelSize().width != size.width ||
                liquidBitmap_->GetPixelSize().height != size.height) {
                liquidBitmap_.Reset();
                const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(
                    DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
                if (FAILED(c.target->CreateBitmap(size,nullptr,0,props,&liquidBitmap_))) return false;
            }
            if (FAILED(liquidBitmap_->CopyFromMemory(nullptr,liquidFrame_.pixels.data(),size.width*4))) return false;
            liquidSource_ = frame.identity;
            std::memcpy(liquidKey_,key,sizeof(key));
            liquidSettings_ = settings;
        }
        const auto& r = liquidFrame_.rect;
        c.target->DrawBitmap(liquidBitmap_.Get(),D2D1::RectF(r.left,r.top,r.right,r.bottom));
        return true;
    }

    bool Update(SettingsCanvas& c, Frame frame, D2D1_RECT_F pane, D2D1_RECT_F bar, float radius, bool panel=false) {
        const float w = bar.right-bar.left, h = bar.bottom-bar.top;
        // A small texture covers only the capsule, independent of screen DPI.
        const float density=panel?.16f:.5f;
        const auto nx = static_cast<unsigned>(std::ceil(w*density)), ny = static_cast<unsigned>(std::ceil(h*density));
        if (!bitmap_ || bitmap_->GetPixelSize().width != nx || bitmap_->GetPixelSize().height != ny) {
            brush_.Reset();
            bitmap_.Reset();
            const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(
                DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
            if (FAILED(c.target->CreateBitmap(D2D1::SizeU(nx,ny),nullptr,0,props,&bitmap_))) return false;
            data_.resize(nx*ny);
        }
        if (!brush_ && FAILED(c.target->CreateBitmapBrush(bitmap_.Get(),&brush_))) return false;
        const float scale = std::min(frame.width/pane.right,frame.height/pane.bottom);
        const float ox = (frame.width-pane.right*scale)*.5f;
        const float oy = (frame.height-pane.bottom*scale)*.5f;
        for (unsigned j=0;j<ny;++j) for (unsigned i=0;i<nx;++i) {
            const float x=(i+.5f)*w/nx, y=(j+.5f)*h/ny;
            // The lens is flat under the text and bends inward along the rounded rim.
            const float dx=x-std::clamp(x,radius,w-radius), dy=y-std::clamp(y,radius,h-radius);
            const float edge=std::max(0.f,radius-std::sqrt(dx*dx+dy*dy));
            const float bevel=std::max(0.f,1.f-edge/8.f);
            const float bend=.07f+.65f*bevel*bevel;
            const float sx=ox+(bar.left+x-dx*bend)*scale, sy=oy+(bar.top+y-dy*bend)*scale;
            const float spread=(panel?12.f:5.f-3.f*bevel)*scale;
            unsigned red=0,green=0,blue=0;
            for (int v=-1;v<=1;++v) {
                const int row=std::clamp(int(sy+spread*v),0,int(frame.height)-1);
                for (int u=-1;u<=1;++u) {
                    const int col=std::clamp(int(sx+spread*u),0,int(frame.width)-1);
                    const auto pixel=frame.pixels[row*frame.width+col];
                    red+=(pixel>>16)&255; green+=(pixel>>8)&255; blue+=pixel&255;
                }
            }
            const float luma=(red*.21f+green*.72f+blue*.07f)/9.f;
            const float light=std::abs(.55f*dx+.83f*dy)/radius;
            const float gleam=bevel*bevel*light*light*(dy<0?65.f:38.f);
            const float tint=23.f+10.f*(1.f-y/h)+gleam;
            // Limit luminance on pale wallpapers without washing out saturated colors.
            const float gain=std::min(.86f,82.f/std::max(1.f,luma));
            const auto channel=[&](unsigned sum) {
                return static_cast<unsigned>(std::clamp(tint+(sum/9.f*1.15f-luma*.15f)*gain,0.f,255.f));
            };
            data_[j*nx+i]=0xff000000u | (channel(red)<<16) | (channel(green)<<8) | channel(blue);
        }
        if (FAILED(bitmap_->CopyFromMemory(nullptr,data_.data(),nx*4))) return false;
        brush_->SetTransform(D2D1::Matrix3x2F::Scale(w/nx,h/ny)*D2D1::Matrix3x2F::Translation(bar.left,bar.top));
        return true;
    }
    std::vector<std::uint32_t> data_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap_;
    Microsoft::WRL::ComPtr<ID2D1BitmapBrush> brush_;
    std::unique_ptr<platform::windows::material::OffscreenLiquidGlass> liquid_;
    platform::windows::material::Frame liquidFrame_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> liquidBitmap_;
    std::shared_ptr<const void> liquidSource_;
    float liquidKey_[10]{};
    LumeStudioSettings liquidSettings_{};
    bool liquidFailed_ = false;
};
} // namespace lume::remake::preview
