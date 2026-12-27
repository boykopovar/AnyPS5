#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace NKWebKit {

struct DecodedDocument {
    std::u16string encoding;
    bool usesDefaultEncoding = false;
    bool hasByteOrderMark = false;
    std::optional<std::u16string> text;
    std::u16string_view knownEncoding{};
    bool isReadAtEnd = false;
};

DecodedDocument DecodeDocument(std::span<const std::uint8_t> bytes, const std::u16string& encoding, const std::u16string& defaultEncoding, bool isMarkup);
const void* QueryEncodingOf(std::u16string_view knownEncoding);

}  // namespace NKWebKit
