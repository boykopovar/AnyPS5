#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace NKWebKit {

enum class Encoding { Unknown, Windows1252, Utf8, Utf16LittleEndian, Utf16BigEndian };

struct DecodedDocument {
    std::u16string encoding;
    bool usesDefaultEncoding = false;
    bool hasByteOrderMark = false;
    std::optional<std::u16string> text;
    Encoding decodedAs = Encoding::Unknown;
    bool isReadAtEnd = false;
};

std::optional<std::u16string> Decode(std::span<const std::uint8_t> bytes, Encoding encoding);
std::string Encode(std::u16string_view text, std::u16string_view knownEncoding);
std::optional<std::u16string> DecodePlainAscii(std::span<const std::uint8_t> bytes, std::u16string_view encoding);
DecodedDocument DecodeDocument(std::span<const std::uint8_t> bytes, const std::u16string& encoding, const std::u16string& defaultEncoding, bool isMarkup);
std::u16string_view KnownNameOf(Encoding encoding);
const void* QueryEncodingOf(std::u16string_view knownEncoding);

}  // namespace NKWebKit
