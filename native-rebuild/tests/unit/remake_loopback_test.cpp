#include "apps/settings-shell/login_loopback.h"
#include <cstdlib>
#include <iostream>

namespace {
constexpr UINT CallbackMessage = WM_APP + 44;

void Check(bool ok, const char* why) {
    if (!ok) {
        std::cerr << why << '\n';
        std::exit(1);
    }
}

SOCKET Connect(std::uint16_t port) {
    const SOCKET client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    Check(client != INVALID_SOCKET && connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
          "connect to local listener");
    u_long nonblocking = 1;
    Check(ioctlsocket(client, FIONBIO, &nonblocking) == 0, "nonblocking client");
    return client;
}
}

int main() {
    WSADATA data{};
    Check(WSAStartup(MAKEWORD(2, 2), &data) == 0, "client winsock");
    HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    Check(window != nullptr, "message-only window");
    lume::remake::LoginLoopback receiver;
    const auto port = receiver.Start(window, CallbackMessage);
    Check(port && receiver.Active(), "listener start");
    const std::string host = "127.0.0.1:" + std::to_string(port);
    const std::string path = "/login?code=test&state=ok";
    const std::string callback = "http://" + host + path;
    const auto idle = Connect(port);
    int attempts = 0;
    const auto pump = [&] {
        MSG message{};
        while (PeekMessageW(&message, window, CallbackMessage, CallbackMessage, PM_REMOVE)) {
            receiver.Handle(message.wParam, message.lParam, [&](std::wstring_view uri) {
                ++attempts;
                return uri == std::wstring(callback.begin(), callback.end());
            });
        }
    };
    const auto submit = [&](const std::string& request) {
        const auto client = Connect(port);
        const auto length = static_cast<int>(request.size());
        Check(send(client, request.data(), 5, 0) == 5, "partial write");
        pump();
        Check(send(client, request.data() + 5, length - 5, 0) == length - 5, "complete request");
        std::string response;
        const auto deadline = GetTickCount64() + 3000;
        while (GetTickCount64() < deadline) {
            pump();
            char bytes[1024];
            const int n = recv(client, bytes, sizeof(bytes), 0);
            if (!n) break;
            if (n > 0) response.append(bytes, static_cast<std::size_t>(n));
            else {
                Check(WSAGetLastError() == WSAEWOULDBLOCK, "receive result");
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
            }
        }
        closesocket(client);
        return response;
    };
    const auto request = "GET " + path + " HTTP/1.1\r\nHost: ";
    const auto suffix = host + "\r\n\r\n";
    for (const auto& invalid : {
            request + "localhost\r\n\r\n",
            request + host + "\r\nHost: " + suffix,
            "GET /wrong?code=test HTTP/1.1\r\nHost: " + suffix,
            "POST " + path + " HTTP/1.1\r\nHost: " + suffix,
            "GET /login?code=" + std::string(8192, 'a') + " HTTP/1.1\r\nHost: " + suffix}) {
        Check(submit(invalid).find("HTTP/1.1 400") == 0, "invalid route rejected");
        Check(attempts == 0 && receiver.Active(), "invalid route cannot reach account session");
    }
    Check(submit("GET /login?code=test&state=bad HTTP/1.1\r\nHost: " + suffix).find("HTTP/1.1 400") == 0 &&
          attempts == 1 && receiver.Active(), "rejected callback leaves listener available");
    const auto success = submit(request + suffix);
    Check(success.find("HTTP/1.1 200") == 0 && success.find("code=test") == std::string::npos &&
          attempts == 2 && !receiver.Active(), "accepted callback closes listener and omits query");
    closesocket(idle);
    Check(receiver.Start(window, CallbackMessage) != 0, "restart after success");
    receiver.Stop();
    Check(!receiver.Active(), "cancel login closes listener");
    DestroyWindow(window);
    WSACleanup();
    std::cout << "Remake loopback callback passed\n";
}
