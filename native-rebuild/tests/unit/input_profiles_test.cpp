#include "platform/windows/control_center/input_profiles.h"
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace ip = lume::platform::windows::control_center::input_profiles;
namespace {
void Check(bool value, const char* text) { if (!value) throw std::runtime_error(text); }
HKL Layout(std::uintptr_t value) { return reinterpret_cast<HKL>(value); }
HWND Window(std::uintptr_t value) { return reinterpret_cast<HWND>(value); }
ip::Profile Keyboard(HKL layout) {
    ip::Profile result;
    result.native.dwProfileType = TF_PROFILETYPE_KEYBOARDLAYOUT;
    result.native.langid = LOWORD(reinterpret_cast<UINT_PTR>(layout));
    result.native.hkl = layout; result.native.dwFlags = TF_IPP_FLAG_ENABLED;
    result.name = L"Fictional layout";
    return result;
}
ip::Profile Tip(LANGID language = 0x804) {
    ip::Profile result;
    result.native.dwProfileType = TF_PROFILETYPE_INPUTPROCESSOR;
    result.native.langid = language; result.native.catid = GUID_TFCAT_TIP_KEYBOARD;
    result.native.clsid.Data1 = 123; result.native.guidProfile.Data1 = 456;
    result.native.dwFlags = TF_IPP_FLAG_ENABLED; result.name = L"Fictional text service";
    return result;
}
void Planning() {
    const auto us = Layout(0x04090409), dvorak = Layout(0xf0020409), cn = Layout(0x08040804), altCn = Layout(0xe0010804);
    const auto key = Keyboard(us);
    Check(ip::ResolveLoadedLayout(key, {us, dvorak}) == us, "exact loaded keyboard layout");
    Check(!ip::ResolveLoadedLayout(key, {dvorak}), "do not substitute a different physical layout");
    auto tip = Tip(); tip.native.hklSubstitute = altCn;
    Check(ip::ResolveLoadedLayout(tip, {us, cn, altCn}) == altCn, "prefer loaded matching substitute");
    Check(ip::ResolveLoadedLayout(tip, {us, cn}) == cn, "fallback to loaded language");
    tip.native.hklSubstitute = us;
    Check(ip::ResolveLoadedLayout(tip, {us, cn}) == cn, "reject wrong-language substitute");
    Check(!ip::ResolveLoadedLayout(tip, {us}), "no matching loaded language");
    auto unsupported = tip; unsupported.native.dwProfileType = 99;
    Check(!ip::ResolveLoadedLayout(unsupported, {cn}), "reject unsupported profile type");
    tip.native.hkl = cn;
    Check(!ip::ResolveLoadedLayout(tip, {cn}), "text service requires null hkl");
    tip = Tip();
    std::vector<HKL> beyond(ip::MaxProfiles, us); beyond.push_back(cn);
    Check(!ip::ResolveLoadedLayout(tip, beyond), "layout planning honors 256 limit");
    std::vector<ip::Profile> profiles;
    auto englishTip = Tip(0x409);
    Check(ip::AppendProfile(profiles, englishTip), "append enabled tip fixture");
    Check(!ip::RepresentsLayout(profiles, us), "same-language tip does not hide every hkl");
    englishTip.native.hklSubstitute = us; profiles.clear(); ip::AppendProfile(profiles, englishTip);
    Check(ip::RepresentsLayout(profiles, us) && !ip::RepresentsLayout(profiles, dvorak), "only exact substitute deduplicates");
    Check(ip::AppendProfile(profiles, Keyboard(dvorak)), "retain distinct same-language fallback");
    Check(!ip::AppendProfile(profiles, Keyboard(dvorak)), "deduplicate exact hkl");
    Check(!ip::Checked(englishTip, us, nullptr), "equal hkl alone cannot establish target tip");
    Check(ip::Checked(englishTip, us, &englishTip.native), "trustworthy exact target profile can be checked");
    auto otherTip = englishTip.native; ++otherTip.guidProfile.Data1;
    Check(!ip::Checked(englishTip, us, &otherTip), "different target guid remains unchecked");
    Check(ip::Checked(Keyboard(dvorak), dvorak, nullptr), "target physical hkl is sufficient");
    Check(!ip::Checked(Keyboard(us), us, &englishTip.native), "a text service and its host cannot both be selected");
    Check(ip::ChineseBadge(L"微软拼音", true) == L"中" && ip::ChineseBadge(L"微软拼音", false) == L"英",
        "a shared Chinese layout reports its current conversion mode");
    Check(ip::ChineseBadge(L"OpenLess Voice Input", false) == L"语" &&
        ip::ChineseBadge(L"微软拼音", std::nullopt) == L"拼", "voice and unknown Pinyin mode stay distinguishable");
    profiles.clear();
    for (std::size_t i = 0; i < ip::MaxProfiles + 10; ++i) {
        const auto value = Layout(((i + 1) << 16) | 0x409);
        ip::AppendProfile(profiles, Keyboard(value));
    }
    Check(profiles.size() == ip::MaxProfiles, "shared final result cap");
    Check(ip::Read(nullptr).empty(), "invalid target enumeration remains empty");
}
struct Fake {
    ip::Target expected{Window(1), 10, 20}, current = expected;
    HWND foreground = expected.window;
    const HWND menu = Window(2), foreign = Window(3);
    std::vector<HKL> loaded{Layout(0x04090409), Layout(0x08040804)};
    std::vector<std::string> calls;
    HRESULT getResult = S_OK, activateResult = S_OK;
    bool enabled = true, focusResult = true, postResult = true;
    DWORD flags = 0; HKL posted = nullptr;
    std::function<void()> afterLayouts, afterGet, afterActivate;
    ip::ActivationPort Port() {
        ip::ActivationPort port;
        port.identify = [this](HWND window) {
            if (window == expected.window) return current;
            if (window == menu) return ip::Target{menu, 99, 88};
            if (window == foreign) return ip::Target{foreign, 77, 66};
            return ip::Target{};
        };
        port.foreground = [this] { return foreground; };
        port.callingThread = [] { return 99u; };
        port.focus = [this](HWND window) { calls.push_back("focus"); if (focusResult) foreground = window; return focusResult; };
        port.loadedLayouts = [this] { calls.push_back("layouts"); if (afterLayouts) afterLayouts(); return loaded; };
        port.getProfile = [this](const auto& native, auto& result) {
            calls.push_back("get"); result = native; result.dwFlags = enabled ? TF_IPP_FLAG_ENABLED : 0;
            if (afterGet) afterGet(); return getResult;
        };
        port.activateProfile = [this](const auto&, DWORD value) {
            calls.push_back("activate"); flags = value;
            if (afterActivate) afterActivate(); return activateResult;
        };
        port.postLanguageRequest = [this](HWND window, HKL layout) {
            calls.push_back("post"); Check(window == expected.window, "request keeps original target");
            posted = layout; return postResult;
        };
        return port;
    }
    bool Requested(const ip::Profile& profile) { return ip::RequestActivation(profile, expected, Port()) == ip::RequestResult::Requested; }
    bool Called(const char* name) const { return std::find(calls.begin(), calls.end(), name) != calls.end(); }
};
void Requests() {
    {
        Fake fake;
        Check(fake.Requested(Tip()), "schedule then queue cross-language request");
        Check(fake.calls == std::vector<std::string>{"layouts", "get", "activate", "post"}, "validated activation order");
        Check(fake.posted == Layout(0x08040804) &&
            fake.flags == (TF_IPPMF_FORSESSION | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE), "language and bounded activation flags");
    }
    {
        Fake fake; fake.foreground = fake.menu;
        Check(fake.Requested(Tip()) && fake.Called("focus"), "own menu can restore original target");
    }
    for (const auto result : {S_FALSE, E_FAIL}) {
        Fake fake; fake.activateResult = result;
        Check(!fake.Requested(Tip()) && !fake.Called("post"), "only S_OK schedules language request");
    }
    {
        Fake fake; fake.getResult = S_FALSE;
        Check(!fake.Requested(Tip()) && !fake.Called("activate"), "only S_OK validates profile");
    }
    {
        Fake fake; fake.enabled = false;
        Check(!fake.Requested(Tip()) && !fake.Called("activate"), "never enable disabled profile");
    }
    {
        Fake fake; fake.loaded = {Layout(0x04090409)};
        Check(!fake.Requested(Tip()) && !fake.Called("get") && !fake.Called("activate"), "no side effect without loaded match");
    }
    {
        Fake fake; fake.foreground = fake.foreign;
        Check(!fake.Requested(Tip()) && fake.calls.empty(), "foreign foreground prevents all actions");
        Check(!fake.Requested(Keyboard(Layout(0x04090409))) && fake.calls.empty(), "keyboard shares foreground guard");
    }
    {
        Fake fake; ++fake.current.process;
        Check(!fake.Requested(Tip()) && fake.calls.empty(), "original process identity required");
    }
    {
        Fake fake; fake.afterGet = [&] { ++fake.current.thread; };
        Check(!fake.Requested(Tip()) && !fake.Called("activate"), "target thread rechecked before scheduling");
    }
    {
        Fake fake; fake.afterActivate = [&] { fake.foreground = fake.foreign; };
        Check(!fake.Requested(Tip()) && !fake.Called("post"), "foreground rechecked before post");
    }
    {
        Fake fake; fake.afterLayouts = [&] { ++fake.current.thread; };
        Check(!fake.Requested(Keyboard(Layout(0x04090409))) && !fake.Called("post"), "keyboard target rechecked after planning");
    }
    {
        Fake fake; fake.foreground = fake.menu; fake.focusResult = false;
        Check(!fake.Requested(Tip()) && !fake.Called("activate"), "focus denial prevents scheduling");
    }
    {
        Fake fake; fake.postResult = false;
        Check(!fake.Requested(Tip()) && fake.Called("activate") && fake.Called("post"), "failed queue is rejected");
    }
    {
        Fake fake;
        Check(fake.Requested(Keyboard(Layout(0x04090409))) &&
            fake.calls == std::vector<std::string>{"layouts", "post"}, "physical layout only queues target request");
    }
}
void ChineseModes() {
    const ip::Target target{Window(10),20,30};
    HWND foreground=target.window;
    int writes=0;
    ip::ModeState state{true,0x401};
    ip::ModePort port{
        [&](HWND h){return h==target.window?target:ip::Target{h,55,66};},
        [&]{return foreground;},[]{return 55u;},
        [&](HWND h){foreground=h;return true;},
        [&](HWND h)->std::optional<ip::ModeState>{Check(h==target.window,"mode uses original editor");return state;},
        [&](HWND,ip::ModeState next){state=next;++writes;return true;}
    };
    Check(ip::SetChineseMode(target,false,port)==ip::RequestResult::Requested&&!state.open&&state.conversion==0x400,
        "English mode clears native bit and preserves other conversion flags");
    foreground=Window(50);
    Check(ip::SetChineseMode(target,true,port)==ip::RequestResult::Requested&&state.open&&state.conversion==0x401&&foreground==target.window,
        "Chinese mode returns focus to editor and restores native bit");
    foreground=Window(60);
    port.callingThread=[]{return 99u;};
    Check(ip::SetChineseMode(target,false,port)==ip::RequestResult::Rejected&&writes==2,"another application's focus cancels mode change");
    foreground=target.window;
    port.read=[](HWND)->std::optional<ip::ModeState>{return {};};
    Check(ip::SetChineseMode(target,false,port)==ip::RequestResult::Rejected&&writes==2,"unavailable IME stays unchanged");
}
}
int main() {
    try { Planning(); Requests(); ChineseModes(); std::cout << "input-profile planning, activation and Chinese/English modes passed\n"; return 0; }
    catch (const std::exception& error) { std::cerr << "input-profile test failed: " << error.what() << '\n'; return 1; }
}
