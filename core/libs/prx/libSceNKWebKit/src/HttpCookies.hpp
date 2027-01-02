#pragma once

#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/SessionCookieJar.hpp"

#include <string>

namespace NKWebKit {

void StoreCookies(WebCoreAbi::SessionCookieJar& jar, const WtfAbi::URL& url, const HttpResponse& response);
std::string CookieHeader(const WebCoreAbi::SessionCookieJar& jar, const WtfAbi::URL& url);

}  // namespace NKWebKit
