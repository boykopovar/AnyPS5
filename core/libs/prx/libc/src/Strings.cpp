#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <cfenv>
#include <cmath>
#include <cwchar>
#include <cstdio>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/SonyCrt.hpp"

namespace {

int CompareUnits(char16_t left, char16_t right) {
    return left < right ? -1 : 1;
}

#if defined(__SSE2__)
size_t BlocksInPage(const char16_t* s) {
    return (4096 - (reinterpret_cast<uintptr_t>(s) & 4095)) / 16;
}

template<bool StopAtZero>
[[gnu::no_sanitize_address]] unsigned MismatchedUnits(const char16_t* s1, const char16_t* s2) {
    const __m128i left = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s1));
    const __m128i right = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s2));
    unsigned mask = ~static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi16(left, right))) & 0xffff;
    if constexpr (StopAtZero) mask |= static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi16(left, _mm_setzero_si128())));
    return mask;
}

template<bool StopAtZero>
size_t EqualUnits(const char16_t* s1, const char16_t* s2, size_t n) {
    size_t index = 0;
    while (n - index >= 8) {
        size_t blocks = (n - index) / 8;
        if constexpr (StopAtZero) {
            blocks = (std::min)({blocks, BlocksInPage(s1 + index), BlocksInPage(s2 + index)});
            if (blocks == 0) {
                if (s1[index] != s2[index] || s1[index] == 0) return index;
                ++index;
                continue;
            }
        }
        for (; blocks != 0; --blocks, index += 8) {
            const unsigned mask = MismatchedUnits<StopAtZero>(s1 + index, s2 + index);
            if (mask != 0) return index + std::countr_zero(mask) / 2;
        }
    }
    return index;
}
#endif

int ByteDifference(const void* s1, const void* s2, size_t n, bool stopAtNul) {
    const auto* left = static_cast<const unsigned char*>(s1);
    const auto* right = static_cast<const unsigned char*>(s2);
    if (!stopAtNul) {
        while (n >= sizeof(std::uint64_t)) {
            std::uint64_t leftWord;
            std::uint64_t rightWord;
            std::memcpy(&leftWord, left, sizeof(leftWord));
            std::memcpy(&rightWord, right, sizeof(rightWord));
            if (leftWord != rightWord) break;
            left += sizeof(leftWord);
            right += sizeof(rightWord);
            n -= sizeof(leftWord);
        }
    }
    for (size_t index = 0; index < n; ++index) {
        if (left[index] != right[index]) return left[index] - right[index];
        if (stopAtNul && left[index] == 0) return 0;
    }
    return 0;
}

bool Contains(const char16_t* set, char16_t character) {
    for (; *set != 0; ++set) {
        if (*set == character) return true;
    }
    return false;
}

class WideSetTable {
public:
    bool Build(const char16_t* units) {
        pageOf_.fill(0);
        pages_[0] = {};
        size_t used = 0;
        for (; *units != 0; ++units) {
            auto& page = pageOf_[*units >> 8];
            if (page == 0) {
                if (used == MaxPages) return false;
                page = static_cast<std::uint8_t>(++used);
                pages_[page] = {};
            }
            pages_[page][(*units & 0xff) >> 6] |= std::uint64_t{1} << (*units & 63);
        }
        return true;
    }

    bool Has(char16_t character) const {
        return ((pages_[pageOf_[character >> 8]][(character & 0xff) >> 6] >> (character & 63)) & 1) != 0;
    }

private:
    static constexpr size_t MaxPages = 32;
    std::array<std::uint8_t, 256> pageOf_;
    std::array<std::array<std::uint64_t, 4>, MaxPages + 1> pages_;
};

template<typename TScan>
auto ScanIndexed(const char16_t* units, TScan scan) {
    WideSetTable table;
    if (table.Build(units)) return scan([&table](char16_t character) { return table.Has(character); });
    return scan([units](char16_t character) { return Contains(units, character); });
}

template<typename TScan>
auto ScanWideSet(const char16_t* units, TScan scan) {
    constexpr size_t LinearLimit = 16;
    size_t length = 0;
    while (units[length] != 0 && length < LinearLimit) ++length;
    if (units[length] != 0) return ScanIndexed(units, scan);
    return scan([units](char16_t character) { return Contains(units, character); });
}

#if defined(__SSE2__)
bool UnitAligned(const char16_t* s) {
    return (reinterpret_cast<uintptr_t>(s) & 1) == 0;
}

const char16_t* UnitAt(uintptr_t block, unsigned mask) {
    return reinterpret_cast<const char16_t*>(block + std::countr_zero(mask));
}

[[gnu::no_sanitize_address]] unsigned MatchUnits(uintptr_t block, __m128i target) {
    const __m128i units = _mm_load_si128(reinterpret_cast<const __m128i*>(block));
    return static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi16(units, target)));
}

[[gnu::no_sanitize_address]] unsigned MatchUnitsOrZero(uintptr_t block, __m128i target) {
    const __m128i units = _mm_load_si128(reinterpret_cast<const __m128i*>(block));
    const __m128i matches = _mm_or_si128(_mm_cmpeq_epi16(units, target), _mm_cmpeq_epi16(units, _mm_setzero_si128()));
    return static_cast<unsigned>(_mm_movemask_epi8(matches));
}

const char16_t* FindUnitOrZero(const char16_t* s, char16_t c) {
    const __m128i target = _mm_set1_epi16(static_cast<short>(c));
    const auto address = reinterpret_cast<uintptr_t>(s);
    uintptr_t block = address & ~uintptr_t{15};
    unsigned mask = MatchUnitsOrZero(block, target) & (~0u << (address - block));
    while (mask == 0) {
        block += 16;
        mask = MatchUnitsOrZero(block, target);
    }
    return UnitAt(block, mask);
}

const char16_t* FindUnit(const char16_t* s, char16_t c, size_t n) {
    const __m128i target = _mm_set1_epi16(static_cast<short>(c));
    const auto address = reinterpret_cast<uintptr_t>(s);
    n = (std::min)(n, (UINTPTR_MAX - address) / sizeof(char16_t));
    const uintptr_t end = address + n * sizeof(char16_t);
    uintptr_t block = address & ~uintptr_t{15};
    unsigned mask = MatchUnits(block, target) & (~0u << (address - block));
    for (;;) {
        const uintptr_t remaining = end - block;
        if (remaining <= 16) {
            mask &= (1u << remaining) - 1;
            return mask == 0 ? nullptr : UnitAt(block, mask);
        }
        if (mask != 0) return UnitAt(block, mask);
        block += 16;
        mask = MatchUnits(block, target);
    }
}

[[gnu::no_sanitize_address]] const char16_t* FindLastUnit(const char16_t* s, char16_t c) {
    const __m128i target = _mm_set1_epi16(static_cast<short>(c));
    const __m128i zero = _mm_setzero_si128();
    const auto address = reinterpret_cast<uintptr_t>(s);
    uintptr_t block = address & ~uintptr_t{15};
    unsigned skip = ~0u << (address - block);
    const char16_t* found = nullptr;
    for (;; block += 16, skip = ~0u) {
        const __m128i units = _mm_load_si128(reinterpret_cast<const __m128i*>(block));
        unsigned matches = static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi16(units, target))) & skip;
        const unsigned zeros = static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi16(units, zero))) & skip;
        if (zeros != 0) matches &= ((zeros & (0u - zeros)) << 2) - 1;
        if (matches != 0) found = reinterpret_cast<const char16_t*>(block + 30 - std::countl_zero(matches));
        if (zeros != 0) return found;
    }
}
#endif

size_t Length(const char16_t* s) {
#if defined(__SSE2__)
    if (UnitAligned(s)) return static_cast<size_t>(FindUnitOrZero(s, 0) - s);
#endif
    size_t length = 0;
    while (s[length] != 0) ++length;
    return length;
}

constexpr size_t NaiveSearchSlack = 256;

template<typename TUnit, typename TBefore>
size_t MaximalSuffix(const TUnit* needle, size_t length, size_t& period, TBefore before) {
    size_t suffix = SIZE_MAX;
    size_t candidate = 0;
    size_t offset = 1;
    period = 1;
    while (candidate + offset < length) {
        const TUnit next = needle[candidate + offset];
        const TUnit current = needle[suffix + offset];
        if (before(next, current)) {
            candidate += offset;
            offset = 1;
            period = candidate - suffix;
        } else if (next == current) {
            if (offset != period) {
                ++offset;
            } else {
                candidate += period;
                offset = 1;
            }
        } else {
            suffix = candidate++;
            offset = period = 1;
        }
    }
    return suffix;
}

