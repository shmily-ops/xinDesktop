#include "platform/windows/dynamic_island/island_window_impl.h"

namespace lume::platform::windows {
std::vector<IslandMonitor> ConnectedIslandMonitors() { return ConnectedDisplayMonitors(); }
IslandWindow::IslandWindow(HINSTANCE i, Act act, std::function<bool()> allow, EditWidget edit, Seek seek)
    : impl_(std::make_unique<Impl>(i, std::move(act), std::move(allow), std::move(edit), std::move(seek))) {}
IslandWindow::~IslandWindow() = default;
void IslandWindow::SetToolsData(std::shared_ptr<IslandToolsData> value){
    if(!value)return;
    impl_->tools=std::move(value);impl_->clipboardOffset=impl_->fileOffset=0;
    impl_->RefreshTools();
    if(impl_->hwnd&&!impl_->animating)impl_->Place();
}
void IslandWindow::RefreshTools(){impl_->RefreshTools();}
std::optional<performance::Snapshot> IslandWindow::PerformanceReading() const { return impl_->performanceSample; }
bool IslandWindow::Start(const widget::Preferences& p, const IslandDisplay& d) { return impl_->Start(p, d); }
void IslandWindow::SetMonitor(const IslandMonitor& monitor) {
    if(impl_->targetMonitor&&*impl_->targetMonitor==monitor)return;
    impl_->CancelMediaPress();
    impl_->targetMonitor=monitor;
    impl_->InvalidateDisplayTiming();
    if(!impl_->hwnd)return;
    impl_->DetachGlass();
    impl_->StopClock();
    RECT current{};GetWindowRect(impl_->hwnd,&current);
    SetWindowPos(impl_->hwnd,nullptr,monitor.work.left+(monitor.work.right-monitor.work.left-(current.right-current.left))/2,
        monitor.work.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    impl_->dpi=GetDpiForWindow(impl_->hwnd);if(!impl_->dpi)impl_->dpi=96;
    impl_->SyncFileIcons();
    impl_->CheckForeground();impl_->Activity();impl_->Place();impl_->Animate();
}
void IslandWindow::Stop() { impl_->Stop(); }
bool IslandWindow::SetDisplay(const IslandDisplay& d) {
    if (!impl_->hwnd) { impl_->display = d; return true; }
    const auto previous = impl_->display;
    if(previous.material==IslandMaterial::Acrylic&&d.material!=IslandMaterial::Acrylic)ForgetAcrylicWindow(impl_->hwnd);
    impl_->StopClockFlip();
    const bool startAutoHide = d.autoHide && !previous.autoHide;
    if (!impl_->Start(impl_->prefs, d)) {
        // A layering change destroys the window before creating the new one:
        // bring the previous window back so the island does not vanish.
        if (!impl_->hwnd) impl_->Start(impl_->prefs, previous);
        else impl_->display = previous;
        return false;
    }
    if (startAutoHide || d.shape!=previous.shape || d.size!=previous.size || d.material!=previous.material ||
        d.topOffsetDip!=previous.topOffsetDip || d.scalePercent!=previous.scalePercent ||
        d.lightOutline!=previous.lightOutline || d.expandedSize!=previous.expandedSize)
        impl_->Activity();  // Show changed appearance briefly before tucking again.
    if(d.hoverExpand!=previous.hoverExpand||d.hoverDelayMs!=previous.hoverDelayMs){
        impl_->SyncHoverExpansion();
        if(!d.hoverExpand&&impl_->hoverExpanded){
            impl_->hoverExpanded=false;
            if(impl_->expanded&&!impl_->hovered)SetTimer(impl_->hwnd,CollapseTimer,3500,nullptr);
        }
    }
    return true;
}
void IslandWindow::SetAutoPopupEnabled(bool enabled) {
    if (impl_->display.autoPopupEnabled == enabled) return;
    impl_->display.autoPopupEnabled = enabled;
    impl_->ReconcileAutoPopup();
    if (!enabled) impl_->Animate();
}
void IslandWindow::Update(IslandPresentation view) {
    const bool had = impl_->HasMedia();
    const bool compact = impl_->CompactPlaybackShown();
    const bool languageChanged=impl_->view.english!=view.english;
    const bool focusChanged=impl_->view.focusing!=view.focusing || impl_->view.finished!=view.finished ||
        impl_->view.remaining!=view.remaining;
    const auto oldId = impl_->view.media.id;
    const bool oldPlaying = impl_->view.media.playing;
    // Keep a gesture bound to its original track, even if the player switches back before mouse-up.
    if(impl_->PressedMedia()&&(oldId!=view.media.id||impl_->view.media.session!=view.media.session||
       impl_->view.media.app!=view.media.app||(impl_->pressed==Impl::SeekHit&&
       (impl_->view.media.percentage!=view.media.percentage||std::abs(impl_->seekDuration-view.media.duration)>1.))))
        impl_->CancelMediaPress();
    impl_->view = std::move(view);
    if(impl_->PressedMedia()&&!impl_->MediaEnabled(impl_->pressed))impl_->CancelMediaPress();
    impl_->mediaAt = GetTickCount64();
    if (!impl_->hwnd) return;
    impl_->Pulse();
    // A new track or a play/pause change briefly brings a tucked island out.
    if (oldId != impl_->view.media.id || oldPlaying != impl_->view.media.playing) impl_->AutomaticActivity();
    if (had != impl_->HasMedia() || (!impl_->expanded && compact != impl_->CompactPlaybackShown())) { impl_->Animate(); return; }
    if (impl_->animating || !impl_->ContentShown()) return;
    using W=dynamic_island::ExpandedWidget;
    const auto& widgets=impl_->display.expandedWidgets;
    const bool usesMedia=impl_->expanded ? dynamic_island::HasExpandedWidget(widgets,W::Music) :
        impl_->CompactMedia();
    const bool usesFocus=impl_->expanded && dynamic_island::HasExpandedWidget(widgets,W::Focus);
    if (languageChanged || (impl_->WidgetsShown() && (usesMedia || (usesFocus && focusChanged)))) impl_->Place();
}
void IslandWindow::Expand(bool expanded) { impl_->Expand(expanded); }
void IslandWindow::SetTodoSource(IslandTodoSource source) {
    impl_->todos=std::move(source);impl_->todoCacheValid=false;impl_->todoScroll=0;
}
void IslandWindow::SetHistorySource(std::shared_ptr<const std::vector<IslandHistoryEntry>> history,
                                    std::function<bool(std::uint64_t)> openEntry,
                                    std::function<void(std::uint64_t)> deleteEntry) {
    const bool similar = impl_->history == history &&
        static_cast<bool>(impl_->deleteHistoryEntry) == static_cast<bool>(deleteEntry);
    impl_->openHistoryEntry = std::move(openEntry);
    impl_->deleteHistoryEntry = std::move(deleteEntry);
    if (similar) return;
    impl_->history = std::move(history);
    if (impl_->page == IslandPage::History) {
        impl_->historyActions.clear();
        impl_->pressed = -1;
        impl_->hoverHit = -1;
        if (impl_->historyDetail && !impl_->HistoryEntry(impl_->historyDetail)) impl_->SetHistoryDetail(0);
        if (!impl_->history) { impl_->SetPage(IslandPage::Music); return; }
    }
    if (impl_->hwnd && impl_->visible && impl_->expanded && !impl_->animating) impl_->Place();
}
void IslandWindow::SetWeather(dynamic_island::Weather value) {
    const auto& previous=impl_->weather;
    if(previous.available!=value.available||previous.failed!=value.failed||
        previous.temperature!=value.temperature||previous.condition!=value.condition)
        impl_->desktopCards.InvalidateWeather();
    impl_->weather = std::move(value);
    // A running animation consumes the latest data on its next display frame.
    const auto& display=impl_->display;
    const bool usesWeather=impl_->expanded ? ExpandedIslandWeather(display) :
        dynamic_island::WeatherCompactWidget(display.leftWidget) || dynamic_island::WeatherCompactWidget(display.rightWidget);
    if (usesWeather && !impl_->animating && impl_->WidgetsShown()) impl_->Place();
}
void IslandWindow::RefreshTodos() {
    impl_->todoCacheValid = false;
    if (impl_->hwnd && impl_->visible && !impl_->animating && impl_->expanded && (impl_->page == IslandPage::Reminder || impl_->Workspace())) impl_->Place();
}
IslandPage IslandWindow::Page() const { return impl_->page; }
bool IslandWindow::ShowNotice(const std::string& id, const std::wstring& title, const std::wstring& time,
                              std::function<void()> shown) {
    return impl_->ShowNotice(id, title, time, std::move(shown));
}
bool IslandWindow::ShowNotification(const IslandNotification& value) { return impl_->ShowNotification(value); }
bool IslandWindow::RefreshNotification(const std::string& id, const std::wstring& title, const std::wstring& body) {
    if (!impl_->NotificationsAllowed() || id.empty()) return false;
    const auto update = [&](Impl::Notice& item) {
        if (!item.transient || item.id != id) return false;
        // The compact view uses time for the small heading and title for the main line.
        if (!title.empty()) item.time = title.substr(0,128);
        if (!body.empty()) item.title = body.substr(0,512);
        return true;
    };
    if (impl_->notice && update(*impl_->notice)) {
        if (!impl_->animating) impl_->Place();
        return true;
    }
    return std::any_of(impl_->queued.begin(), impl_->queued.end(), update);
}
void IslandWindow::ClearNotifications() { impl_->ClearNotifications(); }
HWND IslandWindow::Handle() const { return impl_->hwnd; }
bool IslandWindow::Expanded() const { return impl_->expanded; }
bool IslandWindow::Shown() const { return impl_->hwnd && impl_->visible; }
WidgetBitmap IslandWindow::Frame() const { return impl_->bitmap; }
IslandPreviewFrame IslandWindow::Preview(const IslandDisplay& display,bool expanded,float advanceSeconds,IslandPreviewMode mode) {
    const bool snapshot=mode==IslandPreviewMode::Snapshot;
    std::unique_ptr<Impl> singleFrame;
    auto& preview=snapshot?singleFrame:impl_->preview;
    const bool firstFrame=!preview;
    if(firstFrame)preview=std::make_unique<Impl>(impl_->instance,Act{});
    auto& p=*preview;
    const bool music=expanded&&dynamic_island::HasExpandedWidget(display.expandedWidgets,dynamic_island::ExpandedWidget::Music);
    if(firstFrame&&(!snapshot||music)) {
        auto& sample=p.view.media;
        sample.available=true;sample.playing=true;sample.title=L"Forest";sample.artist=L"Lume";
        sample.position=35;sample.duration=180;sample.energy=.35f;
        sample.spectrum={.3f,.45f,.7f,.5f,.8f,.6f,.4f,.55f,.7f,.45f,.6f,.35f,.5f,.8f,.65f,.4f};
        const auto setCover=[&sample](const BYTE* bytes,DWORD size){
            constexpr DWORD flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
            DWORD count=0;
            if(!bytes||!size||size>=100000||!CryptBinaryToStringA(bytes,size,flags,nullptr,&count))return;
            std::string encoded(count,'\0');
            if(CryptBinaryToStringA(bytes,size,flags,encoded.data(),&count)){
                if(!encoded.empty()&&encoded.back()=='\0')encoded.pop_back();
                sample.artwork="data:image/png;base64,"+encoded;
            }
        };
        const auto cover=FindResourceW(nullptr,MAKEINTRESOURCEW(IDR_MUSIC_PREVIEW_COVER),RT_RCDATA);
        if(cover) {
            setCover(static_cast<const BYTE*>(LockResource(LoadResource(nullptr,cover))),SizeofResource(nullptr,cover));
        } else if(!snapshot) {
            // The standalone preview demo uses the copied UI assets.
            wchar_t executable[32768]{};
            if(GetModuleFileNameW(nullptr,executable,32768)) {
                const auto file=std::filesystem::path(executable).parent_path()/L"ui/assets/island-preview/cover.png";
                std::ifstream input(file,std::ios::binary|std::ios::ate);
                if(input&&input.tellg()>0&&input.tellg()<100000) {
                    const auto size=static_cast<DWORD>(input.tellg());std::vector<BYTE> bytes(size);input.seekg(0);
                    if(input.read(reinterpret_cast<char*>(bytes.data()),size))setCover(bytes.data(),size);
                }
            }
        }
    }
    if(snapshot)p.compactData=impl_->compactData;
    else impl_->SyncPerformance();
    const auto use=ReadoutsFor(display,expanded);
    p.compactData.Refresh(use.power,use.disk);
    p.compactData.files=static_cast<unsigned>(impl_->tools->files.size());
    if(p.weather.available!=impl_->weather.available||p.weather.failed!=impl_->weather.failed||
       p.weather.temperature!=impl_->weather.temperature||p.weather.condition!=impl_->weather.condition)
        p.desktopCards.InvalidateWeather();
    p.weather=impl_->weather;p.performanceSample=snapshot?impl_->performanceSample:impl_->performance.Latest();
    p.view.english=impl_->view.english;
    wchar_t time[16]{};swprintf_s(time,L"%02u:%02u",p.compactData.time.wHour,p.compactData.time.wMinute);
    p.view.time=time;p.today=Today();p.todos.forDay=impl_->todos.forDay;
    p.view.remaining=impl_->view.remaining;p.view.focusing=impl_->view.focusing;p.view.finished=impl_->view.finished;
    if(!p.canvas)p.canvas=std::make_unique<WidgetCanvas>();
    p.display=display;p.dpi=96;p.page=IslandPage::Music;p.mediaAt=GetTickCount64();
    p.expanded=expanded;p.hovered=false;p.suppressed=false;p.pageFade.Snap(1);p.tuck.Snap(0);
    const bool first=!p.sampleRendering;
    p.sampleRendering=true;
    p.Targets();p.previewScale.target=p.LiveScale(expanded);
    if(first||advanceSeconds<=0||!Impl::Animations()) {
        p.width.Snap(p.width.target);p.height.Snap(p.height.target);p.shape.Snap(p.shape.target);p.previewScale.Snap(p.previewScale.target);
    } else {
        const float advance=std::clamp(advanceSeconds,.001f,.05f);
        const int steps=static_cast<int>(std::ceil(advance/(Impl::TrajectoryStepMs/1000)));
        const float dt=advance/static_cast<float>(steps);
        const auto width=MotionParameters(0,display),height=MotionParameters(1,display),shape=MotionParameters(5,display);
        for(int i=0;i<steps;++i) {
            p.width.Step(dt,width.stiffness,width.damping);p.height.Step(dt,height.stiffness,height.damping);
            p.shape.Step(dt,shape.stiffness,shape.damping);p.previewScale.Step(dt,shape.stiffness,shape.damping);
        }
    }
    const bool moving=!p.width.Settled()||!p.height.Settled()||
        std::abs(p.shape.x-p.shape.target)>.001f||std::abs(p.shape.v)>.005f||
        std::abs(p.previewScale.x-p.previewScale.target)>.001f||std::abs(p.previewScale.v)>.005f;
    if(!moving){p.width.Snap(p.width.target);p.height.Snap(p.height.target);p.shape.Snap(p.shape.target);p.previewScale.Snap(p.previewScale.target);}
    if(!moving){
        using W=dynamic_island::ExpandedWidget;
        p.desktopCards.Retain(expanded&&DesktopClockStyle(display.clockStyle)&&dynamic_island::HasExpandedWidget(display.expandedWidgets,W::Clock),
            expanded&&DesktopCalendarStyle(display.calendarStyle)&&dynamic_island::HasExpandedWidget(display.expandedWidgets,W::CalendarWeather));
    }
    if(!p.Draw())return {};
    IslandPreviewFrame result;result.width=static_cast<unsigned>(p.Px(p.drawnWidth));result.height=static_cast<unsigned>(p.Px(p.drawnHeight));
    result.cornerRadius=p.Radius()*p.ScaleFactor();result.accent=p.accent;
    result.shapeMix=std::clamp(p.shape.x,0.f,1.f);
    result.topOffset=TopMargin*p.ScaleFactor()*(1-result.shapeMix)+static_cast<float>(display.topOffsetDip);
    result.contentScale=static_cast<float>(p.CanvasDpi())/96.f;
    result.animating=moving;
    if(result.width>p.bitmap.width||result.height>p.bitmap.height)return {};
    result.pixels.width=result.width;result.pixels.height=result.height;
    result.pixels.pixels.resize(static_cast<std::size_t>(result.width)*result.height);
    for(unsigned y=0;y<result.height;++y)
        std::copy_n(p.bitmap.pixels.data()+static_cast<std::size_t>(y)*p.bitmap.width,result.width,
                    result.pixels.pixels.data()+static_cast<std::size_t>(y)*result.width);
    return result;
}
void IslandWindow::ReleasePreview(){impl_->preview.reset();impl_->SyncPerformance();}
std::wstring IslandWindow::CompactReadings(){
    auto& data=impl_->preview?impl_->preview->compactData:impl_->compactData;
    data.Refresh(true,true);data.files=static_cast<unsigned>(impl_->tools->files.size());
    const auto sample=impl_->performance.Latest();
    auto rows=nlohmann::json::array();
    for(int i=1;i<static_cast<int>(dynamic_island::CompactWidget::Count);++i){
        const auto value=ReadCompact(static_cast<dynamic_island::CompactWidget>(i),data,impl_->weather,sample,impl_->view.english);
        rows.push_back({{"id",i},{"text",text::Utf8(value.text)},{"secondary",text::Utf8(value.secondary)},
            {"available",value.available},{"progress",value.progress?nlohmann::json(*value.progress):nlohmann::json(nullptr)}});
    }
    const auto result=rows.dump(-1,' ',true);return {result.begin(),result.end()};
}
void IslandWindow::Settle() { impl_->Settle(); }
}
namespace lume::platform::windows {
std::shared_ptr<const WidgetBitmap> DecodeMediaArtwork(const std::string& value) { return DecodeArtwork(value); }
}
