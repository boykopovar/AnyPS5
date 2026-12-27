#include "prx/libSceNKWebKit/src/CssTokenizer.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

namespace {

using namespace std::literals;
using namespace NKWebKit;
using namespace NKWebKit::Css;

struct TokenCase {
    std::u16string_view input;
    std::string_view tokens;
    std::size_t keptStrings;
};

constexpr TokenCase TokenCases[] = {
    {u"a b"sv, "ident'a' space ident'b'"sv, 0},
    {u"-a --b -"sv, "ident'-a' space ident'--b' space '-'"sv, 0},
    {u"_x \xe9" u"-1"sv, "ident'_x' space ident'<e9>-1'"sv, 0},
    {u"a\\62 c"sv, "ident'abc'"sv, 1},
    {u"\\0 a\\d800 b\\110000 c"sv, "ident'<fffd>a<fffd>b<fffd>c'"sv, 1},
    {u"\\10ffff d"sv, "ident'<dbff><dfff>d'"sv, 1},
    {u"\\1f600z"sv, "ident'<d83d><de00>z'"sv, 1},
    {u"a\\\nb"sv, "ident'a' '\\' space ident'b'"sv, 1},
    {u"\\"sv, "ident'<fffd>'"sv, 1},
    {u"\\zz\\"sv, "ident'zz<fffd>'"sv, 1},
    {u"\\41\r\nb\\000041 c"sv, "ident'AbAc'"sv, 1},
    {u"\\00004123"sv, "ident'A23'"sv, 1},
    {u"a( b"sv, "function+'a' space ident'b'"sv, 0},
    {u"A:hover(c)"sv, "ident'A' : function+'hover' ident'c' )-"sv, 0},
    {u"url(a)"sv, "url'a'"sv, 0},
    {u"URL(  a.b  )"sv, "url'a.b'"sv, 1},
    {u"url( 'a' )"sv, "function+'url' string'a' space )-"sv, 0},
    {u"url(\"a\""sv, "function+'url' string'a'"sv, 0},
    {u"url(a b)c"sv, "bad-url ident'c'"sv, 0},
    {u"url(a\\41 b\\)c)d"sv, "url'aAb)c' ident'd'"sv, 1},
    {u"url(a\\\nb)c"sv, "bad-url ident'c'"sv, 0},
    {u"url(a(b)c"sv, "bad-url ident'c'"sv, 0},
    {u"url(a\"b)c"sv, "bad-url ident'c'"sv, 0},
    {u"url(a\x1" u"b\\)c)d"sv, "bad-url ident'd'"sv, 0},
    {u"url(a"sv, "url'a'"sv, 1},
    {u"url(a "sv, "url'a'"sv, 1},
    {u"url( "sv, "url''"sv, 1},
    {u"url()"sv, "url''"sv, 0},
    {u"url(\\"sv, "url'<fffd>'"sv, 1},
    {u"url(a\x7f" u")"sv, "bad-url"sv, 0},
    {u"url(\\)\xb" u")x"sv, "bad-url ident'x'"sv, 0},
    {u"@media @-x @1 @ @\\41"sv, "at'media' space at'-x' space '@' number 1i'1' space '@' space at'A'"sv, 1},
    {u"#a #1 #-1 #-- # #\\31 b #\\"sv, "hash'a'id space hash'1' space hash'-1' space hash'--'id space '#' space hash'1b'id space hash'<fffd>'id"sv, 2},
    {u"\"a'b\" 'c\"d'"sv, "string'a'b' space string'c\"d'"sv, 0},
    {u"'a"sv, "string'a'"sv, 1},
    {u"'a\nb'"sv, "bad-string space ident'b' string''"sv, 1},
    {u"'a\fb'"sv, "bad-string space ident'b' string''"sv, 1},
    {u"a\\\fb"sv, "ident'a' '\\' space ident'b'"sv, 1},
    {u"'a\\\nb\\\r\nc'"sv, "string'abc'"sv, 1},
    {u"'a\\41 b\\' c'"sv, "string'aAb' c'"sv, 1},
    {u"'\\"sv, "string''"sv, 1},
    {u"'a\\62\nd'"sv, "string'abd'"sv, 1},
    {u"'a\\'\nb"sv, "bad-string space ident'b'"sv, 0},
    {u"1 +2 -3 .5 +.5 -.5 1. 1.5"sv, "number 1i'1' space number +2i'+2' space number s-3i'-3' space number 0.5'.5' space number +0.5'+.5' space number s-0.5'-.5' space number 1i'1' '.' space number 1.5'1.5'"sv, 0},
    {u"1e3 1E+3 1.5e-3 1e 1e+ 2e2e2"sv, "number 1000'1e3' space number 1000'1E+3' space number 0.0015'1.5e-3' space dimension 1i'e''1e' space dimension 1i'e''1e' '+' space dimension 200'e2''2e2e2'"sv, 0},
    {u"00012 0.1 1e400 -1e400 +0 -0"sv, "number 12i'00012' space number 0.10000000000000001'0.1' space number inf'1e400' space number s-inf'-1e400' space number +0i'+0' space number s-0i'-0'"sv, 0},
    {u"5% +5% 1e2% 5 %"sv, "percentage 5i'5' space percentage +5i'+5' space percentage 100'1e2' space number 5i'5' space '%'"sv, 0},
    {u"1px 1PX 1.5Em 1Q 1hz 1kHz 1ms 1s 1x"sv, "dimension 1i'px''1px' space dimension 1i'PX''1PX' space dimension 1.5'Em''1.5Em' space dimension 1i'Q''1Q' space dimension 1i'hz''1hz' space dimension 1i'kHz''1kHz' space dimension 1i'ms''1ms' space dimension 1i's''1s' space dimension 1i'x''1x'"sv, 0},
    {u"1cm 1mm 1in 1pt 1pc 1deg 1rad 1grad 1turn"sv, "dimension 1i'cm''1cm' space dimension 1i'mm''1mm' space dimension 1i'in''1in' space dimension 1i'pt''1pt' space dimension 1i'pc''1pc' space dimension 1i'deg''1deg' space dimension 1i'rad''1rad' space dimension 1i'grad''1grad' space dimension 1i'turn''1turn'"sv, 0},
    {u"1ex 1rem 1ch 1ic 1vw 1vh 1vmin 1vmax 1vi 1vb"sv, "dimension 1i'ex''1ex' space dimension 1i'rem''1rem' space dimension 1i'ch''1ch' space dimension 1i'ic''1ic' space dimension 1i'vw''1vw' space dimension 1i'vh''1vh' space dimension 1i'vmin''1vmin' space dimension 1i'vmax''1vmax' space dimension 1i'vi''1vi' space dimension 1i'vb''1vb'"sv, 0},
    {u"1svw 1svh 1svmin 1svmax 1svi 1svb 1lvw 1lvh 1lvmin 1lvmax 1lvi 1lvb"sv, "dimension 1i'svw''1svw' space dimension 1i'svh''1svh' space dimension 1i'svmin''1svmin' space dimension 1i'svmax''1svmax' space dimension 1i'svi''1svi' space dimension 1i'svb''1svb' space dimension 1i'lvw''1lvw' space dimension 1i'lvh''1lvh' space dimension 1i'lvmin''1lvmin' space dimension 1i'lvmax''1lvmax' space dimension 1i'lvi''1lvi' space dimension 1i'lvb''1lvb'"sv, 0},
    {u"1dvw 1dvh 1dvmin 1dvmax 1dvi 1dvb 1dpi 1dpcm 1dppx 1fr 1__qem"sv, "dimension 1i'dvw''1dvw' space dimension 1i'dvh''1dvh' space dimension 1i'dvmin''1dvmin' space dimension 1i'dvmax''1dvmax' space dimension 1i'dvi''1dvi' space dimension 1i'dvb''1dvb' space dimension 1i'dpi''1dpi' space dimension 1i'dpcm''1dpcm' space dimension 1i'dppx''1dppx' space dimension 1i'fr''1fr' space dimension 1i'__qem''1__qem'"sv, 0},
    {u"1lh 1rlh 1abcdef 1\xe9" u" 1pxx 1p 1-x 1--x 1-"sv, "dimension 1i'lh''1lh' space dimension 1i'rlh''1rlh' space dimension 1i'abcdef''1abcdef' space dimension 1i'<e9>''1<e9>' space dimension 1i'pxx''1pxx' space dimension 1i'p''1p' space dimension 1i'-x''1-x' space dimension 1i'--x''1--x' space number 1i'1' '-'"sv, 0},
    {u"123456789012345px 1234567890123456px 1\\70 x"sv, "dimension 123456789012345i'px''123456789012345px' space dimension 1234567890123456i'px''px' space dimension 1i'px''px'"sv, 1},
    {u"1n+2 -n-1 u+1f U+0-7 u+?"sv, "dimension 1i'n''1n' number +2i'+2' space ident'-n-1' space ident'u' dimension +1i'f''+1f' space ident'U' number +0i'+0' number s-7i'-7' space ident'u' '+' '?'"sv, 0},
    {u"a:b;c,d"sv, "ident'a' : ident'b' ; ident'c' , ident'd'"sv, 0},
    {u"([{}])"sv, "(+ [+ {+ }- ]- )-"sv, 0},
    {u")]}"sv, ") ] }"sv, 0},
    {u"(]) {[}]}"sv, "(+ ] )- space {+ [+ } ]- }-"sv, 0},
    {u"~= |= ^= $= *= || | ~ ^ $ * ="sv, "~= space |= space ^= space $= space *= space || space '|' space '~' space '^' space '$' space '*' space '='"sv, 0},
    {u"<!-- --> <!- -- -> <"sv, "<!-- space --> space '<' '!' '-' space ident'--' space '-' '>' space '<'"sv, 0},
    {u"/* a */b/**/c/***/d/*"sv, "ident'b' ident'c' ident'd'"sv, 0},
    {u"/ * /*/a*/b"sv, "'/' space '*' space ident'b'"sv, 0},
    {u"/* a/b */c /* * / */d"sv, "ident'c' space ident'd'"sv, 0},
    {u"+ - . , > & % ! ` = ?"sv, "'+' space '-' space '.' space , space '>' space '&' space '%' space '!' space '`' space '=' space '?'"sv, 0},
    {u"a \t\r\n\f b"sv, "ident'a' space ident'b'"sv, 0},
    {u"\x0" u"a\x0" u""sv, "ident'<fffd>a<fffd>'"sv, 1},
    {u"'\x0" u"'"sv, "string'<fffd>'"sv, 1},
    {u"a\x20ac" u"b\xd83d" u"\xde00" u""sv, "ident'a<20ac>b<d83d><de00>'"sv, 0},
    {u"\xd800" u"a\xdc00" u""sv, "ident'<fffd>a<fffd>'"sv, 1},
    {u"'\xd83d" u"' \xde00" u"x"sv, "string'<fffd>' space ident'<fffd>x'"sv, 1},
    {u"a{color:red;b:c(1,2) !important}"sv, "ident'a' {+ ident'color' : ident'red' ; ident'b' : function+'c' number 1i'1' , number 2i'2' )- space '!' ident'important' }-"sv, 0},
    {u"--x:{a:b}"sv, "ident'--x' : {+ ident'a' : ident'b' }-"sv, 0},
    {u"calc(1px + 2%*3)"sv, "function+'calc' dimension 1i'px''1px' space '+' space percentage 2i'2' '*' number 3i'3' )-"sv, 0},
    {u"a/**/b a/**/( a/**/-b a/**/url(x) a/**/1 a/**/--> a/**/-"sv, "ident'a' ident'b' space ident'a' (+ space ident'a' ident'-b' space ident'a' url'x' space ident'a' number 1i'1' space ident'a' --> space ident'a' '-'"sv, 0},
    {u"@a/**/b #a/**/1 1px/**/b #1/**/2"sv, "at'a' ident'b' space hash'a'id number 1i'1' space dimension 1i'px''1px' ident'b' space hash'1' number 2i'2'"sv, 0},
    {u"1/**/b 1/**/2 1/**/% 1/**/-"sv, "number 1i'1' ident'b' space number 1i'1' number 2i'2' space number 1i'1' '%' space number 1i'1' '-'"sv, 0},
    {u"+/**/1 ./**/1 -/**/b @/**/a #/**/a //**/* #/**/- @/**/-"sv, "'+' number 1i'1' space '.' number 1i'1' space '-' ident'b' space '@' ident'a' space '#' ident'a' space '/' '*' space '#' '-' space '@' '-'"sv, 0},
    {u"+1 -1 1e3 +5% +5px"sv, "number +1i'+1' space number s-1i'-1' space number 1000'1e3' space percentage +5i'+5' space dimension +5i'px''+5px'"sv, 0},
    {u"'a\"\\\n' \"\\1 \""sv, "string'a\"' space string'<1>'"sv, 2},
    {u"'a\nb url(a\"b) \\\n"sv, "bad-string space ident'b' space bad-url space '\\' space"sv, 0},
    {u"a\\ b #\\31 1\\\""sv, "ident'a b' space hash'11\"'id"sv, 2},
};

constexpr TokenCase RangeCases[] = {
    {u"u+f U+12-3a u+1?? u+? u+123456"sv, "unicode-range space unicode-range space unicode-range space unicode-range space unicode-range"sv, 0},
    {u"u+furl(/*)url(b)"sv, "unicode-range url'/*' url'b'"sv, 0},
    {u"u+1234567 u+?1 u+12345??"sv, "unicode-range number 7i'7' space unicode-range number 1i'1' space unicode-range '?'"sv, 0},
    {u"u+1-1234567 u+1?-2 u+1-?"sv, "unicode-range number 7i'7' space unicode-range number s-2i'-2' space unicode-range '-' '?'"sv, 0},
    {u"uab Ua1 u+g u +1 xu+1 u+ U"sv, "ident'uab' space ident'Ua1' space ident'u' '+' ident'g' space ident'u' space number +1i'+1' space ident'xu' number +1i'+1' space ident'u' '+' space ident'U'"sv, 0},
};

constexpr std::string_view KindNames[] = {
    "ident", "function", "at", "hash", "url", "bad-url", "unicode-range", "delimiter", "number", "percentage", "dimension", "~=", "|=", "^=", "$=", "*=", "||",
    "space", "<!--", "-->", ":", ";", ",", "(", ")", "[", "]", "{", "}", "string", "bad-string", "end", "comment"};

int failures = 0;

void Expect(const std::string& actual, std::string_view expected, const std::string& what) {
    if (actual == expected) return;
    std::fprintf(stderr, "check failed: %s: %s instead of %.*s\n", what.c_str(), actual.c_str(), static_cast<int>(expected.size()), expected.data());
    ++failures;
}

std::string Quote(const TextView& text) {
    std::string output = "'";
    char escaped[8];
    for (unsigned index = 0; index < text.length; ++index) {
        const char16_t unit = text[index];
        std::snprintf(escaped, sizeof(escaped), unit >= 32 && unit < 127 ? "%c" : "<%x>", unit);
        output += escaped;
    }
    return output + "'";
}

std::string DescribeNumber(const Token& token) {
    constexpr std::string_view signs[] = {"", "+", "s"};
    char digits[40];
    std::snprintf(digits, sizeof(digits), "%.17g", token.Number());
    std::string output = " " + std::string(signs[static_cast<unsigned>(token.Sign())]) + digits;
    if (token.Numeric() == NumericType::Integer) output += 'i';
    if (token.Type() == Css::TokenType::Dimension) output += Quote(token.UnitText());
    return output;
}

std::string Describe(const Token& token) {
    const Css::TokenType type = token.Type();
    if (type == Css::TokenType::Delimiter) {
        const char16_t unit = token.DelimiterUnit();
        return Quote(TextView(std::u16string_view(&unit, 1)));
    }
    std::string output(KindNames[static_cast<unsigned>(type)]);
    if (token.Block() == BlockType::Start) output += '+';
    if (token.Block() == BlockType::End) output += '-';
    if (type == Css::TokenType::Number || type == Css::TokenType::Percentage || type == Css::TokenType::Dimension) output += DescribeNumber(token);
    if (token.Value().data) output += Quote(token.Value());
    if (type == Css::TokenType::Hash && token.Hash() == HashType::Id) output += "id";
    return output;
}

std::string Describe(const TokenRange& range) {
    std::string output;
    for (const Token* token = range.Begin(); token != range.End(); ++token) output += (output.empty() ? "" : " ") + Describe(*token);
    return output;
}

void CheckTokens(std::span<const TokenCase> cases) {
    for (const TokenCase& test : cases) {
        Tokenizer tokenizer(WtfAbi::MakeString(test.input));
        const TokenRange range = tokenizer.Range();
        const std::string name = "tokens of " + Quote(TextView(test.input));
        Expect(Describe(range), test.tokens, name);
        Expect(std::to_string(tokenizer.TakeStrings().size()), std::to_string(test.keptStrings), "strings of " + name);
    }
}

void CheckRanges() {
    const Tokenizer tokenizer(WtfAbi::MakeString(u"a  (b[c]d) {e (f) g"sv));
    const TokenRange whole = tokenizer.Range();
    TokenRange range = whole;
    Expect(Describe(range.ConsumeIncludingWhitespace()), "ident'a'", "first token");
    TokenRange copy = range;
    Expect(Describe(range.ConsumeBlock()), "ident'b' [+ ident'c' ]- ident'd'", "closed block");
    copy.ConsumeComponentValue();
    Expect(std::to_string(copy.Begin() - whole.Begin()), std::to_string(range.Begin() - whole.Begin()), "component value");
    range.ConsumeWhitespace();
    const TokenRange open = range.ConsumeBlock();
    Expect(Describe(open), "ident'e' space (+ ident'f' )- space ident'g'", "open block");
    Expect(range.AtEnd() ? "end" : "more", "end", "after the open block");
    Expect(Describe(range.Peek()) + Describe(range.Consume()) + Describe(whole.Peek(1000)), "endendend", "past the end");
    Expect(range.AtEnd() ? "end" : "more", "end", "after consuming past the end");
}

}

int main() {
    for (const std::uint32_t version : {0x09000000, 0x08600000}) {
        ProgramSdkVersion::Set(version);
        CheckTokens(TokenCases);
    }
    ProgramSdkVersion::Set(0x05500000);
    CheckTokens(RangeCases);
    ProgramSdkVersion::Set(0x08600000);
    CheckRanges();
    return failures ? 1 : 0;
}
