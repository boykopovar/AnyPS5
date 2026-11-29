/*
 * Copyright (C) 2003 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2005 Allan Sandfeld Jensen (kde@carewolf.com)
 * Copyright (C) 2004-2022 Apple Inc. All rights reserved.
 * Copyright (C) 2007 Nicholas Shanks <webkit@nickshanks.com>
 * Copyright (C) 2008 Eric Seidel <eric@webkit.org>
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2012, 2013 Adobe Systems Incorporated. All rights reserved.
 * Copyright (C) 2012 Intel Corporation. All rights reserved.
 * Copyright (C) 2014, 2016 The Chromium Authors. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 * Derived from Source/WebCore/css/parser/CSSParser.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba,
 * Source/WebCore/css/parser/CSSParserFastPaths.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba,
 * Source/WebCore/css/parser/CSSPropertyParserHelpers.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba,
 * Source/WebCore/platform/ColorData.gperf@80f77e94c63ee7202eec3d4b5b1a021dd89011ba,
 * and Source/WebCore/platform/graphics/ColorConversion.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/CSSParserColorExports.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace WebCore {

namespace {

constexpr std::uint64_t kFlagsShift = 48;
constexpr std::uint64_t kColorSpaceShift = 56;
constexpr std::uint64_t kValidFlag = 1ULL << (kFlagsShift + 2);
constexpr std::uint64_t kColorSpaceSRGB = 17ULL << kColorSpaceShift;
constexpr std::size_t kGuestPageSize = 4096;
constexpr double kPi = 3.14159265358979323846;

struct NamedColorEntry {
    const char* name;
    std::uint32_t argb;
};

constexpr std::array<NamedColorEntry, 152> kNamedColors{{
    {"aliceblue", 0xfff0f8ffu},
    {"alpha", 0x00000000u},
    {"antiquewhite", 0xfffaebd7u},
    {"aqua", 0xff00ffffu},
    {"aquamarine", 0xff7fffd4u},
    {"azure", 0xfff0ffffu},
    {"beige", 0xfff5f5dcu},
    {"bisque", 0xffffe4c4u},
    {"black", 0xff000000u},
    {"blanchedalmond", 0xffffebcdu},
    {"blue", 0xff0000ffu},
    {"blueviolet", 0xff8a2be2u},
    {"brown", 0xffa52a2au},
    {"burlywood", 0xffdeb887u},
    {"cadetblue", 0xff5f9ea0u},
    {"chartreuse", 0xff7fff00u},
    {"chocolate", 0xffd2691eu},
    {"coral", 0xffff7f50u},
    {"cornflowerblue", 0xff6495edu},
    {"cornsilk", 0xfffff8dcu},
    {"crimson", 0xffdc143cu},
    {"cyan", 0xff00ffffu},
    {"darkblue", 0xff00008bu},
    {"darkcyan", 0xff008b8bu},
    {"darkgoldenrod", 0xffb8860bu},
    {"darkgray", 0xffa9a9a9u},
    {"darkgreen", 0xff006400u},
    {"darkgrey", 0xffa9a9a9u},
    {"darkkhaki", 0xffbdb76bu},
    {"darkmagenta", 0xff8b008bu},
    {"darkolivegreen", 0xff556b2fu},
    {"darkorange", 0xffff8c00u},
    {"darkorchid", 0xff9932ccu},
    {"darkred", 0xff8b0000u},
    {"darksalmon", 0xffe9967au},
    {"darkseagreen", 0xff8fbc8fu},
    {"darkslateblue", 0xff483d8bu},
    {"darkslategray", 0xff2f4f4fu},
    {"darkslategrey", 0xff2f4f4fu},
    {"darkturquoise", 0xff00ced1u},
    {"darkviolet", 0xff9400d3u},
    {"deeppink", 0xffff1493u},
    {"deepskyblue", 0xff00bfffu},
    {"dimgray", 0xff696969u},
    {"dimgrey", 0xff696969u},
    {"dodgerblue", 0xff1e90ffu},
    {"firebrick", 0xffb22222u},
    {"floralwhite", 0xfffffaf0u},
    {"forestgreen", 0xff228b22u},
    {"fuchsia", 0xffff00ffu},
    {"gainsboro", 0xffdcdcdcu},
    {"ghostwhite", 0xfff8f8ffu},
    {"gold", 0xffffd700u},
    {"goldenrod", 0xffdaa520u},
    {"gray", 0xff808080u},
    {"green", 0xff008000u},
    {"greenyellow", 0xffadff2fu},
    {"grey", 0xff808080u},
    {"honeydew", 0xfff0fff0u},
    {"hotpink", 0xffff69b4u},
    {"indianred", 0xffcd5c5cu},
    {"indigo", 0xff4b0082u},
    {"ivory", 0xfffffff0u},
    {"khaki", 0xfff0e68cu},
    {"lavender", 0xffe6e6fau},
    {"lavenderblush", 0xfffff0f5u},
    {"lawngreen", 0xff7cfc00u},
    {"lemonchiffon", 0xfffffacdu},
    {"lightblue", 0xffadd8e6u},
    {"lightcoral", 0xfff08080u},
    {"lightcyan", 0xffe0ffffu},
    {"lightgoldenrodyellow", 0xfffafad2u},
    {"lightgray", 0xffd3d3d3u},
    {"lightgreen", 0xff90ee90u},
    {"lightgrey", 0xffd3d3d3u},
    {"lightpink", 0xffffb6c1u},
    {"lightsalmon", 0xffffa07au},
    {"lightseagreen", 0xff20b2aau},
    {"lightskyblue", 0xff87cefau},
    {"lightslateblue", 0xff8470ffu},
    {"lightslategray", 0xff778899u},
    {"lightslategrey", 0xff778899u},
    {"lightsteelblue", 0xffb0c4deu},
    {"lightyellow", 0xffffffe0u},
    {"lime", 0xff00ff00u},
    {"limegreen", 0xff32cd32u},
    {"linen", 0xfffaf0e6u},
    {"magenta", 0xffff00ffu},
    {"maroon", 0xff800000u},
    {"mediumaquamarine", 0xff66cdaau},
    {"mediumblue", 0xff0000cdu},
    {"mediumorchid", 0xffba55d3u},
    {"mediumpurple", 0xff9370dbu},
    {"mediumseagreen", 0xff3cb371u},
    {"mediumslateblue", 0xff7b68eeu},
    {"mediumspringgreen", 0xff00fa9au},
    {"mediumturquoise", 0xff48d1ccu},
    {"mediumvioletred", 0xffc71585u},
    {"midnightblue", 0xff191970u},
    {"mintcream", 0xfff5fffau},
    {"mistyrose", 0xffffe4e1u},
    {"moccasin", 0xffffe4b5u},
    {"navajowhite", 0xffffdeadu},
    {"navy", 0xff000080u},
    {"oldlace", 0xfffdf5e6u},
    {"olive", 0xff808000u},
    {"olivedrab", 0xff6b8e23u},
    {"orange", 0xffffa500u},
    {"orangered", 0xffff4500u},
    {"orchid", 0xffda70d6u},
    {"palegoldenrod", 0xffeee8aau},
    {"palegreen", 0xff98fb98u},
    {"paleturquoise", 0xffafeeeeu},
    {"palevioletred", 0xffdb7093u},
    {"papayawhip", 0xffffefd5u},
    {"peachpuff", 0xffffdab9u},
    {"peru", 0xffcd853fu},
    {"pink", 0xffffc0cbu},
    {"plum", 0xffdda0ddu},
    {"powderblue", 0xffb0e0e6u},
    {"purple", 0xff800080u},
    {"rebeccapurple", 0xff663399u},
    {"red", 0xffff0000u},
    {"rosybrown", 0xffbc8f8fu},
    {"royalblue", 0xff4169e1u},
    {"saddlebrown", 0xff8b4513u},
    {"salmon", 0xfffa8072u},
    {"sandybrown", 0xfff4a460u},
    {"seagreen", 0xff2e8b57u},
    {"seashell", 0xfffff5eeu},
    {"sienna", 0xffa0522du},
    {"silver", 0xffc0c0c0u},
    {"skyblue", 0xff87ceebu},
    {"slateblue", 0xff6a5acdu},
    {"slategray", 0xff708090u},
    {"slategrey", 0xff708090u},
    {"snow", 0xfffffafau},
    {"springgreen", 0xff00ff7fu},
    {"steelblue", 0xff4682b4u},
    {"tan", 0xffd2b48cu},
    {"teal", 0xff008080u},
    {"thistle", 0xffd8bfd8u},
    {"tomato", 0xffff6347u},
    {"transparent", 0x00000000u},
    {"turquoise", 0xff40e0d0u},
    {"violet", 0xffee82eeu},
    {"violetred", 0xffd02090u},
    {"wheat", 0xfff5deb3u},
    {"white", 0xffffffffu},
    {"whitesmoke", 0xfff5f5f5u},
    {"yellow", 0xffffff00u},
    {"yellowgreen", 0xff9acd32u},
}};

constexpr bool NamedColorsSorted() {
    for (std::size_t i = 1; i < kNamedColors.size(); ++i) {
        if (!(std::string_view(kNamedColors[i - 1].name) < std::string_view(kNamedColors[i].name))) {
            return false;
        }
    }
    return true;
}

static_assert(NamedColorsSorted());

Color MakeSRGBA(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    const std::uint64_t packed = (static_cast<std::uint64_t>(r) << 24)
                               | (static_cast<std::uint64_t>(g) << 16)
                               | (static_cast<std::uint64_t>(b) << 8)
                               | static_cast<std::uint64_t>(a);
    return Color{packed | kColorSpaceSRGB | kValidFlag};
}

Color* StoreColor(Color* result, const Color& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(result, &value, sizeof(value))) {
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    }
    return result;
}

void RequireCopied(bool copied, int savedErrno, const char* what) {
    errno = savedErrno;
    if (!copied) {
        throw std::invalid_argument(std::string("WebCore::CSSParser::parseColor: unreadable ") + what);
    }
}

std::optional<std::string> ReadGuestAsciiString(const NKWebKit::WtfAbi::String* string) {
    const int savedErrno = errno;
    NKWebKit::WtfAbi::StringImpl* guestImpl = nullptr;
    RequireCopied(GuestCopyIn_nid_no_patch(&guestImpl, &string->impl, sizeof(guestImpl)), savedErrno, "WTF::String");
    if (!guestImpl) return std::nullopt;
    NKWebKit::WtfAbi::StringImpl impl{};
    RequireCopied(GuestCopyIn_nid_no_patch(&impl, guestImpl, sizeof(impl)), savedErrno, "StringImpl");
    if (!impl.length) return std::nullopt;
    if (!impl.data) {
        errno = savedErrno;
        throw std::invalid_argument("WebCore::CSSParser::parseColor: null WTF character buffer");
    }
    const std::size_t width = (impl.hashAndFlags & 4u) ? 1 : 2;
    const auto* cursor = static_cast<const unsigned char*>(impl.data);
    std::uint64_t remaining = std::uint64_t{impl.length} * width;
    std::string out;
    bool allAscii = true;
    unsigned char chunk[kGuestPageSize];
    while (remaining) {
        std::size_t size = kGuestPageSize - reinterpret_cast<std::uintptr_t>(cursor) % kGuestPageSize;
        size = static_cast<std::size_t>(std::min<std::uint64_t>(size, remaining));
        size -= size % width;
        if (!size) size = width;
        RequireCopied(GuestCopyIn_nid_no_patch(chunk, cursor, size), savedErrno, "string characters");
        if (allAscii) {
            for (std::size_t offset = 0; offset < size; offset += width) {
                char16_t codeUnit = chunk[offset];
                if (width == 2) std::memcpy(&codeUnit, chunk + offset, sizeof(codeUnit));
                if (codeUnit == 0 || codeUnit > 0x7fu) {
                    allAscii = false;
                    out.clear();
                    break;
                }
                out.push_back(static_cast<char>(codeUnit));
            }
        }
        cursor += size;
        remaining -= size;
    }
    if (!allAscii) return std::nullopt;
    return out;
}

bool IsCSSSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

char ToLowerASCII(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

std::string_view TrimCSSSpace(std::string_view text) {
    while (!text.empty() && IsCSSSpace(text.front())) text.remove_prefix(1);
    while (!text.empty() && IsCSSSpace(text.back())) text.remove_suffix(1);
    return text;
}

bool EqualsIgnoreASCIICase(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (ToLowerASCII(left[i]) != ToLowerASCII(right[i])) return false;
    }
    return true;
}

std::optional<std::uint8_t> HexValue(char c) {
    if (c >= '0' && c <= '9') return static_cast<std::uint8_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<std::uint8_t>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return static_cast<std::uint8_t>(c - 'A' + 10);
    return std::nullopt;
}

std::optional<Color> ParseHexColor(std::string_view digits) {
    const std::size_t len = digits.size();
    if (len != 3 && len != 4 && len != 6 && len != 8) return std::nullopt;
    std::uint32_t value = 0;
    for (char c : digits) {
        auto d = HexValue(c);
        if (!d) return std::nullopt;
        value = (value << 4) | *d;
    }
    if (len == 3) {
        auto r = static_cast<std::uint8_t>(((value >> 8) & 0xFu) * 0x11u);
        auto g = static_cast<std::uint8_t>(((value >> 4) & 0xFu) * 0x11u);
        auto b = static_cast<std::uint8_t>((value & 0xFu) * 0x11u);
        return MakeSRGBA(r, g, b, 255);
    }
    if (len == 4) {
        auto r = static_cast<std::uint8_t>(((value >> 12) & 0xFu) * 0x11u);
        auto g = static_cast<std::uint8_t>(((value >> 8) & 0xFu) * 0x11u);
        auto b = static_cast<std::uint8_t>(((value >> 4) & 0xFu) * 0x11u);
        auto a = static_cast<std::uint8_t>((value & 0xFu) * 0x11u);
        return MakeSRGBA(r, g, b, a);
    }
    if (len == 6) {
        auto r = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
        auto g = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
        auto b = static_cast<std::uint8_t>(value & 0xFFu);
        return MakeSRGBA(r, g, b, 255);
    }
    auto r = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
    auto g = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    auto b = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    auto a = static_cast<std::uint8_t>(value & 0xFFu);
    return MakeSRGBA(r, g, b, a);
}

std::optional<Color> ParseNamedColor(std::string_view text) {
    if (text.empty() || text.size() > 63) return std::nullopt;
    std::string lower;
    lower.reserve(text.size());
    for (char c : text) {
        if (c < 'A' || (c > 'Z' && c < 'a') || c > 'z') return std::nullopt;
        lower.push_back(ToLowerASCII(c));
    }
    std::size_t lo = 0;
    std::size_t hi = kNamedColors.size();
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        const std::string_view entry(kNamedColors[mid].name);
        if (entry == lower) {
            const std::uint32_t argb = kNamedColors[mid].argb;
            return MakeSRGBA(
                static_cast<std::uint8_t>((argb >> 16) & 0xFFu),
                static_cast<std::uint8_t>((argb >> 8) & 0xFFu),
                static_cast<std::uint8_t>(argb & 0xFFu),
                static_cast<std::uint8_t>((argb >> 24) & 0xFFu));
        }
        if (entry < lower) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return std::nullopt;
}

bool ConsumeCSSNumber(std::string_view& input, double& outValue) {
    std::size_t pos = 0;
    const std::size_t len = input.size();
    if (pos < len && (input[pos] == '+' || input[pos] == '-')) ++pos;
    bool hasIntDigits = false;
    while (pos < len && IsDigit(input[pos])) {
        hasIntDigits = true;
        ++pos;
    }
    bool hasFracDigits = false;
    if (pos < len && input[pos] == '.') {
        if (pos + 1 < len && IsDigit(input[pos + 1])) {
            ++pos;
            while (pos < len && IsDigit(input[pos])) {
                hasFracDigits = true;
                ++pos;
            }
        } else if (!hasIntDigits) {
            return false;
        }
    }
    if (!hasIntDigits && !hasFracDigits) return false;
    if (pos < len && (input[pos] == 'e' || input[pos] == 'E')) {
        std::size_t expPos = pos + 1;
        if (expPos < len && (input[expPos] == '+' || input[expPos] == '-')) ++expPos;
        if (expPos < len && IsDigit(input[expPos])) {
            while (expPos < len && IsDigit(input[expPos])) ++expPos;
            pos = expPos;
        }
    }
    if (pos < len && input[pos] == '.') return false;
    const std::string token(input.substr(0, pos));
    char* endPtr = nullptr;
    const int savedErrno = errno;
    errno = 0;
    const double parsed = std::strtod(token.c_str(), &endPtr);
    const int parseErrno = errno;
    errno = savedErrno;
    if (endPtr != token.c_str() + token.size() || !std::isfinite(parsed) || parseErrno == ERANGE) {
        if (!std::isfinite(parsed)) return false;
    }
    outValue = parsed;
    input.remove_prefix(pos);
    return true;
}

bool IsIdentContinue(char c) {
    return IsDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
}

enum class NumericUnit { Number, Percentage, Invalid };

struct ParsedNumeric {
    double value;
    NumericUnit unit;
    bool hadTrailingUnitChar;
};

std::optional<ParsedNumeric> ConsumeNumberOrPercentage(std::string_view& input) {
    double value = 0.0;
    if (!ConsumeCSSNumber(input, value)) return std::nullopt;
    if (!input.empty() && input.front() == '%') {
        input.remove_prefix(1);
        return ParsedNumeric{value, NumericUnit::Percentage, true};
    }
    if (!input.empty() && IsIdentContinue(input.front())) return std::nullopt;
    return ParsedNumeric{value, NumericUnit::Number, false};
}

std::optional<double> ConsumeAlpha(std::string_view& input) {
    auto parsed = ConsumeNumberOrPercentage(input);
    if (!parsed) return std::nullopt;
    const double alpha = parsed->unit == NumericUnit::Percentage ? parsed->value / 100.0 : parsed->value;
    return std::clamp(alpha, 0.0, 1.0);
}

bool SkipCSSSpace(std::string_view& input) {
    bool skipped = false;
    while (!input.empty() && IsCSSSpace(input.front())) {
        input.remove_prefix(1);
        skipped = true;
    }
    return skipped;
}

std::uint8_t ToClampedByte(double scaled) {
    const double clamped = std::clamp(scaled, 0.0, 255.0);
    return static_cast<std::uint8_t>(std::clamp(std::lround(clamped), 0l, 255l));
}

bool ConsumeSeparator(std::string_view& args, bool& useCommas, bool commaDecided, bool prevHadUnitChar) {
    const bool hadSpace = SkipCSSSpace(args);
    if (args.empty()) return false;
    if (args.front() == ',') {
        if (commaDecided && !useCommas) return false;
        useCommas = true;
        args.remove_prefix(1);
        SkipCSSSpace(args);
        return true;
    }
    if (commaDecided && useCommas) return false;
    if (!hadSpace && !prevHadUnitChar) return false;
    return true;
}

std::optional<Color> ParseRGBFunction(std::string_view args) {
    SkipCSSSpace(args);
    auto r = ConsumeNumberOrPercentage(args);
    if (!r) return std::nullopt;
    bool useCommas = false;
    if (!ConsumeSeparator(args, useCommas, false, r->hadTrailingUnitChar)) return std::nullopt;
    auto g = ConsumeNumberOrPercentage(args);
    if (!g || g->unit != r->unit) return std::nullopt;
    if (!ConsumeSeparator(args, useCommas, true, g->hadTrailingUnitChar)) return std::nullopt;
    auto b = ConsumeNumberOrPercentage(args);
    if (!b || b->unit != r->unit) return std::nullopt;

    SkipCSSSpace(args);
    double alpha = 1.0;
    if (!args.empty()) {
        if (useCommas) {
            if (args.front() != ',') return std::nullopt;
        } else {
            if (args.front() != '/') return std::nullopt;
        }
        args.remove_prefix(1);
        SkipCSSSpace(args);
        auto parsedAlpha = ConsumeAlpha(args);
        if (!parsedAlpha) return std::nullopt;
        alpha = *parsedAlpha;
        SkipCSSSpace(args);
        if (!args.empty()) return std::nullopt;
    }

    auto toChannel = [](const ParsedNumeric& component) -> std::uint8_t {
        if (component.unit == NumericUnit::Percentage) {
            return ToClampedByte((std::clamp(component.value, 0.0, 100.0) / 100.0) * 255.0);
        }
        return ToClampedByte(component.value);
    };
    return MakeSRGBA(toChannel(*r), toChannel(*g), toChannel(*b), ToClampedByte(alpha * 255.0));
}

std::optional<std::pair<double, bool>> ConsumeHueAngleOrNumber(std::string_view& input) {
    double value = 0.0;
    if (!ConsumeCSSNumber(input, value)) return std::nullopt;
    std::size_t unitLen = 0;
    while (unitLen < input.size() && ((input[unitLen] >= 'a' && input[unitLen] <= 'z') || (input[unitLen] >= 'A' && input[unitLen] <= 'Z'))) {
        ++unitLen;
    }
    if (unitLen == 0) {
        if (!input.empty() && (IsIdentContinue(input.front()) || input.front() == '%')) return std::nullopt;
        return std::pair<double, bool>{value, false};
    }
    const std::string_view unit = input.substr(0, unitLen);
    if (unitLen < input.size() && (IsIdentContinue(input[unitLen]) || input[unitLen] == '%')) return std::nullopt;
    input.remove_prefix(unitLen);
    if (EqualsIgnoreASCIICase(unit, "deg")) return std::pair<double, bool>{value, true};
    if (EqualsIgnoreASCIICase(unit, "rad")) return std::pair<double, bool>{value * (180.0 / kPi), true};
    if (EqualsIgnoreASCIICase(unit, "grad")) return std::pair<double, bool>{value * 0.9, true};
    if (EqualsIgnoreASCIICase(unit, "turn")) return std::pair<double, bool>{value * 360.0, true};
    return std::nullopt;
}

double NormalizeHue(double hue) {
    double normalized = std::fmod(hue, 360.0);
    if (normalized < 0.0) normalized += 360.0;
    if (normalized == 0.0) normalized = 0.0;
    return normalized;
}

std::optional<Color> ParseHSLFunction(std::string_view args) {
    SkipCSSSpace(args);
    auto hue = ConsumeHueAngleOrNumber(args);
    if (!hue) return std::nullopt;
    bool useCommas = false;
    if (!ConsumeSeparator(args, useCommas, false, hue->second)) return std::nullopt;
    auto sat = ConsumeNumberOrPercentage(args);
    if (!sat || sat->unit != NumericUnit::Percentage) return std::nullopt;
    if (!ConsumeSeparator(args, useCommas, true, sat->hadTrailingUnitChar)) return std::nullopt;
    auto light = ConsumeNumberOrPercentage(args);
    if (!light || light->unit != NumericUnit::Percentage) return std::nullopt;

    SkipCSSSpace(args);
    double alpha = 1.0;
    if (!args.empty()) {
        if (useCommas) {
            if (args.front() != ',') return std::nullopt;
        } else {
            if (args.front() != '/') return std::nullopt;
        }
        args.remove_prefix(1);
        SkipCSSSpace(args);
        auto parsedAlpha = ConsumeAlpha(args);
        if (!parsedAlpha) return std::nullopt;
        alpha = *parsedAlpha;
        SkipCSSSpace(args);
        if (!args.empty()) return std::nullopt;
    }

    const std::uint8_t alphaByte = ToClampedByte(alpha * 255.0);
    const float s = static_cast<float>(std::clamp(sat->value, 0.0, 100.0) / 100.0);
    const float l = static_cast<float>(std::clamp(light->value, 0.0, 100.0) / 100.0);
    if (s == 0.0f) {
        const std::uint8_t grey = ToClampedByte(static_cast<double>(l) * 255.0);
        return MakeSRGBA(grey, grey, grey, alphaByte);
    }
    const float scaledHue = static_cast<float>((NormalizeHue(hue->first) / 360.0) * 6.0);
    float hueForRed = scaledHue + 2.0f;
    if (hueForRed > 6.0f) hueForRed -= 6.0f;
    const float hueForGreen = scaledHue;
    float hueForBlue = scaledHue - 2.0f;
    if (hueForBlue < 0.0f) hueForBlue += 6.0f;
    const float temp2 = l <= 0.5f ? l * (1.0f + s) : l + s - l * s;
    const float temp1 = 2.0f * l - temp2;
    const auto hueToRGB = [temp1, temp2](float componentHue) -> float {
        if (componentHue < 1.0f) return temp1 + (temp2 - temp1) * componentHue;
        if (componentHue < 3.0f) return temp2;
        if (componentHue < 4.0f) return temp1 + (temp2 - temp1) * (4.0f - componentHue);
        return temp1;
    };
    return MakeSRGBA(
        ToClampedByte(static_cast<double>(hueToRGB(hueForRed)) * 255.0),
        ToClampedByte(static_cast<double>(hueToRGB(hueForGreen)) * 255.0),
        ToClampedByte(static_cast<double>(hueToRGB(hueForBlue)) * 255.0),
        alphaByte);
}

Color ParseCSSColorText(std::string_view rawText, bool strict) {
    if (!strict && (rawText.size() == 3 || rawText.size() == 6)) {
        if (auto hex = ParseHexColor(rawText)) return *hex;
    }
    const std::string_view text = TrimCSSSpace(rawText);
    if (text.empty()) return Color{0};
    if (text.front() == '#') {
        if (auto hex = ParseHexColor(text.substr(1))) return *hex;
        return Color{0};
    }
    if (auto named = ParseNamedColor(text)) return *named;
    if (text.back() == ')') {
        if (text.size() >= 5 && EqualsIgnoreASCIICase(text.substr(0, 4), "rgb(")) {
            if (auto parsed = ParseRGBFunction(text.substr(4, text.size() - 5))) return *parsed;
        } else if (text.size() >= 6 && EqualsIgnoreASCIICase(text.substr(0, 5), "rgba(")) {
            if (auto parsed = ParseRGBFunction(text.substr(5, text.size() - 6))) return *parsed;
        } else if (text.size() >= 5 && EqualsIgnoreASCIICase(text.substr(0, 4), "hsl(")) {
            if (auto parsed = ParseHSLFunction(text.substr(4, text.size() - 5))) return *parsed;
        } else if (text.size() >= 6 && EqualsIgnoreASCIICase(text.substr(0, 5), "hsla(")) {
            if (auto parsed = ParseHSLFunction(text.substr(5, text.size() - 6))) return *parsed;
        }
    }
    return Color{0};
}

}  // namespace

}  // namespace WebCore

extern "C" {

WebCore::Color* APS5_VABI _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(
    WebCore::Color* result, const NKWebKit::WtfAbi::String* string, bool strict) {
    if (!result) throw std::invalid_argument("WebCore::CSSParser::parseColor: null result");
    if (!string) throw std::invalid_argument("WebCore::CSSParser::parseColor: null WTF::String");
    const auto text = WebCore::ReadGuestAsciiString(string);
    const WebCore::Color parsed = text ? WebCore::ParseCSSColorText(*text, strict) : WebCore::Color{0};
    return WebCore::StoreColor(result, parsed, __func__);
}

}
