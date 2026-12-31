#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace NKWebKit::Css {

constexpr char16_t ReplacementCharacter = 0xfffd;

constexpr bool IsAscii(char32_t unit) { return unit < 0x80; }
constexpr bool IsAsciiDigit(char32_t unit) { return unit >= '0' && unit <= '9'; }
constexpr bool IsAsciiAlpha(char32_t unit) { return (unit | 0x20) >= 'a' && (unit | 0x20) <= 'z'; }
constexpr bool IsAsciiHexDigit(char32_t unit) { return IsAsciiDigit(unit) || ((unit | 0x20) >= 'a' && (unit | 0x20) <= 'f'); }
constexpr char16_t ToAsciiLower(char16_t unit) { return unit >= 'A' && unit <= 'Z' ? unit | 0x20 : unit; }
constexpr bool IsNewLine(char16_t unit) { return unit == '\r' || unit == '\n' || unit == '\f'; }
constexpr bool IsSpace(char16_t unit) { return unit == ' ' || unit == '\t' || IsNewLine(unit); }
constexpr bool IsNameStart(char32_t unit) { return IsAsciiAlpha(unit) || unit == '_' || !IsAscii(unit); }
constexpr bool IsNameUnit(char32_t unit) { return IsNameStart(unit) || IsAsciiDigit(unit) || unit == '-'; }

struct TextView : WtfAbi::StringView {
    constexpr TextView() : WtfAbi::StringView{nullptr, 0, true} {}
    constexpr TextView(const WtfAbi::StringView& view) : WtfAbi::StringView(view) {}
    explicit TextView(const WtfAbi::String& string) : WtfAbi::StringView(WtfAbi::ViewOf(string.impl)) {}
    explicit TextView(std::string_view latin1) : WtfAbi::StringView{latin1.data(), static_cast<unsigned>(latin1.size()), true} {}
    explicit TextView(std::u16string_view units) : WtfAbi::StringView{units.data(), static_cast<unsigned>(units.size()), false} {}

    char16_t operator[](unsigned index) const {
        return is8Bit ? static_cast<const unsigned char*>(data)[index] : static_cast<const char16_t*>(data)[index];
    }
    bool IsEmpty() const { return !length; }
    TextView Part(unsigned start, unsigned count = ~0u) const {
        start = std::min(start, length);
        count = std::min(count, length - start);
        return WtfAbi::StringView{static_cast<const unsigned char*>(data) + std::size_t{start} * (is8Bit ? 1 : 2), count, is8Bit};
    }
    std::u16string Units() const {
        if (!is8Bit) return {static_cast<const char16_t*>(data), length};
        const auto* characters = static_cast<const unsigned char*>(data);
        return {characters, characters + length};
    }
};

bool operator==(const TextView& left, const TextView& right);
bool EqualsIgnoringAsciiCase(const TextView& text, std::string_view lowercase);

}