template<typename TUnit>
size_t CriticalFactorization(const TUnit* needle, size_t length, size_t& period) {
    if (length < 3) {
        period = 1;
        return length - 1;
    }
    size_t forwardPeriod = 1;
    size_t reversePeriod = 1;
    const size_t forward = MaximalSuffix(needle, length, forwardPeriod, [](TUnit a, TUnit b) { return a < b; });
    const size_t reverse = MaximalSuffix(needle, length, reversePeriod, [](TUnit a, TUnit b) { return b < a; });
    if (reverse + 1 < forward + 1) {
        period = forwardPeriod;
        return forward + 1;
    }
    period = reversePeriod;
    return reverse + 1;
}

template<typename TUnit, typename TAvailable>
const TUnit* TwoWaySearch(const TUnit* haystack, const TUnit* needle, size_t length, TAvailable available) {
    size_t period = 1;
    const size_t suffix = CriticalFactorization(needle, length, period);
    size_t start = 0;
    if (std::equal(needle, needle + suffix, needle + period)) {
        size_t memory = 0;
        while (available(start + length)) {
            size_t index = std::max(suffix, memory);
            while (index < length && needle[index] == haystack[index + start]) ++index;
            if (index < length) {
                start += index - suffix + 1;
                memory = 0;
                continue;
            }
            index = suffix - 1;
            while (memory < index + 1 && needle[index] == haystack[index + start]) --index;
            if (index + 1 < memory + 1) return haystack + start;
            start += period;
            memory = length - period;
        }
        return nullptr;
    }
    period = std::max(suffix, length - suffix) + 1;
    while (available(start + length)) {
        size_t index = suffix;
        while (index < length && needle[index] == haystack[index + start]) ++index;
        if (index < length) {
            start += index - suffix + 1;
            continue;
        }
        index = suffix - 1;
        while (index != SIZE_MAX && needle[index] == haystack[index + start]) --index;
        if (index == SIZE_MAX) return haystack + start;
        start += period;
    }
    return nullptr;
}

#if defined(__SSE2__)
[[gnu::no_sanitize("address")]] unsigned MatchBytes(uintptr_t block, __m128i target) {
    const __m128i bytes = _mm_load_si128(reinterpret_cast<const __m128i*>(block));
    return static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(bytes, target)));
}

const unsigned char* FindLastByte(const unsigned char* s, unsigned char value, size_t n) {
    const __m128i target = _mm_set1_epi8(static_cast<char>(value));
    const auto start = reinterpret_cast<uintptr_t>(s);
    const uintptr_t last = start + n - 1;
    uintptr_t block = last & ~uintptr_t{15};
    unsigned mask = MatchBytes(block, target) & ((2u << (last - block)) - 1);
    for (;;) {
        if (block <= start) {
            mask &= ~0u << (start - block);
            return mask == 0 ? nullptr : reinterpret_cast<const unsigned char*>(block + 31 - std::countl_zero(mask));
        }
        if (mask != 0) return reinterpret_cast<const unsigned char*>(block + 31 - std::countl_zero(mask));
        block -= 16;
        mask = MatchBytes(block, target);
    }
}
#endif

std::string AsciiPrefix(const char16_t* text) {
    std::string prefix;
    for (; *text != 0 && *text < 0x80; ++text) prefix.push_back(static_cast<char>(*text));
    return prefix;
}

struct NanSubject {
    const char* tail;
    bool negative;
};

NanSubject FindNanSubject(const char* text) {
    while (*text == ' ' || (*text >= '\t' && *text <= '\r')) ++text;
    bool negative = false;
    if (*text == '+' || *text == '-') negative = *text++ == '-';
    if ((text[0] | 0x20) == 'n' && (text[1] | 0x20) == 'a' && (text[2] | 0x20) == 'n') return {text + 3, negative};
    return {nullptr, negative};
}

unsigned HexNanDigit(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0' + 0x10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 0x1a;
    if (c >= 'A' && c <= 'F') return c - 'A' + 0x1a;
    return 0;
}

void ShiftNanWords(std::uint32_t* words, int from, int to, int digits) {
    const int shift = (8 - digits) * 4;
    const int carry = 32 - shift;
    int index = from;
    do {
        words[index] |= words[index + 1] << carry;
        words[index + 1] >>= shift;
    } while (++index < to);
}

template<int Words>
std::uint64_t HexNanPayload(const char* open, const char*& end) {
    std::uint32_t words[Words] = {};
    constexpr int high = Words - 1;
    int top = high;
    int group = high;
    int digits = 0;
    int groupStart = 0;
    int inWord = 0;
    const auto* s = reinterpret_cast<const unsigned char*>(open);
    const auto skipBlanksAndPrefix = [&s](bool inside) {
        while (s[1] != 0 && s[1] <= ' ') ++s;
        if (inside && s[1] == 0) throw std::invalid_argument("strtod: blanks after a NAN payload digit reach the terminating NUL, where the console reads past it");
        if (s[1] == '0' && (s[2] == 'x' || s[2] == 'X') && s[3] > ' ') s += 2;
    };
    skipBlanksAndPrefix(false);
    for (unsigned char c; (c = *++s) != 0;) {
        const unsigned digit = HexNanDigit(c);
        if (digit == 0) {
            if (c <= ' ') {
                if (groupStart < digits) {
                    if (top < group && inWord < 8) ShiftNanWords(words, top, group, inWord);
                    if (top <= 0) {
                        inWord = 8;
                        continue;
                    }
                    groupStart = digits;
                    words[--top] = 0;
                    group = top;
                    inWord = 0;
                }
                skipBlanksAndPrefix(true);
                continue;
            }
            if (c == ')' && digits != 0) {
                end = reinterpret_cast<const char*>(s + 1);
                break;
            }
            for (; c != 0; c = *++s) {
                if (c == ')') {
                    end = reinterpret_cast<const char*>(s + 1);
                    break;
                }
            }
            return 0;
        }
        ++digits;
        if (++inWord > 8) {
            if (top <= 0) continue;
            inWord = 1;
            words[--top] = 0;
        }
        words[top] = (words[top] << 4) | (digit & 0xf);
    }
    if (digits == 0) return 0;
    if (top < group && inWord < 8) ShiftNanWords(words, top, group, inWord);
    if (top > 0) {
        int to = 0;
        int from = top;
        do words[to++] = words[from++];
        while (from <= high);
        do words[to++] = 0;
        while (to <= high);
    } else {
        words[high] &= 0xffffffffu >> (Words == 2 ? 12 : 8);
    }
    if constexpr (Words == 2) {
        if (words[0] == 0 && words[1] == 0) words[0] = 1;
        return (static_cast<std::uint64_t>(words[1]) << 32) | words[0];
    } else {
        if (words[0] == 0) words[0] = 1;
        return words[0];
    }
}

const char* NanSequenceEnd(const char* tail) {
    if (*tail != '(') return tail;
    const char* cursor = tail + 1;
    while ((*cursor >= '0' && *cursor <= '9') || ((*cursor | 0x20) >= 'a' && (*cursor | 0x20) <= 'z') || *cursor == '_') ++cursor;
    return *cursor == ')' ? cursor + 1 : tail;
}

template<typename TFloat>
TFloat NanValue(const NanSubject& subject, const char*& end) {
    if constexpr (std::is_same_v<TFloat, double>) {
        end = subject.tail;
        const std::uint64_t payload = *subject.tail == '(' ? HexNanPayload<2>(subject.tail, end) : 0;
        return std::bit_cast<double>((subject.negative ? 0x8000000000000000ull : 0) | 0x7ff8000000000000ull | payload);
    } else if constexpr (std::is_same_v<TFloat, float>) {
        end = subject.tail;
        const auto payload = static_cast<std::uint32_t>(*subject.tail == '(' ? HexNanPayload<1>(subject.tail, end) : 0);
        return std::bit_cast<float>((subject.negative ? 0x80000000u : 0) | 0x7fc00000u | payload);
    } else {
        end = NanSequenceEnd(subject.tail);
        TFloat value{};
        const std::uint64_t significand = 0xc000000000000000u;
        const std::uint16_t signExponent = 0x7fff;
        std::memcpy(&value, &significand, sizeof(significand));
        std::memcpy(reinterpret_cast<unsigned char*>(&value) + sizeof(significand), &signExponent, sizeof(signExponent));
        return value;
    }
}

struct HexadecimalSubject {
    std::uint64_t significand;
    long long exponent;
};

constexpr long long HexadecimalExponentLimit = 1ll << 62;

