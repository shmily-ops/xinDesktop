#include "apps/settings-shell/widgets/widget_gallery_panel.h"
#include "apps/settings-shell/membership_badge.h"
#include "apps/shell/widget_style_access.h"
#include "apps/settings-shell/widgets/widget_popover_glass.h"
#include "apps/settings-shell/menu_bar/panel_wordmark.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include "platform/windows/material/widget_material_runtime.h"
#include "platform/windows/menu_bar/menu_bar_motion.h"
#include "platform/windows/ui/vblank_ticker.h"
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace lume::remake {
namespace {
using D2D1::ColorF;
using D2D1::RectF;
using labels::Text;
namespace win = platform::windows;
namespace motion = win::menu_bar_motion;
using Microsoft::WRL::ComPtr;
constexpr wchar_t ClassName[] = L"IceWidgetGalleryPanel";
constexpr float Width=280, Height=638, Tip=10, Header=106, Footer=44;
constexpr float Row=244, LensRadius=14;
constexpr UINT Ink=0x262632;
constexpr UINT_PTR MaterialStart=2, Feedback=3;
bool MemberStyle(const WidgetGalleryEntry& entry) {
    return (entry.component==DesktopWidgetComponent::Time&&shell::MemberClockStyle(entry.style))||
           (entry.component==DesktopWidgetComponent::Music&&shell::MemberMusicStyle(entry.style));
}
constexpr Text Title{L"组件",L"元件",L"Widgets"};
constexpr Text Manage{L"管理组件",L"管理元件",L"Manage widgets"};
constexpr Text Failed{L"添加失败或数量已达上限",L"加入失敗或數量已達上限",L"Could not add. Check widget limit."};
constexpr std::array<Text,4> Tabs{{
    {L"全部",L"全部",L"All"},{L"时间",L"時間",L"Time"},
    {L"效率",L"效率",L"Focus"},{L"生活",L"生活",L"Life"}
}};
bool Inside(D2D1_RECT_F r,float x,float y) {
    return x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom;
}
ComPtr<ID2D1LinearGradientBrush> Gradient(SettingsCanvas& c,std::initializer_list<D2D1_GRADIENT_STOP> stops) {
    ComPtr<ID2D1GradientStopCollection> colors;
    ComPtr<ID2D1LinearGradientBrush> brush;
    if(SUCCEEDED(c.target->CreateGradientStopCollection(stops.begin(),static_cast<UINT32>(stops.size()),&colors)))
        c.target->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0,0},{Width,Height}),colors.Get(),&brush);
    return brush;
}
}
struct WidgetGalleryPanel::View {
    enum class Action { None, Tab, Card, Add, Manage };
    struct Hit {
        Action action=Action::None;
        int index=-1;
        bool operator==(const Hit& other)const{return action==other.action&&index==other.index;}
    };
    struct Graphics {
        SettingsCanvas canvas;
        win::LayeredSurface surface;
        win::WidgetMaterialRuntime glass;
        WidgetGalleryPreview preview;
        ComPtr<ID2D1PathGeometry> outline;
        ComPtr<ID2D1TransformedGeometry> wordmark;
        ComPtr<ID2D1BitmapBrush> lettering;
        ComPtr<ID2D1Bitmap> outgoing;
        std::vector<D2D1_RECT_F> outgoingPanes;
        ComPtr<ID2D1LinearGradientBrush> backdrop;
        std::array<ComPtr<ID2D1GeometryGroup>,2> masks;
        std::map<int,ComPtr<ID2D1Bitmap>> previews;
    };
    WidgetGalleryPanel& owner;
    std::unique_ptr<Graphics> graphics;
    win::VBlankTicker ticker;
    HWND hwnd=nullptr,bar=nullptr;
    platform::windows::ForegroundLease foreground;
    POINT origin{};
    UINT dpi=96;
    float height=Height,tipX=Width/2,scale=1,offset=0,mouseX=-1,mouseY=-1;
    std::string language;
    bool animate=false,closing=false,tracking=false,allowFrost=false,frosted=false;
    MotionValue reveal{0.f},scroll{0.f},indicator{0.f},slide{1.f};
    float pageX=0,pageStart=0;
    int tab=0,focused=-1,added=-1,failed=-1;
    Hit pressed{},hover{};
    std::vector<int> entries;
    explicit View(WidgetGalleryPanel& panel):owner(panel){Filter(0);}
    const wchar_t* Tr(Text text)const{return text.For(language);}
    int Px(float value)const{return static_cast<int>(std::lround(value*dpi/96.f));}
    float Dip(int value)const{return value*96.f/dpi;}
    float FeedBottom()const{return height-Footer;}
    float FeedHeight()const{return Row*static_cast<float>(entries.size());}
    float MaxScroll()const{return std::max(0.f,Header+FeedHeight()-FeedBottom());}
    D2D1_RECT_F Card(int index)const {
        const float y=Header+Row*index-offset;
        return RectF(14,y+6,266,y+Row-6);
    }
    static D2D1_RECT_F PreviewAt(float top,bool square) {
        const float w=square?168.f:228.f,h=square?w:w*190/400;
        const float y=top+98;
        return RectF((Width-w)/2,y-h/2,(Width+w)/2,y+h/2);
    }
    D2D1_RECT_F Preview(int index)const {
        return PreviewAt(Card(index).top,WidgetGalleryEntries()[entries[index]].Square());
    }
    // Cut the preview out of the foreground wash, including its shadow. The
    // material presenter underneath supplies the complete widget surface.
    bool PrepareMasks() {
        ComPtr<ID2D1Factory> factory;
        graphics->canvas.target->GetFactory(&factory);
        ComPtr<ID2D1RectangleGeometry> row;
        if(FAILED(factory->CreateRectangleGeometry(RectF(0,-6,Width,Row-6),&row)))return false;
        for(int square=0;square<2;++square) {
            ComPtr<ID2D1RoundedRectangleGeometry> pane;
            const auto bounds=D2D1::RoundedRect(PreviewAt(0,square!=0),LensRadius,LensRadius);
            if(FAILED(factory->CreateRoundedRectangleGeometry(bounds,&pane)))return false;
            ID2D1Geometry* parts[]={row.Get(),pane.Get()};
            if(FAILED(factory->CreateGeometryGroup(D2D1_FILL_MODE_ALTERNATE,parts,2,&graphics->masks[square])))return false;
        }
        return true;
    }
    static D2D1_POINT_2F AddCenter(D2D1_RECT_F preview) {
        return {preview.left+14,preview.top+14};
    }
    void Invalidate()const{if(hwnd&&graphics)InvalidateRect(hwnd,nullptr,FALSE);}
    void Move(MotionValue& value,float target,int ms) {
        value.Retarget(target,MotionValue::Clock::now(),MotionValue::Duration(animate?ms:0));
        Invalidate();
    }
    void Filter(int next) {
        tab=next;entries.clear();
        const auto& all=WidgetGalleryEntries();
        for(std::size_t i=0;i<all.size();++i) {
            if(tab&&all[i].category!=tab)continue;
            entries.push_back(static_cast<int>(i));
        }
        focused=-1;hover=pressed={};scroll.Snap(0);offset=0;
        if(graphics)graphics->previews.clear();
    }
    void SwitchTab(int next) {
        if(next==tab)return;
        const auto now=MotionValue::Clock::now();
        offset=scroll.Value(now);pageX=pageStart*(1-slide.Value(now));
        auto panes=VisiblePanes();
        auto outgoing=animate?CaptureCards():nullptr;
        const float direction=next>tab?1.f:-1.f;
        Filter(next);
        Move(indicator,static_cast<float>(next),220);
        graphics->outgoing=std::move(outgoing);
        graphics->outgoingPanes=graphics->outgoing?std::move(panes):std::vector<D2D1_RECT_F>{};
        pageStart=pageX=graphics->outgoing?direction*Width:0;
        slide.Snap(graphics->outgoing?0.f:1.f);
        Move(slide,1,270);
    }
    std::vector<D2D1_RECT_F> VisiblePanes() const {
        std::vector<D2D1_RECT_F> panes;
        const auto add=[&](D2D1_RECT_F r,float x) {
            if(panes.size()==8)return;
            r.left+=x;r.right+=x;
            if(r.top>=Header+5&&r.bottom<=FeedBottom()-5&&r.right>0&&r.left<Width)panes.push_back(r);
        };
        if(graphics&&graphics->outgoing)
            for(const auto& r:graphics->outgoingPanes)add(r,pageX-pageStart);
        for(int i=0;i<static_cast<int>(entries.size());++i)add(Preview(i),pageX);
        return panes;
    }
    ComPtr<ID2D1Bitmap> CaptureCards() {
        auto& c=graphics->canvas;
        ComPtr<ID2D1BitmapRenderTarget> layer;
        if(FAILED(c.target->CreateCompatibleRenderTarget(D2D1::SizeF(Width,FeedBottom()-Header),&layer)))return {};
        auto target=std::move(c.target);
        c.target=layer;
        layer->BeginDraw();layer->Clear(ColorF(0u,0.f));
        layer->SetTransform(D2D1::Matrix3x2F::Translation(0,-Header));
        PaintCards();
        c.target=std::move(target);
        ComPtr<ID2D1Bitmap> bitmap;
        if(FAILED(layer->EndDraw())||FAILED(layer->GetBitmap(&bitmap)))return {};
        return bitmap;
    }
    void Dismiss() {
        if(!hwnd||closing)return;
        if(GetForegroundWindow()==hwnd)foreground.Release();else foreground.Reset();
        closing=true;
        if(animate)Move(reveal,0,motion::CloseMs);
        else DestroyWindow(hwnd);
    }
    bool Open(HWND parent,RECT anchor,const std::string& locale,bool animations) {
        bar=parent;language=locale;
        BOOL enabled=TRUE;
        SystemParametersInfoW(SPI_GETMENUANIMATION,0,&enabled,0);
        animate=animations&&enabled;
        MONITORINFO monitor{sizeof(monitor)};
        if(!GetMonitorInfoW(MonitorFromRect(&anchor,MONITOR_DEFAULTTONEAREST),&monitor))return false;
        const auto work=monitor.rcWork;
        const int top=std::max(work.top,anchor.bottom),available=work.bottom-top-8;
        if(available<120||work.right-work.left<160)return false;
        dpi=std::min({GetDpiForWindow(bar),static_cast<UINT>((work.right-work.left-16)*96/Width),
            static_cast<UINT>(available*96/320)});
        if(!dpi)return false;
        const int w=Px(Width),h=std::min(Px(Height),available);
        const LONG mid=anchor.left+(anchor.right-anchor.left)/2;
        origin={std::clamp(mid-w/2,work.left+8,work.right-w-8),top};
        height=Dip(h);tipX=std::clamp(Dip(mid-origin.x),32.f,Width-32.f);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=Procedure;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpszClassName=ClassName;
        if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        if(!CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,ClassName,Tr(Title),WS_POPUP,
            origin.x,origin.y,w,h,bar,nullptr,wc.hInstance,this))return false;
        graphics=std::make_unique<Graphics>();
        auto& g=*graphics;
        if(!g.canvas.InitializePopup(language,owner.host_)||!g.surface.EnsureSize(w,h)||
            FAILED(g.canvas.EnsureRenderTarget(hwnd,dpi,g.surface.Dc())))return false;
        D2D1_POINT_2F pointer{};
        g.outline=PopoverGlass::Outline(g.canvas,RectF(0,Tip,Width,height),true,tipX,true,pointer);
        if(!g.outline)return false;
        g.backdrop=Gradient(g.canvas,{{0,ColorF(0xd6cfe9)},{.45f,ColorF(0xf3e6df)},{1,ColorF(0xb6c7d5)}});
        HIGHCONTRASTW contrast{sizeof(contrast)};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0);
        g.wordmark=panel_art::Wordmark(g.canvas,"widgets");
        if(owner.titleCover_&&!(contrast.dwFlags&HCF_HIGHCONTRASTON)) {
            if(const auto cover=owner.titleCover_())
                g.lettering=panel_art::CoverBrush(g.canvas,*cover,RectF(15,22,203,62));
        }
        BOOL compositor=FALSE;
        allowFrost=GetDpiForWindow(hwnd)==dpi&&!(contrast.dwFlags&HCF_HIGHCONTRASTON)&&
            !GetSystemMetrics(SM_REMOTESESSION)&&win::WindowsTheme().transparency&&
            SUCCEEDED(DwmIsCompositionEnabled(&compositor))&&compositor&&PrepareMasks();
        Move(reveal,1,motion::OpenMs);
        if(!Render()||!hwnd)return false;
        foreground.RecordForeground(hwnd);
        ShowWindow(hwnd,SW_SHOW);
        foreground.Activate();
        return true;
    }
    void Release() {
        ticker.Stop();
        if(hwnd){KillTimer(hwnd,MaterialStart);KillTimer(hwnd,Feedback);}
        graphics.reset();
    }
    void DisableFrost() {
        allowFrost=frosted=false;
        KillTimer(hwnd,MaterialStart);
        graphics->glass.Detach();
    }
    void CheckFrost(bool expired) {
        if(!allowFrost||!graphics)return;
        const auto status=graphics->glass.Status();
        const bool ready=status.frameReady&&status.frames;
        if(status.failed||(expired&&!ready)){DisableFrost();Invalidate();}
        else if(ready&&!frosted){KillTimer(hwnd,MaterialStart);frosted=true;Invalidate();}
    }
    void UpdateFrost(float opacity) {
        if(!allowFrost)return;
        auto& glass=graphics->glass;
        IceMaterialParameters p{};
        p.size=sizeof(p);p.owner=hwnd;p.frosted=p.lightForeground=1;
        p.opticalProfile=7;p.popoverTip=tipX/Width;p.studioScope=win::glass_scope::Global;
        p.cornerRadius=19*scale;p.opacityEnabled=p.lensOverride=1;p.opacity=opacity;
        p.lensX=tipX*(1-scale);p.lensWidth=Width*scale;p.lensHeight=height*scale;
        p.contactX=-.62f;p.contactY=-.85f;p.reducedMotion=!animate;
        // These overlay lenses share the popover's scene and render thread.
        // They are not clipped by D2D, so keep partial cards out of the fixed controls.
        for(const auto& r:VisiblePanes()) {
            if(p.panelCount==std::size(p.panels))break;
            p.panels[p.panelCount++]={r.left*scale,r.top*scale,(r.right-r.left)*scale,
                (r.bottom-r.top)*scale,LensRadius*scale};
        }
        if(glass.State()==win::WidgetMaterialState::Detached) {
            if(!glass.Attach(p)||!SetTimer(hwnd,MaterialStart,1200,nullptr))DisableFrost();
        }else if(!glass.Update(p))DisableFrost();
    }
    Hit At(float x,float y)const {
        if(closing||x<0||x>=Width||y<Tip||y>=height)return {};
        if(y>=67&&y<103)return {Action::Tab,static_cast<int>(x/(Width/4))};
        if(y>=FeedBottom())return {Action::Manage,0};
        if(y<Header)return {};
        x-=pageX;
        if(x<0||x>=Width)return {};
        const int i=static_cast<int>((y-Header+offset)/Row);
        if(i<0||i>=static_cast<int>(entries.size())||!Inside(Card(i),x,y))return {};
        const auto center=AddCenter(Preview(i));
        return {std::hypot(x-center.x,y-center.y)<=16?Action::Add:Action::Card,i};
    }
    void ScrollTo(float y){focused=-1;Move(scroll,std::clamp(y,0.f,MaxScroll()),135);}
    void Activate(Hit hit) {
        if(hit.action==Action::Tab){SwitchTab(hit.index);return;}
        if(hit.action==Action::Manage) {
            Dismiss();
            if(owner.catalog_)owner.catalog_();
            return;
        }
        if(hit.action!=Action::Add||hit.index<0||hit.index>=static_cast<int>(entries.size()))return;
        const int id=entries[hit.index];
        const auto& entry=WidgetGalleryEntries()[id];
        if(!owner.member_&&MemberStyle(entry)){
            const auto request=owner.requestMembership_;
            Dismiss();
            if(request)request();
            return;
        }
        const bool ok=owner.add_&&owner.add_(entry);
        added=ok?id:-1;failed=ok?-1:id;
        if(hwnd)SetTimer(hwnd,Feedback,ok?900:2800,nullptr);
        Invalidate();
    }
    void Key(WPARAM key) {
        if(key==VK_ESCAPE){Dismiss();return;}
        if(key==VK_LEFT||key==VK_RIGHT){SwitchTab((tab+(key==VK_LEFT?3:1))%4);return;}
        if(entries.empty())return;
        if(key==VK_PRIOR||key==VK_NEXT){ScrollTo(scroll.Target()+(key==VK_NEXT?1:-1)*(FeedBottom()-Header));return;}
        if(key==VK_HOME||key==VK_END)focused=key==VK_HOME?0:static_cast<int>(entries.size())-1;
        else if(key==VK_TAB||key==VK_DOWN||key==VK_UP)
            focused=std::clamp(focused+((key==VK_UP||(key==VK_TAB&&GetKeyState(VK_SHIFT)<0))?-1:1),0,static_cast<int>(entries.size())-1);
        else if(key==VK_RETURN||key==VK_SPACE){Activate({Action::Add,focused});return;}
        else return;
        const float top=focused*Row,viewport=FeedBottom()-Header;
        const float target=std::min(top,std::max(scroll.Target(),top+Row-viewport));
        Move(scroll,std::clamp(target,0.f,MaxScroll()),135);
    }
    void PaintCards() {
        auto& c=graphics->canvas;
        D2D1_MATRIX_3X2_F transform;
        c.target->GetTransform(&transform);
        c.target->PushAxisAlignedClip(RectF(0,Header,Width,FeedBottom()),D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if(graphics->outgoing)
            c.target->DrawBitmap(graphics->outgoing.Get(),
                RectF(pageX-pageStart,Header,Width+pageX-pageStart,FeedBottom()),1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        c.target->SetTransform(D2D1::Matrix3x2F::Translation(pageX,0)*transform);
        PaintPage();
        c.target->SetTransform(transform);
        c.target->PopAxisAlignedClip();
    }
    void PaintPage() {
        auto& g=*graphics;auto& c=g.canvas;
        std::set<int> visible;
        const float opacity=1.f;
        for(int i=0;i<static_cast<int>(entries.size());++i) {
            const auto r=Card(i);
            if(r.bottom+6<=Header||r.top-6>=FeedBottom())continue;
            const auto preview=Preview(i);
            const int id=entries[i];visible.insert(id);
            const auto& entry=WidgetGalleryEntries()[id];
            const bool hovered=hover==Hit{Action::Card,i}||hover==Hit{Action::Add,i};
            if(frosted) {
                c.target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),g.masks[entry.Square()].Get(),
                    D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,D2D1::Matrix3x2F::Translation(0,r.top)),nullptr);
                c.FillRect(0,r.top-7,Width,r.bottom+7,ColorF(0xf8f6ff,.58f));
            }
            c.FillRoundRect(r.left,r.top,r.right,r.bottom,19,ColorF(0xffffff,(hovered?.53f:.44f)*opacity));
            for(int n=1;n<=9;++n) {
                const float pad=n*1.f;
                c.FillRoundRect(preview.left-pad,preview.top+4-pad,preview.right+pad,preview.bottom+4+pad,
                    LensRadius+pad,ColorF(0x040815,(.037f-.0038f*n)*opacity));
            }
            if(frosted)c.target->PopLayer();
            else c.FillRoundRect(preview.left,preview.top,preview.right,preview.bottom,LensRadius,ColorF(Ink,.55f*opacity));
            auto found=g.previews.find(id);
            if(found==g.previews.end()) {
                win::WidgetBitmap image;
                ComPtr<ID2D1Bitmap> bitmap;
                // Previews are scaled to a maximum of 2x and retained only while visible.
                if(g.preview.Render(entry,std::min(dpi,192u),image)&&image.width&&image.height)
                    c.target->CreateBitmap(D2D1::SizeU(image.width,image.height),image.pixels.data(),image.width*4,
                        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED)),&bitmap);
                found=g.previews.emplace(id,std::move(bitmap)).first;
            }
            if(found->second) {
                c.target->DrawBitmap(found->second.Get(),preview,opacity,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            }else c.Text(Tr(Title),c.centered.Get(),12,preview.top,268,preview.bottom,ColorF(0xffffff));
            const std::wstring caption=std::wstring(WidgetTitle(entry.component).For(language))+L" · "+entry.name.For(language);
            const bool premium=MemberStyle(entry);
            // Leave the upper-left add button and live preview unobscured.
            if(premium)membership::Badge(c,r.right-10-membership::BadgeWidth,r.bottom-38);
            c.Text(failed==id?Tr(Failed):caption.c_str(),c.note.Get(),r.left+16,r.bottom-36,
                r.right-10-(premium?membership::BadgeWidth+5:0),r.bottom-9,
                ColorF(failed==id?0x982325:Ink,opacity));
            if(hovered||focused==i) {
                const auto [x,y]=AddCenter(preview);
                const float radius=hover.action==Action::Add&&hover.index==i?12.f:10.f;
                c.FillEllipse(x,y+1,radius+1,radius+1,ColorF(0x000000,.17f*opacity));
                c.FillEllipse(x,y,radius,radius,ColorF(0x13bf70,opacity));
                c.SetBrush(ColorF(0xffffff,opacity));
                if(added==id) {
                    c.target->DrawLine({x-5,y},{x-1,y+4},c.brush.Get(),2);
                    c.target->DrawLine({x-1,y+4},{x+5,y-4},c.brush.Get(),2);
                }else {
                    c.target->DrawLine({x-5,y},{x+5,y},c.brush.Get(),2);
                    c.target->DrawLine({x,y-5},{x,y+5},c.brush.Get(),2);
                }
            }
        }
        for(auto it=g.previews.begin();it!=g.previews.end();) {
            if(!visible.count(it->first))it=g.previews.erase(it);else ++it;
        }
        if(MaxScroll()>0) {
            const float track=FeedBottom()-Header-12,thumb=std::max(24.f,track*(FeedBottom()-Header)/FeedHeight());
            const float y=Header+6+(track-thumb)*offset/MaxScroll();
            c.FillRoundRect(275,y,278,y+thumb,1.5f,ColorF(Ink,.3f));
        }
    }
    bool Render() {
        if(!graphics||!hwnd)return false;
        const auto now=MotionValue::Clock::now();
        const float amount=reveal.Value(now);
        if(closing&&amount<=0){DestroyWindow(hwnd);return true;}
        const auto frame=motion::Sample(amount);
        scale=frame.scale;offset=scroll.Value(now);
        pageX=pageStart*(1-slide.Value(now));
        if(!slide.Active(now)) {
            graphics->outgoing.Reset();graphics->outgoingPanes.clear();pageX=pageStart=0;
        }
        hover=At(tipX+(mouseX-tipX)/scale,mouseY/scale);
        UpdateFrost(frame.opacity);
        auto& g=*graphics;auto& c=g.canvas;
        c.target->BeginDraw();c.target->Clear(ColorF(0u,0.f));
        c.target->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale,D2D1::Point2F(tipX,0)));
        c.target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),g.outline.Get()),nullptr);
        if(frosted) {
            // Match the desktop widget's alpha-only input surface.
            c.FillRect(0,0,Width,height,ColorF(0xffffff,1.f/255));
            c.FillRect(0,0,Width,Header,ColorF(0xf8f6ff,.58f));
            c.FillRect(0,FeedBottom(),Width,height,ColorF(0xf8f6ff,.58f));
        }else if(g.backdrop) {
            g.backdrop->SetEndPoint({Width,height});
            c.target->FillRectangle(RectF(0,0,Width,height),g.backdrop.Get());
        }else c.FillRect(0,0,Width,height,ColorF(0xf8f6ff));
        if(!g.wordmark)c.Text(L"widgets",c.hero.Get(),16,18,264,65,ColorF(Ink));
        else panel_art::Paint(c,g.wordmark.Get(),g.lettering.Get(),true);
        for(int i=0;i<4;++i)c.Text(Tr(Tabs[i]),c.centered.Get(),i*70.f,67,(i+1)*70.f,99,ColorF(Ink,i==tab?1.f:.7f));
        const float cursor=(indicator.Value(now)+.5f)*70;
        c.FillRoundRect(cursor-11,97,cursor+11,99.5f,1.25f,ColorF(Ink));
        PaintCards();
        c.Text(Tr(Manage),c.centered.Get(),12,FeedBottom(),268,height,ColorF(Ink,.9f));
        c.target->PopLayer();
        c.SetBrush(ColorF(0xffffff,.12f));c.target->DrawGeometry(g.outline.Get(),c.brush.Get(),1);
        c.target->SetTransform(D2D1::Matrix3x2F::Identity());
        if(FAILED(c.target->EndDraw())||!g.surface.PresentFrame(hwnd,&origin,static_cast<BYTE>(std::lround(255*frame.opacity))))return false;
        if(reveal.Active(now)||scroll.Active(now)||indicator.Active(now)||slide.Active(now))
            ticker.Run(hwnd,[this]{Invalidate();});
        else ticker.Pause();
        return true;
    }
    static LRESULT CALLBACK Procedure(HWND window,UINT msg,WPARAM w,LPARAM l) {
        auto* self=reinterpret_cast<View*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->hwnd=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(!self)return DefWindowProcW(window,msg,w,l);
        if(msg==WM_NCDESTROY){SetWindowLongPtrW(window,GWLP_USERDATA,0);self->Release();self->hwnd=nullptr;}
        if(!self->graphics)return DefWindowProcW(window,msg,w,l);
        const auto pointer=[&] {
            self->mouseX=self->Dip(GET_X_LPARAM(l));self->mouseY=self->Dip(GET_Y_LPARAM(l));
            return self->At(self->tipX+(self->mouseX-self->tipX)/self->scale,self->mouseY/self->scale);
        };
        switch(msg) {
        case WM_ERASEBKGND:return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};BeginPaint(window,&paint);EndPaint(window,&paint);
            if(!self->Render()&&self->hwnd){self->foreground.Release();DestroyWindow(window);}
            return 0;
        }
        case WM_PRINTCLIENT:
            if(w)BitBlt(reinterpret_cast<HDC>(w),0,0,self->graphics->surface.Width(),self->graphics->surface.Height(),
                self->graphics->surface.Dc(),0,0,SRCCOPY);
            return 0;
        case WM_TIMER:
            if(w==MaterialStart)self->CheckFrost(true);
            else if(w==Feedback){KillTimer(window,Feedback);self->added=self->failed=-1;self->Invalidate();}
            return 0;
        case IceMaterialStatusChangedMessage:self->CheckFrost(false);return 0;
        case WM_ACTIVATE:if(LOWORD(w)==WA_INACTIVE)self->Dismiss();return 0;
        case WM_DPICHANGED:case WM_DISPLAYCHANGE:case WM_SETTINGCHANGE:case WM_CLOSE:case WM_CANCELMODE:
            self->foreground.Release();
            DestroyWindow(window);return 0;
        case WM_KEYDOWN:if(!self->closing&&(!(l&(1L<<30))||(w>=VK_PRIOR&&w<=VK_DOWN)))self->Key(w);return 0;
        case WM_MOUSEWHEEL:if(!self->closing)self->ScrollTo(self->scroll.Target()-GET_WHEEL_DELTA_WPARAM(w)*96.f/WHEEL_DELTA);return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,window,0};
            if(!self->tracking)self->tracking=TrackMouseEvent(&event)!=FALSE;
            const auto hit=pointer();
            if(!(self->hover==hit))self->Invalidate();
            if(self->focused>=0){self->focused=-1;self->Invalidate();}
            SetCursor(LoadCursorW(nullptr,hit.action==Action::None||hit.action==Action::Card?IDC_ARROW:IDC_HAND));
            return 0;
        }
        case WM_MOUSELEAVE:self->tracking=false;self->mouseX=self->mouseY=-1;self->pressed={};self->Invalidate();return 0;
        case WM_LBUTTONDOWN:self->pressed=pointer();return 0;
        case WM_LBUTTONUP: {
            const auto hit=pointer(),pressed=std::exchange(self->pressed,Hit{});
            if(hit==pressed)self->Activate(hit);
            return 0;
        }
        }
        return DefWindowProcW(window,msg,w,l);
    }
};
WidgetGalleryPanel::WidgetGalleryPanel()=default;
WidgetGalleryPanel::~WidgetGalleryPanel(){Close();}
void WidgetGalleryPanel::SetMembership(bool member,std::function<void()> requestMembership) {
    member_=member;
    requestMembership_=std::move(requestMembership);
}
HWND WidgetGalleryPanel::Handle()const{return view_?view_->hwnd:nullptr;}
void WidgetGalleryPanel::Configure(const SettingsCanvas* host,std::function<bool(const WidgetGalleryEntry&)> add,
    std::function<void()> catalog,std::function<std::shared_ptr<const platform::windows::wallpaper::StaticImage>()> titleCover) {
    host_=host;add_=std::move(add);catalog_=std::move(catalog);
    titleCover_=std::move(titleCover);
}
void WidgetGalleryPanel::Toggle(HWND bar,RECT anchor,const std::string& language,bool animations) {
    if(Handle()&&view_->bar==bar) {
        if(view_->closing){
            view_->closing=false;
            view_->Move(view_->reveal,1,motion::OpenMs);
            view_->foreground.RecordForeground(Handle());
            view_->foreground.Activate();
        }
        else view_->Dismiss();
        return;
    }
    Close();view_=std::make_unique<View>(*this);
    if(!view_->Open(bar,anchor,language,animations))Close();
}
void WidgetGalleryPanel::Close(){
    if(view_)view_->foreground.Release();
    if(Handle())DestroyWindow(Handle());
    view_.reset();
}
}
