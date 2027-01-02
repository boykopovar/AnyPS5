#pragma once

#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>

namespace NKWebKit::ContentPolicy {

inline WtfAbi::String StringOf(const WtfAbi::StringView& view) {
    void* characters = nullptr;
    WtfAbi::String string(WtfAbi::CreateUninitialized(view.length, view.is8Bit, characters));
    if (view.length) std::memcpy(characters, view.data, view.length * (view.is8Bit ? sizeof(char) : sizeof(char16_t)));
    return string;
}

inline std::u16string UnitsOf(const WtfAbi::StringView& view) {
    std::u16string units(view.length, u'\0');
    for (unsigned index = 0; index < view.length; ++index) units[index] = WtfAbi::CodeUnitAt(view, index);
    return units;
}

inline std::string LowercaseAscii(const WtfAbi::StringView& view) {
    std::string text(view.length, '\0');
    for (unsigned index = 0; index < view.length; ++index) text[index] = static_cast<char>(WtfAbi::ToASCIILower(WtfAbi::CodeUnitAt(view, index)));
    return text;
}

inline bool IsSpace(char16_t unit) {
    return unit == ' ' || (unit >= '\t' && unit <= '\r');
}

inline bool IsNotSpace(char16_t unit) {
    return !IsSpace(unit);
}

inline bool IsHTMLSpace(char16_t unit) {
    return IsSpace(unit) && unit != '\v';
}

inline bool IsNotHTMLSpace(char16_t unit) {
    return !IsHTMLSpace(unit);
}

inline bool IsDigit(char16_t unit) {
    return unit >= '0' && unit <= '9';
}

inline bool IsLetter(char16_t unit) {
    return (unit >= 'a' && unit <= 'z') || (unit >= 'A' && unit <= 'Z');
}

inline bool IsNameUnit(char16_t unit) {
    return IsLetter(unit) || IsDigit(unit) || unit == '-';
}

class Cursor {
public:
    explicit Cursor(const WtfAbi::StringView& view)
        : m_view(view) {}

    unsigned Position() const { return m_position; }
    unsigned Remaining() const { return m_view.length - m_position; }
    bool AtEnd() const { return !Remaining(); }
    bool IsAt(char16_t unit, unsigned offset = 0) const { return offset < Remaining() && WtfAbi::CodeUnitAt(m_view, m_position + offset) == unit; }

    WtfAbi::StringView Between(unsigned start, unsigned end) const {
        const auto* const characters = static_cast<const char*>(m_view.data);
        return {characters + start * (m_view.is8Bit ? sizeof(char) : sizeof(char16_t)), end - start, m_view.is8Bit};
    }
    WtfAbi::StringView From(unsigned start) const { return Between(start, m_position); }
    WtfAbi::StringView Rest() const { return Between(m_position, m_view.length); }

    void SkipCount(unsigned count) { m_position += count; }
    template<typename TPredicate>
    void SkipWhile(TPredicate predicate) {
        while (!AtEnd() && predicate(WtfAbi::CodeUnitAt(m_view, m_position))) ++m_position;
    }
    void SkipUntil(char16_t end) {
        SkipWhile([end](char16_t unit) { return unit != end; });
    }
    template<typename TPredicate>
    bool SkipOne(TPredicate predicate) {
        if (AtEnd() || !predicate(WtfAbi::CodeUnitAt(m_view, m_position))) return false;
        ++m_position;
        return true;
    }
    bool Skip(char16_t expected) {
        return SkipOne([expected](char16_t unit) { return unit == expected; });
    }
    bool SkipWord(std::string_view lowercaseWord) {
        if (!WtfAbi::StartsWithLettersIgnoringASCIICase(Rest(), lowercaseWord)) return false;
        m_position += static_cast<unsigned>(lowercaseWord.size());
        return true;
    }

private:
    WtfAbi::StringView m_view;
    unsigned m_position{};
};

}  // namespace NKWebKit::ContentPolicy