HexadecimalSubject ReadHexadecimalSubject(const char* digits, const char* parsedEnd) {
    std::uint64_t significand = 0;
    long long exponent = 0;
    bool fraction = false;
    bool sticky = false;
    const char* cursor = digits;
    for (; cursor < parsedEnd && (*cursor | 0x20) != 'p'; ++cursor) {
        if (*cursor == '.') {
            fraction = true;
            continue;
        }
        const unsigned digit = HexNanDigit(static_cast<unsigned char>(*cursor)) & 0xf;
        if (significand >> 60 == 0) {
            significand = significand << 4 | digit;
            if (fraction) exponent -= 4;
        } else {
            sticky = sticky || digit != 0;
            if (!fraction) exponent += 4;
        }
    }
    if (cursor < parsedEnd) {
        ++cursor;
        const bool negative = *cursor == '-';
        if (*cursor == '+' || *cursor == '-') ++cursor;
        long long scale = 0;
        for (; cursor < parsedEnd; ++cursor) {
            const int digit = *cursor - '0';
            scale = scale > (HexadecimalExponentLimit - digit) / 10 ? HexadecimalExponentLimit : scale * 10 + digit;
        }
        exponent += negative ? -scale : scale;
    }
    if (significand == 0) return {0, 0};
    const int shift = std::countl_zero(significand);
    return {(significand << shift) | (sticky ? 1u : 0u), exponent - shift};
}

double RoundHexadecimalSubnormal(const HexadecimalSubject& exact, bool negative) {
    const int shift = static_cast<int>(-1074 - exact.exponent);
    const std::uint64_t remainder = exact.significand & ((1ull << shift) - 1);
    const std::uint64_t half = 1ull << (shift - 1);
    std::uint64_t bits = exact.significand >> shift;
    switch (std::fegetround()) {
    case FE_UPWARD: bits += remainder != 0 && !negative; break;
    case FE_DOWNWARD: bits += remainder != 0 && negative; break;
    case FE_TOWARDZERO: break;
    default: bits += remainder > half || (remainder == half && (bits & 1) != 0); break;
    }
    return std::bit_cast<double>(bits | (negative ? 0x8000000000000000ull : 0));
}

template<typename TParse>
auto ParseAsciiPrefixHost(const char16_t* text, char16_t** end, TParse parse) {
    const std::string prefix = AsciiPrefix(text);
    char* parsedEnd = nullptr;
    const auto value = parse(prefix.c_str(), &parsedEnd);
    SonyStoreHostEnd(end, const_cast<char16_t*>(text) + (parsedEnd - prefix.c_str()));
    return value;
}

template<typename TParse>
auto ParseAsciiPrefix(const char16_t* text, char16_t** end, TParse parse) {
    char16_t* parsedEnd = nullptr;
    const auto value = ParseAsciiPrefixHost(text, &parsedEnd, parse);
    SonyStoreEnd(end, parsedEnd);
    return value;
}

bool FlushToZeroEnabled() {
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
    return (_mm_getcsr() & 0x8000) != 0;
#else
    return false;
#endif
}

template<typename TFloat>
TFloat ParseFloatHost(const char* text, char** end, TFloat (*parse)(const char*, char**)) {
    if (const NanSubject subject = FindNanSubject(text); subject.tail != nullptr) {
        const char* stop = subject.tail;
        const TFloat value = NanValue<TFloat>(subject, stop);
        SonyStoreHostEnd(end, const_cast<char*>(stop));
        return value;
    }
    char* parsedEnd = nullptr;
    const int saved = errno;
    const TFloat value = parse(text, &parsedEnd);
    if (errno == ERANGE && value != 0 && (value < 0 ? -value : value) < std::numeric_limits<TFloat>::min()) errno = saved;
    SonyStoreHostEnd(end, parsedEnd);
    const char* subject = text;
    while (std::isspace(static_cast<unsigned char>(*subject))) ++subject;
    if (parsedEnd == text) {
        if (subject[0] != '-') return TFloat{0};
        if constexpr (std::is_same_v<TFloat, float>) return subject[1] == '\0' ? TFloat{0} : -TFloat{0};
        const bool special = std::strchr("iInN", subject[1]) != nullptr && subject[1] != '\0';
        return std::is_same_v<TFloat, long double> && !special ? -TFloat{0} : TFloat{0};
    }
    if (*subject == '+' || *subject == '-') ++subject;
    const bool hexadecimal = subject[0] == '0' && (subject[1] == 'x' || subject[1] == 'X') && parsedEnd > subject + 2;
    if constexpr (std::is_same_v<TFloat, float>) {
        constexpr auto minimumNormalBits = std::bit_cast<std::uint32_t>(std::numeric_limits<float>::min());
        const std::uint32_t magnitude = std::bit_cast<std::uint32_t>(value) & 0x7fffffffu;
        if (magnitude - 1u < minimumNormalBits - 1u) {
            const long double exact = std::fabs(std::strtold(text, nullptr));
            const long double parsed = std::ldexp(static_cast<long double>(magnitude), -149);
            const bool roundedUp = magnitude == 1 && exact < parsed;
            errno = hexadecimal ? (roundedUp ? ERANGE : saved) : (parsed != exact ? ERANGE : saved);
        }
        return value;
    }
    if (!hexadecimal) {
        if constexpr (std::is_same_v<TFloat, double>) {
            const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
            constexpr std::uint64_t signMask = 1ull << 63;
            constexpr auto minimumNormalBits = std::bit_cast<std::uint64_t>(std::numeric_limits<double>::min());
            const std::uint64_t magnitude = bits & ~signMask;
            if (FlushToZeroEnabled() && magnitude - 1 < minimumNormalBits - 1) {
                errno = ERANGE;
                return std::bit_cast<double>(bits & signMask);
            }
        }
        return value;
    }
    if constexpr (std::is_same_v<TFloat, double>) {
        const HexadecimalSubject exact = ReadHexadecimalSubject(subject + 2, parsedEnd);
        const long long leadingExponent = exact.exponent + 63;
        if (exact.significand == 0 || leadingExponent > -1075) {
            if (std::isfinite(value)) errno = saved;
            if (exact.significand == 0 || leadingExponent > -1023) return value;
            return RoundHexadecimalSubnormal(exact, std::signbit(value));
        }
        errno = ERANGE;
        const bool smallest = leadingExponent == -1075 && (exact.significand & 0x7fffffffffffffffull) >= (1ull << 11);
        const double magnitude = smallest ? std::numeric_limits<double>::denorm_min() : 0.0;
        return std::signbit(value) ? -magnitude : magnitude;
    } else if (errno == ERANGE) {
        errno = saved;
    }
    return value;
}

template<typename TFloat>
TFloat ParseFloat(const char* text, char** end, TFloat (*parse)(const char*, char**)) {
    char* parsedEnd = nullptr;
    const TFloat value = ParseFloatHost<TFloat>(text, &parsedEnd, parse);
    SonyStoreEnd(end, parsedEnd);
    return value;
}

bool HasHexadecimalPrefix(const char* text, const char* parsedEnd) {
    while (std::isspace(static_cast<unsigned char>(*text))) ++text;
    if (*text == '+' || *text == '-') ++text;
    return text[0] == '0' && (text[1] == 'x' || text[1] == 'X') && parsedEnd > text + 2;
}

}

double SonyStrtodHost_nid_no_patch(const char* str, char** end) {
    char* parsedEnd = nullptr;
    const double value = ParseFloatHost<double>(str, &parsedEnd, std::strtod);
    if (parsedEnd != str && !HasHexadecimalPrefix(str, parsedEnd) && std::fpclassify(value) == FP_SUBNORMAL) errno = ERANGE;
    SonyStoreHostEnd(end, parsedEnd);
    return value;
}

float SonyStrtofHost_nid_no_patch(const char* str, char** end) {
    return ParseFloatHost<float>(str, end, std::strtof);
}

long double SonyStrtoldHost_nid_no_patch(const char* str, char** end) {
    return ParseFloatHost<long double>(str, end, std::strtold);
}

long long SonyStrtollHost_nid_no_patch(const char* str, char** end, int base) {
    return ParseIntegerHost<long long>(str, end, base, std::strtoll);
}

unsigned long long SonyStrtoullHost_nid_no_patch(const char* str, char** end, int base) {
    return ParseIntegerHost<unsigned long long>(str, end, base, std::strtoull);
}

