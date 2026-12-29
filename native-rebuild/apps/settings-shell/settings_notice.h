#pragma once
#include <windows.h>
#include <string>

namespace lume::remake {
enum class NoticeKind { GuestQuota, MemberQuota, MemberFeature, Update, RemoveWallpaper, GuestFeature, VipQuota };

// The caller rechecks the target after the modal message loop returns.
bool ShowSettingsNotice(HWND owner, const std::string& language, NoticeKind kind,
                        const std::wstring& version = {}, const RECT* anchor = nullptr);
}
