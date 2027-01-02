#ifndef CORE_LIBS_PRX_LIBSCEIME_INCLUDE_IMEHOSTTEXT_HPP
#define CORE_LIBS_PRX_LIBSCEIME_INCLUDE_IMEHOSTTEXT_HPP

#include <cstddef>
#include <cstdint>
#include <string>

namespace ImeHostText {

inline constexpr std::size_t MaxClipboardBytes = 65536;

inline std::size_t BoundedUtf8Size(const char* text, std::size_t size) {
    if (size <= MaxClipboardBytes) return size;
    if ((static_cast<unsigned char>(text[MaxClipboardBytes]) & 0xc0) != 0x80) {
        return MaxClipboardBytes;
    }
    std::size_t pos = MaxClipboardBytes - 1;
    while (pos > 0 && MaxClipboardBytes - pos < 3 && (static_cast<unsigned char>(text[pos]) & 0xc0) == 0x80) {
        --pos;
    }
    const auto lead = static_cast<unsigned char>(text[pos]);
    std::size_t sequenceBytes = 0;
    if (lead >= 0xc2 && lead <= 0xdf) sequenceBytes = 2;
    else if ((lead & 0xf0) == 0xe0) sequenceBytes = 3;
    else if (lead >= 0xf0 && lead <= 0xf4) sequenceBytes = 4;
    return pos + sequenceBytes > MaxClipboardBytes ? pos : MaxClipboardBytes;
}

inline std::u32string DecodeUtf8Lenient(const char* text, std::size_t size, bool dropIncompleteTail) {
    std::u32string points;
    std::size_t i = 0;
    while (i < size) {
        const auto lead = static_cast<unsigned char>(text[i]);
        if (lead < 0x80) {
            points.push_back(lead);
            ++i;
            continue;
        }
        std::size_t extra = 0;
        char32_t point = 0;
        char32_t minimum = 0;
        if (lead >= 0xc2 && lead <= 0xdf) { extra = 1; point = lead & 0x1f; minimum = 0x80; }
        else if ((lead & 0xf0) == 0xe0) { extra = 2; point = lead & 0x0f; minimum = 0x800; }
        else if (lead >= 0xf0 && lead <= 0xf4) { extra = 3; point = lead & 0x07; minimum = 0x10000; }
        else {
            points.push_back(0xfffd);
            ++i;
            continue;
        }
        std::size_t present = 0;
        while (present < extra && i + 1 + present < size && (static_cast<unsigned char>(text[i + 1 + present]) & 0xc0) == 0x80) {
            point = (point << 6) | (static_cast<unsigned char>(text[i + 1 + present]) & 0x3f);
            ++present;
        }
        if (present < extra) {
            const bool endOfInput = i + 1 + present >= size;
            if (!(endOfInput && dropIncompleteTail)) points.push_back(0xfffd);
            i += 1 + present;
            continue;
        }
        i += 1 + extra;
        const bool surrogate = point >= 0xd800 && point <= 0xdfff;
        points.push_back(point < minimum || point > 0x10ffff || surrogate ? char32_t{0xfffd} : point);
    }
    return points;
}

inline void AppendUtf16(std::u16string& units, char32_t point) {
    if (point >= 0x10000) {
        point -= 0x10000;
        units.push_back(static_cast<char16_t>(0xd800 + (point >> 10)));
        units.push_back(static_cast<char16_t>(0xdc00 + (point & 0x3ff)));
    } else {
        units.push_back(static_cast<char16_t>(point));
    }
}

inline bool IsLineBreak(char32_t point) {
    return point == U'\n' || point == U'\r' || point == U'\f' || point == U'\v' || point == 0x85 || point == 0x2028 || point == 0x2029;
}

inline bool IsControl(char32_t point) {
    return point < 0x20 || (point >= 0x7f && point <= 0x9f);
}

struct Preedit {
    std::u16string units;
    std::int32_t start = 0;
    std::int32_t length = 0;
};

inline Preedit PreeditUnits(const char* text, std::size_t size, std::int32_t start, std::int32_t length) {
    const std::size_t begin = start > 0 ? start : 0;
    const std::size_t end = begin + (length > 0 ? length : 0);
    const std::u32string points = DecodeUtf8Lenient(text, size, true);
    Preedit result;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (IsControl(points[i])) continue;
        AppendUtf16(result.units, points[i]);
        if (i < begin) ++result.start;
        else if (i < end) ++result.length;
    }
    return result;
}

inline std::u16string ClipboardUnits(const char* text, std::size_t size, bool multiline) {
    std::u16string units;
    const std::u32string points = DecodeUtf8Lenient(text, BoundedUtf8Size(text, size), false);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const char32_t point = points[i];
        if (IsLineBreak(point)) {
            if (point == U'\r' && i + 1 < points.size() && points[i + 1] == U'\n') ++i;
            if (multiline) units.push_back(u'\n');
            continue;
        }
        if (!IsControl(point)) AppendUtf16(units, point);
    }
    return units;
}

}

#endif