extern "C" {

const char* NanSubjectEnd_nid_no_patch(const char* text) {
    if (text == nullptr) return nullptr;
    const auto subject = FindNanSubject(text);
    return subject.tail == nullptr ? nullptr : NanSequenceEnd(subject.tail);
}

void* APS5_VABI memset_nid_no_patch(void* s, int c, size_t n) {
    // APS5_LOG_OUT("s=%p c=%d n=%zu", s, c, n);
    return std::memset(s, c, n);
}


void* APS5_VABI memset_nid_postfix(void* s, int c, size_t n) {
    return memset_nid_no_patch(s, c, n);
}

void* APS5_VABI memset_explicit_nid_postfix(void* destination, int value, size_t count) {
    auto* bytes = static_cast<volatile unsigned char*>(destination);
    for (size_t index = 0; index < count; ++index) bytes[index] = static_cast<unsigned char>(value);
    return destination;
}

void APS5_VABI bzero_nid_postfix(void* destination, size_t count) {
    std::memset(destination, 0, count);
}

void APS5_VABI bcopy_nid_postfix(const void* source, void* destination, size_t count) {
    if (count != 0) std::memmove(destination, source, count);
}

void* APS5_VABI memcpy_nid_no_patch(void* dest, const void* src, size_t n) {
    return std::memcpy(dest, src, n);
}


void* APS5_VABI memcpy_nid_postfix(void* dest, const void* src, size_t n) {
    return memcpy_nid_no_patch(dest, src, n);
}

void* APS5_VABI memmove_nid_no_patch(void* dest, const void* src, size_t n) {
    return std::memmove(dest, src, n);
}


void* APS5_VABI memmove_nid_postfix(void* dest, const void* src, size_t n) {
    return memmove_nid_no_patch(dest, src, n);
}

int APS5_VABI memcmp_nid_no_patch(const void* s1, const void* s2, size_t n) {
    return std::memcmp(s1, s2, n) == 0 ? 0 : ByteDifference(s1, s2, n, false);
}


int APS5_VABI memcmp_nid_postfix(const void* s1, const void* s2, size_t n) {
    return memcmp_nid_no_patch(s1, s2, n);
}

const void* APS5_VABI memchr_nid_no_patch(const void* s, int c, size_t n) {
    return std::memchr(s, c, n);
}


const void* APS5_VABI memchr_nid_postfix(const void* s, int c, size_t n) {
    return memchr_nid_no_patch(s, c, n);
}

void* APS5_VABI memrchr_nid_postfix(const void* s, int c, size_t n) {
    const auto* bytes = static_cast<const unsigned char*>(s);
    const auto value = static_cast<unsigned char>(c);
#if defined(__SSE2__)
    if (n != 0 && n <= UINTPTR_MAX - reinterpret_cast<uintptr_t>(bytes)) {
        return const_cast<unsigned char*>(FindLastByte(bytes, value, n));
    }
#endif
    while (n != 0) {
        --n;
        if (bytes[n] == value) return const_cast<unsigned char*>(bytes + n);
    }
    return nullptr;
}

void* APS5_VABI memccpy_nid_postfix(void* dest, const void* src, int c, size_t n) {
    auto* d = static_cast<unsigned char*>(dest);
    const auto* s = static_cast<const unsigned char*>(src);
    if (n == 0) return nullptr;
    const auto* found = static_cast<const unsigned char*>(std::memchr(s, static_cast<unsigned char>(c), n));
    const size_t count = found == nullptr ? n : static_cast<size_t>(found - s) + 1;
    std::memmove(d, s, count);
    return found == nullptr ? nullptr : d + count;
}

void* APS5_VABI memmem_nid_postfix(const void* haystack, size_t haystacklen, const void* needle, size_t needlelen) {
    if (needlelen == 0) return const_cast<void*>(haystack);
    if (haystacklen < needlelen) return nullptr;
    const auto* h = static_cast<const unsigned char*>(haystack);
    const auto* n = static_cast<const unsigned char*>(needle);
    const size_t limit = haystacklen - needlelen;
    size_t wasted = 0;
    for (size_t start = 0; start <= limit; ++start) {
        const void* candidate = std::memchr(h + start, n[0], limit - start + 1);
        if (candidate == nullptr) return nullptr;
        start = static_cast<size_t>(static_cast<const unsigned char*>(candidate) - h);
        size_t matched = 1;
        while (matched < needlelen && h[start + matched] == n[matched]) ++matched;
        if (matched == needlelen) return const_cast<unsigned char*>(h + start);
        wasted += matched;
        if (wasted > start + NaiveSearchSlack) {
            const size_t rest = haystacklen - start - 1;
            return const_cast<unsigned char*>(TwoWaySearch(h + start + 1, n, needlelen, [rest](size_t end) { return end <= rest; }));
        }
    }
    return nullptr;
}

int APS5_VABI strcmp_nid_no_patch(const char* s1, const char* s2) {
    return std::strcmp(s1, s2) == 0 ? 0 : ByteDifference(s1, s2, std::numeric_limits<size_t>::max(), true);
}


int APS5_VABI strcmp_nid_postfix(const char* s1, const char* s2) {
    return strcmp_nid_no_patch(s1, s2);
}

int APS5_VABI strncmp_nid_no_patch(const char* s1, const char* s2, size_t n) {
    return std::strncmp(s1, s2, n) == 0 ? 0 : ByteDifference(s1, s2, n, true);
}


int APS5_VABI strncmp_nid_postfix(const char* s1, const char* s2, size_t n) {
    return strncmp_nid_no_patch(s1, s2, n);
}

size_t APS5_VABI strlen_nid_no_patch(const char* s) {
    return std::strlen(s);
}


size_t APS5_VABI strlen_nid_postfix(const char* s) {
    return strlen_nid_no_patch(s);
}

char* APS5_VABI strcpy_nid_no_patch(char* dest, const char* src) {
    return std::strcpy(dest, src);
}


char* APS5_VABI strcpy_nid_postfix(char* dest, const char* src) {
    return strcpy_nid_no_patch(dest, src);
}

char* APS5_VABI strncpy_nid_no_patch(char* dest, const char* src, size_t count) {
    return std::strncpy(dest, src, count);
}


char* APS5_VABI strncpy_nid_postfix(char* dest, const char* src, size_t count) {
    return strncpy_nid_no_patch(dest, src, count);
}

char* APS5_VABI strcat_nid_no_patch(char* dest, const char* src) {
    return std::strcat(dest, src);
}


char* APS5_VABI strcat_nid_postfix(char* dest, const char* src) {
    return strcat_nid_no_patch(dest, src);
}

const char* APS5_VABI strchr_nid_no_patch(const char* s, int c) {
    return std::strchr(s, c);
}


const char* APS5_VABI strchr_nid_postfix(const char* s, int c) {
    return strchr_nid_no_patch(s, c);
}

char* APS5_VABI index_nid_postfix(const char* s, int c) {
    return const_cast<char*>(strchr_nid_postfix(s, c));
}

char* APS5_VABI strrchr_nid_no_patch(const char* s, int c) {
    return std::strrchr(const_cast<char*>(s), static_cast<char>(c));
}


char* APS5_VABI strrchr_nid_postfix(const char* s, int c) {
    return strrchr_nid_no_patch(s, c);
}

char* APS5_VABI rindex_nid_postfix(const char* s, int c) {
    return strrchr_nid_postfix(s, c);
}

int APS5_VABI ffs_nid_postfix(int value) {
    return value == 0 ? 0 : std::countr_zero(static_cast<unsigned int>(value)) + 1;
}

int APS5_VABI ffsl_nid_postfix(std::int64_t value) {
    return value == 0 ? 0 : std::countr_zero(static_cast<std::uint64_t>(value)) + 1;
}

int APS5_VABI ffsll_nid_postfix(std::int64_t value) {
    return value == 0 ? 0 : std::countr_zero(static_cast<std::uint64_t>(value)) + 1;
}

int APS5_VABI fls_nid_postfix(int mask) {
    return mask == 0 ? 0 : 32 - std::countl_zero(static_cast<std::uint32_t>(mask));
}

int APS5_VABI flsl_nid_postfix(std::int64_t mask) {
    return mask == 0 ? 0 : 64 - std::countl_zero(static_cast<std::uint64_t>(mask));
}

int APS5_VABI flsll_nid_postfix(std::int64_t mask) {
    return mask == 0 ? 0 : 64 - std::countl_zero(static_cast<std::uint64_t>(mask));
}

char* APS5_VABI strstr_nid_no_patch(const char* haystack, const char* needle) {
    return std::strstr(const_cast<char*>(haystack), needle);
}


char* APS5_VABI strstr_nid_postfix(const char* haystack, const char* needle) {
    return strstr_nid_no_patch(haystack, needle);
}

size_t APS5_VABI strlcpy_nid_no_patch(char* dest, const char* src, size_t size) {
    const size_t srcLen = std::strlen(src);
    if (size != 0u) {
        const size_t copyLen = srcLen < size - 1u ? srcLen : size - 1u;
        std::memcpy(dest, src, copyLen);
        dest[copyLen] = '\0';
    }
    return srcLen;
}


size_t APS5_VABI strlcpy_nid_postfix(char* dest, const char* src, size_t size) {
    return strlcpy_nid_no_patch(dest, src, size);
}

bool StopAtRejectedSign_nid_no_patch(const char* str, char** endptr) {
    const auto space = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    auto cursor = reinterpret_cast<std::uintptr_t>(str);
    char c;
    do {
        if (!GuestCopyIn_nid_no_patch(&c, reinterpret_cast<const void*>(cursor), 1)) return false;
        ++cursor;
    } while (space(c));
    if (c != '+' && c != '-') return false;
    if (!GuestCopyIn_nid_no_patch(&c, reinterpret_cast<const void*>(cursor), 1)) return false;
    if (c != '+' && c != '-' && !space(c)) return false;
    SonyStoreEnd(endptr, const_cast<char*>(str));
    return true;
}

bool StopAtPrefixLetter_nid_no_patch(const char* str, char** endptr, int base) {
    if (base != 0 && base != 2 && base != 16) return false;
    const char* const start = str;
    while (*str == ' ' || (*str >= '\t' && *str <= '\r')) ++str;
    if (*str == '+' || *str == '-') ++str;
    if (str[0] != '0' || str[1] == '\0') return false;
    const char next = str[2];
    const bool binary = base != 16 && (str[1] == 'b' || str[1] == 'B') && (next == '0' || next == '1');
    const bool hexDigit = (next >= '0' && next <= '9') || (next >= 'a' && next <= 'f') || (next >= 'A' && next <= 'F');
    const bool bareHex = base != 2 && (str[1] == 'x' || str[1] == 'X') && !hexDigit;
    if (!binary && !bareHex) return false;
    SonyStoreHostEnd(endptr, const_cast<char*>(binary ? str + 1 : start));
    return true;
}

bool RejectIntegerBase_nid_no_patch(const char* str, char** endptr, int base, bool setError) {
    if (base == 0 || (base >= 2 && base <= 36)) return false;
    SonyStoreHostEnd(endptr, const_cast<char*>(str));
    if (setError) errno = EINVAL;
    return true;
}

std::int64_t APS5_VABI strtol_nid_no_patch(const char* str, char** endptr, int base) {
    if ((base < 0 || base == 1 || base > 36) && StopAtRejectedSign_nid_no_patch(str, endptr)) return 0;
    return ParseInteger<long long>(str, endptr, base, std::strtoll);
}


std::int64_t APS5_VABI strtol_nid_postfix(const char* str, char** endptr, int base) {
    return strtol_nid_no_patch(str, endptr, base);
}

std::uint64_t APS5_VABI strtoul_nid_postfix(const char* str, char** endptr, int base) {
    return ParseInteger<unsigned long long>(str, endptr, base, std::strtoull);
}

long long APS5_VABI strtoll_nid_no_patch(const char* str, char** endptr, int base) {
    return strtol_nid_no_patch(str, endptr, base);
}


long long APS5_VABI strtoll_nid_postfix(const char* str, char** endptr, int base) {
    return strtoll_nid_no_patch(str, endptr, base);
}

unsigned long long APS5_VABI strtoull_nid_no_patch(const char* str, char** endptr, int base) {
    return ParseInteger<unsigned long long>(str, endptr, base, std::strtoull);
}


unsigned long long APS5_VABI strtoull_nid_postfix(const char* str, char** endptr, int base) {
    return strtoull_nid_no_patch(str, endptr, base);
}

long long APS5_VABI strtoq_nid_postfix(const char* str, char** endptr, int base) {
    return strtoll_nid_postfix(str, endptr, base);
}

unsigned long long APS5_VABI strtouq_nid_postfix(const char* str, char** endptr, int base) {
    return strtoull_nid_postfix(str, endptr, base);
}

double APS5_VABI strtod_nid_no_patch(const char* str, char** endptr) {
    char* parsedEnd = nullptr;
    const double value = SonyStrtodHost_nid_no_patch(str, &parsedEnd);
    SonyStoreEnd(endptr, parsedEnd);
    return value;
}


double APS5_VABI strtod_nid_postfix(const char* str, char** endptr) {
    return strtod_nid_no_patch(str, endptr);
}

double APS5_VABI atof_nid_no_patch(const char* str) { return strtod_nid_postfix(str, nullptr); }


double APS5_VABI atof_nid_postfix(const char* str) {
    return atof_nid_no_patch(str);
}
float APS5_VABI strtof_nid_no_patch(const char* str, char** endptr) {
    return ParseFloat<float>(str, endptr, std::strtof);
}


float APS5_VABI strtof_nid_postfix(const char* str, char** endptr) {
    return strtof_nid_no_patch(str, endptr);
}
long double APS5_VABI strtold_nid_postfix(const char* str, char** endptr) {
    static_assert(sizeof(long double) == 16, "Guest long double requires x87 extended precision storage");
    return ParseFloat<long double>(str, endptr, std::strtold);
}

int APS5_VABI atoi_nid_postfix(const char* str) {
    return static_cast<int>(strtoull_nid_postfix(str, nullptr, 10));
}

std::int64_t APS5_VABI atol_nid_postfix(const char* str) {
    return static_cast<std::int64_t>(strtoull_nid_postfix(str, nullptr, 10));
}

long long APS5_VABI atoll_nid_postfix(const char* str) {
    return static_cast<long long>(strtoull_nid_postfix(str, nullptr, 10));
}

std::div_t APS5_VABI div_nid_no_patch(int numerator, int denominator) {
    if (denominator == -1) {
        if (numerator == std::numeric_limits<int>::min()) GuestFault_nid_no_patch("div_nid_postfix");
        return {static_cast<int>(0u - static_cast<unsigned int>(numerator)), 0};
    }
    return std::div(numerator, denominator);
}


std::div_t APS5_VABI div_nid_postfix(int numerator, int denominator) {
    return div_nid_no_patch(numerator, denominator);
}

const char16_t* APS5_VABI wmemchr_nid_no_patch(const char16_t* s, char16_t c, size_t n) {
#if defined(__SSE2__)
    if (n != 0 && UnitAligned(s)) return FindUnit(s, c, n);
#endif
    for (; n != 0; ++s, --n) {
        if (*s == c) return s;
    }
    return nullptr;
}


const char16_t* APS5_VABI wmemchr_nid_postfix(const char16_t* s, char16_t c, size_t n) {
    return wmemchr_nid_no_patch(s, c, n);
}

int APS5_VABI wmemcmp_nid_no_patch(const char16_t* s1, const char16_t* s2, size_t n) {
#if defined(__SSE2__)
    const size_t equal = EqualUnits<false>(s1, s2, n);
    s1 += equal;
    s2 += equal;
    n -= equal;
#endif
    for (; n != 0; ++s1, ++s2, --n) {
        if (*s1 != *s2) return CompareUnits(*s1, *s2);
    }
    return 0;
}


int APS5_VABI wmemcmp_nid_postfix(const char16_t* s1, const char16_t* s2, size_t n) {
    return wmemcmp_nid_no_patch(s1, s2, n);
}

char16_t* APS5_VABI wmemcpy_nid_no_patch(char16_t* dest, const char16_t* src, size_t n) {
    if (n > SIZE_MAX / sizeof(char16_t)) throw std::invalid_argument(std::string("wmemcpy_nid_postfix") + ": count overflows the byte size");
    if (n != 0) std::memcpy(dest, src, n * sizeof(char16_t));
    return dest;
}


char16_t* APS5_VABI wmemcpy_nid_postfix(char16_t* dest, const char16_t* src, size_t n) {
    return wmemcpy_nid_no_patch(dest, src, n);
}

char16_t* APS5_VABI wmemmove_nid_no_patch(char16_t* dest, const char16_t* src, size_t n) {
    if (n > SIZE_MAX / sizeof(char16_t)) throw std::invalid_argument(std::string("wmemmove_nid_postfix") + ": count overflows the byte size");
    if (n != 0) std::memmove(dest, src, n * sizeof(char16_t));
    return dest;
}


char16_t* APS5_VABI wmemmove_nid_postfix(char16_t* dest, const char16_t* src, size_t n) {
    return wmemmove_nid_no_patch(dest, src, n);
}

}

