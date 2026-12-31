#include "apps/settings-shell/wallpaper/wallpaper_settings_page.h"
#include "apps/settings-shell/wallpaper/wallpaper_controller.h"
#include <algorithm>
#include <cmath>

namespace lume::remake {
namespace {
using D2D1::ColorF;
using D2D1::RectF;
using labels::Text;
using Microsoft::WRL::ComPtr;
constexpr Text ListTitle{L"列表设置", L"列表設定", L"Playlist settings"};
constexpr Text ListHint{L"拖动排序，点击右上角的 × 移出", L"拖曳排序，點擊右上角的 × 移出",
                        L"Drag to reorder. Click × to remove."};
constexpr Text ListName{L"播放列表", L"播放清單", L"Playlist"};
constexpr Text AddLabel{L"添加壁纸", L"加入桌布", L"Add wallpapers"};
constexpr Text Rotation{L"轮播设置", L"輪播設定", L"Slideshow"};
constexpr Text Change{L"更换壁纸时机", L"更換桌布時機", L"Change wallpaper"};
constexpr Text Timed{L"定时", L"定時", L"On a timer"};
constexpr Text Startup{L"启动时", L"啟動時", L"At startup"};
constexpr Text Manual{L"手动", L"手動", L"Manually"};
constexpr Text Next{L"切换到下一张", L"切換到下一張", L"Next wallpaper"};
constexpr Text NoNext{L"暂无可切换的壁纸，请检查播放列表。", L"暫無可切換的桌布，請檢查播放清單。",
                      L"No other wallpaper is available. Check your playlist."};
constexpr Text Interval{L"更换间隔", L"更換間隔", L"Change every"};
constexpr Text Order{L"播放顺序", L"播放順序", L"Playback order"};
constexpr Text Shuffle{L"随机", L"隨機", L"Shuffle"};
constexpr Text InOrder{L"顺序", L"依序", L"In order"};
constexpr Text Transition{L"过渡效果", L"過渡效果", L"Transition"};
constexpr Text Effect{L"显示壁纸过渡", L"顯示桌布過渡", L"Transition effect"};
constexpr Text Fade{L"淡化", L"淡化", L"Fade"};
constexpr Text Direct{L"无", L"無", L"None"};
constexpr Text Duration{L"过渡时间", L"過渡時間", L"Duration"};
constexpr Text WeatherTitle{L"桌面天气特效", L"桌面天氣特效", L"Weather effects"};
constexpr Text WeatherEffect{L"特效", L"特效", L"Effect"};
constexpr Text WeatherOff{L"关闭", L"關閉", L"Off"};
constexpr Text WeatherSnow{L"下雪", L"下雪", L"Snow"};
constexpr Text WeatherRain{L"下雨", L"下雨", L"Rain"};
constexpr Text WeatherIntensity{L"强度", L"強度", L"Intensity"};
constexpr Text WeatherSpeed{L"速度", L"速度", L"Speed"};
constexpr Text WeatherWind{L"风力", L"風力", L"Wind"};
constexpr float Top = 64.5f, Panel = Top + 29.f, CardsTop = Panel + 31.f;
constexpr float Inset = 10.f, ColumnGap = 7.f, RowGap = 6.f, Toolbar = 52.f;
constexpr int Columns = 3, VisibleRows = 2, Slots = Columns * VisibleRows;

bool Contains(D2D1_RECT_F rect, float x, float y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

float LastRow(int count) {
    return static_cast<float>(std::max(0,(count + Columns - 1) / Columns - VisibleRows));
}

void Plus(SettingsCanvas& c, float x, float y, float radius, D2D1_COLOR_F color) {
    c.SetBrush(color);
    c.target->DrawLine({x-radius,y},{x+radius,y},c.brush.Get(),1.4f);
    c.target->DrawLine({x,y-radius},{x,y+radius},c.brush.Get(),1.4f);
}

bool PaintCover(SettingsCanvas& c, const platform::windows::wallpaper::StaticImage& image, D2D1_RECT_F r) {
    ComPtr<ID2D1Bitmap> bitmap;
    const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    if (FAILED(c.target->CreateBitmap(D2D1::SizeU(image.width,image.height),image.pixels.data(),
                                      image.width * 4,props,&bitmap))) return false;
    ComPtr<ID2D1BitmapBrush> brush;
    if (FAILED(c.target->CreateBitmapBrush(bitmap.Get(),&brush))) return false;
    const float w = static_cast<float>(image.sourceWidth ? image.sourceWidth : image.width);
    const float h = static_cast<float>(image.sourceHeight ? image.sourceHeight : image.height);
    const float scale = std::max((r.right-r.left)/w,(r.bottom-r.top)/h);
    brush->SetTransform(D2D1::Matrix3x2F::Scale(w*scale/image.width,h*scale/image.height) *
        D2D1::Matrix3x2F::Translation((r.left+r.right-w*scale)*.5f,(r.top+r.bottom-h*scale)*.5f));
    c.target->FillRoundedRectangle(D2D1::RoundedRect(r,9.f,9.f),brush.Get());
    return true;
}
}

struct WallpaperSettingsPage::Layout {
    PageBounds b;
    float position, width, height, pitch, bottom;
    D2D1_RECT_F add, clip;
    static float CardWidth(float span) {
        return std::max(1.f,(span-2*Inset-2*ColumnGap)/Columns);
    }
    Layout(PageBounds bounds, float first, bool english) : b(bounds), position(first) {
        width = CardWidth(b.right-b.left);
        height = width * 9.f / 16.f;
        pitch = height + RowGap;
        bottom = CardsTop + VisibleRows*pitch - RowGap + Inset;
        add = RectF(b.right-(english ? 116.f : 84.f),Panel+2,b.right-4,CardsTop-2);
        clip = RectF(b.left+Inset,CardsTop,b.right-Inset,bottom-Inset);
    }
    D2D1_RECT_F Card(int i) const {
        const float x = clip.left + (i%Columns)*(width+ColumnGap);
        const float y = CardsTop + (static_cast<float>(i/Columns)-position)*pitch;
        return RectF(x,y,x+width,y+height);
    }
    int At(int count, float x, float y) const {
        if (y<Toolbar || y>=b.height) return None;
        y += b.scroll;
        if (Contains(add,x,y)) return Add;
        if (!Contains(clip,x,y)) return None;
        const int column = static_cast<int>((x-clip.left)/(width+ColumnGap));
        const int row = static_cast<int>((y-CardsTop)/pitch+position);
        const int i = row*Columns+column;
        return i < std::max(Slots,count) && Contains(Card(i),x,y) ? i : None;
    }
};

void WallpaperSettingsPage::Configure(HWND owner, UINT message, const std::string& directory) {
    owner_ = owner;
    imageReady_ = message;
    coverDirectory_ = directory;
}

void WallpaperSettingsPage::Build() {
    const auto& s = playlist_.Get();
    const auto tr = [this](Text text) { return text.For(language_); };
    const auto edit = [this](auto update, bool rebuild = false) {
        return [this,update,rebuild](int value) {
            auto next = playlist_.Get();
            update(next,value);
            if (rebuild) RebuildAfterCommit();
            return playlist_.Save(std::move(next));
        };
    };
    rows_.Group(Rotation,[this] {
        auto next = playlist_.Get();
        const WallpaperPlaylistSettings defaults;
        next.mode = defaults.mode;
        next.intervalSeconds = defaults.intervalSeconds;
        next.random = defaults.random;
        return playlist_.Save(std::move(next));
    });
    rows_.Choice(Change,{tr(Timed),tr(Startup),tr(Manual)},s.mode,
        edit([](auto& next,int value){ next.mode = value; },true));
    if (s.mode == 0) rows_.Interval(Interval,s.intervalSeconds,
        edit([](auto& next,int value){ next.intervalSeconds = value; }));
    if (s.mode == 2) rows_.Action(Next,[this](int) {
        if (!playlist_.PlayNext()) listError_ = NoNext;
        return true;
    });
    rows_.Choice(Order,{tr(Shuffle),tr(InOrder)},s.random ? 0 : 1,
        edit([](auto& next,int value){ next.random = value == 0; }));
    rows_.Group(Transition,[this] {
        auto next = playlist_.Get();
        const WallpaperPlaylistSettings defaults;
        next.fade = defaults.fade;
        next.durationMs = defaults.durationMs;
        return playlist_.Save(std::move(next));
    });
    rows_.Choice(Effect,{tr(Fade),tr(Direct)},s.fade ? 0 : 1,
        edit([](auto& next,int value){ next.fade = value == 0; },true));
    if (s.fade) rows_.Slider(Duration,labels::Empty,labels::Empty,0,3000,100,s.durationMs,
        edit([](auto& next,int value){ next.durationMs = value; }),
        [](int value){ return std::to_wstring(value)+L" ms"; });
    const auto weather = controller_.WeatherEffect();
    rows_.Group(WeatherTitle, [this] {
        return controller_.SetWeatherEffect(lume::wallpaper::WeatherEffectSettings{});
    });
    const auto updateWeather = [this](auto mutate, bool rebuild) {
        return [this, mutate, rebuild](int value) {
            auto next = controller_.WeatherEffect();
            mutate(next, value);
            if (!controller_.SetWeatherEffect(next)) return false;
            if (rebuild) RebuildAfterCommit();
            return true;
        };
    };
    const int weatherIndex = weather.mode == lume::wallpaper::WeatherEffectMode::Snow ? 1 :
                             weather.mode == lume::wallpaper::WeatherEffectMode::Rain ? 2 : 0;
    rows_.Choice(WeatherEffect, {tr(WeatherOff), tr(WeatherSnow), tr(WeatherRain)}, weatherIndex,
        updateWeather([](lume::wallpaper::WeatherEffectSettings& next, int value) {
            next.mode = value == 1 ? lume::wallpaper::WeatherEffectMode::Snow :
                        value == 2 ? lume::wallpaper::WeatherEffectMode::Rain :
                        lume::wallpaper::WeatherEffectMode::Off;
        }, true));
    if (weather.mode != lume::wallpaper::WeatherEffectMode::Off) {
        rows_.Slider(WeatherIntensity, labels::Empty, labels::Empty, 40, 160, 5,
            static_cast<int>(std::lround(weather.intensity * 100.0f)),
            updateWeather([](lume::wallpaper::WeatherEffectSettings& next, int value) {
                next.intensity = static_cast<float>(value) / 100.0f;
            }, false),
            [](int value) { return std::to_wstring(value) + L"%"; });
        rows_.Slider(WeatherSpeed, labels::Empty, labels::Empty, 50, 180, 5,
            static_cast<int>(std::lround(weather.speed * 100.0f)),
            updateWeather([](lume::wallpaper::WeatherEffectSettings& next, int value) {
                next.speed = static_cast<float>(value) / 100.0f;
            }, false),
            [](int value) { return std::to_wstring(value) + L"%"; });
        rows_.Slider(WeatherWind, labels::Empty, labels::Empty, -100, 100, 10,
            static_cast<int>(std::lround(weather.wind * 100.0f)),
            updateWeather([](lume::wallpaper::WeatherEffectSettings& next, int value) {
                next.wind = static_cast<float>(value) / 100.0f;
            }, false),
            [](int value) { return std::to_wstring(value) + L"%"; });
    }
    DataChanged();
}

void WallpaperSettingsPage::DataChanged() {
    if (position_.Target() > LastRow(Count())) position_.Snap(LastRow(Count()));
    if (focus_ >= Count()) focus_ = Count()-1;
    if (hover_ >= std::max(Slots,Count())) hover_ = None;
    if (held_ >= 0 && (held_ >= Count() || playlist_.Get().ids[held_] != heldId_)) Cancel(owner_);
}

void WallpaperSettingsPage::ReleaseGraphics() {
    gallery_ = nullptr;
    coverViewport_ = 0.f;
    images_.Clear();
    hover_ = focus_ = None;
    pointerX_ = pointerY_ = -1.f;
    position_.Snap(0);
}

float WallpaperSettingsPage::Bottom(PageBounds b) const {
    return Layout(b,0,false).bottom + 16.f + (rows_.Bottom()-rows_.FirstHeading());
}

void WallpaperSettingsPage::Paint(SettingsCanvas& c, PageBounds b, bool focused) {
    const Layout box(b,position_.Value(MotionValue::Clock::now()),language_=="en");
    if (!Dragging()) hover_ = box.At(Count(),pointerX_,pointerY_);
    rows_.SetFirstHeading(box.bottom+16.f);
    PaintList(c,box,focused);
    rows_.Paint(c,b,language_,focused && focus_==None);
}

void WallpaperSettingsPage::PaintList(SettingsCanvas& c, const Layout& box, bool focused) {
    const auto b = box.b;
    if (box.bottom <= b.scroll+Toolbar) {
        images_.Clear();
        return;
    }
    const Palette p;
    for (float x : {b.left+4,b.left+11}) for (float y : {Top+5,Top+12})
        c.DrawRoundRect(x,y,x+4.5f,y+4.5f,1.f,p.secondary,1.15f);
    const float split = b.left+(language_=="en" ? 148.f : 105.f);
    c.Text(ListTitle.For(language_),c.semibold.Get(),b.left+24,Top,split,Top+22,p.text);
    const auto alignment = c.noteCentered->GetTextAlignment();
    c.noteCentered->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    c.Text(ListHint.For(language_),c.noteCentered.Get(),split,Top,b.right-3,Top+22,p.secondary);
    c.FillRoundRect(b.left,Panel,b.right,box.bottom,12,p.card);
    const auto a = box.add;
    if (hover_==Add) c.FillRoundRect(a.left,a.top,a.right,a.bottom,7,ColorF(0x3478F6,.08f));
    if (focused && focus_==Add) c.DrawRoundRect(a.left,a.top,a.right,a.bottom,7,p.selected,1.5f);
    const float cy = Panel+15.5f;
    Plus(c,a.right-(language_=="en" ? 99.f : 60.f),cy,5,p.selected);
    c.Text(AddLabel.For(language_),c.noteCentered.Get(),a.left+15,a.top,a.right-7,a.bottom,p.selected);
    c.noteCentered->SetTextAlignment(alignment);
    c.SetBrush(p.text);
    for (int i=0; i<3; ++i) {
        const float y = cy-5+i*5.f;
        c.target->DrawLine({b.left+12,y},{b.left+(i ? 20.f : 26.f),y},c.brush.Get(),1.4f);
    }
    c.target->DrawLine({b.left+23,cy},{b.left+27,cy+2.5f},c.brush.Get(),1.4f);
    c.target->DrawLine({b.left+27,cy+2.5f},{b.left+23,cy+5},c.brush.Get(),1.4f);
    c.target->DrawLine({b.left+23,cy+5},{b.left+23,cy},c.brush.Get(),1.4f);
    const auto title = std::wstring(ListName.For(language_))+L"  "+std::to_wstring(Count());
    c.Text(title.c_str(),c.body.Get(),b.left+35,Panel,a.left-3,CardsTop,p.secondary);

    if (Count() == 0) images_.Clear();
    else {
        images_.SetCacheDirectory(coverDirectory_);
        images_.BeginFrame(owner_,imageReady_);
    }
    c.target->PushAxisAlignedClip(box.clip,D2D1_ANTIALIAS_MODE_ALIASED);
    const int first = static_cast<int>(box.position)*Columns;
    const int past = std::min(first+Slots+Columns,std::max(Count(),Slots));
    for (int slot=first; slot<past; ++slot) {
        const auto r = box.Card(slot);
        if (r.bottom<=box.clip.top || r.top>=box.clip.bottom || r.bottom<=b.scroll+Toolbar || r.top>=b.scroll+b.height)
            continue;
        int item = slot;
        if (moving_) {
            const int gap = target_ < 0 ? held_ : target_;
            if (slot == gap) {
                c.FillRoundRect(r.left,r.top,r.right,r.bottom,9,ColorF(0x3478F6,.12f));
                continue;
            }
            if (slot>=held_ && slot<gap) ++item;
            else if (slot<=held_ && slot>gap) --item;
        }
        PaintItem(c,item,r,focused && focus_==item,false);
    }
    if (moving_ && held_>=0 && held_<Count()) {
        const auto r = box.Card(held_);
        const float x = std::clamp(r.left+dx_,box.clip.left,box.clip.right-box.width);
        const float y = std::clamp(r.top+dy_,box.clip.top,box.clip.bottom-box.height);
        PaintItem(c,held_,RectF(x,y,x+box.width,y+box.height),false,true);
    }
    c.target->PopAxisAlignedClip();
    if (Count()) images_.EndFrame(0,!controller_.State().downloading.empty());
    const float last = LastRow(Count());
    if (last>0) {
        const float length = box.clip.bottom-box.clip.top;
        const float thumb = std::max(15.f,length*VisibleRows/(last+VisibleRows));
        const float y = box.clip.top+(length-thumb)*box.position/last;
        c.FillRoundRect(b.right-6,y,b.right-3,y+thumb,1.5f,ColorF(0x000000,.22f));
    }
}

void WallpaperSettingsPage::PaintItem(SettingsCanvas& c, int index, D2D1_RECT_F r, bool focused, bool floating) {
    const Palette p;
    const bool hovered = hover_==index && !moving_;
    if (index>=Count()) {
        c.FillRoundRect(r.left,r.top,r.right,r.bottom,9,ColorF(hovered ? 0xE6EFFD : 0xEFEFF1));
        c.DrawRoundRect(r.left+.5f,r.top+.5f,r.right-.5f,r.bottom-.5f,9,hovered ? p.selected : p.divider);
        Plus(c,(r.left+r.right)*.5f,(r.top+r.bottom)*.5f,7,hovered ? p.selected : p.tertiary);
        return;
    }
    const auto& id = playlist_.Get().ids[index];
    const auto& items = controller_.State().items;
    const auto item = std::find_if(items.begin(),items.end(),[&](const auto& it){ return it.id==id; });
    const float scale = owner_ ? GetDpiForWindow(owner_)/96.f : 1.f;
    bool painted = false;
    if (item!=items.end() && !item->thumbnail.empty() && !item->missing) {
        // The card follows each animation frame, but the asynchronous decode must
        // keep the same key all the way to the final size, including the last frame.
        const float width = coverViewport_ > 0.f ? Layout::CardWidth(coverViewport_) : r.right-r.left;
        const int w = static_cast<int>(std::lround(width*scale));
        const int h = static_cast<int>(std::lround(width*scale*9.f/16.f));
        auto image = images_.Get(item->thumbnail,w,h);
        if (!image && gallery_) image = gallery_->Peek(item->thumbnail);
        if (image) painted = PaintCover(c,*image,r);
    }
    if (!painted) {
        c.FillRoundRect(r.left,r.top,r.right,r.bottom,9,ColorF(0xE6EBF0));
        const auto* title = item==items.end() || item->title.empty() ? labels::wall::NoCover.For(language_) : item->title.c_str();
        c.Text(title,c.noteCentered.Get(),r.left+6,r.top+6,r.right-6,r.bottom-6,p.secondary);
    }
    if (focused || floating)
        c.DrawRoundRect(r.left+1,r.top+1,r.right-1,r.bottom-1,8,p.selected,2);
    if (hovered || focused) {
        const float x = r.right-15, y = r.top+15;
        c.FillEllipse(x,y,10,10,ColorF(0x151820,.75f));
        c.SetBrush(p.white);
        c.target->DrawLine({x-3.5f,y-3.5f},{x+3.5f,y+3.5f},c.brush.Get(),1.4f);
        c.target->DrawLine({x-3.5f,y+3.5f},{x+3.5f,y-3.5f},c.brush.Get(),1.4f);
    }
}

bool WallpaperSettingsPage::Hit(PageBounds b, float x, float y) const {
    const Layout box(b,position_.Value(MotionValue::Clock::now()),language_=="en");
    return box.At(Count(),x,y)!=None || SettingsPage::Hit(b,x,y);
}

bool WallpaperSettingsPage::Hover(PageBounds b, float x, float y) {
    if (Dragging()) return false;
    pointerX_=x;
    pointerY_=y;
    const Layout box(b,position_.Value(MotionValue::Clock::now()),language_=="en");
    const int next = box.At(Count(),x,y);
    return std::exchange(hover_,next)!=next;
}

bool WallpaperSettingsPage::Wheel(PageBounds b, float x, float y, float delta) {
    if (Count()<=Slots || Dragging() || y<Toolbar || y>=b.height) return false;
    pointerX_=x;
    pointerY_=y;
    const Layout box(b,0,language_=="en");
    if (!Contains(RectF(b.left,Panel,b.right,box.bottom),x,y+b.scroll)) return false;
    const float last = LastRow(Count());
    const auto next = std::clamp(position_.Target()-delta/WHEEL_DELTA,0.f,last);
    if (position_.Target()==next) return false;
    position_.Retarget(next,MotionValue::Clock::now(),MotionValue::Duration(animate_ ? 145 : 0));
    hover_=None;
    return true;
}

void WallpaperSettingsPage::Remove(int index) {
    if (index<0 || index>=Count()) return;
    auto next = playlist_.Get();
    next.ids.erase(next.ids.begin()+index);
    if (!playlist_.Save(std::move(next))) listError_ = labels::SettingsSaveFailed;
    hover_=None;
    DataChanged();
}

void WallpaperSettingsPage::Move(int from, int to) {
    if (from<0 || to<0 || from>=Count() || to>=Count() || from==to) return;
    auto next = playlist_.Get();
    auto item = std::move(next.ids[from]);
    next.ids.erase(next.ids.begin()+from);
    next.ids.insert(next.ids.begin()+to,std::move(item));
    if (!playlist_.Save(std::move(next))) listError_ = labels::SettingsSaveFailed;
    else if (focus_==from) focus_=to;
}

bool WallpaperSettingsPage::Click(HWND hwnd, PageBounds b, float x, float y) {
    if (Dragging()) return false;
    listError_=labels::Empty;
    const int oldFocus = focus_;
    focus_=None;
    const auto now = MotionValue::Clock::now();
    const Layout box(b,position_.Value(now),language_=="en");
    const int index = box.At(Count(),x,y);
    rows_.SetFirstHeading(box.bottom+16.f);
    if (index==None) return SettingsPage::Click(hwnd,b,x,y);
    CommitInterval();
    rows_.Cancel(hwnd);
    if (index==Add || index>=Count()) {
        if (add_) add_();
        return true;
    }
    const auto r = box.Card(index);
    const float dx=x-(r.right-15.f), dy=y+b.scroll-(r.top+15.f);
    if ((hover_==index || oldFocus==index) && dx*dx+dy*dy<=144.f) {
        Remove(index);
        return true;
    }
    SetCapture(hwnd);
    if (!hwnd || GetCapture()!=hwnd) return false;
    position_.Snap(box.position);
    held_ = target_ = index;
    heldId_ = playlist_.Get().ids[index];
    pressX_=x;
    pressY_=y+b.scroll;
    moving_=false;
    return true;
}

bool WallpaperSettingsPage::Drag(HWND hwnd, PageBounds b, float x, float y, bool finish) {
    if (held_<0) return SettingsPage::Drag(hwnd,b,x,y,finish);
    if (held_>=Count() || playlist_.Get().ids[held_]!=heldId_) {
        Cancel(hwnd);
        return true;
    }
    const Layout box(b,position_.Target(),language_=="en");
    dx_=x-pressX_;
    dy_=y+b.scroll-pressY_;
    if (std::abs(dx_)>=4.f || std::abs(dy_)>=4.f) moving_=true;
    target_=None;
    if (moving_ && y>=Toolbar && y<b.height && Contains(box.clip,x,y+b.scroll)) {
        const int col=std::clamp(static_cast<int>((x-box.clip.left+ColumnGap*.5f)/(box.width+ColumnGap)),0,Columns-1);
        const int row=static_cast<int>((y+b.scroll-CardsTop+RowGap*.5f)/box.pitch+box.position);
        target_=std::min(Count()-1,row*Columns+col);
    }
    if (!finish) return true;
    const int from=held_, to=target_;
    Cancel(hwnd);
    if (to>=0) Move(from,to);
    Hover(b,x,y);
    return true;
}

void WallpaperSettingsPage::Cancel(HWND hwnd) {
    CommitInterval();
    if (held_>=0) {
        held_=target_=None;
        heldId_.clear();
        moving_=false;
        if (hwnd && GetCapture()==hwnd) ReleaseCapture();
    }
    focus_=hover_=None;
    pointerX_=pointerY_=-1.f;
    SettingsPage::Cancel(hwnd);
}

void WallpaperSettingsPage::KeepVisible(PageBounds b, float& scroll) {
    const Layout box(b,0,language_=="en");
    if (focus_==Add) {
        scroll=0;
        return;
    }
    const float row=static_cast<float>(focus_/Columns);
    position_.Snap(std::clamp(position_.Target(),std::max(0.f,row-1),std::min(row,LastRow(Count()))));
    const float y=CardsTop+(row-position_.Target())*box.pitch;
    const float top=std::max(0.f,y-Toolbar-8.f);
    scroll=std::clamp(scroll,std::clamp(y+box.height+8.f-b.height,0.f,top),top);
}

bool WallpaperSettingsPage::Key(HWND hwnd, PageBounds b, WPARAM key, float& scroll) {
    if (key==VK_ESCAPE) {
        // Escape discards the entire time edit, unlike leaving the page.
        if (!Dragging()) rows_.Cancel(hwnd);
        Cancel(hwnd);
        return true;
    }
    if (Dragging()) return true;
    const Layout box(b,0,language_=="en");
    rows_.SetFirstHeading(box.bottom+16.f);
    hover_=None;
    pointerX_=pointerY_=-1.f;
    listError_=labels::Empty;
    if (key==VK_TAB) {
        const bool reverse=GetKeyState(VK_SHIFT)<0;
        if (focus_==None && rows_.AtTabBoundary(reverse)) {
            rows_.Cancel(hwnd);
            focus_=reverse ? Count()-1 : Add;
        } else if (focus_!=None) {
            if ((!reverse && focus_==Count()-1) || (reverse && focus_==Add)) focus_=None;
            else focus_+=reverse ? -1 : 1;
        }
    }
    if (focus_==None) return SettingsPage::Key(hwnd,b,key,scroll);
    if (key==VK_RETURN || key==VK_SPACE) {
        if (focus_==Add) {
            if (add_) add_();
            return true;
        }
        Remove(focus_);
    } else if (key==VK_DELETE) {
        Remove(focus_);
    } else if (key!=VK_TAB) {
        int next=focus_;
        switch (key) {
        case VK_LEFT: --next; break;
        case VK_RIGHT: ++next; break;
        case VK_DOWN: next=focus_==Add ? 0 : next+Columns; break;
        case VK_UP: next-=Columns; break;
        case VK_HOME: next=0; break;
        case VK_END: next=Count()-1; break;
        default: return false;
        }
        next=std::clamp(next,Add,Count()-1);
        if (GetKeyState(VK_CONTROL)<0 && focus_>=0 && next>=0) Move(focus_,next);
        else focus_=next;
    }
    KeepVisible(b,scroll);
    return true;
}
}
