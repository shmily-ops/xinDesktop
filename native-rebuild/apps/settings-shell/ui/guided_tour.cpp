#include "apps/settings-shell/ui/guided_tour.h"
#include "apps/settings-shell/ui/guide_modules.h"
#include "platform/windows/local_settings_file_store.h"

namespace lume::remake {
namespace {
using labels::Text;
using D2D1::ColorF;
using D2D1::RectF;
using Rect = D2D1_RECT_F;
using guide::Modules;
constexpr Text Skip{L"退出引导",L"退出導覽",L"Exit tour"};
constexpr Text All{L"全部模块",L"所有模組",L"All topics"};
constexpr Text Chapters{L"步骤目录",L"步驟目錄",L"All steps"};
constexpr Text Preview{L"仅预览 · 前往开启",L"僅預覽 · 前往開啟",L"Preview · Go to switch"};
constexpr Text Next{L"下一步", L"下一步", L"Next"};
constexpr Text Back{L"上一步", L"上一步", L"Back"};
constexpr Text Done{L"完成", L"完成", L"Finish"};
bool Contains(Rect r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
}

void GuidedTour::Initialize(std::string marker) {
    marker_ = std::move(marker);
    pending_ = !marker_.empty() && !platform::windows::LocalSettingsFileStore{}.Exists(marker_);
}

void GuidedTour::MarkSeen() {
    if (!pending_) return;
    platform::windows::LocalSettingsFileStore files;
    const auto tmp = marker_ + ".tmp";
    if (files.Write(tmp,"1") && files.Rename(tmp,marker_)) pending_ = false;
    else files.Remove(tmp);
}

void GuidedTour::Enter(View view, std::size_t index, bool animate) {
    from_ = painted_;
    direction_ = index >= index_ ? 1.f : -1.f;
    if (view != View::Lesson || view_ != View::Lesson) placed_ = false;
    view_ = view;
    index_ = index;
    selection_ = view == View::Modules ? module_ : index;
    hover_ = tiles_.size();
    tileCount_ = 0;
    focus_ = view == View::Lesson ? Action::Next : Action::Choose;
    target_ = next_ = back_ = skip_ = directory_ = chapters_ = enable_ = {};
    entry_.Snap(0.f);
    entry_.Retarget(1.f, MotionValue::Clock::now(), MotionValue::Duration(animate ? 300 : 0));
}

void GuidedTour::Start(bool animate, bool automatic) {
    active_ = true;
    keyboard_ = false;
    placed_ = false;
    if (automatic) Jump(Page::Wallpaper,animate);
    else Enter(View::Modules,0,animate);
    MarkSeen();
}

void GuidedTour::End() {
    if (!active_) return;
    MarkSeen();
    active_ = false;
    Snap();
}

Page GuidedTour::Current() const { return view_ == View::Lesson ? Modules[module_].page : Page::Guide; }
GuideAnchor GuidedTour::Anchor() const { return Modules[module_].steps[index_].anchor; }

bool GuidedTour::Jump(Page page, bool animate) {
    if (!active_) return false;
    for (std::size_t i = 0; i < std::size(Modules); ++i) {
        if (Modules[i].page != page) continue;
        module_ = i;
        placed_ = false;
        Enter(View::Lesson,0,animate);
        return true;
    }
    return false;
}

void GuidedTour::Move(Action action, bool animate) {
    if (action == Action::Skip) End();
    else if (action == Action::Directory) Enter(View::Modules,0,animate);
    else if (action == Action::Chapters) Enter(View::Chapters,index_,animate);
    else if (action == Action::Enable) Enter(View::Lesson,0,animate);
    else if (action == Action::Choose && selection_ < tileCount_) {
        if (view_ == View::Modules) Jump(Modules[selection_].page,animate);
        else Enter(View::Lesson,selection_,animate);
    } else if (action == Action::Next) {
        if (index_+1 < Modules[module_].count) Enter(View::Lesson,index_+1,animate);
        else {
            completed_[module_] = true;
            Enter(View::Modules,0,animate);
        }
    } else if (action == Action::Back && index_) Enter(View::Lesson,index_-1,animate);
}

GuidedTour::Action GuidedTour::Key(WPARAM key, bool shift) {
    keyboard_ = true;
    if (key == VK_ESCAPE) return Action::Skip;
    if (key == VK_RETURN || key == VK_SPACE) return focus_;
    if (view_ != View::Lesson && tileCount_) {
        if (key == VK_TAB) {
            const auto count = tileCount_ + (view_ == View::Chapters ? 2 : 1);
            const auto old = focus_ == Action::Skip ? tileCount_ : focus_ == Action::Directory ? tileCount_+1 : selection_;
            const auto next = (old + (shift ? count-1 : 1)) % count;
            if (next < tileCount_) { selection_ = next; focus_ = Action::Choose; }
            else focus_ = next == tileCount_ ? Action::Skip : Action::Directory;
        }
        return Action::None;
    }
    if (key == VK_TAB) {
        const Action order[]{Action::Next,Action::Skip,Action::Directory,Action::Chapters,Action::Back,Action::Enable};
        const int count = enable_.right > 0 ? 6 : index_ ? 5 : 4;
        for (int i=0; i<count; ++i) if (order[i] == focus_) {
            focus_ = order[(i+(shift ? count-1 : 1))%count];
            break;
        }
    }
    return Action::None;
}

bool GuidedTour::Hover(float x, float y) {
    auto old = hover_;
    hover_ = tiles_.size();
    for (std::size_t i=0; i<tileCount_; ++i) if (Contains(tiles_[i],x,y)) hover_=i;
    return old != hover_;
}

GuidedTour::Action GuidedTour::Hit(float x, float y) const {
    if (Contains(next_,x,y)) return Action::Next;
    if (Contains(back_,x,y)) return Action::Back;
    if (Contains(skip_,x,y)) return Action::Skip;
    if (Contains(directory_,x,y)) return Action::Directory;
    if (Contains(chapters_,x,y)) return Action::Chapters;
    if (Contains(enable_,x,y)) return Action::Enable;
    for (std::size_t i=0; i<tileCount_; ++i) if (Contains(tiles_[i],x,y)) return Action::Choose;
    return Contains(target_,x,y) ? Action::Target : Action::None;
}

void GuidedTour::PaintDirectory(SettingsCanvas& c, std::string_view lang, float width, float height,
                                float sidebar, float progress) {
    const bool home = view_ == View::Modules;
    const auto& module = Modules[module_];
    const auto ink = ColorF(0x243754), muted = ColorF(0x62738C), white = ColorF(0xFFFFFF);
    const auto accent = ColorF(home ? 0x2877EB : module.color);
    const float panel = std::min(width-sidebar-36,660.f);
    const float left = (width+sidebar-panel)/2, right = left+panel;
    const bool compact = height < 526;
    const float top = compact ? 47.f : 58.f;
    const float header = compact ? 66.f : std::clamp(height*.17f,86.f,118.f);
    const float gap = compact ? 6.f : 10.f;
    const float first = top + header + gap*1.6f;
    const float cell = (panel-gap)/2;
    const float rows = home ? 5.f : std::max(5.f,static_cast<float>((module.count+1)/2));
    const float row = std::min(93.f,(height-first-12-(rows-1)*gap)/rows);
    const float center = top+header*.5f;
    c.FillRect(sidebar+1,0,width,height,ColorF(0xF9FAFD));
    if (!home) {
        directory_ = RectF(left,11,left+98,39);
        c.DrawChevron(left+8,25,true,true,Palette{});
        c.Text(All.For(lang),c.semibold.Get(),left+19,11,left+100,39,accent);
    } else c.Text(labels::Guide.For(lang),c.title.Get(),left,11,right-100,41,ink);
    skip_ = RectF(right-82,11,right,38);
    c.FillRoundRect(skip_.left,11,right,38,14,ColorF(0xE9EEF6));
    c.Text(Skip.For(lang),c.noteCentered.Get(),skip_.left,11,right,38,muted);
    if (keyboard_ && focus_ != Action::Choose) {
        const auto r = focus_ == Action::Skip ? skip_ : directory_;
        c.DrawRoundRect(r.left,r.top,r.right,r.bottom,13,accent,1.5f);
    }
    c.FillRoundRect(left,top,right,top+header,18,ColorF(home ? 0xE4F0FF : module.color,home ? 1.f : .11f));
    const float cx = left+(compact ? 37.f : 52.f), radius = compact ? 22.f : 32.f;
    c.FillEllipse(cx,center,radius+5,radius+5,ColorF(0xFFFFFF,.52f));
    c.FillEllipse(cx,center,radius,radius,accent);
    const auto transform = D2D1::Matrix3x2F::Translation(cx,center);
    c.target->SetTransform(D2D1::Matrix3x2F::Rotation(37-62*(1-progress))*transform);
    for (int k : {-1,1}) {
        c.SetBrush(k < 0 ? white : ColorF(0xA1E7FF));
        for (int j : {-1,1}) c.target->DrawLine({0,k*radius*.72f},{j*radius*.20f,0},c.brush.Get(),2.6f);
    }
    c.FillEllipse(0,0,3,3,white);
    c.target->SetTransform(D2D1::Matrix3x2F::Identity());
    const float tx = cx+radius+(compact ? 15 : 22);
    const Text intro{L"想先了解什么？",L"想先瞭解什麼？",L"Where would you like to start?"};
    const Text hint{L"选一个模块，跟着提示在设置里试一试。",L"選一個模組，跟著提示在設定裡試試看。",L"Pick a topic to explore it in Settings."};
    const Text jump{L"选择一个步骤，直接前往对应的设置。",L"選擇一個步驟，直接前往對應設定。",L"Pick a step to jump to its setting."};
    c.Text((home ? intro : PageTitle(module.page)).For(lang),c.title.Get(),tx,center-26,right-10,center+1,ink);
    c.Text((home ? hint : jump).For(lang),c.body.Get(),tx,center,right-10,center+26,muted);
    tileCount_ = home ? std::size(Modules) : module.count;
    for (std::size_t i=0; i<tileCount_; ++i) {
        const auto& item = home ? Modules[i] : module;
        const float x = left+(i%2)*(cell+gap);
        const float y = first+(i/2)*(row+gap)+(1-progress)*(12+3*(i/2));
        const auto r = tiles_[i] = RectF(x,y,x+cell,y+row);
        const bool hot = hover_ == i || (keyboard_ && focus_ == Action::Choose && selection_ == i);
        const float mid = y+row/2, icon = compact ? 14.f : 17.f;
        const float start = x+(compact ? 10 : 14), text = start+icon*2+11;
        c.FillRoundRect(x,y,r.right,r.bottom,14,hot ? ColorF(item.color,.07f) : white);
        c.DrawRoundRect(x,y,r.right,r.bottom,14,hot ? ColorF(item.color,.65f) : ColorF(0xE5EAF1),hot ? 1.5f : 1.f);
        c.FillRoundRect(start,mid-icon,start+icon*2,mid+icon,icon*.6f,ColorF(item.color));
        if (home && item.page == Page::Island) {
            c.DrawRoundRect(start+5,mid-4,start+icon*2-5,mid+4,4,white,1.6f);
            c.FillEllipse(start+icon*2-9,mid,1.4f,1.4f,white);
        } else if (home && item.page == Page::MenuBar) {
            const float x0 = start+icon;
            c.DrawRoundRect(x0-10,mid-7,x0+10,mid+7,2.5f,white,1.6f);
            c.FillRoundRect(x0-7.5f,mid-4.5f,x0+7.5f,mid-1.5f,1,white);
        } else if (home && item.page == Page::MouseAppearance) {
            const float x0 = start+icon;
            c.DrawRoundRect(x0-6.5f,mid-10,x0+6.5f,mid+10,6.5f,white,1.6f);
            c.FillRoundRect(x0-1,mid-7,x0+1,mid-1,1,white);
        } else if (home) c.Text(item.glyph,c.wallpaperHeart.Get(),start,mid-icon,start+icon*2,mid+icon,white);
        else c.Text(std::to_wstring(i+1).c_str(),c.centered.Get(),start,mid-icon,start+icon*2,mid+icon,white);
        const auto title = home ? PageTitle(item.page) : item.steps[i].title;
        const float textY = home ? mid-10 : mid;
        c.Text(title.For(lang),c.semibold.Get(),text,textY-11,r.right-23,textY+11,ink);
        if (home) c.Text(item.summary.For(lang),c.note.Get(),text,mid+2,r.right-22,mid+19,muted);
        if (home && completed_[i]) c.Text(L"\uE73E",c.accountGlyph.Get(),r.right-24,mid-12,r.right-4,mid+12,ColorF(0x169B79));
        else c.Disclosure(r.right+1,mid);
    }
}
void GuidedTour::Paint(SettingsCanvas& c, std::string_view language, float width, float height,
                       float sidebar, Rect target, bool preview, MotionValue::TimePoint now) {
    if (!active_) return;
    const float progress = entry_.Value(now);
    if (view_ != View::Lesson) {
        PaintDirectory(c,language,width,height,sidebar,progress);
        return;
    }
    const auto& module = Modules[module_];
    const auto& step = module.steps[index_];
    const bool last = index_+1 == module.count;
    const auto white = ColorF(0xFFFFFF), blue = ColorF(0x1685F8);
    const bool valid = target.right > target.left && target.bottom > target.top && target.top >= 0;
    target_ = valid && progress>=.995f ? target : Rect{};
    const Rect end = valid ? RectF(target.left-4,target.top-4,target.right+4,target.bottom+4) :
                            RectF(sidebar+12,6,width-12,49);
    const float w = std::min(390.f,width-sidebar-32.f), h = CardHeight(height);
    const bool below = end.bottom+18+h <= height-10 || end.top < h+28;
    const float finalX = std::clamp((end.left+end.right-w)/2,sidebar+12,width-w-12);
    const float finalY = below ? end.bottom+18 : end.top-h-18;
    if (!placed_) {
        from_ = {RectF(end.left+14,end.top+5,end.right-14,end.bottom-5),
                 finalX, finalY+(below ? 28.f : -28.f),static_cast<float>(index_)};
        placed_ = true;
    }
    const auto blend = [progress](float a,float b) { return a+(b-a)*progress; };
    const Rect spot = RectF(blend(from_.spot.left,end.left),blend(from_.spot.top,end.top),
                            blend(from_.spot.right,end.right),blend(from_.spot.bottom,end.bottom));
    const float x = std::clamp(blend(from_.x,finalX),sidebar+12,width-w-12);
    const float y = std::clamp(blend(from_.y,finalY),10.f,height-h-10);
    painted_ = {spot,x,y,blend(from_.dot,static_cast<float>(index_))};
    // Leave the actual controls visible, including changes made during the tour.
    const auto shade = ColorF(0xD9E1EF,.56f);
    c.FillRect(0,0,sidebar,height,ColorF(0xF4F4F7,.18f));
    // A single filled path avoids seams between adjacent translucent rectangles.
    using Microsoft::WRL::ComPtr;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1RectangleGeometry> pane;
    ComPtr<ID2D1RoundedRectangleGeometry> hole;
    ComPtr<ID2D1PathGeometry> mask;
    ComPtr<ID2D1GeometrySink> sink;
    c.target->GetFactory(&factory);
    if (SUCCEEDED(factory->CreateRectangleGeometry(RectF(sidebar,0,width,height),&pane)) &&
        SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(spot,12,12),&hole)) &&
        SUCCEEDED(factory->CreatePathGeometry(&mask)) && SUCCEEDED(mask->Open(&sink)) &&
        SUCCEEDED(pane->CombineWithGeometry(hole.Get(),D2D1_COMBINE_MODE_EXCLUDE,nullptr,sink.Get())) &&
        SUCCEEDED(sink->Close())) {
        c.SetBrush(shade);
        c.target->FillGeometry(mask.Get(),c.brush.Get());
    }
    c.DrawRoundRect(spot.left-1,spot.top-1,spot.right+1,spot.bottom+1,13,ColorF(0x238BFF,.17f),6);
    c.DrawRoundRect(spot.left,spot.top,spot.right,spot.bottom,12,ColorF(0x3994FF),2.2f);

