// WSAAsyncSelect integrates socket events with the existing Win32 message pump.
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include "apps/settings-shell/login_loopback.h"
#include "apps/settings-shell/settings_text.h"
#include <algorithm>

namespace lume::remake {
namespace {
constexpr std::size_t MaxRequest = 16 * 1024;
constexpr std::size_t MaxClients = 8;
constexpr std::string_view SuccessPrefix =
    "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
    "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
    "Content-Security-Policy: default-src 'none'; frame-ancestors 'none'\r\nConnection: close\r\n\r\n"
    "<!doctype html><html lang=";
constexpr std::string_view Rejected =
    "HTTP/1.1 400 Bad Request\r\nCache-Control: no-store\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";

std::wstring Callback(std::string_view request, const std::string& host) {
    const auto end = request.find("\r\n");
    if (end == request.npos || request.find("\r\n\r\n") != request.size() - 4) return {};
    const auto line = request.substr(0, end);
    constexpr std::string_view prefix = "GET /login?", suffix = " HTTP/1.1";
    if (line.size() <= prefix.size() + suffix.size() || line.substr(0, prefix.size()) != prefix ||
        line.substr(line.size() - suffix.size()) != suffix)
        return {};
    const auto target = line.substr(4, line.size() - 4 - suffix.size());
    if (target.size() + host.size() + 7 > 8192) return {};
    for (unsigned char ch : target)
        if (ch <= ' ' || ch >= 127 || ch == '#' || ch == '\\') return {};

    bool foundHost = false;
    request.remove_prefix(end + 2);
    while (request != "\r\n") {
        const auto next = request.find("\r\n");
        if (next == request.npos) return {};
        const auto field = request.substr(0, next);
        const auto separator = field.find(':');
        if (!separator || separator == field.npos) return {};
        for (unsigned char ch : field)
            if ((ch < 32 && ch != '\t') || ch == 127) return {};
        std::string key(field.substr(0, separator));
        if (key.find_first_of(" \t") != key.npos) return {};
        auto value = field.substr(separator + 1);
        const auto start = value.find_first_not_of(" \t");
        if (start != value.npos) value = value.substr(start, value.find_last_not_of(" \t") + 1 - start);
        if (_stricmp(key.c_str(), "host") == 0) {
            if (foundHost || value != host) return {};
            foundHost = true;
        } else if (_stricmp(key.c_str(), "transfer-encoding") == 0 ||
                   (_stricmp(key.c_str(), "content-length") == 0 && value != "0")) return {};
        request.remove_prefix(next + 2);
    }
    if (!foundHost) return {};
    const auto uri = "http://" + host + std::string(target);
    return {uri.begin(), uri.end()};
}
}

void LoginLoopback::SetLanguage(std::string_view language) {
    const auto code = language == "en" ? "en" : language == "zh-TW" ? "zh-TW" : "zh-CN";
    success_.assign(SuccessPrefix);
    success_.append(code).append("><meta charset=utf-8><title>Lume</title><p>");
    success_.append(labels::LoginReceived(code)).append("</p></html>");
}

std::uint16_t LoginLoopback::Start(HWND window, UINT message) {
    Stop();
    if (success_.empty()) SetLanguage("zh-CN");
    WSADATA data{};
    if (!window || message < WM_APP || WSAStartup(MAKEWORD(2, 2), &data) != 0) return 0;
    window_ = window;
    message_ = message;
    listener_ = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    const BOOL exclusive = TRUE;
    if (!Active() || setsockopt(listener_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
            reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0 ||
        bind(listener_, reinterpret_cast<sockaddr*>(&address), size) != 0 ||
        getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
        listen(listener_, SOMAXCONN) != 0 ||
        WSAAsyncSelect(listener_, window_, message_, FD_ACCEPT) != 0) {
        Stop();
        return 0;
    }
    const auto port = ntohs(address.sin_port);
    host_ = "127.0.0.1:" + std::to_string(port);
    return port;
}

void LoginLoopback::Stop() {
    if (!window_) return;
    for (auto& client : clients_) closesocket(client.socket);
    clients_.clear();
    if (Active()) closesocket(listener_);
    listener_ = INVALID_SOCKET;
    window_ = nullptr;
    WSACleanup();
}

void LoginLoopback::Handle(WPARAM socketId, LPARAM event, const std::function<bool(std::wstring_view)>& accept) {
    if (!Active()) return;
    const auto kind = WSAGETSELECTEVENT(event);
    if (socketId == listener_ && kind == FD_ACCEPT) {
        const SOCKET incoming = ::accept(listener_, nullptr, nullptr);
        if (incoming == INVALID_SOCKET) return;
        if (WSAAsyncSelect(incoming, window_, message_, FD_READ | FD_CLOSE) != 0) {
            closesocket(incoming);
            return;
        }
        // Browsers can preconnect without sending anything. Keep space for the actual redirect.
        if (clients_.size() == MaxClients) {
            closesocket(clients_.front().socket);
            clients_.pop_front();
        }
        clients_.push_back({incoming, {}});
        return;
    }
    if (kind != FD_READ && kind != FD_CLOSE) return;
    const auto it = std::find_if(clients_.begin(), clients_.end(),
        [socketId](const Client& client) { return client.socket == socketId; });
    if (it == clients_.end()) return;
    char bytes[4096];
    const int n = recv(it->socket, bytes, sizeof(bytes), 0);
    if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) return;
    std::wstring uri;
    if (n > 0 && it->request.size() + n <= MaxRequest) {
        it->request.append(bytes, static_cast<std::size_t>(n));
        if (it->request.find("\r\n\r\n") == std::string::npos && it->request.size() < MaxRequest) return;
        uri = Callback(it->request, host_);
    }
    const auto client = it->socket;
    clients_.erase(it);
    const bool received = !uri.empty() && accept && accept(uri);
    const auto response = received ? std::string_view(success_) : Rejected;
    if (n > 0) send(client, response.data(), static_cast<int>(response.size()), 0);
    closesocket(client);
    if (received) Stop();
}
}
