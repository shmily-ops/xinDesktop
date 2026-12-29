#pragma once
#include "core/account/ports.h"
#include <memory>
#include <windows.h>
namespace lume::platform::windows::account {
bool ValidAccountHeaders(const lume::account::HttpRequest&) noexcept;
bool MayRetryDirect(DWORD error) noexcept;
bool MayRetryAccountRead(const lume::account::HttpRequest&, DWORD error) noexcept;
class WinHttpTransport final : public lume::account::ITransport {
public:
    WinHttpTransport();
    ~WinHttpTransport() override;
    bool SupportsConcurrentGet() const noexcept override { return true; }
    lume::account::HttpResponse Send(const lume::account::HttpRequest&, const lume::account::Cancellation&) override;
private:
    struct Sessions;
    std::unique_ptr<Sessions> sessions_;
};
}
