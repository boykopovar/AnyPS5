#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit {

struct DocumentText {
    std::optional<std::u16string> title;
    bool usesDefaultEncoding = false;
    bool isReadAtEnd = false;
};

DocumentText ReadDocument(const std::vector<std::uint8_t>& bytes, const std::optional<std::u16string>& encoding, const std::string& caller);
void CheckStyle(std::u16string_view style, const std::string& caller);
void CheckDefaultEncoding(const std::u16string& encoding, const std::string& caller);

}  // namespace NKWebKit