namespace {

unsigned long long WcstoullHost(const char16_t* text, char16_t** end, int base) {
    return ParseAsciiPrefixHost(text, end, [base](const char* ascii, char** parsedEnd) {
        return ParseIntegerHost<unsigned long long>(ascii, parsedEnd, base, std::strtoull, false);
    });
}

unsigned long long WStoullHost(const char16_t* str, char16_t** endptr, int base) {
    static constexpr char16_t digits[] = u"0123456789abcdefghijklmnopqrstuvwxyz";
    static constexpr signed char maxDigits[] = {0, 0, 65, 41, 33, 28, 25, 23, 22, 21, 20, 19, 18, 18, 17, 17, 17, 16, 16,
        16, 15, 15, 15, 15, 14, 14, 14, 14, 14, 14, 14, 13, 13, 13, 13, 13, 13};
    const char16_t* current = str;
    while (_Iswctype_nid_postfix(*current, 9)) ++current;
    const char16_t sign = *current == u'-' || *current == u'+' ? *current++ : u'+';
    if (base < 0 || base == 1 || base > 36) {
        SonyStoreHostEnd(endptr, const_cast<char16_t*>(str));
        return 0;
    }
    const bool hexPrefix = current[0] == u'0' && (current[1] | 0x20) == u'x';
    if (base == 0) base = current[0] != u'0' ? 10 : hexPrefix ? 16 : 8;
    if (base == 16 && hexPrefix) current += 2;
    const char16_t* const start = current;
    while (*current == u'0') ++current;
    const char16_t* const significant = current;
    unsigned long long value = 0;
    unsigned long long previous = 0;
    unsigned long long digit = 0;
    for (const char16_t* found; (found = wmemchr_nid_postfix(digits, static_cast<char16_t>(_Towctrans_nid_postfix(*current, 1)),
             static_cast<std::size_t>(base))) != nullptr; ++current) {
        previous = value;
        digit = static_cast<unsigned long long>(found - digits);
        value = value * static_cast<unsigned long long>(base) + digit;
    }
    if (current == start) {
        SonyStoreHostEnd(endptr, const_cast<char16_t*>(str));
        return 0;
    }
    const std::ptrdiff_t excess = (current - significant) - maxDigits[base];
    if (excess > 0 || (excess == 0 && (value < digit || (value - digit) / static_cast<unsigned long long>(base) != previous))) {
        errno = ERANGE;
        value = std::numeric_limits<unsigned long long>::max();
    } else if (sign == u'-') {
        value = 0 - value;
    }
    SonyStoreHostEnd(endptr, const_cast<char16_t*>(current));
    return value;
}

}