    const float right = x+w, bottom = y+h;
    const auto panel = ColorF(0xF4F4F7,.94f);
    const float tip = std::clamp((spot.left+spot.right)/2,x+25,right-25);
    const float edge = below ? y : bottom;
    const auto base = D2D1::Matrix3x2F::Translation(tip,edge);
    c.target->SetTransform(D2D1::Matrix3x2F::Rotation(45)*base);
    c.FillRoundRect(-7,-7,7,7,2,panel);
    c.target->SetTransform(D2D1::Matrix3x2F::Identity());
    c.IntroductionPanel(RectF(x,y,right,bottom));
    const auto label = [&](Rect r, Text text, IDWriteTextFormat* font, D2D1_COLOR_F color) {
        c.Text(text.For(language),font,r.left,r.top,r.right,r.bottom,color);
    };
    const auto button = [&](Rect r, Action action, Text text, bool primary) {
        const bool skip = action != Action::Next && action != Action::Back;
        const float radius = (r.bottom-r.top)*.5f;
        if (action == Action::Chapters || action == Action::Enable) {
            label(r,text,c.noteCentered.Get(),blue);
        } else {
            c.FillRoundRect(r.left,r.top,r.right,r.bottom,radius,primary ? blue : ColorF(0xE4E4E7));
            label(r,text,skip ? c.noteCentered.Get() : c.button.Get(),primary ? white : ColorF(0x28252E));
        }
        if (keyboard_ && focus_ == action)
            c.DrawRoundRect(r.left-2,r.top-2,r.right+2,r.bottom+2,radius+2,blue,1.4f);
    };
    skip_ = RectF(right-86,y+14,right-16,y+38);
    const float dx = direction_*28*(1-progress);
    c.target->PushAxisAlignedClip(RectF(x+16,y+8,right-16,y+115),D2D1_ANTIALIAS_MODE_ALIASED);
    label(RectF(x+20+dx,y+12,skip_.left-5+dx,y+42),step.title,c.title.Get(),ColorF(0x242428,progress));
    label(RectF(x+20+dx,y+45,right-20+dx,y+101),step.hint,c.guideBody.Get(),ColorF(0x52545C,progress));
    c.target->PopAxisAlignedClip();
    button(skip_,Action::Skip,Skip,false);
    const auto count = std::to_wstring(index_+1)+L" / "+std::to_wstring(module.count);
    const float line = bottom-59;
    c.Text(count.c_str(),c.detail.Get(),right-85,line-11,right-20,line+11,ColorF(0x74747A));
    enable_ = {};
    if (preview) {
        enable_ = RectF(x+14,line-12,x+153,line+12);
        button(enable_,Action::Enable,Preview,false);
    } else {
        const float dot = x+23;
        for (std::size_t i=0; i<module.count; ++i)
            c.FillEllipse(dot+13*i,line,2.8f,2.8f,ColorF(0xBFC0C4));
        c.FillEllipse(dot+13*painted_.dot,line,3.6f,3.6f,blue);
    }
    chapters_ = RectF(x+14,bottom-44,x+91,bottom-13);
    directory_ = RectF(x+94,chapters_.top,x+171,chapters_.bottom);
    next_ = RectF(right-91,chapters_.top,right-16,chapters_.bottom);
    button(chapters_,Action::Chapters,Chapters,false);
    button(directory_,Action::Directory,All,false);
    button(next_,Action::Next,last ? Done : Next,true);
    if (index_) {
        back_ = RectF(next_.left-82,next_.top,next_.left-9,next_.bottom);
        button(back_,Action::Back,Back,false);
    }
}
}
