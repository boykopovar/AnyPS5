#pragma once

#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/NetworkProcess.hpp"
#include "prx/libSceNKWebKit/src/SessionCookieJar.hpp"

#include <string>
#include <string_view>

namespace NKWebKit {

void StoreCookies(WebCoreAbi::SessionCookieJar& jar, const WtfAbi::URL& url, const HttpResponse& response);
void StoreCookieOfProgram(NetworkSession& session, const std::string& hostname, std::u16string_view text);
std::string CookieHeader(const WebCoreAbi::SessionCookieJar& jar, const WtfAbi::URL& url);

}  // namespace NKWebKit