extern "C" {

int APS5_VABI strcasecmp_nid_no_patch(const char* s1, const char* s2) {
    for (;; ++s1, ++s2) {
        if (*s1 == *s2) {
            if (*s1 == 0) return 0;
            continue;
        }
        const int a = tolower_nid_postfix(static_cast<unsigned char>(*s1));
        const int b = tolower_nid_postfix(static_cast<unsigned char>(*s2));
        if (a != b || *s1 == 0) return (a > b) - (a < b);
    }
}


int APS5_VABI strcasecmp_nid_postfix(const char* s1, const char* s2) {
    return strcasecmp_nid_no_patch(s1, s2);
}

int APS5_VABI strncasecmp_nid_no_patch(const char* s1, const char* s2, size_t n) {
    for (; n != 0; ++s1, ++s2, --n) {
        if (*s1 == *s2) {
            if (*s1 == 0) break;
            continue;
        }
        const int a = tolower_nid_postfix(static_cast<unsigned char>(*s1));
        const int b = tolower_nid_postfix(static_cast<unsigned char>(*s2));
        if (a != b) return a < b ? -1 : 1;
        if (*s1 == 0) break;
    }
    return 0;
}


int APS5_VABI strncasecmp_nid_postfix(const char* s1, const char* s2, size_t n) {
    return strncasecmp_nid_no_patch(s1, s2, n);
}

int APS5_VABI bcmp_nid_no_patch(const void* s1, const void* s2, size_t n) {
    return n != 0 && std::memcmp(s1, s2, n) != 0 ? 1 : 0;
}


int APS5_VABI bcmp_nid_postfix(const void* s1, const void* s2, size_t n) {
    return bcmp_nid_no_patch(s1, s2, n);
}

size_t APS5_VABI strspn_nid_no_patch(const char* s, const char* accept) {
    return std::strspn(s, accept);
}


size_t APS5_VABI strspn_nid_postfix(const char* s, const char* accept) {
    return strspn_nid_no_patch(s, accept);
}

int APS5_VABI strcoll_nid_postfix(const char* s1, const char* s2) {
    for (;; ++s1, ++s2) {
        const int a = static_cast<unsigned char>(*s1);
        const int b = static_cast<unsigned char>(*s2);
        if (a != b || a == 0) return a - b;
    }
}

int APS5_VABI strncpy_s_nid_no_patch(char* dest, size_t destsz, const char* src, size_t count) {
    return SonyCopyStringS("strncpy_s", dest, destsz, src, count, true);
}


int APS5_VABI strncpy_s_nid_postfix(char* dest, size_t destsz, const char* src, size_t count) {
    return strncpy_s_nid_no_patch(dest, destsz, src, count);
}

int APS5_VABI strcpy_s_nid_no_patch(char* dest, size_t destsz, const char* src) {
    return SonyCopyStringS("strcpy_s", dest, destsz, src, SIZE_MAX, false);
}


int APS5_VABI strcpy_s_nid_postfix(char* dest, size_t destsz, const char* src) {
    return strcpy_s_nid_no_patch(dest, destsz, src);
}

int APS5_VABI strncat_s_nid_no_patch(char* dest, size_t destsz, const char* src, size_t count) {
    return SonyAppendStringS("strncat_s", dest, destsz, src, count, true, false);
}


int APS5_VABI strncat_s_nid_postfix(char* dest, size_t destsz, const char* src, size_t count) {
    return strncat_s_nid_no_patch(dest, destsz, src, count);
}

int APS5_VABI strcat_s_nid_postfix(char* dest, size_t destsz, const char* src) {
    return SonyAppendStringS("strcat_s", dest, destsz, src, SIZE_MAX, false, true);
}

int APS5_VABI memcpy_s_nid_no_patch(void* dest, size_t destsz, const void* src, size_t count) {
    return SonyCopyMemoryS("memcpy_s", static_cast<unsigned char*>(dest), destsz, static_cast<const unsigned char*>(src), count, false);
}


int APS5_VABI memcpy_s_nid_postfix(void* dest, size_t destsz, const void* src, size_t count) {
    return memcpy_s_nid_no_patch(dest, destsz, src, count);
}

int APS5_VABI memmove_s_nid_postfix(void* dest, size_t destsz, const void* src, size_t count) {
    return SonyCopyMemoryS("memmove_s", static_cast<unsigned char*>(dest), destsz, static_cast<const unsigned char*>(src), count, true);
}

int APS5_VABI memset_s_nid_no_patch(void* dest, size_t destsz, int value, size_t count) {
    constexpr int GuestErange = 34;
    constexpr size_t RsizeMax = SIZE_MAX >> 3;
    if (!dest || destsz > RsizeMax || count > destsz) {
        SonyInvokeConstraintHandler("memset_s: bad destination argument", nullptr, GuestErange);
        return GuestErange;
    }
    auto* bytes = static_cast<volatile unsigned char*>(dest);
    for (size_t index = 0; index < count; ++index) bytes[index] = static_cast<unsigned char>(value);
    return 0;
}


int APS5_VABI memset_s_nid_postfix(void* dest, size_t destsz, int value, size_t count) {
    return memset_s_nid_no_patch(dest, destsz, value, count);
}

char* APS5_VABI strnstr_nid_postfix(const char* haystack, const char* needle, size_t length) {
    const size_t needleLength = std::strlen(needle);
    if (needleLength == 0) return const_cast<char*>(haystack);
    size_t wasted = 0;
    for (size_t start = 0; start < length && haystack[start] != '\0'; ++start) {
        if (needleLength > length - start) break;
        if (haystack[start] != needle[0]) continue;
        size_t matched = 1;
        while (matched < needleLength && haystack[start + matched] == needle[matched]) ++matched;
        if (matched == needleLength) return const_cast<char*>(haystack + start);
        wasted += matched;
        if (wasted > start + NaiveSearchSlack) {
            const char* rest = haystack + start + 1;
            const size_t bound = length - start - 1;
            size_t known = 0;
            return const_cast<char*>(TwoWaySearch(rest, needle, needleLength, [rest, bound, &known](size_t end) {
                if (end > bound) return false;
                for (; known < end; ++known) {
                    if (rest[known] == '\0') return false;
                }
                return true;
            }));
        }
    }
    return nullptr;
}

unsigned long long APS5_VABI _Stoull_nid_postfix(const char* str, char** endptr, int base) {
    return ParseInteger<unsigned long long>(str, endptr, base, std::strtoull, false);
}

size_t APS5_VABI wcslen_nid_no_patch(const char16_t* s) {
    return Length(s);
}


size_t APS5_VABI wcslen_nid_postfix(const char16_t* s) {
    return wcslen_nid_no_patch(s);
}

size_t APS5_VABI wcsnlen_s_nid_no_patch(const char16_t* s, size_t maxlen) {
    if (!s) return 0;
#if defined(__SSE2__)
    if (maxlen != 0 && UnitAligned(s)) {
        const char16_t* end = FindUnit(s, 0, maxlen);
        return end == nullptr ? maxlen : static_cast<size_t>(end - s);
    }
#endif
    size_t length = 0;
    while (length < maxlen && s[length] != 0) ++length;
    return length;
}


size_t APS5_VABI wcsnlen_s_nid_postfix(const char16_t* s, size_t maxlen) {
    return wcsnlen_s_nid_no_patch(s, maxlen);
}

int APS5_VABI wcscmp_nid_no_patch(const char16_t* s1, const char16_t* s2) {
#if defined(__SSE2__)
    const size_t equal = EqualUnits<true>(s1, s2, SIZE_MAX);
    s1 += equal;
    s2 += equal;
#endif
    for (; *s1 == *s2; ++s1, ++s2) {
        if (*s1 == 0) return 0;
    }
    return CompareUnits(*s1, *s2);
}


int APS5_VABI wcscmp_nid_postfix(const char16_t* s1, const char16_t* s2) {
    return wcscmp_nid_no_patch(s1, s2);
}

int APS5_VABI wcsncmp_nid_no_patch(const char16_t* s1, const char16_t* s2, size_t n) {
#if defined(__SSE2__)
    const size_t equal = EqualUnits<true>(s1, s2, n);
    s1 += equal;
    s2 += equal;
    n -= equal;
#endif
    for (; n != 0; ++s1, ++s2, --n) {
        if (*s1 != *s2) return CompareUnits(*s1, *s2);
        if (*s1 == 0) return 0;
    }
    return 0;
}


int APS5_VABI wcsncmp_nid_postfix(const char16_t* s1, const char16_t* s2, size_t n) {
    return wcsncmp_nid_no_patch(s1, s2, n);
}

char16_t* APS5_VABI wcscpy_nid_no_patch(char16_t* dest, const char16_t* src) {
    std::memcpy(dest, src, (Length(src) + 1) * sizeof(char16_t));
    return dest;
}


char16_t* APS5_VABI wcscpy_nid_postfix(char16_t* dest, const char16_t* src) {
    return wcscpy_nid_no_patch(dest, src);
}

char16_t* APS5_VABI wcscat_nid_no_patch(char16_t* dest, const char16_t* src) {
    std::memcpy(dest + Length(dest), src, (Length(src) + 1) * sizeof(char16_t));
    return dest;
}


char16_t* APS5_VABI wcscat_nid_postfix(char16_t* dest, const char16_t* src) {
    return wcscat_nid_no_patch(dest, src);
}

char16_t* APS5_VABI wcsncpy_nid_no_patch(char16_t* dest, const char16_t* src, size_t n) {
    size_t index = 0;
    for (; index < n && src[index] != 0; ++index) dest[index] = src[index];
    for (; index < n; ++index) dest[index] = 0;
    return dest;
}


char16_t* APS5_VABI wcsncpy_nid_postfix(char16_t* dest, const char16_t* src, size_t n) {
    return wcsncpy_nid_no_patch(dest, src, n);
}

const char16_t* APS5_VABI wcschr_nid_no_patch(const char16_t* s, char16_t c) {
#if defined(__SSE2__)
    if (UnitAligned(s)) {
        const char16_t* found = FindUnitOrZero(s, c);
        return *found == c ? found : nullptr;
    }
#endif
    for (;; ++s) {
        if (*s == c) return s;
        if (*s == 0) return nullptr;
    }
}


const char16_t* APS5_VABI wcschr_nid_postfix(const char16_t* s, char16_t c) {
    return wcschr_nid_no_patch(s, c);
}

const char16_t* APS5_VABI wcsrchr_nid_no_patch(const char16_t* s, char16_t c) {
#if defined(__SSE2__)
    if (UnitAligned(s)) return FindLastUnit(s, c);
#endif
    const char16_t* found = nullptr;
    for (;; ++s) {
        if (*s == c) found = s;
        if (*s == 0) return found;
    }
}


const char16_t* APS5_VABI wcsrchr_nid_postfix(const char16_t* s, char16_t c) {
    return wcsrchr_nid_no_patch(s, c);
}

const char16_t* APS5_VABI wcsstr_nid_no_patch(const char16_t* haystack, const char16_t* needle) {
    const size_t length = Length(needle);
    if (length == 0) return haystack;
    size_t wasted = 0;
    for (size_t start = 0; haystack[start] != 0; ++start) {
        if (haystack[start] != needle[0]) continue;
        size_t matched = 1;
        while (matched < length && haystack[start + matched] == needle[matched]) ++matched;
        if (matched == length) return haystack + start;
        wasted += matched;
        if (wasted > start + NaiveSearchSlack) {
            const char16_t* rest = haystack + start + 1;
            size_t known = 0;
            return TwoWaySearch(rest, needle, length, [rest, &known](size_t end) {
                for (; known < end; ++known) {
                    if (rest[known] == 0) return false;
                }
                return true;
            });
        }
    }
    return nullptr;
}


const char16_t* APS5_VABI wcsstr_nid_postfix(const char16_t* haystack, const char16_t* needle) {
    return wcsstr_nid_no_patch(haystack, needle);
}

const char16_t* APS5_VABI wcspbrk_nid_postfix(const char16_t* s, const char16_t* accept) {
    return ScanWideSet(accept, [s](auto member) -> const char16_t* {
        for (const char16_t* unit = s; *unit != 0; ++unit) {
            if (member(*unit)) return unit;
        }
        return nullptr;
    });
}

size_t APS5_VABI wcsspn_nid_postfix(const char16_t* s, const char16_t* accept) {
    return ScanWideSet(accept, [s](auto member) {
        size_t count = 0;
        while (s[count] != 0 && member(s[count])) ++count;
        return count;
    });
}

size_t APS5_VABI wcscspn_nid_postfix(const char16_t* s, const char16_t* reject) {
    return ScanWideSet(reject, [s](auto member) {
        size_t count = 0;
        while (s[count] != 0 && !member(s[count])) ++count;
        return count;
    });
}

char16_t* APS5_VABI wcstok_nid_postfix(char16_t* text, const char16_t* delimiters, char16_t** last) {
    static const char16_t exhausted[] = u"";
    if (text == nullptr) text = *last;
    if (text == nullptr) return nullptr;
    return ScanWideSet(delimiters, [text, last](auto member) mutable -> char16_t* {
        while (*text != 0 && member(*text)) ++text;
        if (*text == 0) {
            *last = const_cast<char16_t*>(exhausted);
            return nullptr;
        }
        char16_t* end = text;
        while (*end != 0 && !member(*end)) ++end;
        if (*end == 0) {
            *last = end;
        } else {
            *end = 0;
            *last = end + 1;
        }
        return text;
    });
}

char16_t* APS5_VABI wmemset_nid_no_patch(char16_t* s, char16_t c, size_t n) {
    for (size_t index = 0; index < n; ++index) s[index] = c;
    return s;
}


char16_t* APS5_VABI wmemset_nid_postfix(char16_t* s, char16_t c, size_t n) {
    return wmemset_nid_no_patch(s, c, n);
}

double APS5_VABI wcstod_nid_no_patch(const char16_t* str, char16_t** endptr) {
    return ParseAsciiPrefix(str, endptr, [](const char* text, char** end) { return SonyStrtodHost_nid_no_patch(text, end); });
}


double APS5_VABI wcstod_nid_postfix(const char16_t* str, char16_t** endptr) {
    return wcstod_nid_no_patch(str, endptr);
}

float APS5_VABI wcstof_nid_no_patch(const char16_t* str, char16_t** endptr) {
    return ParseAsciiPrefix(str, endptr, [](const char* text, char** end) { return SonyStrtofHost_nid_no_patch(text, end); });
}


float APS5_VABI wcstof_nid_postfix(const char16_t* str, char16_t** endptr) {
    return wcstof_nid_no_patch(str, endptr);
}

long double APS5_VABI wcstold_nid_postfix(const char16_t* str, char16_t** endptr) {
#ifndef __EMSCRIPTEN__
    static_assert(sizeof(long double) == 16);
    static_assert(std::numeric_limits<long double>::digits == 64);
#endif
    return ParseAsciiPrefix(str, endptr, [](const char* text, char** end) { return SonyStrtoldHost_nid_no_patch(text, end); });
}

unsigned long long APS5_VABI wcstoul_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    char16_t* parsedEnd = nullptr;
    const unsigned long long value = WcstoullHost(str, &parsedEnd, base);
    SonyStoreEnd(endptr, parsedEnd);
    return value;
}

