#include <iostream>
#include "platform/windows/account/http.h"
#include "core/application_settings/application_settings.h"
#include <winhttp.h>
#include <cstdlib>
using namespace lume::account;
using namespace lume::platform::windows::account;
void Expect(bool ok, const char* why) { if (!ok) { std::cerr << why << '\n'; std::exit(1); } }
int main() {
    Expect(MayRetryDirect(ERROR_WINHTTP_CANNOT_CONNECT), "dead default proxy can retry direct");
    Expect(MayRetryDirect(ERROR_WINHTTP_AUTODETECTION_FAILED), "auto proxy failure");
    Expect(!MayRetryDirect(ERROR_WINHTTP_SECURE_FAILURE), "TLS validation failure not bypassed");
    Expect(!MayRetryDirect(ERROR_WINHTTP_TIMEOUT), "ambiguous POST timeout not replayed");
    HttpRequest read;
    for (const auto target : {Target::Discovery, Target::Jwks, Target::Userinfo, Target::Device, Target::ProfileRead}) {
        read.target = target;
        Expect(MayRetryAccountRead(read, ERROR_WINHTTP_TIMEOUT) && MayRetryAccountRead(read, ERROR_WINHTTP_CONNECTION_ERROR),
            "only interrupted account reads can retry in place");
        Expect(!MayRetryAccountRead(read, ERROR_WINHTTP_SECURE_FAILURE), "TLS errors never trigger an account retry");
    }
    for (const auto target : {Target::WallpaperTicket, Target::MembershipStatus, Target::MembershipCheckout, Target::Token}) {
        read.target = target;
        Expect(!MayRetryAccountRead(read, ERROR_WINHTTP_TIMEOUT), "no replay of ticket, payment or grant requests");
    }
    read.target = Target::Device;
    read.method = "POST";
    Expect(!MayRetryAccountRead(read, ERROR_WINHTTP_CONNECTION_ERROR), "device registration never retries after a dropped reply");
    read.headers["x-lume-device-id"] = "fixture-device";
    read.headers["x-lume-version"] = lume::application_settings::CurrentVersion;
    Expect(ValidAccountHeaders(read), "allow the product version on a device request");
    for (const auto target : {Target::ProfileRead, Target::WallpaperGrant, Target::MembershipStatus, Target::Token}) {
        read.target = target;
        Expect(!ValidAccountHeaders(read), "the account adapter never forwards a version to other targets");
    }
    read.target = Target::Device;
    for (const auto version : {"0.0.0", "1.0.0\r\nother: value", ""}) {
        read.headers["x-lume-version"] = version;
        Expect(!ValidAccountHeaders(read), "reject version overrides even on a device request");
    }
    WinHttpTransport http;
    Cancellation cancel;
    HttpRequest request; request.target = Target::Token; request.url = "http://evil.example"; request.method = "POST";
    bool rejected = false;
    try { http.Send(request, cancel); } catch (const Failure& e) { rejected = e.code == Error::InvalidTarget; }
    Expect(rejected, "HTTP adapter validates before touching network");
    request.url = std::string(Issuer) + "/api/login/oauth/access_token";
    cancel.Cancel(); rejected = false;
    try { http.Send(request, cancel); } catch (const Failure& e) { rejected = e.code == Error::Cancelled; }
    Expect(rejected, "pre-cancelled HTTP never sends");
    std::cout << "HTTP security policy passed without network\n";
}
