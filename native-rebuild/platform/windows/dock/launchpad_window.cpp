#include "platform/windows/dock/launchpad_window_impl.h"

namespace lume::platform::windows {


LaunchpadWindow::LaunchpadWindow(HINSTANCE instance, LaunchpadPorts ports, Presentation presentation)
    : impl_(std::make_unique<Impl>(instance, std::move(ports), presentation)) {}
LaunchpadWindow::~LaunchpadWindow() = default;
bool LaunchpadWindow::Show(RECT bounds, bool frosted, dock::Edge edge, bool transparent, bool acrylic) { return impl_->Show(bounds, frosted, transparent, false, edge, acrylic); }
bool LaunchpadWindow::Prepare(RECT bounds, bool frosted, dock::Edge edge, bool transparent, bool acrylic) { return impl_->Show(bounds, frosted, transparent, true, edge, acrylic); }
void LaunchpadWindow::Hide() { impl_->Hide(); }
bool LaunchpadWindow::Visible() const { return impl_->visible; }
void LaunchpadWindow::Refresh() {
    if (!impl_->visible) return;
    // Mid-opening, the new entries land once the glide settles (FrameMessage).
    if (impl_->clock.Running() && (impl_->presenceMoving || impl_->zoom.active || impl_->slidingPage) && !impl_->closing) { impl_->refreshPending = true; return; }
    impl_->Refresh(); impl_->Animate(); impl_->Paint();
}
void LaunchpadWindow::SetFrosted(bool frosted) { SetMaterial(frosted, false); }
void LaunchpadWindow::SetMaterial(bool frosted, bool transparent, bool acrylic) {
    if (impl_->frosted == frosted && impl_->transparent == transparent && impl_->acrylic == acrylic) return;
    impl_->frosted = frosted;
    impl_->transparent = transparent;
    impl_->acrylic = acrylic;
    if(!acrylic && impl_->window) ForgetAcrylicWindow(impl_->window);
    if (impl_->FullScreenPresentation()) return;
    if (transparent || acrylic) {
        impl_->stage = impl_->stageForeground = impl_->stageHandoff = false;
        impl_->closeStage = impl_->pendingClose = false;
        if (impl_->material.State() != WidgetMaterialState::Detached) impl_->material.Detach();
    }
    if (impl_->visible) impl_->Paint();
}
bool LaunchpadWindow::SetAppearance(int panelScale,int iconScale){return impl_->SetAppearance(panelScale,iconScale);}
bool LaunchpadWindow::SetMaximized(bool maximized) { return impl_->SetMaximized(maximized); }
bool LaunchpadWindow::Maximized() const { return impl_->Full(); }
bool LaunchpadWindow::CoversScreen() const { return impl_->CoversScreen(); }
bool LaunchpadWindow::Paint() { return impl_->Paint(); }
void LaunchpadWindow::Stop() { impl_->Stop(); }
HWND LaunchpadWindow::Handle() const { return impl_->window; }
HWND LaunchpadWindow::SearchHandle() const { return impl_->search; }
WidgetMaterialState LaunchpadWindow::MaterialState() const { return impl_->material.State(); }
void LaunchpadWindow::SetCollection(std::string id, std::string title) {
    impl_->SetCollectionView(std::move(id), std::move(title));
}
void LaunchpadWindow::BeginRename(std::string id, std::string title) {
    impl_->BeginRename(std::move(id), std::move(title));
}
int LaunchpadWindow::Page() const { return impl_->page; }
int LaunchpadWindow::Pages() const { return impl_->Pages(); }
std::vector<dock::Entry> LaunchpadWindow::PageEntries() const { return impl_->PageEntries(); }
std::vector<dock::Entry> LaunchpadWindow::IconEntries() const { return impl_->IconEntries(); }
void LaunchpadWindow::Turn(int delta) { impl_->Turn(delta); }
void LaunchpadWindow::Invalidate() {
    if (!impl_->visible && !impl_->closing) return;
    // While opening, repaint once the glide settles (see FrameMessage).
    if (impl_->clock.Running() && (impl_->zoom.active || impl_->slidingPage || impl_->presenceMoving || std::abs(impl_->presence.velocity) > .05f)) impl_->dirty = true;
    else impl_->Paint();
}
void LaunchpadWindow::RefreshLanguage() {
    if (impl_->window)
        SetWindowTextW(impl_->window, impl_->compact ? dock_ui::Text(L"Lume 收纳", L"Lume 收納", L"Lume Collection") : dock_ui::Text(L"Lume 启动台", L"Lume 啟動台", L"Lume Launchpad"));
    impl_->RequestSearchPaint();
    Invalidate();
}
bool LaunchpadWindow::Animating() const { return impl_->clock.Running(); }
void LaunchpadWindow::Settle() { impl_->Settle(); }
float LaunchpadWindow::Presence() const { return impl_->presence.value; }
float LaunchpadWindow::CollectionPresence() const { return impl_->collectionExpand.value; }
WidgetRect LaunchpadWindow::CollectionBounds() const { return impl_->CollectionPanel(); }
WidgetBitmap LaunchpadWindow::ContentSnapshot() const {
    const auto& surface = impl_->surface;
    if ((!impl_->slidingPage && !impl_->transformed) || !surface.Pixels()) return impl_->bitmap;
    const auto count = static_cast<std::size_t>(surface.Width()) * surface.Height();
    return {surface.Width(), surface.Height(), {surface.Pixels(), surface.Pixels() + count}};
}
}  // namespace lume::platform::windows