unsigned long long APS5_VABI wcstoull_nid_no_patch(const char16_t* str, char16_t** endptr, int base) {
    char16_t* parsedEnd = nullptr;
    const unsigned long long value = WcstoullHost(str, &parsedEnd, base);
    SonyStoreEnd(endptr, parsedEnd);
    return value;
}


unsigned long long APS5_VABI wcstoull_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    return wcstoull_nid_no_patch(str, endptr, base);
}

long long APS5_VABI wcstoll_nid_no_patch(const char16_t* str, char16_t** endptr, int base) {
    const char16_t* digits = str;
    while (*digits == u' ' || (*digits >= u'\t' && *digits <= u'\r')) ++digits;
    const bool negative = *digits == u'-';
    if (*digits == u'+' || *digits == u'-') ++digits;
    const int saved = errno;
    errno = 0;
    char16_t* stop = nullptr;
    const unsigned long long magnitude = WcstoullHost(digits, &stop, base);
    const bool overflowed = errno == ERANGE;
    errno = saved;
    if (stop == digits) {
        SonyStoreEnd(endptr, const_cast<char16_t*>(str));
        return 0;
    }
    SonyStoreEnd(endptr, stop);
    const unsigned long long limit = negative ? 0x8000000000000000ULL : 0x7fffffffffffffffULL;
    if (overflowed || magnitude > limit) {
        errno = ERANGE;
        return negative ? std::numeric_limits<long long>::min() : std::numeric_limits<long long>::max();
    }
    return static_cast<long long>(negative ? 0 - magnitude : magnitude);
}


