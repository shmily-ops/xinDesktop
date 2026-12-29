#pragma once
#include "apps/settings-shell/wallpaper/preview_glass.h"
#include "apps/settings-shell/wallpaper/wallpaper_controller.h"
#include "apps/settings-shell/widgets/widget_popover_glass.h"
#include "apps/settings-shell/settings_text.h"

namespace lume::remake {
// Painted in the media viewport. The numbers follow the same display order as
// the original wallpaper menu; commands always address the underlying display ID.
class ScreenPicker {
    using Rect = D2D1_RECT_F;
    struct Option { Rect rect; std::uint64_t id; bool applied; };
public:
    static bool Applied(const WallpaperDisplay& display, const std::string& item) {
        return display.wallpaperId==item && display.error.empty() &&
            (display.state=="playing" || display.state=="paused");
    }
    bool Open() const { return motion_.Target()>0; }
    std::function<void(const std::string&,std::uint64_t,bool)> onChoose;
    bool Moving(MotionValue::TimePoint now) const { return motion_.Active(now); }
    void Snap() { motion_.Snap(motion_.Target()); }
    void Show(const std::string& id, Rect anchor, bool keyboard, bool animate) {
        id_=id;
        anchor_=anchor;
        hover_=0;
        focus_=keyboard?0:-1;
        first_=0;
        options_.clear();
        previous_=next_={};
        motion_.Retarget(1,MotionValue::Clock::now(),MotionValue::Duration(animate?185:0));
    }
    void Close(bool animate) {
        motion_.Retarget(0,MotionValue::Clock::now(),MotionValue::Duration(animate?110:0));
        if (!animate) Reset();
    }
    void Reset() {
        motion_.Snap(0);
        id_.clear();
        options_.clear();
        outline_.Reset();
        glass_={};
    }
    const std::string& Item() const { return id_; }
    bool Hover(float x,float y) {
        const auto before=hover_;
        hover_=0;
        const auto point=Local(x,y);
        for (const auto& option:options_) if (Inside(option.rect,point)) hover_=option.id;
        return before!=hover_;
    }
    void Click(float x,float y,WallpaperController& controller,bool animate) {
        const auto point=Local(x,y);
        if (Inside(previous_,point)) { ChangePage(-1); return; }
        if (Inside(next_,point)) { ChangePage(1); return; }
        for (const auto& option:options_) {
            if (Inside(option.rect,point)) { Choose(option,controller,animate); return; }
        }
        if (!Inside(body_,point)) Close(animate);
    }
    void Key(WPARAM key,WallpaperController& controller,bool animate) {
        const int count=static_cast<int>(controller.State().displays.size());
        if (!count || key==VK_ESCAPE || key==VK_BACK) { Close(animate); return; }
        if (key==VK_RETURN || key==VK_SPACE) {
            const int slot=focus_-first_;
            if (slot>=0 && slot<int(options_.size())) Choose(options_[slot],controller,animate);
            return;
        }
        const bool back=key==VK_LEFT || key==VK_UP || (key==VK_TAB && GetKeyState(VK_SHIFT)<0);
        if (key==VK_HOME) focus_=0;
        else if (key==VK_END) focus_=count-1;
        else if (back || key==VK_RIGHT || key==VK_DOWN || key==VK_TAB)
            focus_=(std::max(focus_,back?0:-1)+(back?count-1:1))%count;
        else return;
        const int page=focus_/pageSize_*pageSize_;
        if (page!=first_) options_.clear();
        first_=page;
        hover_=0;
    }
    void Paint(SettingsCanvas& c,preview::Frame frame,Rect pane,const WallpaperState& state,
               const std::string& language) {
        using namespace D2D1;
        if (id_.empty()) return;
        const float progress=motion_.Value(MotionValue::Clock::now());
        const int count=static_cast<int>(state.displays.size());
        if ((!Open() && progress<=0) || !count || pane.right<132 || pane.bottom<112) { Reset(); return; }
        // 1.1.7 used a single glass menu with 32 DIP rows, 6 DIP gaps and 8 DIP insets.
        // Only show paging arrows when the full list would not fit in the viewport.
        const float maxHeight=std::min(420.f,pane.bottom-24.f);
        const bool paged=count*Pitch+Rim>maxHeight;
        const float footer=paged?28.f:0.f;
        pageSize_=std::max(1,int((maxHeight-footer-Rim)/Pitch));
        if (focus_>=count) focus_=-1;
        first_=std::min(focus_>=0?focus_:first_,count-1)/pageSize_*pageSize_;
        const int shown=std::min(pageSize_,count-first_);
        const float width=std::min(pane.right-24,180.f);
        const float height=shown*Pitch+Rim+footer;
        const float center=(anchor_.left+anchor_.right)*.5f;
        const float x=std::clamp(anchor_.right-width,12.f,pane.right-width-12.f);
        const bool below=anchor_.top<height+24 && pane.bottom-anchor_.bottom>anchor_.top;
        const float y=std::clamp(below?anchor_.bottom+13:anchor_.top-13-height,10.f,pane.bottom-height-10);
        const float tip=std::clamp(center,x+33,x+width-33);
        if (!outline_ || body_.left!=x || body_.top!=y || body_.right!=x+width ||
            body_.bottom!=y+height || tip_.x!=tip || below_!=below) {
            body_=RectF(x,y,x+width,y+height);
            below_=below;
            outline_=PopoverGlass::Outline(c,body_,below,tip,true,tip_);
            if (!outline_) { Reset(); return; }
        }
        D2D1_MATRIX_3X2_F before;
        c.target->GetTransform(&before);
        scale_=.83f+.17f*progress;
        c.target->SetTransform(Matrix3x2F::Scale(scale_,scale_,tip_)*before);
        if (progress<1) {
            auto layer=LayerParameters(RectF(x-12,y-12,x+width+12,y+height+16));
            layer.opacity=progress;
            c.target->PushLayer(layer,nullptr);
        }
        glass_.PaintPanel(c,frame,pane,body_,outline_.Get());
        previous_=next_={};
        if (paged) {
            const float mid=x+width*.5f, top=body_.bottom-footer-5.f;
            previous_=RectF(mid-40,top,mid,top+footer);
            next_=RectF(mid,top,mid+40,top+footer);
            c.Text(L"\uE76B",c.accountGlyph.Get(),previous_.left,top,mid,top+footer,ColorF(0xFFFFFF,first_?.95f:.28f));
            c.Text(L"\uE76C",c.accountGlyph.Get(),mid,top,next_.right,top+footer,ColorF(0xFFFFFF,first_+shown<count?.95f:.28f));
            if (!first_) previous_={};
            if (first_+shown==count) next_={};
        }
        options_.clear();
        for (int i=0;i<shown;++i) {
            const auto& display=state.displays[first_+i];
            const float top=y+Padding+i*Pitch;
            const auto rect=RectF(x+Padding,top,x+width-Padding,top+RowHeight);
            options_.push_back({rect,display.id,Applied(display,id_)});
            DrawOption(c,options_.back(),first_+i,language);
        }
        if (progress<1) c.target->PopLayer();
        c.target->SetTransform(before);
    }
private:
    static constexpr float Padding=8.f, RowHeight=32.f, Gap=6.f;
    static constexpr float Pitch=RowHeight+Gap, Rim=2*Padding-Gap;
    static bool Inside(Rect r,D2D1_POINT_2F p) {
        return p.x>=r.left && p.x<r.right && p.y>=r.top && p.y<r.bottom;
    }
    D2D1_POINT_2F Local(float x,float y) const {
        return {tip_.x+(x-tip_.x)/scale_,tip_.y+(y-tip_.y)/scale_};
    }
    void ChangePage(int delta) {
        first_+=delta*pageSize_;
        options_.clear();
        previous_=next_={};
        focus_=-1;
        hover_=0;
    }
    void Choose(Option option,WallpaperController& controller,bool animate) {
        const auto& screens=controller.State().displays;
        const auto display=std::find_if(screens.begin(),screens.end(),[&](const auto& d){return d.id==option.id;});
        // Never turn a stale "apply" click into "stop" or send it to another display.
        if (!option.id || display==screens.end() || Applied(*display,id_)!=option.applied) { Close(animate); return; }
        const auto id=id_;
        Close(animate);
        if (onChoose) onChoose(id,option.id,option.applied);
        else if (option.applied) controller.Stop(option.id);
        else controller.Apply(id,option.id);
    }
    void DrawOption(SettingsCanvas& c,const Option& option,int index,const std::string& language) const {
        using D2D1::ColorF;
        constexpr labels::Text cancel{L"取消屏幕",L"取消螢幕",L"Unapply screen "};
        const auto& r=option.rect;
        const bool hot=hover_?hover_==option.id:index==focus_;
        if (option.applied || hot)
            c.FillRoundRect(r.left,r.top,r.right,r.bottom,RowHeight*.5f,
                option.applied?ColorF(0xFF3B30,hot?.24f:.16f):ColorF(0xFFFFFF,.10f));
        if (index==focus_ && !hover_)
            c.DrawRoundRect(r.left,r.top,r.right,r.bottom,RowHeight*.5f,ColorF(0x469FFF),1.5f);
        const auto text=(option.applied?cancel:labels::wall::Screen).For(language)+std::to_wstring(index+1);
        c.Text(text.c_str(),c.wallpaperLabel.Get(),r.left+3,r.top,r.right-3,r.bottom,
            option.applied?ColorF(0xFFB6B1):ColorF(0xFFFFFF,hot?1.f:.9f));
    }
    MotionValue motion_{0.f};
    std::string id_;
    Rect body_{},anchor_{},previous_{},next_{};
    D2D1_POINT_2F tip_{};
    float scale_=1;
    bool below_=false;
    int pageSize_=1,first_=0,focus_=-1;
    std::uint64_t hover_=0;
    std::vector<Option> options_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> outline_;
    preview::Glass glass_;
};
} // namespace lume::remake
