#pragma once

#include "platform/windows/dynamic_island/domestic_player.h"
#include "platform/windows/dynamic_island/media_timeline.h"
#include <ole2.h>
#include <oleacc.h>
#include <wrl/client.h>
#include <functional>

namespace lume::platform::windows {

// Some native QQ Music and KuGou skins expose an empty shadow window to UIA
// but a full MSAA tree via OBJID_CLIENT. Keep these objects on the COM worker.
class PlayerMsaa {
    struct Node {
        Microsoft::WRL::ComPtr<IAccessible> object;
        LONG id = CHILDID_SELF;
        VARIANT Child() const {
            VARIANT child{};
            child.vt = VT_I4;
            child.lVal = id;
            return child;
        }
        LONG Role() const {
            VARIANT role{};
            object->get_accRole(Child(), &role);
            const auto result = role.vt == VT_I4 ? role.lVal : -1;
            VariantClear(&role);
            return result;
        }
        std::wstring Text(bool value = false) const {
            BSTR text = nullptr;
            if (value) object->get_accValue(Child(), &text);
            else object->get_accName(Child(), &text);
            const auto size = SysStringLen(text);
            std::wstring result;
            if (size && size <= 64) result.assign(text, size);
            SysFreeString(text);
            return result;
        }
        RECT Bounds() const {
            LONG x = 0, y = 0, w = 0, h = 0;
            if (FAILED(object->accLocation(&x, &y, &w, &h, Child())) || w <= 0 || h <= 0 ||
                w > 32767 || h > 32767 || x > LONG_MAX - w || y > LONG_MAX - h) return {};
            return {x, y, x + w, y + h};
        }
        std::vector<Node> Children(int& remaining) const {
            LONG count = 0, actual = 0;
            if (id || FAILED(object->get_accChildCount(&count)) || count <= 0 ||
                count > 48 || count > remaining) return {};
            remaining -= count;
            std::vector<VARIANT> values(count);
            const auto hr = AccessibleChildren(object.Get(), 0, count, values.data(), &actual);
            std::vector<Node> children;
            for (auto& item : values) {
                Node node;
                if (item.vt == VT_I4 && item.lVal > 0) node = {object, item.lVal};
                else if (item.vt == VT_DISPATCH && item.pdispVal)
                    item.pdispVal->QueryInterface(IID_PPV_ARGS(&node.object));
                VariantClear(&item);
                if (node.object) children.push_back(std::move(node));
            }
            if (FAILED(hr) || actual != count || children.size() != values.size()) return {};
            return children;
        }
    };

    Node left_, slider_, right_;
    bool qq_ = false;

    // The minimized HWND reports only the size of its taskbar icon. Both
    // clients still lay out accessible controls at full size relative to
    // the current (possibly negative) window origin.
    static bool Frame(HWND window, RECT& frame) {
        if (!GetWindowRect(window, &frame)) return false;
        if (!IsIconic(window)) return true;
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!GetWindowPlacement(window, &placement)) return false;
        const auto normal = placement.rcNormalPosition;
        const auto width = normal.right - normal.left;
        const auto height = normal.bottom - normal.top;
        if (width <= 0 || height <= 0 || width > 32767 || height > 32767) return false;
        frame.right = frame.left + width;
        frame.bottom = frame.top + height;
        return true;
    }

    bool Search(const Node& parent, RECT frame, LONG band, int depth, int& remaining) {
        if (depth > 10 || remaining <= 0) return false;
        const auto nodes = parent.Children(remaining);
        if (qq_ && nodes.size() == 3 && nodes[0].Role() == ROLE_SYSTEM_STATICTEXT &&
            nodes[2].Role() == ROLE_SYSTEM_STATICTEXT && nodes[1].Role() == ROLE_SYSTEM_PANE &&
            PlayerClocks(nodes[0].Text(), nodes[2].Text()).known) {
            left_ = nodes[0];
            slider_ = nodes[1];
            right_ = nodes[2];
            return true;
        }
        for (const auto& node : nodes) {
            const auto r = node.Bounds();
            if (r.right - r.left < (frame.right - frame.left) / (qq_ ? 5 : 2) ||
                r.bottom <= frame.bottom - band || r.bottom > frame.bottom + 2 ||
                r.left < frame.left - 2 || r.right > frame.right + 2) continue;
            const auto role = node.Role();
            if (!qq_ && role == ROLE_SYSTEM_SLIDER) {
                const auto name = node.Text();
                if (name == L"进度" || name == L"進度" || PlayerSliderName(name)) {
                    slider_ = node;
                    return true;
                }
            }
            if (role == 0 || role == ROLE_SYSTEM_PANE || role == ROLE_SYSTEM_CLIENT || role == ROLE_SYSTEM_GROUPING) {
                if (Search(node, frame, band, depth + 1, remaining)) return true;
            }
        }
        return false;
    }

