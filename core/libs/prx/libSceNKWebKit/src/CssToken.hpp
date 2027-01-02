#pragma once

#include "prx/libSceNKWebKit/src/CssText.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace NKWebKit::Css {

enum class TokenType : std::uint8_t {
    Ident,
    Function,
    AtKeyword,
    Hash,
    Url,
    BadUrl,
    UnicodeRange,
    Delimiter,
    Number,
    Percentage,
    Dimension,
    IncludeMatch,
    DashMatch,
    PrefixMatch,
    SuffixMatch,
    SubstringMatch,
    Column,
    Whitespace,
    CommentOpen,
    CommentClose,
    Colon,
    Semicolon,
    Comma,
    LeftParenthesis,
    RightParenthesis,
    LeftBracket,
    RightBracket,
    LeftBrace,
    RightBrace,
    String,
    BadString,
    EndOfFile,
    Comment
};

enum class BlockType : std::uint8_t { None, Start, End };
enum class NumericSign : std::uint8_t { None, Plus, Minus };
enum class NumericType : std::uint8_t { Integer, Number };
enum class HashType : std::uint8_t { Id, Unrestricted };

class Token {
public:
    explicit Token(TokenType kind, BlockType block = BlockType::None);
    Token(TokenType kind, const TextView& text, BlockType block = BlockType::None);
    static Token OfDelimiter(char16_t unit);
    static Token OfHash(HashType hash, const TextView& text);
    static Token OfNumber(double number, NumericType kind, NumericSign sign, const TextView& originalText);

    void ConvertToDimension(const TextView& unitText);
    void ConvertToPercentage();

    TokenType Type() const { return static_cast<TokenType>(type); }
    BlockType Block() const { return static_cast<BlockType>(blockType); }
    TextView Value() const { return WtfAbi::StringView{valueData, valueLength, valueIs8Bit != 0}; }
    TextView UnitText() const { return Value().Part(nonUnitPrefixLength); }
    char16_t DelimiterUnit() const { return delimiter; }
    bool IsDelimiter(char16_t unit) const { return Type() == TokenType::Delimiter && delimiter == unit; }
    HashType Hash() const { return static_cast<HashType>(hashType); }
    NumericSign Sign() const { return static_cast<NumericSign>(numericSign); }
    NumericType Numeric() const { return static_cast<NumericType>(numericType); }
    double Number() const { return numericValue; }

private:
    void setText(const TextView& text);

    std::uint32_t type : 6;
    std::uint32_t blockType : 2;
    std::uint32_t numericType : 1;
    std::uint32_t numericSign : 2;
    std::uint32_t nonUnitPrefixLength : 4;
    std::uint32_t valueIs8Bit : 1;
    std::uint32_t valueLength;
    const void* valueData;
    union {
        char16_t delimiter;
        std::uint32_t hashType;
        double numericValue;
    };
};

static_assert(sizeof(Token) == 24);

class TokenRange {
public:
    TokenRange(const Token* begin, const Token* end) : first(begin), last(end) {}
    explicit TokenRange(const std::vector<Token>& tokens) : TokenRange(tokens.data(), tokens.data() + tokens.size()) {}

    static const Token& EndToken();

    bool AtEnd() const { return first == last; }
    const Token* Begin() const { return first; }
    const Token* End() const { return last; }
    const Token& Peek(unsigned offset = 0) const { return offset < static_cast<std::size_t>(last - first) ? first[offset] : EndToken(); }
    const Token& Consume() { return first == last ? EndToken() : *first++; }
    const Token& ConsumeIncludingWhitespace();
    void ConsumeWhitespace();
    TokenRange ConsumeBlock();
    void ConsumeComponentValue();

private:
    unsigned skipComponentValue();

    const Token* first;
    const Token* last;
};

static_assert(sizeof(TokenRange) == 16);

}
