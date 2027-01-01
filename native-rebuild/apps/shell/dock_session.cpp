#include "apps/shell/dock_session_impl.h"

namespace lume::shell {


DockSession::DockSession(HINSTANCE instance, DockSessionOptions options, Notify notify, std::function<void()> openManager,
                         std::function<void()> openSettings, std::function<bool()> managerVisible, settings::IFileStore* files)
    : impl_(std::make_unique<Impl>(instance, std::move(options), std::move(notify), std::move(openManager),
                                   std::move(openSettings), std::move(managerVisible), files)) {}
DockSession::~DockSession() = default;
bool DockSession::Restore() { return impl_->Restore(); }
bool DockSession::Apply(const dock::Preferences& preferences) { return impl_->Apply(preferences); }
bool DockSession::ResetAppearance() {
    auto next = impl_->prefs;
    impl_->ResetLook(next);
    return impl_->Apply(std::move(next));
}
void DockSession::SetSummonCapturing(bool capturing) {
    impl_->summonCapturing = capturing;
    if (capturing && impl_->prefs.summonMode == dock::SummonMode::Edge) impl_->EndSummon();
    impl_->UpdateSummonTriggers(true);
}
bool DockSession::SummonHotkeyRegistered() const { return impl_->summonHotkeyRegistered; }
void DockSession::SetLaunchpadHotkeyCapturing(bool capturing) {
    impl_->launchpadHotkeyCapturing = capturing;
    impl_->UpdateLaunchpadHotkey();
}
bool DockSession::LaunchpadHotkeyRegistered() const { return impl_->launchpadHotkeyRegistered; }
const std::string& DockSession::Error() const { return impl_->error; }
const std::vector<DisplayMonitor>& DockSession::Monitors() const { return impl_->screens; }
void DockSession::SetMaterialSelectionHandler(MaterialSelectionHandler handler) { impl_->materialSelection=std::move(handler); }
bool DockSession::RemapItemPaths(const std::string& from, const std::string& to) { return impl_->RemapItemPaths(from, to); }
bool DockSession::AddPath(const std::string& path, bool launchpad) { return impl_->AddPath(path, launchpad); }
void DockSession::SetItemRenamedHandler(std::function<bool(const std::string&, const std::string&)> handler) {
    impl_->itemRenamed = std::move(handler);
}
std::optional<std::wstring> DockSession::HandlePage(ui::PageCommand command) { return impl_->HandlePage(command); }
std::wstring DockSession::State() const { return impl_->State(); }
bool DockSession::Running() const { return impl_->Running(); }
HWND DockSession::Handle() const { return impl_->ActiveDock().Handle(); }
void DockSession::SetGameIdle(bool idle) { impl_->SetGameIdle(idle); }
void DockSession::Refresh() { impl_->Refresh(); }
void DockSession::RefreshLanguage() {
    ItemRenameDialog::RefreshLanguage(dock_ui::English(), dock_ui::Language() == "zh-TW");
    for (std::size_t slot = 0; slot < impl_->projected.size(); ++slot) impl_->docks[slot]->RefreshLanguage();
    impl_->launchpad.RefreshLanguage();
    impl_->collectionPopup.RefreshLanguage();
    impl_->controlCenter.RefreshLanguage();
    for (const auto& strip : impl_->statusStrips) strip->Refresh();
}
bool DockSession::ToggleLaunchpad() { return impl_->ToggleLaunchpad(); }
bool DockSession::OpenLaunchpad(HMONITOR monitor) { return impl_->OpenLaunchpad(monitor); }
const dock::Preferences& DockSession::Snapshot() const { return impl_->prefs; }
void DockSession::Shutdown() { impl_->Shutdown(); }
}  // namespace lume::shell
