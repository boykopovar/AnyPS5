#pragma once

#include "WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace NKWebKit::WtfAbi {

struct StringBuilder {
    mutable String string;
    StringImpl* buffer{nullptr};
    unsigned length{0};
    bool shouldCrashOnOverflow{true};
};

struct TextStream {
    StringBuilder text;
    int indent{0};
    std::uint8_t formattingFlags{0};
    bool multiLineMode{true};
    unsigned containerSizeLimit{0};
};

struct LegacyStringBuilder {
    String string;
    StringImpl* buffer;
    const void* characters;
    bool overflowed;
    bool shouldCrashOnOverflow;
    std::int32_t length;
    bool is8Bit;
};

struct LegacyTextStream {
    LegacyStringBuilder text;
    unsigned formattingFlags;
    int indent;
    bool multiLineMode;
};

bool IsLegacy(const StringBuilder& builder);
bool HasOverflowed(const StringBuilder& builder);
bool Is8Bit(const StringBuilder& builder);
void AppendString(StringBuilder& builder, const StringImpl* string);
void AppendCharacter(StringBuilder& builder, unsigned char character);
void AppendCString(StringBuilder& builder, const char* characters);
void ReserveCapacity(StringBuilder& builder, unsigned newCapacity);
void AppendAdapted(StringBuilder& builder, const char* characters, unsigned length);
void AppendQuotedJSONString(StringBuilder& builder, const String& string);
String ToString(StringBuilder& builder);
void Clear(StringBuilder& builder);
void DidOverflow(StringBuilder& builder);
void AllocateBufferUpConvert(StringBuilder& builder, unsigned requiredCapacity);
std::string NumberToString(float number);
std::string NumberToString(double number);
std::string NumberToFixedWidthString(double number, unsigned decimalPlaces);
std::string NumberToFixedPrecisionString(double number, unsigned significantFigures, bool truncateTrailingZeros = true);
std::size_t StreamSize(const TextStream& stream);
int& Indent(TextStream& stream);
bool IsMultiLine(const TextStream& stream);
unsigned FormattingFlags(const TextStream& stream);
void SetFormattingFlags(TextStream& stream, unsigned flags);
void AppendRespectingIntegers(TextStream& stream, double value);
void Resize(StringBuilder& builder, unsigned newSize);

static_assert(sizeof(StringBuilder) == 24);
static_assert(alignof(StringBuilder) == 8);
static_assert(offsetof(StringBuilder, string) == 0);
static_assert(offsetof(StringBuilder, buffer) == 8);
static_assert(offsetof(StringBuilder, length) == 16);
static_assert(offsetof(StringBuilder, shouldCrashOnOverflow) == 20);
static_assert(sizeof(TextStream) == 40);
static_assert(offsetof(TextStream, text) == 0);
static_assert(offsetof(TextStream, indent) == 24);
static_assert(offsetof(TextStream, formattingFlags) == 28);
static_assert(offsetof(TextStream, multiLineMode) == 29);
static_assert(offsetof(TextStream, containerSizeLimit) == 32);
static_assert(sizeof(LegacyStringBuilder) == 40);
static_assert(alignof(LegacyStringBuilder) == 8);
static_assert(offsetof(LegacyStringBuilder, string) == 0);
static_assert(offsetof(LegacyStringBuilder, buffer) == 8);
static_assert(offsetof(LegacyStringBuilder, characters) == 16);
static_assert(offsetof(LegacyStringBuilder, overflowed) == 24);
static_assert(offsetof(LegacyStringBuilder, shouldCrashOnOverflow) == 25);
static_assert(offsetof(LegacyStringBuilder, length) == 28);
static_assert(offsetof(LegacyStringBuilder, is8Bit) == 32);
static_assert(sizeof(LegacyTextStream) == 56);
static_assert(offsetof(LegacyTextStream, text) == 0);
static_assert(offsetof(LegacyTextStream, formattingFlags) == 40);
static_assert(offsetof(LegacyTextStream, indent) == 44);
static_assert(offsetof(LegacyTextStream, multiLineMode) == 48);

}  // namespace NKWebKit::WtfAbi
