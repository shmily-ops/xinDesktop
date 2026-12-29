#include "platform/windows/organizer/organizer_icon_client.h"

namespace lume::platform::windows {
bool OpenDesktopApplication(const std::wstring& target) {
    // Keep ShellExecute and third-party shortcut handlers in the disposable
    // launch process. Explorer also owns the desktop and taskbar.
    return OpenOrganizerTarget(target);
}
}  // namespace lume::platform::windows