    // MSAA coordinates are physical screen pixels. Never use a fixed skin
    // offset, a foreground-window hit test, or input in screen coordinates.
    std::optional<RECT> Track(HWND window) const {
        if (!slider_.object || !IsWindowEnabled(window)) return {};
        RECT bounds = slider_.Bounds(), frame{};
        const LONG band = MulDiv(180, GetDpiForWindow(window), 96);
        if (!Frame(window, frame) || bounds.top < frame.bottom - band ||
            bounds.bottom > frame.bottom || bounds.left < frame.left || bounds.right > frame.right ||
            bounds.right - bounds.left < 80 || bounds.bottom - bounds.top > band / 3) return {};
        if (qq_) {
            const auto a = left_.Bounds(), b = right_.Bounds();
            if (a.right <= a.left || b.right <= b.left || a.right > bounds.left || b.left < bounds.right ||
                a.bottom <= bounds.top || a.top >= bounds.bottom || b.bottom <= bounds.top || b.top >= bounds.bottom)
                return {};
        } else if (bounds.right - bounds.left < (frame.right - frame.left) / 2) return {};
        return bounds;
    }

public:
    bool Locate(const DomesticPlayer& player) {
        qq_ = player.app == "qqmusic.exe";
        if (!qq_ && player.app != "kugou.exe") return false;
        wchar_t cls[64]{};
        const auto window = player.window;
        RECT frame{};
        Node root;
        if (!GetClassNameW(window, cls, ARRAYSIZE(cls)) ||
            _wcsicmp(cls, qq_ ? L"TXGuiFoundation" : L"kugou_ui") || !Frame(window, frame) ||
            FAILED(AccessibleObjectFromWindow(window, static_cast<DWORD>(OBJID_CLIENT), IID_PPV_ARGS(&root.object))) ||
            !root.object) return false;
        int remaining = 192;
        return Search(root, frame, MulDiv(180, GetDpiForWindow(window), 96), 0, remaining);
    }
    bool Found() const { return slider_.object != nullptr; }
    bool PercentSlider() const { return Found() && !qq_; }
    MediaTimelineReading Time(double duration) const {
        if (!Found()) return {};
        if (qq_) return PlayerClocks(left_.Text(), right_.Text());
        const auto value = slider_.Text(true);
        if (value.size() < 2 || value.size() > 4 || value.back() != L'%') return {};
        int percent = 0;
        for (size_t i = 0; i + 1 < value.size(); ++i) {
            if (value[i] < L'0' || value[i] > L'9') return {};
            percent = percent * 10 + value[i] - L'0';
        }
        if (percent > 100) return {};
        if (!(duration > 0)) duration = 100;
        return {duration * percent / 100, duration, true};
    }
    bool CanSeek(HWND window) const { return Track(window).has_value(); }
    bool Seek(const DomesticPlayer& player, double position, double duration,
              const std::function<bool()>& active) const {
        // Re-acquire and verify both the playback group and song. Cached
        // objects can still return their old geometry after a skin change.
        PlayerMsaa fresh;
        if (!fresh.Locate(player) || fresh.qq_ != qq_ || !std::isfinite(position) || !std::isfinite(duration) ||
            duration <= 0 || position < 0 || position > duration) return false;
        const auto time = fresh.Time(player.duration);
        const auto hwnd = player.window;
        const auto bar = fresh.Track(hwnd);
        if (!time.known || time.duration != duration || !bar) return false;
        const LONG inset = qq_ ? MulDiv(5, GetDpiForWindow(hwnd), 96) : 0;
        const auto width = bar->right - bar->left - 2 * inset;
        if (width < 32) return false;
        const auto offset = static_cast<LONG>(std::lround(position / duration * width));
        POINT p{(std::min)(bar->left + inset + offset, bar->right - 1), bar->top + (bar->bottom - bar->top) / 2};
        RECT client{};
        if (IsIconic(hwnd)) {
            if (!Frame(hwnd, client) || !PtInRect(&client, p)) return false;
            p.x -= client.left;
            p.y -= client.top;
        } else if (!ScreenToClient(hwnd, &p) || !GetClientRect(hwnd, &client) || !PtInRect(&client, p)) return false;
        if (p.x > 32767 || p.y > 32767 || !StillCurrent(player) || !active() ||
            (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return false;
        const auto send = [&](UINT msg, WPARAM key) {
            DWORD_PTR result = 0;
            return SendMessageTimeoutW(hwnd, msg, key, MAKELPARAM(p.x, p.y),
                SMTO_BLOCK | SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 200, &result) != 0;
        };
        if (!send(WM_MOUSEMOVE, 0) || !active()) return false;
        const bool down = send(WM_LBUTTONDOWN, MK_LBUTTON);
        const bool up = send(WM_LBUTTONUP, 0);
        return down && up;
    }
};
} // namespace lume::platform::windows
