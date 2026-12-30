#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace NKWebKit::Html {

enum class MatchResult { DidNotMatch, DidMatch, NotEnoughCharacters };

class InputStream {
public:
    void Append(std::u16string_view text);
    void Close();

    bool IsClosed() const { return isClosed; }
    bool IsEmpty() const { return position == text.size(); }
    std::size_t Length() const { return text.size() - position; }
    char16_t Current() const { return IsEmpty() ? u'\0' : text[position]; }
    bool IsAtEndOfFile() const { return isClosed && Length() == 1; }

    void Advance() { if (!IsEmpty()) ++position; }
    void PushBack(std::size_t count) { position -= count; }
    MatchResult AdvancePast(std::string_view literal);
    MatchResult AdvancePastIgnoringCase(std::string_view lowercaseLetters);

private:
    template <typename TEqual>
    MatchResult advancePast(std::string_view literal, TEqual equal);

    std::u16string text;
    std::size_t position{0};
    bool isClosed{false};
};

class InputPreprocessor {
public:
    char16_t Current() const { return current; }
    bool Peek(InputStream& source, bool skipNullCharacters);
    bool Advance(InputStream& source, bool skipNullCharacters);

private:
    char16_t current{0};
    bool skipNextNewline{false};
};

}
