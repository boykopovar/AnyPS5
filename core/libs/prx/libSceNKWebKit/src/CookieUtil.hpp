#pragma once

#include "prx/libSceNKWebKit/src/CookieAbi.hpp"

#include <optional>

namespace NKWebKit::WebCoreAbi {

std::optional<Cookie> ParseCookieHeader(const WtfAbi::String& cookieLine);

}  // namespace NKWebKit::WebCoreAbi
