#include "prx/libSceNKWebKit/src/SessionState.hpp"

#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include <cstring>

namespace NKWebKit {

namespace {

template<typename Characters>
WtfAbi::String CopyString(const Characters& text) {
    void* characters = nullptr;
    auto* const impl = WtfAbi::CreateUninitialized(static_cast<unsigned>(text.size()), sizeof(typename Characters::value_type) == 1, characters);
    std::memcpy(characters, text.data(), text.size() * sizeof(typename Characters::value_type));
    return WtfAbi::String(impl);
}

SessionText TextOf(const WtfAbi::StringView& view) {
    if (view.is8Bit) return std::string(static_cast<const char*>(view.data), view.length);
    return std::u16string(static_cast<const char16_t*>(view.data), view.length);
}

}  // namespace

SessionText SessionTextOfAddress(const std::string& address) {
    auto characters = DecodeUtf8(address.data(), address.size()).value_or(std::u16string());
    if (characters.size() == address.size()) return address;
    return characters;
}

SessionText ParseSessionAddress(const SessionText& address) {
    const auto* const latin1 = std::get_if<std::string>(&address);
    const auto* const utf16 = std::get_if<std::u16string>(&address);
    if ((!latin1 || latin1->empty()) && (!utf16 || utf16->empty())) return address;
    const WtfAbi::URL base{};
    const auto input = latin1 ? CopyString(*latin1) : CopyString(*utf16);
    WtfAbi::URL parsed{};
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&parsed, &base, &input, nullptr);
    const WtfAbi::String owner(parsed.impl);
    return TextOf(WtfAbi::ViewOf(parsed.impl));
}

std::optional<SessionHistory> ReadSessionState(const Data& data) {
    auto history = DecodeSessionHistory(data.bytes, ProgramWebKitVersion());
    if (history) history->provisionalURL = ParseSessionAddress(history->provisionalURL);
    return history;
}

Retained<Data> EncodeSessionState(const SessionHistory& history) {
    return Make<Data>(EncodeSessionHistory(history, ProgramWebKitVersion()));
}

}  // namespace NKWebKit

extern "C" {

const void* APS5_VABI WKSessionStateCreateFromData(const void* data) {
    if (!data) return nullptr;
    auto history = NKWebKit::ReadSessionState(*NKWebKit::Cast<NKWebKit::Data>(data, __func__));
    if (!history) return nullptr;
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::SessionState>(std::move(*history)));
}

const void* APS5_VABI WKSessionStateCopyData(const void* sessionState) {
    if (!sessionState) return nullptr;
    return NKWebKit::ToRef(NKWebKit::EncodeSessionState(NKWebKit::Cast<NKWebKit::SessionState>(sessionState, __func__)->history));
}

}
