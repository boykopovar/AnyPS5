#pragma once

#include "prx/libSceNKWebKit/src/CssToken.hpp"

#include <string>
#include <utility>
#include <vector>

namespace NKWebKit::Css {

class Tokenizer {
public:
    explicit Tokenizer(const WtfAbi::String& source);
    Tokenizer(const Tokenizer&) = delete;
    Tokenizer& operator=(const Tokenizer&) = delete;

    TokenRange Range() const { return TokenRange(tokens); }
    std::vector<WtfAbi::String> TakeStrings() { return std::exchange(strings, {}); }

private:
    char16_t peek(unsigned lookahead = 0) const { return position + std::size_t{lookahead} < text.length ? text[position + lookahead] : u'\0'; }
    char16_t consume();
    bool consumeIfNext(char16_t unit);
    unsigned skipDigits(unsigned lookahead) const;
    void skipSpace();
    void skipOneSpace();
    void skipComment();
    TextView take(unsigned length);
    TextView keep(const std::u16string& units);

    bool startsNumber(char16_t first, unsigned lookahead) const;
    bool startsEscape(unsigned lookahead) const { return peek(lookahead) == '\\' && !IsNewLine(peek(lookahead + 1)); }
    bool startsIdentifier(unsigned lookahead) const;
    bool startsUnicodeRange() const;

    Token nextToken();
    Token startBlock(TokenType kind);
    Token endBlock(TokenType kind, TokenType startKind);
    Token matchOrDelimiter(char16_t unit, TokenType match);
    Token consumeNumeric();
    Token consumeIdentifierLike();
    Token consumeQuoted(char16_t quote);
    Token consumeUrl();
    Token consumeUnicodeRange();
    unsigned consumeHexDigits(unsigned limit);
    TextView consumeName();
    char32_t consumeEscape();

    TextView text;
    unsigned position = 0;
    std::vector<TokenType> blocks;
    std::vector<Token> tokens;
    std::vector<WtfAbi::String> strings;
    WtfAbi::String input;
};

}
