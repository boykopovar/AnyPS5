#include "prx/libSceJsc/include/ApiBridgeExports.hpp"
#include "prx/libSceJsc/include/WtfJsonEscapeExports.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using namespace Jsc::WtfAbi;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Jsc JSON escape check failed at line %d\n", line);
        std::exit(1);
    }
}

#define Require(value) Check((value), __LINE__)

std::map<const StringBuilder*, std::string> contents;
std::vector<std::string> pieces;

void RecordAppend(StringBuilder* builder, const unsigned char* characters, unsigned length) {
    Require(builder && characters && length);
    std::string piece(reinterpret_cast<const char*>(characters), length);
    pieces.push_back(piece);
    contents[builder] += piece;
}

void Escape(StringBuilder& builder, StringView string) {
    _ZN3WTF8JSONImpl5Value12escapeStringERNS_13StringBuilderENS_10StringViewE(&builder, string);
}

std::string Escaped8(const std::string& text) {
    StringBuilder builder{};
    contents.erase(&builder);
    Escape(builder, StringView{text.data(), static_cast<unsigned>(text.size()), true});
    return contents[&builder];
}

std::string Escaped16(const std::u16string& text) {
    StringBuilder builder{};
    contents.erase(&builder);
    Escape(builder, StringView{text.data(), static_cast<unsigned>(text.size()), false});
    return contents[&builder];
}

void RequireNotImplemented(void (*call)()) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()) == "_ZN3WTF8JSONImpl5Value12escapeStringERNS_13StringBuilderENS_10StringViewE not implemented");
        return;
    }
    Require(false);
}

template<typename Exception, typename Function> bool Throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

void TestArguments() {
    StringBuilder builder{};
    Require(Throws<std::invalid_argument>([] {
        _ZN3WTF8JSONImpl5Value12escapeStringERNS_13StringBuilderENS_10StringViewE(nullptr, StringView{"a", 1, true});
    }));
    Require(Throws<std::invalid_argument>([&] { Escape(builder, StringView{nullptr, 1, true}); }));
    Require(Throws<std::invalid_argument>([&] { Escape(builder, StringView{nullptr, 2, false}); }));
    Escape(builder, StringView{nullptr, 0, true});
    Escape(builder, StringView{"ignored", 0, false});
}

void TestUnbridged() {
    TestArguments();
    RequireNotImplemented([] {
        StringBuilder builder{};
        Escape(builder, StringView{"a", 1, true});
    });
    RequireNotImplemented([] {
        StringBuilder builder{};
        const char16_t text[] = {u'\n'};
        Escape(builder, StringView{text, 1, false});
    });
}

void TestEightBit() {
    Require(Escaped8("plain text 0-9 / ~") == "plain text 0-9 / ~");
    Require(Escaped8("a\"b\\c") == "a\\\"b\\\\c");
    Require(Escaped8("\b\f\n\r\t") == "\\b\\f\\n\\r\\t");
    Require(Escaped8(std::string("\0\x01\x0b\x1f", 4)) == "\\u0000\\u0001\\u000B\\u001F");
    Require(Escaped8(" ~\x7f") == " ~\\u007F");
    Require(Escaped8("<a>") == "\\u003Ca\\u003E");
    Require(Escaped8("\x80\xe9\xff") == "\\u0080\\u00E9\\u00FF");
}

void TestSixteenBit() {
    Require(Escaped16(u"plain \"q\" \\") == "plain \\\"q\\\" \\\\");
    Require(Escaped16(u"\b\f\n\r\t\x01\x7f<>") == "\\b\\f\\n\\r\\t\\u0001\\u007F\\u003C\\u003E");
    Require(Escaped16(u"é  ꯍ﻿￿") == "\\u00E9\\u2028\\u2029\\uABCD\\uFEFF\\uFFFF");
    Require(Escaped16(std::u16string{0xD83D, 0xDE00}) == "\\uD83D\\uDE00");
    Require(Escaped16(std::u16string{0xD800, u'x', 0xDC00}) == "\\uD800x\\uDC00");
    Require(Escaped16(std::u16string{0xDBFF}) == "\\uDBFF");
}

void TestPieces() {
    pieces.clear();
    Require(Escaped8("a\n\x01<") == "a\\n\\u0001\\u003C");
    Require((pieces == std::vector<std::string>{"a", "\\n", "\\u0001", "\\u003C"}));
    pieces.clear();
    Require(Escaped16(u"b\" ") == "b\\\"\\u2028");
    Require((pieces == std::vector<std::string>{"b", "\\\"", "\\u2028"}));
}

void TestNonEmptyBuilder() {
    StringBuilder builder{};
    builder.length = 7;
    builder.is8Bit = true;
    contents[&builder] = "prefix:";
    Escape(builder, StringView{"\"x\"", 3, true});
    const char16_t wide[] = {u'\t', 0x3B1};
    Escape(builder, StringView{wide, 2, false});
    Require(contents[&builder] == "prefix:\\\"x\\\"\\t\\u03B1");
    Require(builder.length == 7 && builder.is8Bit && !builder.overflowed);
}

}

int main() {
    TestUnbridged();

    const Jsc::ApiBridge partial{nullptr, nullptr, nullptr};
    RegisterApiBridge_nid_no_patch(&partial);
    TestUnbridged();

    Jsc::ApiBridge full{};
    full.appendStringBuilderCharacters = &RecordAppend;
    RegisterApiBridge_nid_no_patch(&full);
    TestArguments();
    Require(contents.empty() && pieces.empty());
    TestEightBit();
    TestSixteenBit();
    TestPieces();
    TestNonEmptyBuilder();

    RegisterApiBridge_nid_no_patch(nullptr);
    return 0;
}
