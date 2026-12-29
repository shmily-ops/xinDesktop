#pragma once
#include <windows.h>
#include <msctf.h>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lume::platform::windows::control_center::input_profiles {
inline constexpr std::size_t MaxProfiles = 256;
struct Profile {
    TF_INPUTPROCESSORPROFILE native{};
    std::wstring name;
    bool checked = false;
};
struct Target {
    HWND window = nullptr;
    DWORD thread = 0, process = 0;
};
enum class RequestResult { Rejected, Requested };
Target Identify(HWND);
// Observe the focused editor's mode without changing its input context.
std::wstring Badge(HWND target);
std::wstring ChineseBadge(std::wstring_view profile, std::optional<bool> native);
std::optional<bool> ChineseMode(HWND target);
struct ModeState { bool open=false; DWORD conversion=0; };
struct ModePort {
    std::function<Target(HWND)> identify;
    std::function<HWND()> foreground;
    std::function<DWORD()> callingThread;
    std::function<bool(HWND)> focus;
    std::function<std::optional<ModeState>(HWND)> read;
    std::function<bool(HWND,ModeState)> write;
};
RequestResult SetChineseMode(const Target&,bool native);
RequestResult SetChineseMode(const Target&,bool native,const ModePort&);
// Pure planning and reconciliation. HKLs outside the bounded loaded list are
// never selected, and unrelated layouts of the same language remain distinct.
std::optional<HKL> ResolveLoadedLayout(const Profile&, const std::vector<HKL>&);
bool AppendProfile(std::vector<Profile>&, Profile);
bool RepresentsLayout(const std::vector<Profile>&, HKL);
bool Checked(const Profile&, HKL targetLayout, const TF_INPUTPROCESSORPROFILE* trustworthyActive);
// Enumerates enabled keyboard profiles only when the menu opens.
std::vector<Profile> Read(HWND target);
struct ActivationPort {
    std::function<Target(HWND)> identify;
    std::function<HWND()> foreground;
    std::function<DWORD()> callingThread;
    std::function<bool(HWND)> focus;
    std::function<std::vector<HKL>()> loadedLayouts;
    std::function<HRESULT(const TF_INPUTPROCESSORPROFILE&, TF_INPUTPROCESSORPROFILE&)> getProfile;
    std::function<HRESULT(const TF_INPUTPROCESSORPROFILE&, DWORD)> activateProfile;
    std::function<bool(HWND, HKL)> postLanguageRequest;
};
// Called only after a user selection. Requested means Windows accepted a
// queued request. The target can reject it, so this does not confirm a switch.
RequestResult RequestActivation(const Profile&, const Target&);
RequestResult RequestActivation(const Profile&, const Target&, const ActivationPort&);
}
