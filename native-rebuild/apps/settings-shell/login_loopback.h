#pragma once
#include <winsock2.h>
#include <windows.h>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <string_view>

namespace lume::remake {
// Owned by the settings window. All calls and callback delivery run on its UI thread.
class LoginLoopback final {
public:
    LoginLoopback() = default;
    ~LoginLoopback() { Stop(); }
    LoginLoopback(const LoginLoopback&) = delete;
    LoginLoopback& operator=(const LoginLoopback&) = delete;

    std::uint16_t Start(HWND window, UINT message);
    void SetLanguage(std::string_view language);
    void Stop();
    bool Active() const { return listener_ != INVALID_SOCKET; }
    void Handle(WPARAM socketId, LPARAM event, const std::function<bool(std::wstring_view)>& accept);

private:
    struct Client { SOCKET socket; std::string request; };
    std::deque<Client> clients_;
    HWND window_ = nullptr;
    UINT message_ = 0;
    SOCKET listener_ = INVALID_SOCKET;
    std::string host_;
    std::string success_;
};
}
