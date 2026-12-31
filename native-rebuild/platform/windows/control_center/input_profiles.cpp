#include "platform/windows/control_center/input_profiles.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <imm.h>
#include <wrl/client.h>
#include <algorithm>
#include <utility>

namespace lume::platform::windows::control_center::input_profiles {
namespace {
template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
LANGID Language(HKL layout) { return LOWORD(reinterpret_cast<UINT_PTR>(layout)); }
std::wstring LayoutName(HKL layout) {
    const auto language = Language(layout);
    wchar_t name[128]{};
    if (!GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SLOCALIZEDDISPLAYNAME, name, 128))
        GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SNATIVELANGNAME, name, 128);
    return name;
}
bool Same(const TF_INPUTPROCESSORPROFILE& a, const TF_INPUTPROCESSORPROFILE& b) {
    return a.dwProfileType == b.dwProfileType && a.langid == b.langid &&
        (a.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT ? a.hkl == b.hkl :
            IsEqualGUID(a.clsid, b.clsid) && IsEqualGUID(a.guidProfile, b.guidProfile));
}
bool SameTarget(const Target& a, const Target& b) {
    return a.window && a.thread && a.process && a.window == b.window && a.thread == b.thread && a.process == b.process;
}
std::vector<HKL> LoadedLayouts() {
    const int count = std::clamp(GetKeyboardLayoutList(0, nullptr), 0, static_cast<int>(MaxProfiles));
    std::vector<HKL> result(static_cast<std::size_t>(count));
    if (count) result.resize(std::clamp(GetKeyboardLayoutList(count, result.data()), 0, count));
    return result;
}
bool ActiveProfile(ITfInputProcessorProfileMgr* manager, DWORD thread, HKL layout, TF_INPUTPROCESSORPROFILE& active) {
    if (!manager || !layout) return false;
    if (thread && thread != GetCurrentThreadId()) {
        // With per-window input enabled our thread's TSF profile is not
        // evidence of the profile in another app, even if their HKLs match.
        BOOL separate = TRUE;
        if (!SystemParametersInfoW(SPI_GETTHREADLOCALINPUTSETTINGS, 0, &separate, 0) ||
            separate || layout != GetKeyboardLayout(0)) return false;
    }
    return manager->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &active) == S_OK &&
        active.langid == Language(layout) &&
        (active.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT ? active.hkl == layout :
            active.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR &&
            (!active.hklSubstitute || active.hklSubstitute == layout));
}
std::wstring Description(ITfInputProcessorProfiles* profiles, const TF_INPUTPROCESSORPROFILE& item) {
    BSTR text = nullptr;
    std::wstring result;
    if (SUCCEEDED(profiles->GetLanguageProfileDescription(item.clsid, item.langid, item.guidProfile, &text)) && text)
        result.assign(text, std::min<UINT>(SysStringLen(text), 256));
    SysFreeString(text);
    return result;
}
std::optional<bool> NativeMode(HWND editor) {
    const auto ime = editor ? ImmGetDefaultIMEWnd(editor) : nullptr;
    if (!ime) return {};
    // Read only the two scalar IME controls. Do not acquire another process's
    // input context or wait indefinitely for an unresponsive editor.
    constexpr WPARAM getOpen = 0x0005, getConversion = 0x0001;
    const auto query = [&](WPARAM command, DWORD_PTR& result) {
        return SendMessageTimeoutW(ime, WM_IME_CONTROL, command, 0,
            SMTO_BLOCK | SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 8, &result) != 0;
    };
    DWORD_PTR open = 0, mode = 0;
    if (!query(getOpen, open)) return {};
    if (!open) return false;
    if (!query(getConversion, mode)) return {};
    return (mode & IME_CMODE_NATIVE) != 0;
}
}
std::wstring ChineseBadge(std::wstring_view profile, std::optional<bool> native) {
    // Voice profiles can share the Pinyin HKL but have no native/Latin toggle.
    if (profile.find(L"Voice") != std::wstring_view::npos || profile.find(L"语音") != std::wstring_view::npos ||
        profile.find(L"語音") != std::wstring_view::npos) return L"语";
    if (!native) return profile.find(L"拼音") != std::wstring_view::npos ? L"拼" : L"中";
    return *native ? L"中" : L"英";
}
std::wstring Badge(HWND target) {
    const DWORD thread = target ? GetWindowThreadProcessId(target, nullptr) : 0;
    GUITHREADINFO gui{sizeof(gui)};
    auto editor = target;
    if (thread && GetGUIThreadInfo(thread, &gui) && gui.hwndFocus &&
        GetAncestor(gui.hwndFocus, GA_ROOT) == target) editor = gui.hwndFocus;
    const auto inputThread = editor ? GetWindowThreadProcessId(editor, nullptr) : thread;
    const auto layout = GetKeyboardLayout(inputThread);
    const auto language = Language(layout);
    if (PRIMARYLANGID(language) == LANG_CHINESE) {
        ComPtr<ITfInputProcessorProfiles> descriptions;
        ComPtr<ITfInputProcessorProfileMgr> manager;
        TF_INPUTPROCESSORPROFILE active{};
        std::wstring profile;
        if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(&descriptions))) && SUCCEEDED(descriptions.As(&manager)) &&
            ActiveProfile(manager.Get(), inputThread, layout, active) && active.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR)
            profile = Description(descriptions.Get(), active);
        return ChineseBadge(profile, NativeMode(editor));
    }
    wchar_t text[32]{};
    if (!language || !GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SISO639LANGNAME, text, 32)) return L"··";
    CharUpperBuffW(text, static_cast<DWORD>(wcslen(text)));
    return text;
}
Target Identify(HWND window) {
    Target result;
    if (!IsWindow(window)) return result;
    result.window = window;
    result.thread = GetWindowThreadProcessId(window, &result.process);
    return result.thread && result.process ? result : Target{};
}
namespace {
HWND InputEditor(HWND root) {
    const auto thread=GetWindowThreadProcessId(root,nullptr);
    GUITHREADINFO gui{sizeof(gui)};
    return thread&&GetGUIThreadInfo(thread,&gui)&&gui.hwndFocus&&
        GetAncestor(gui.hwndFocus,GA_ROOT)==root?gui.hwndFocus:root;
}
std::optional<ModeState> ReadMode(HWND root) {
    if(!IsWindow(root))return {};
    const auto editor=InputEditor(root);
    if(PRIMARYLANGID(Language(GetKeyboardLayout(GetWindowThreadProcessId(editor,nullptr))))!=LANG_CHINESE)return {};
    const auto ime=ImmGetDefaultIMEWnd(editor);
    DWORD_PTR open=0,conversion=0;
    constexpr UINT flags=SMTO_BLOCK|SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT;
    if(!ime||!SendMessageTimeoutW(ime,WM_IME_CONTROL,0x0005,0,flags,40,&open)||
        !SendMessageTimeoutW(ime,WM_IME_CONTROL,0x0001,0,flags,40,&conversion))return {};
    return ModeState{open!=0,static_cast<DWORD>(conversion)};
}
}
std::optional<bool> ChineseMode(HWND target) {
    const auto mode=ReadMode(target);
    return mode?std::optional<bool>{mode->open&&(mode->conversion&IME_CMODE_NATIVE)!=0}:std::nullopt;
}
RequestResult SetChineseMode(const Target& target,bool native,const ModePort& port) {
    if(!port.identify||!port.foreground||!port.callingThread||!port.focus||!port.read||!port.write)
        return RequestResult::Rejected;
    const auto permitted=[&]{
        if(!SameTarget(target,port.identify(target.window)))return false;
        return port.foreground()==target.window||port.identify(port.foreground()).thread==port.callingThread();
    };
    if(!permitted())return RequestResult::Rejected;
    if(port.foreground()!=target.window&&(!port.focus(target.window)||port.foreground()!=target.window))
        return RequestResult::Rejected;
    const auto current=port.read(target.window);
    if(!current||!permitted())return RequestResult::Rejected;
    auto next=*current;
    next.open=native;
    next.conversion=native?next.conversion|IME_CMODE_NATIVE:next.conversion&~IME_CMODE_NATIVE;
    return port.write(target.window,next)?RequestResult::Requested:RequestResult::Rejected;
}
RequestResult SetChineseMode(const Target& target,bool native) {
    ModePort port{Identify,[]{return GetForegroundWindow();},[]{return GetCurrentThreadId();},
        [](HWND window){return ForegroundLease::TakeForeground(window);},ReadMode,[](HWND root,ModeState mode){
            const auto ime=ImmGetDefaultIMEWnd(InputEditor(root));
            if(!ime)return false;
            constexpr UINT flags=SMTO_BLOCK|SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT;
            DWORD_PTR result=0;
            if(!SendMessageTimeoutW(ime,WM_IME_CONTROL,0x0002,mode.conversion,flags,40,&result)||
               !SendMessageTimeoutW(ime,WM_IME_CONTROL,0x0006,mode.open,flags,40,&result))return false;
            const auto observed=ReadMode(root);
            return observed&&observed->open==mode.open&&
                (!mode.open||(observed->conversion&IME_CMODE_NATIVE));
        }};
    return SetChineseMode(target,native,port);
}
std::optional<HKL> ResolveLoadedLayout(const Profile& profile, const std::vector<HKL>& loaded) {
    const auto& native = profile.native;
    const auto count = std::min(loaded.size(), MaxProfiles);
    const auto contains = [&](HKL layout) {
        return layout && Language(layout) == native.langid &&
            std::find(loaded.begin(), loaded.begin() + count, layout) != loaded.begin() + count;
    };
    if (native.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT)
        return contains(native.hkl) ? std::optional<HKL>(native.hkl) : std::nullopt;
    if (native.dwProfileType != TF_PROFILETYPE_INPUTPROCESSOR || native.hkl ||
        !IsEqualGUID(native.catid, GUID_TFCAT_TIP_KEYBOARD)) return std::nullopt;
    if (contains(native.hklSubstitute)) return native.hklSubstitute;
    for (std::size_t i = 0; i < count; ++i)
        if (loaded[i] && Language(loaded[i]) == native.langid) return loaded[i];
    return std::nullopt;
}
bool AppendProfile(std::vector<Profile>& result, Profile item) {
    if (result.size() >= MaxProfiles || item.name.empty() ||
        std::any_of(result.begin(), result.end(), [&](const auto& value) { return Same(value.native, item.native); })) return false;
    result.push_back(std::move(item));
    return true;
}
bool RepresentsLayout(const std::vector<Profile>& profiles, HKL layout) {
    if (!layout) return false;
    return std::any_of(profiles.begin(), profiles.end(), [&](const auto& item) {
        return item.native.langid == Language(layout) &&
            (item.native.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT ? item.native.hkl == layout :
                item.native.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR && item.native.hklSubstitute == layout);
    });
}
bool Checked(const Profile& profile, HKL targetLayout, const TF_INPUTPROCESSORPROFILE* trustworthyActive) {
    const auto& native = profile.native;
    if (!targetLayout || native.langid != Language(targetLayout)) return false;
    if (trustworthyActive) return Same(*trustworthyActive, native);
    return native.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT && native.hkl == targetLayout;
}
std::vector<Profile> Read(HWND target) {
    std::vector<Profile> result;
    const auto identity = Identify(target);
    if (!identity.window) return result;
    const auto current = GetKeyboardLayout(identity.thread);
    const auto layouts = LoadedLayouts();
    std::vector<LANGID> languages;
    const auto appendLanguage = [&](LANGID language) {
        if (language && languages.size() < MaxProfiles &&
            std::find(languages.begin(), languages.end(), language) == languages.end()) languages.push_back(language);
    };
    for (const auto layout : layouts) appendLanguage(Language(layout));
    ComPtr<ITfInputProcessorProfiles> descriptions;
    ComPtr<ITfInputProcessorProfileMgr> manager;
    TF_INPUTPROCESSORPROFILE active{};
    bool activeKnown = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&descriptions))) && SUCCEEDED(descriptions.As(&manager))) {
        LANGID* installed = nullptr;
        ULONG installedCount = 0;
        if (SUCCEEDED(descriptions->GetLanguageList(&installed, &installedCount)))
            for (ULONG i = 0; installed && i < std::min(installedCount, 64UL); ++i) appendLanguage(installed[i]);
        CoTaskMemFree(installed);
        activeKnown = ActiveProfile(manager.Get(), identity.thread, current, active);
        for (const auto language : languages) {
            if (result.size() >= MaxProfiles) break;
            ComPtr<IEnumTfInputProcessorProfiles> profiles;
            if (FAILED(manager->EnumProfiles(language, &profiles)) || !profiles) continue;
            for (std::size_t i = 0; i < MaxProfiles && result.size() < MaxProfiles; ++i) {
                TF_INPUTPROCESSORPROFILE native{};
                ULONG fetched = 0;
                if (profiles->Next(1, &native, &fetched) != S_OK || fetched != 1) break;
                if (!(native.dwFlags & TF_IPP_FLAG_ENABLED)) continue;
                if (native.dwProfileType != TF_PROFILETYPE_KEYBOARDLAYOUT &&
                    (native.dwProfileType != TF_PROFILETYPE_INPUTPROCESSOR ||
                        !IsEqualGUID(native.catid, GUID_TFCAT_TIP_KEYBOARD))) continue;
                Profile item;
                item.native = native;
                if (native.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR)
                    item.name = Description(descriptions.Get(), native);
                else item.name = LayoutName(native.hkl);
                item.checked = Checked(item, current, activeKnown ? &active : nullptr);
                AppendProfile(result, std::move(item));
            }
        }
    }
    for (const auto layout : layouts) {
        if (result.size() >= MaxProfiles) break;
        if (RepresentsLayout(result, layout)) continue;
        // A TIP without a substitute shares a host HKL. Do not append that
        // host as another selectable keyboard when TSF identifies its owner.
        if (layout == current && activeKnown && active.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR &&
            std::any_of(result.begin(), result.end(), [](const auto& item) { return item.checked; })) continue;
        Profile item;
        item.native.dwProfileType = TF_PROFILETYPE_KEYBOARDLAYOUT;
        item.native.langid = Language(layout);
        item.native.hkl = layout;
        item.native.dwFlags = TF_IPP_FLAG_ENABLED;
        item.name = LayoutName(layout);
        item.checked = Checked(item, current, activeKnown ? &active : nullptr);
        AppendProfile(result, std::move(item));
    }
    if (!SameTarget(identity, Identify(target))) result.clear();
    return result;
}
RequestResult RequestActivation(const Profile& profile, const Target& target, const ActivationPort& port) {
    if (!port.identify || !port.foreground || !port.callingThread || !port.focus ||
        !port.loadedLayouts || !port.postLanguageRequest) return RequestResult::Rejected;
    const auto permitted = [&] {
        if (!SameTarget(target, port.identify(target.window))) return false;
        const auto foreground = port.foreground();
        if (foreground == target.window) return true;
        const auto owner = port.identify(foreground);
        const auto caller = port.callingThread();
        return owner.window && owner.thread && caller && owner.thread == caller;
    };
    if (!permitted()) return RequestResult::Rejected;
    const auto layout = ResolveLoadedLayout(profile, port.loadedLayouts());
    if (!layout || !permitted()) return RequestResult::Rejected;
    if (port.foreground() != target.window && (!port.focus(target.window) ||
            port.foreground() != target.window || !permitted())) return RequestResult::Rejected;
    if (profile.native.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR) {
        if (!port.getProfile || !port.activateProfile) return RequestResult::Rejected;
        TF_INPUTPROCESSORPROFILE enabled{};
        if (port.getProfile(profile.native, enabled) != S_OK || !(enabled.dwFlags & TF_IPP_FLAG_ENABLED) ||
            !Same(enabled, profile.native) || !permitted()) return RequestResult::Rejected;
        // Schedule only an already-enabled profile, then ask the original
        // target to enter that profile's loaded language. No registry enable,
        // saved default or calling-thread language change is performed.
        if (port.activateProfile(profile.native,
                TF_IPPMF_FORSESSION | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE) != S_OK) return RequestResult::Rejected;
    }
    if (!permitted() || !port.postLanguageRequest(target.window, *layout)) return RequestResult::Rejected;
    return RequestResult::Requested;
}
RequestResult RequestActivation(const Profile& profile, const Target& target) {
    ComPtr<ITfInputProcessorProfileMgr> manager;
    ActivationPort port;
    port.identify = Identify;
    port.foreground = [] { return GetForegroundWindow(); };
    port.callingThread = [] { return GetCurrentThreadId(); };
    port.focus = [](HWND window) { return ForegroundLease::TakeForeground(window); };
    port.loadedLayouts = LoadedLayouts;
    const auto acquire = [&] {
        return manager || SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&manager)));
    };
    port.getProfile = [&](const auto& value, auto& out) {
        if (!acquire()) return E_NOINTERFACE;
        return manager->GetProfile(value.dwProfileType, value.langid, value.clsid, value.guidProfile, value.hkl, &out);
    };
    port.activateProfile = [&](const auto& value, DWORD flags) {
        if (!acquire()) return E_NOINTERFACE;
        return manager->ActivateProfile(value.dwProfileType, value.langid, value.clsid, value.guidProfile, value.hkl, flags);
    };
    port.postLanguageRequest = [](HWND window, HKL layout) {
        return PostMessageW(window, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(layout)) != FALSE;
    };
    return RequestActivation(profile, target, port);
}
}
