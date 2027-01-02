#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace NKWebKit {

enum class Encoding { Unknown, Windows1252, Utf8, Utf16LittleEndian, Utf16BigEndian };

struct DocumentEncoding {
    std::u16string name;
    Encoding decodedAs = Encoding::Unknown;
    bool isDefault = false;
    bool isSupported = true;
};

class Utf8Reader {
public:
    std::u16string Read(std::span<const std::uint8_t> bytes, bool isComplete);

private:
    std::array<std::uint8_t, 4> held{};
    std::size_t heldLength = 0;
};

class DocumentDecoder {
public:
    DocumentDecoder(std::u16string encoding, std::u16string defaultEncoding, bool isMarkup);
    ~DocumentDecoder();

    std::u16string Read(std::span<const std::uint8_t> bytes, bool isComplete);
    const DocumentEncoding& KnownEncoding() const { return encoding; }
    bool HasDecided() const { return hasDecided; }

private:
    class MetaSearch;

    void useMark(std::span<const std::uint8_t> bytes);
    bool useDeclared(std::span<const std::uint8_t> bytes, std::span<const std::uint8_t> piece);
    void use(std::u16string declared);

    DocumentEncoding encoding;
    bool isMarkup;
    bool hasCheckedMark = false;
    bool hasDecided = false;
    std::size_t seenLength = 0;
    std::size_t readLength = 0;
    Utf8Reader utf8;
    std::unique_ptr<MetaSearch> metaSearch;
};

struct DecodedSheet {
    std::u16string encoding;
    std::optional<std::u16string> text;
};

DecodedSheet DecodeSheet(std::span<const std::uint8_t> bytes, const std::u16string& encoding, const std::u16string& defaultEncoding);
std::optional<std::u16string> DecodePlainAscii(std::span<const std::uint8_t> bytes, std::u16string_view encoding);
std::optional<std::u16string> Decode(std::span<const std::uint8_t> bytes, Encoding encoding);
std::string Encode(std::u16string_view text, std::u16string_view knownEncoding);
std::u16string_view KnownNameOf(Encoding encoding);
const void* QueryEncodingOf(std::u16string_view knownEncoding);

}  // namespace NKWebKit
