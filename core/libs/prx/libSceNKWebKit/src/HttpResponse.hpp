#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit {

std::string_view StripSpace(std::string_view text);
bool EqualsIgnoringAsciiCase(std::string_view text, std::string_view other);
std::u16string Latin1Text(std::string_view text);

struct HttpResponse {
    std::int32_t statusCode = 0;
    std::int64_t expectedLength = -1;
    std::int64_t serverAuthentication = 0;
    std::int64_t proxyAuthentication = 0;
    std::vector<std::string> headers;

    std::string Header(std::string_view name) const;
    std::string JoinedHeader(std::string_view name) const;
    bool IsRedirect() const;
    bool HasEmptyLocation() const;
    bool IsAttachment() const;
    std::string MimeType() const;
    std::u16string Encoding() const;
    std::u16string ContentLanguage() const;
    std::string ContentEncoding() const;
    std::optional<std::u16string> SuggestedFilename() const;
};

}  // namespace NKWebKit