long long APS5_VABI wcstoll_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    return wcstoll_nid_no_patch(str, endptr, base);
}

long long APS5_VABI wcstol_nid_no_patch(const char16_t* str, char16_t** endptr, int base) {
    return wcstoll_nid_postfix(str, endptr, base);
}


long long APS5_VABI wcstol_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    return wcstol_nid_no_patch(str, endptr, base);
}

long long APS5_VABI wcstoimax_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    return wcstoll_nid_postfix(str, endptr, base);
}

unsigned long long APS5_VABI wcstoumax_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    return wcstoull_nid_postfix(str, endptr, base);
}

std::uint64_t APS5_VABI _WStoul_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    return wcstoul_nid_postfix(str, endptr, base);
}

unsigned long long APS5_VABI _WStoull_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    char16_t* parsedEnd = nullptr;
    const unsigned long long value = WStoullHost(str, &parsedEnd, base);
    SonyStoreEnd(endptr, parsedEnd);
    return value;
}

long long APS5_VABI _WStoll_nid_postfix(const char16_t* str, char16_t** endptr, int base) {
    const char16_t* current = str;
    while (_Iswctype_nid_postfix(*current, 9)) ++current;
    const char16_t sign = *current == u'-' || *current == u'+' ? *current++ : u'+';
    char16_t* stop = nullptr;
    const unsigned long long magnitude = WStoullHost(current, &stop, base);
    if (stop == current) {
        SonyStoreEnd(endptr, const_cast<char16_t*>(str));
        return 0;
    }
    SonyStoreEnd(endptr, stop);
    constexpr unsigned long long limit = 0x8000000000000000ULL;
    if (sign == u'-' ? magnitude > limit : magnitude >= limit) {
        errno = ERANGE;
        return sign == u'-' ? std::numeric_limits<long long>::min() : std::numeric_limits<long long>::max();
    }
    return static_cast<long long>(sign == u'-' ? 0 - magnitude : magnitude);
}

double APS5_VABI _WStod_nid_postfix(const char16_t* str, char16_t** endptr, std::int64_t pten) {
    return ParseAsciiPrefix(str, endptr, [pten](const char* text, char** end) { return _Stodx_nid_postfix(text, end, pten, nullptr); });
}

float APS5_VABI _WStof_nid_postfix(const char16_t* str, char16_t** endptr, std::int64_t pten) {
    return ParseAsciiPrefix(str, endptr, [pten](const char* text, char** end) { return SonyWideStofHost_nid_no_patch(text, end, pten); });
}

long double APS5_VABI _WStold_nid_postfix(const char16_t* str, char16_t** endptr, std::int64_t pten) {
    return ParseAsciiPrefix(str, endptr, [pten](const char* text, char** end) { return _Stoldx_nid_postfix(text, end, pten, nullptr); });
}

}

namespace {

template<class Character>
std::basic_string<Character> ReadGuestText(const Character* text, const char* caller) {
    constexpr std::size_t PageBytes = 0x1000;
    std::basic_string<Character> result;
    Character chunk[PageBytes / sizeof(Character)];
    const int savedErrno = errno;
    for (std::size_t index = 0;; ) {
        const auto address = reinterpret_cast<std::uintptr_t>(text + index);
        std::size_t elements = (PageBytes - address % PageBytes) / sizeof(Character);
        if (elements == 0) elements = 1;
        if (!GuestCopyIn_nid_no_patch(chunk, text + index, elements * sizeof(Character))) {
            errno = savedErrno;
            GuestFault_nid_no_patch(caller);
        }
        for (std::size_t i = 0; i < elements; ++i) {
            if (chunk[i] == Character{}) {
                errno = savedErrno;
                return result;
            }
            result.push_back(chunk[i]);
        }
        index += elements;
    }
}

}

extern "C" {

int APS5_VABI wcscoll_nid_postfix(const char16_t* first, const char16_t* second) {
    return wcscmp_nid_postfix(first, second);
}

size_t APS5_VABI wcsxfrm_nid_postfix(char16_t* destination, const char16_t* source, size_t count) {
    const auto text = ReadGuestText(source, __func__);
    const size_t length = text.size();
    if (count != 0 && !GuestCopyOut_nid_no_patch(destination, text.c_str(), (length < count ? length + 1 : count) * sizeof(char16_t))) GuestFault_nid_no_patch(__func__);
    return length;
}

size_t APS5_VABI strxfrm_nid_postfix(char* destination, const char* source, size_t count) {
    const auto text = ReadGuestText(source, __func__);
    const size_t length = text.size();
    if (count != 0 && !GuestCopyOut_nid_no_patch(destination, text.c_str(), length < count ? length + 1 : count)) GuestFault_nid_no_patch(__func__);
    return length;
}

char* APS5_VABI strtok_s_nid_postfix(char* str, std::size_t* remaining, const char* delimiters, char** context) {
    return SonyStrtokS(str, remaining, delimiters, context);
}

int APS5_VABI wmemcpy_s_nid_postfix(char16_t* dest, size_t destsz, const char16_t* src, size_t count) {
    return SonyCopyMemoryS("wmemcpy_s", dest, destsz, src, count, false);
}

int APS5_VABI wmemmove_s_nid_postfix(char16_t* dest, size_t destsz, const char16_t* src, size_t count) {
    return SonyCopyMemoryS("wmemmove_s", dest, destsz, src, count, true);
}

int APS5_VABI wcsncpy_s_nid_no_patch(char16_t* dest, size_t destsz, const char16_t* src, size_t count) {
    return SonyCopyStringS("wcsncpy_s", dest, destsz, src, count, true);
}


int APS5_VABI wcsncpy_s_nid_postfix(char16_t* dest, size_t destsz, const char16_t* src, size_t count) {
    return wcsncpy_s_nid_no_patch(dest, destsz, src, count);
}

char16_t* APS5_VABI wcsncat_nid_postfix(char16_t* dest, const char16_t* src, size_t n) {
    const size_t dest_len = Length(dest);
    size_t index = 0;
    for (; index < n && src[index] != 0; ++index) dest[dest_len + index] = src[index];
    dest[dest_len + index] = 0;
    return dest;
}

int APS5_VABI wcsncat_s_nid_no_patch(char16_t* dest, size_t destsz, const char16_t* src, size_t count) {
    return SonyAppendStringS("wcsncat_s", dest, destsz, src, count, true, false);
}


int APS5_VABI wcsncat_s_nid_postfix(char16_t* dest, size_t destsz, const char16_t* src, size_t count) {
    return wcsncat_s_nid_no_patch(dest, destsz, src, count);
}

int APS5_VABI wcscat_s_nid_postfix(char16_t* dest, size_t destsz, const char16_t* src) {
    return SonyAppendStringS("wcscat_s", dest, destsz, src, SIZE_MAX, false, false);
}

/*
 * Copyright (c) 2010 Damien Miller. All rights reserved.
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
/* Adapted from FreeBSD release/11.4.0 lib/libc/string/timingsafe_bcmp.c: https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libc/string/timingsafe_bcmp.c */
int APS5_VABI timingsafe_bcmp_nid_postfix(const void* b1, const void* b2, size_t n) {
    const auto* p1 = static_cast<const unsigned char*>(b1);
    const auto* p2 = static_cast<const unsigned char*>(b2);
    int ret = 0;
    for (size_t i = 0; i < n; ++i) {
        ret |= p1[i] ^ p2[i];
    }
    return ret != 0;
}

int APS5_VABI timingsafe_memcmp_nid_postfix(const void* b1, const void* b2, size_t len) {
    const auto* p1 = static_cast<const unsigned char*>(b1);
    const auto* p2 = static_cast<const unsigned char*>(b2);
    int result = 0;
    std::uint32_t done = 0;
    for (size_t i = 0; i < len; ++i) {
        const std::uint32_t a = p1[i];
        const std::uint32_t b = p2[i];
        const std::uint32_t lt = (a - b) >> 31;
        const std::uint32_t gt = (b - a) >> 31;
        const int cmp = static_cast<int>(gt) - static_cast<int>(lt);
        const std::uint32_t d = a ^ b;
        const std::uint32_t diffMask = static_cast<std::uint32_t>(-static_cast<std::int32_t>((d | -d) >> 31));
        result |= cmp & static_cast<int>(~done);
        done |= diffMask;
    }
    return result;
}

}
