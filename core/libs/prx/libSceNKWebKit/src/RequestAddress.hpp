#pragma once

#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace NKWebKit {

struct RequestURL {
    WebCoreAbi::OwnedUrl url;
    std::string text;
    std::string scheme;
    std::string host;
    std::optional<std::uint16_t> port;
    bool isValid;
};

std::string Text(const WtfAbi::StringView& view);
std::string Latin1Bytes(const WtfAbi::StringView& view);
RequestURL ParseURL(const std::string& text, const WtfAbi::URL& base = {});
bool IsOfNetwork(const RequestURL& url);
WebCoreAbi::OwnedUrl WithoutSignIn(WebCoreAbi::OwnedUrl url);
std::string WithoutSignIn(const std::string& address);

}  // namespace NKWebKit
