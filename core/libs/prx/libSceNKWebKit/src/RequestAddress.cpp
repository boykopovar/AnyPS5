#include "prx/libSceNKWebKit/src/RequestAddress.hpp"

#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <utility>

namespace NKWebKit {

std::string Text(const WtfAbi::StringView& view) {
    std::u16string text;
    text.reserve(view.length);
    for (unsigned index = 0; index < view.length; ++index) text.push_back(WtfAbi::CodeUnitAt(view, index));
    return EncodeUtf8(text);
}

std::string Latin1Bytes(const WtfAbi::StringView& view) {
    std::string bytes;
    bytes.reserve(view.length);
    for (unsigned index = 0; index < view.length; ++index) {
        const auto unit = WtfAbi::CodeUnitAt(view, index);
        bytes.push_back(unit > 0xff ? '?' : static_cast<char>(unit));
    }
    return bytes;
}

RequestURL ParseURL(const std::string& text, const WtfAbi::URL& base) {
    const WtfAbi::String input = _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(text.c_str()));
    WebCoreAbi::OwnedUrl parsed;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&parsed, &base, &input, nullptr);
    auto address = Text(WtfAbi::ViewOf(parsed.impl));
    auto scheme = Text(_ZNK3WTF3URL8protocolEv(&parsed));
    auto host = Text(_ZNK3WTF3URL4hostEv(&parsed));
    const auto port = WtfAbi::PortOf(parsed);
    const bool isValid = (parsed.bits & 1) != 0;
    return {std::move(parsed), std::move(address), std::move(scheme), std::move(host), port, isValid};
}

bool IsOfNetwork(const RequestURL& url) {
    return url.scheme == "http" || url.scheme == "https";
}

WebCoreAbi::OwnedUrl WithoutSignIn(WebCoreAbi::OwnedUrl url) {
    _ZN3WTF3URL17removeCredentialsEv(&url);
    return url;
}

std::string WithoutSignIn(const std::string& address) {
    return Text(WtfAbi::ViewOf(WithoutSignIn(ParseURL(address).url).impl));
}

}  // namespace NKWebKit
