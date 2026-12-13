#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <string>
#include <utility>

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/ExtendedPrecisionParts.hpp"

namespace {

constexpr long long ExponentLimit = 1000000000;
constexpr int InvalidArgument = 22;
constexpr int DomainError = 33;
constexpr int RangeError = 34;

template<typename TValue>
TValue ReadExpValue(const TValue* source, const char* caller) {
    if (source == nullptr) throw std::invalid_argument(std::string(caller) + ": null value");
    TValue value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        throw std::invalid_argument(std::string(caller) + ": unreadable value");
    return value;
}

template<typename TValue>
short WriteExpValue(TValue* destination, const TValue& value, short kind, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        throw std::invalid_argument(std::string(caller) + ": unwritable value");
    return kind;
}

using LibcDetail::LogPolynomial;

float ScaleDecimalCoefficient(std::int64_t coefficient, std::int64_t exponent) {
    constexpr int Parts = 3;
    float value[Parts]{};
    _ZNSt8__sce_v29_FXp_setnEPfil_nid_postfix(value, Parts, coefficient);
    float factor[Parts]{10.0f};
    auto power = static_cast<std::uint64_t>(exponent);
    if (exponent < 0) {
        factor[0] = 0x1.99p-4f;
        factor[1] = 0x1.332p-13f;
        factor[2] = 0x1.332p-25f;
        power = 0 - power;
    }
    const auto multiply = _ZNSt8__sce_v29_FXp_mulxEPfiPKfiS0__nid_postfix;
    float scratch[2 * Parts];
    while (power != 0) {
        if ((power & 1) != 0) multiply(value, Parts, factor, Parts, scratch);
        power >>= 1;
        if (power != 0) {
            float previous[Parts];
            LibcDetail::Move(previous, Parts, factor);
            multiply(factor, Parts, previous, Parts, scratch);
        }
    }
    return LibcDetail::GetWide(value, Parts);
}

std::optional<float> DecimalFloat(const char* text, char** end, std::int64_t scale, int* error) {
    if (text == nullptr) return std::nullopt;
    const char* cursor = text;
    while (std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
    const bool negative = *cursor == '-';
    if (negative || *cursor == '+') ++cursor;
    if (cursor[0] == '0' && (cursor[1] == 'x' || cursor[1] == 'X')) return std::nullopt;
    const char point = localeconv_nid_postfix()->decimal_point[0];
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (!digit(*cursor) && (*cursor != point || !digit(cursor[1]))) return std::nullopt;

    std::uint64_t power = static_cast<std::uint64_t>(scale);
    std::int64_t coefficient = 0;
    unsigned digits = 0;
    bool fractional = false;
    bool discardedNonzero = false;
    while (digit(*cursor) || (!fractional && *cursor == point)) {
        if (*cursor == point) {
            fractional = true;
        } else {
            const int next = *cursor - '0';
            if (digits < 9) {
                coefficient = coefficient * 10 + next;
                if (coefficient != 0) ++digits;
                if (fractional) --power;
            } else {
                if (!fractional) ++power;
                discardedNonzero |= next != 0;
            }
        }
        ++cursor;
    }
    if (*cursor == 'e' || *cursor == 'E') {
        const char* exponent = cursor + 1;
        const bool minus = *exponent == '-';
        if (minus || *exponent == '+') ++exponent;
        if (digit(*exponent)) {
            std::int64_t magnitude = 0;
            do {
                if (magnitude <= 99999999) magnitude = magnitude * 10 + (*exponent - '0');
                ++exponent;
            } while (digit(*exponent));
            power += minus ? -magnitude : magnitude;
            cursor = exponent;
        }
    }
    if (end != nullptr) *end = const_cast<char*>(cursor);
    if (coefficient == 0) return negative ? -0.0f : 0.0f;
    if (discardedNonzero) {
        ++coefficient;
    } else {
        while (coefficient % 10 == 0) {
            coefficient /= 10;
            ++power;
        }
    }
    const float value = ScaleDecimalCoefficient(coefficient, std::bit_cast<std::int64_t>(power));
    if (value == 0 || std::isinf(value)) {
        *__error_nid_postfix() = RangeError;
        if (error != nullptr) *error = 1;
    }
    return std::copysign(value, negative ? -1.0f : 1.0f);
}

bool Hexadecimal(const char* text) {
    while (std::isspace(static_cast<unsigned char>(*text))) ++text;
    if (*text == '+' || *text == '-') ++text;
    return text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
}

int HexadecimalDigit(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

template<typename TFloat>
TFloat ScaleHexadecimal(TFloat value, std::int64_t power, bool negative) {
    constexpr unsigned Precision = std::numeric_limits<TFloat>::digits;
    static_assert(Precision == 24 || Precision == 53 || Precision == 64);
    constexpr auto Hidden = std::uint64_t{1} << (Precision - 1);
    constexpr int MaximumExponent = 2 * std::numeric_limits<TFloat>::max_exponent - 1;
    std::uint64_t mantissa;
    int exponent;
    if constexpr (sizeof(TFloat) == 4) {
        const auto bits = std::bit_cast<std::uint32_t>(value);
        mantissa = (bits & (Hidden - 1)) | Hidden;
        exponent = (bits >> (Precision - 1)) & MaximumExponent;
    } else if constexpr (sizeof(TFloat) == 8) {
        const auto bits = std::bit_cast<std::uint64_t>(value);
        mantissa = (bits & (Hidden - 1)) | Hidden;
        exponent = (bits >> (Precision - 1)) & MaximumExponent;
    } else {
        static_assert(Precision == 64 && sizeof(TFloat) >= 10 && std::endian::native == std::endian::little);
        std::uint16_t encoded;
        std::memcpy(&mantissa, &value, sizeof(mantissa));
        std::memcpy(&encoded, reinterpret_cast<const unsigned char*>(&value) + 8, sizeof(encoded));
        exponent = encoded & MaximumExponent;
    }
    auto adjusted = exponent + power;
    if (adjusted >= MaximumExponent) return std::numeric_limits<TFloat>::infinity();
    if (adjusted <= 0) {
        const auto shift = 1 - adjusted;
        const auto readRounding = [] {
            GuestFloatingPointEnvironment environment;
            if (fegetenv_nid_postfix(&environment) != 0) throw std::runtime_error("cannot read hexadecimal binary rounding");
            return (environment.control >> 10u) & 3u;
        };
        const auto roundAway = [negative](unsigned rounding) {
            return (rounding == 2u && !negative) || (rounding == 1u && negative);
        };
        if (shift > Precision) {
            return roundAway(readRounding()) ? std::numeric_limits<TFloat>::denorm_min() : static_cast<TFloat>(0);
        }
        const auto remainder = shift == 64 ? mantissa : mantissa & ((std::uint64_t{1} << shift) - 1);
        mantissa = shift == 64 ? 0 : mantissa >> shift;
        if (remainder != 0) {
            const auto rounding = readRounding();
            const auto half = std::uint64_t{1} << (shift - 1);
            if (roundAway(rounding) || (rounding == 0u && (remainder > half || (remainder == half && (mantissa & 1u) != 0)))) ++mantissa;
        }
        adjusted = (mantissa & Hidden) != 0 ? 1 : 0;
    }
    if constexpr (sizeof(TFloat) == 4) {
        return std::bit_cast<TFloat>(static_cast<std::uint32_t>((static_cast<std::uint64_t>(adjusted) << (Precision - 1)) | (mantissa & (Hidden - 1))));
    } else if constexpr (sizeof(TFloat) == 8) {
        return std::bit_cast<TFloat>((static_cast<std::uint64_t>(adjusted) << (Precision - 1)) | (mantissa & (Hidden - 1)));
    } else {
        const auto encoded = static_cast<std::uint16_t>(adjusted);
        std::memcpy(&value, &mantissa, sizeof(mantissa));
        std::memcpy(reinterpret_cast<unsigned char*>(&value) + 8, &encoded, sizeof(encoded));
        return value;
    }
}

struct HexadecimalParts {
    std::string digits;
    std::int64_t exponent = 0;
    const char* end = nullptr;
    int carry = 0;
    bool negative = false;
};

template<typename TFloat>
std::optional<HexadecimalParts> ParsedHexadecimal(const char* text) {
    const char* cursor = text;
    while (std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
    const bool negative = *cursor == '-';
    if (*cursor == '+' || *cursor == '-') ++cursor;
    cursor += 2;
    constexpr std::size_t Capacity = 7 * ((std::numeric_limits<TFloat>::digits + 27) / 28);
    static_assert(Capacity * 4 < std::numeric_limits<TFloat>::max_exponent);
    constexpr auto CountLimit = std::numeric_limits<std::int64_t>::max() / 16;
    std::string digits;
    bool point = false;
    bool any = false;
    bool significant = false;
    std::int64_t fractional = 0;
    std::int64_t discarded = 0;
    int carry = 0;
    for (;;) {
        const int digit = HexadecimalDigit(*cursor);
        if (digit < 0) {
            if (*cursor == '.' && !point) { point = true; ++cursor; continue; }
            break;
        }
        any = true;
        if (point) {
            if (fractional == CountLimit) throw std::length_error("hexadecimal floating input is too long");
            ++fractional;
        }
        significant |= digit != 0;
        if (significant) {
            if (digits.size() < Capacity) digits += "0123456789abcdef"[digit];
            else {
                if (discarded == 0) carry = digit >= 8;
                if (discarded == CountLimit) throw std::length_error("hexadecimal floating input is too long");
                ++discarded;
            }
        }
        ++cursor;
    }
    if (!any) return std::nullopt;
    const auto adjustment = 4 * (discarded - fractional);
    const auto bound = std::abs(adjustment) + 2 * (std::numeric_limits<TFloat>::max_exponent + std::numeric_limits<TFloat>::digits) + static_cast<std::int64_t>(Capacity * 4 + 1);
    std::int64_t exponent = 0;
    if (*cursor == 'p' || *cursor == 'P') {
        const char* first = cursor + 1;
        const bool minus = *first == '-';
        if (*first == '+' || *first == '-') ++first;
        if (std::isdigit(static_cast<unsigned char>(*first))) {
            do {
                const int digit = *first++ - '0';
                exponent = exponent > (bound - digit) / 10 ? bound : exponent * 10 + digit;
            } while (std::isdigit(static_cast<unsigned char>(*first)));
            if (minus) exponent = -exponent;
            cursor = first;
        }
    }
    if (!digits.empty()) {
        exponent += adjustment;
        if (carry == 0) while (digits.back() == '0') { digits.pop_back(); exponent += 4; }
    }
    return HexadecimalParts{std::move(digits), exponent, cursor, carry, negative};
}

template<typename TFloat>
TFloat UnscaledHexadecimal(const HexadecimalParts& subject) {
    const std::string& digits = subject.digits;
    const int carry = subject.carry;
    const TFloat sign = subject.negative ? static_cast<TFloat>(-1) : static_cast<TFloat>(1);
    if (digits.empty()) return std::copysign(static_cast<TFloat>(0), sign);
    std::uint64_t high = 0;
    std::uint64_t low = 0;
    for (const char digit : digits) {
        high = (high << 4u) | (low >> 60u);
        low = (low << 4u) | static_cast<unsigned>(HexadecimalDigit(digit));
    }
    TFloat value;
    if constexpr (std::numeric_limits<TFloat>::digits <= 53) value = static_cast<TFloat>(low + carry);
    else {
        const auto top = static_cast<unsigned>((high << 8u) | (low >> 56u));
        const auto middle = static_cast<unsigned>((low >> 28u) & 0xfffffffu);
        const auto bottom = static_cast<unsigned>(low & 0xfffffffu) + carry;
        constexpr TFloat Radix = static_cast<TFloat>(0x1p28L);
        constexpr unsigned LimbBits = std::numeric_limits<TFloat>::digits / 2;
        TFloat limbs[3]{};
        const auto add = [&](TFloat word) {
            for (auto& part : limbs) {
                if (word == 0) return;
                if (part == 0) { part = word; return; }
                std::uint16_t partExponent, wordExponent;
                std::memcpy(&partExponent, reinterpret_cast<const unsigned char*>(&part) + 8, sizeof(partExponent));
                std::memcpy(&wordExponent, reinterpret_cast<const unsigned char*>(&word) + 8, sizeof(wordExponent));
                if (static_cast<int>(partExponent) - static_cast<int>(wordExponent) >= static_cast<int>(LimbBits)) continue;
                const TFloat sum = part + word;
                std::uint64_t mantissa;
                std::memcpy(&mantissa, &sum, sizeof(mantissa));
                mantissa &= ~((std::uint64_t{1} << LimbBits) - 1);
                TFloat upper = sum;
                std::memcpy(&upper, &mantissa, sizeof(mantissa));
                part = upper;
                word = sum - upper;
            }
            if (word != 0) throw std::runtime_error("coefficient expansion exceeded capacity");
        };
        add(static_cast<TFloat>(top));
        for (auto& part : limbs) part *= Radix;
        add(static_cast<TFloat>(middle));
        for (auto& part : limbs) part *= Radix;
        add(static_cast<TFloat>(bottom));
        value = 0;
        for (int index = 2; index >= 0; --index) if (limbs[index] != 0) { if (value == 0) value = limbs[index]; else value += limbs[index]; }
    }
    if (subject.exponent != 0) value = ScaleHexadecimal(value, subject.exponent, subject.negative);
    return std::copysign(value, sign);
}

std::string DecimalCoefficient(const HexadecimalParts& subject) {
    std::string decimal;
    const auto accumulate = [&](unsigned factor, unsigned addend) {
        for (auto digit = decimal.rbegin(); digit != decimal.rend(); ++digit) {
            addend += static_cast<unsigned>(*digit - '0') * factor;
            *digit = static_cast<char>('0' + addend % 10);
            addend /= 10;
        }
        for (; addend != 0; addend /= 10) decimal.insert(decimal.begin(), static_cast<char>('0' + addend % 10));
    };
    for (const char digit : subject.digits) accumulate(16, static_cast<unsigned>(HexadecimalDigit(digit)));
    accumulate(1, static_cast<unsigned>(subject.carry));
    return decimal;
}

template<typename TFloat>
TFloat ScaledHexadecimal(const HexadecimalParts& subject, std::int64_t pten, bool& rangeLost, TFloat (*parse)(const char*, char**)) {
    std::string number = subject.negative ? "-" : "";
    number += DecimalCoefficient(subject);
    number += 'e';
    number += std::to_string(std::clamp<std::int64_t>(pten, -ExponentLimit, ExponentLimit));
    const TFloat scaled = parse(number.c_str(), nullptr);
    rangeLost = scaled == 0 || std::isinf(scaled);
    if (rangeLost) return scaled;
    TFloat magnitude = std::fabs(scaled);
    std::int64_t power = subject.exponent;
    if (std::fpclassify(magnitude) == FP_SUBNORMAL) {
        constexpr int Precision = std::numeric_limits<TFloat>::digits;
        magnitude = std::scalbn(magnitude, Precision);
        power -= Precision;
    }
    const TFloat result = ScaleHexadecimal(magnitude, power, subject.negative);
    rangeLost = result == 0 || std::isinf(result);
    return std::copysign(result, scaled);
}

template<typename TFloat>
TFloat ScaledFloat(const char* text, char** end, std::int64_t pten, int* error, TFloat (*parse)(const char*, char**)) {
    int& guestErrno = *__error_nid_postfix();
    const int saved = guestErrno;
    if (error != nullptr) *error = 0;
    if constexpr (std::is_same_v<TFloat, float>) {
        if (const auto decimal = DecimalFloat(text, end, pten, error)) return *decimal;
    }
    if (const char* stop = NanSubjectEnd_nid_no_patch(text)) {
        if (end != nullptr) *end = const_cast<char*>(stop);
        return std::numeric_limits<TFloat>::quiet_NaN();
    }
    guestErrno = 0;
    if (text != nullptr && Hexadecimal(text)) {
        if (const auto subject = ParsedHexadecimal<TFloat>(text)) {
            if (end != nullptr) *end = const_cast<char*>(subject->end);
            if (pten == 0 || subject->digits.empty()) {
                guestErrno = saved;
                return UnscaledHexadecimal<TFloat>(*subject);
            }
            bool rangeLost = false;
            const TFloat value = ScaledHexadecimal<TFloat>(*subject, pten, rangeLost, parse);
            guestErrno = rangeLost ? RangeError : saved;
            if (rangeLost && error != nullptr) *error = 1;
            return value;
        }
    }
    char* stop = nullptr;
    TFloat value = parse(text, &stop);
    if (end != nullptr) *end = stop;
    if (stop == text) {
        const char* subject = text;
        const bool negative = (_Stopfx_nid_postfix(&subject, nullptr) & 8) != 0;
        value = std::copysign(TFloat{0}, negative ? TFloat{-1} : TFloat{1});
    }
    if (pten == 0 && Hexadecimal(text)) {
        guestErrno = saved;
        return value;
    }
    const bool overflowed = std::isinf(value) && guestErrno == RangeError;
    if (pten != 0 && stop != text && (std::isfinite(value) || overflowed)) {
        std::string number(text, static_cast<const char*>(stop));
        long long exponent = 0;
        const auto marker = number.find_first_of("eE");
        if (marker != std::string::npos) {
            exponent = std::strtoll(number.c_str() + marker + 1, nullptr, 10);
            number.resize(marker);
        }
        exponent = std::clamp(exponent, -ExponentLimit, ExponentLimit) + std::clamp<std::int64_t>(pten, -ExponentLimit, ExponentLimit);
        number += 'e';
        number += std::to_string(exponent);
        guestErrno = 0;
        value = parse(number.c_str(), nullptr);
    }
    if (guestErrno == RangeError && (value == 0 || std::isinf(value))) {
        if (error != nullptr) *error = 1;
    } else if (guestErrno == 0 || guestErrno == RangeError) {
        guestErrno = saved;
    }
    return value;
}

void StoreError(int* error, int value) {
    if (error == nullptr) return;
    if (!GuestCopyOut_nid_no_patch(error, &value, sizeof(value))) throw std::invalid_argument("integer conversion: unwritable error output");
}

void StoreEnd(char** end, const char* value) {
    if (end == nullptr) return;
    if (!GuestCopyOut_nid_no_patch(end, &value, sizeof(value))) throw std::invalid_argument("integer conversion: unwritable end output");
}

bool InvalidBase(const char* text, char** end, int base, int* error) {
    if (base >= 0 && base != 1 && base <= 36) return false;
    StoreEnd(end, text);
    StoreError(error, InvalidArgument);
    return true;
}

template<typename TInteger>
TInteger ParsedInteger(const char* text, char** end, int base, int* error, TInteger (APS5_VABI *parse)(const char*, char**, int)) {
    StoreError(error, 0);
    if (InvalidBase(text, end, base, error)) return 0;
    int& guestErrno = *__error_nid_postfix();
    const int saved = guestErrno;
    guestErrno = 0;
    const TInteger value = parse(text, end, base);
    StoreError(error, guestErrno);
    if (guestErrno == 0) guestErrno = saved;
    return value;
}

constexpr signed char VersionedDigitLimit64[] = {
    0, 0, 65, 41, 33, 28, 25, 23, 22, 21, 20, 19, 18, 18, 17, 17, 17, 16, 16,
    16, 15, 15, 15, 15, 14, 14, 14, 14, 14, 14, 14, 13, 13, 13, 13, 13, 13,
};
constexpr signed char VersionedDigitLimit32[] = {
    0, 0, 33, 21, 17, 14, 13, 12, 11, 11, 10, 10, 9, 9, 9, 9, 9, 8, 8,
    8, 8, 8, 8, 8, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
};

const char* SkipVersionedSpace(const char* text) {
    while (*text == ' ' || (*text >= '\t' && *text <= '\r')) ++text;
    return text;
}

int VersionedDigit(char value) {
    const unsigned char c = static_cast<unsigned char>(value);
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 36;
}

template<typename TUnsigned>
TUnsigned VersionedUnsigned(const char* text, char** end, int base, int* error) {
    const signed char* const limits = sizeof(TUnsigned) == 8 ? VersionedDigitLimit64 : VersionedDigitLimit32;
    if (error != nullptr) *error = 0;
    const char* cursor = SkipVersionedSpace(text);
    const bool negative = *cursor == '-';
    if (*cursor == '-' || *cursor == '+') ++cursor;
    if (base == 1 || static_cast<unsigned>(base) > 36) {
        if (end != nullptr) *end = const_cast<char*>(text);
        return 0;
    }
    const bool hexPrefix = cursor[0] == '0' && (cursor[1] | 0x20) == 'x';
    if (base == 0) base = hexPrefix ? 16 : cursor[0] == '0' ? 8 : 10;
    if (base == 16 && hexPrefix) cursor += 2;
    const char* const digits = cursor;
    while (*cursor == '0') ++cursor;
    const char* const significant = cursor;
    const TUnsigned radix = static_cast<TUnsigned>(base);
    TUnsigned value = 0;
    TUnsigned previous = 0;
    TUnsigned digit = 0;
    for (int next = VersionedDigit(*cursor); next < base; next = VersionedDigit(*++cursor)) {
        previous = value;
        digit = static_cast<TUnsigned>(next);
        value = static_cast<TUnsigned>(value * radix + digit);
    }
    if (cursor == digits) {
        if (end != nullptr) *end = const_cast<char*>(text);
        return 0;
    }
    if (end != nullptr) *end = const_cast<char*>(cursor);
    const std::ptrdiff_t excess = (cursor - significant) - limits[base];
    if (excess > 0 || (excess == 0 && (value < digit || static_cast<TUnsigned>(value - digit) / radix != previous))) {
        *__error_nid_postfix() = RangeError;
        if (error != nullptr) *error = 1;
        return std::numeric_limits<TUnsigned>::max();
    }
    return negative ? static_cast<TUnsigned>(0 - value) : value;
}

template<typename TUnsigned>
TUnsigned VersionedSigned(const char* text, char** end, int base, int* error) {
    constexpr TUnsigned Lowest = static_cast<TUnsigned>(TUnsigned {1} << (sizeof(TUnsigned) * 8 - 1));
    char* local = nullptr;
    char** const stop = end != nullptr ? end : &local;
    const char* cursor = SkipVersionedSpace(text);
    const char sign = *cursor == '-' || *cursor == '+' ? *cursor++ : '+';
    const TUnsigned value = VersionedUnsigned<TUnsigned>(cursor, stop, base, error);
    if (*stop == cursor) *stop = const_cast<char*>(text);
    if ((*stop == text && value != 0) || (sign == '+' && value >= Lowest) || (sign == '-' && value > Lowest)) {
        *__error_nid_postfix() = RangeError;
        if (error != nullptr) *error = 1;
        return sign == '-' ? Lowest : static_cast<TUnsigned>(Lowest - 1);
    }
    return sign == '-' ? static_cast<TUnsigned>(0 - value) : value;
}

constexpr short Denormal = -2, Finite = -1, Zero = 0, Infinite = 1, NotANumber = 2;

void RaiseLibcError(int exceptions) {
    if ((exceptions & (FE_OVERFLOW | FE_UNDERFLOW)) != 0) exceptions |= FE_INEXACT;
    std::feraiseexcept(exceptions);
    const bool range = (exceptions & FE_INVALID) == 0 &&
        (exceptions & (FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW)) != 0;
    errno = range ? ERANGE : EDOM;
}

template<typename TFloat>
short ClassifyValue(TFloat value) {
    switch (std::fpclassify(value)) {
    case FP_NAN:
        return NotANumber;
    case FP_INFINITE:
        return Infinite;
    case FP_ZERO:
        return Zero;
    case FP_SUBNORMAL:
        return Denormal;
    default:
        return Finite;
    }
}

template<typename TFloat>
short ScaledResult(short result, TFloat value, const std::fexcept_t& entryFlags, int entryErrno) {
    if (result == Finite && std::fpclassify(value) == FP_SUBNORMAL) {
        std::fesetexceptflag(&entryFlags, FE_ALL_EXCEPT);
        errno = entryErrno;
    }
    return result;
}

template<typename TFloat>
short ScaleProduct(TFloat& value, TFloat factor, TFloat multiplier, std::int64_t exponent) {
    std::fexcept_t saved;
    std::fegetexceptflag(&saved, FE_ALL_EXCEPT);
    const int savedErrno = errno;
    TFloat result = factor * multiplier;
    if (!std::isfinite(result) || result == static_cast<TFloat>(0)) {
        int factorExponent = 0;
        int multiplierExponent = 0;
        const TFloat factorMantissa = std::frexp(factor, &factorExponent);
        const TFloat multiplierMantissa = std::frexp(multiplier, &multiplierExponent);
        const long long combinedExponent = static_cast<long long>(factorExponent) + multiplierExponent + exponent;
        result = std::scalbn(factorMantissa * multiplierMantissa, static_cast<int>(combinedExponent));
    } else {
        result = std::scalbn(result, static_cast<int>(exponent));
    }
    value = result;
    const short kind = ClassifyValue(result);
    const int raised = std::fetestexcept(FE_ALL_EXCEPT) & ~static_cast<int>(saved) & FE_ALL_EXCEPT;
    std::fesetexceptflag(&saved, FE_ALL_EXCEPT);
    errno = savedErrno;
    if (kind == Infinite) {
        RaiseLibcError(FE_OVERFLOW);
        return Infinite;
    }
    if (kind == Zero) {
        RaiseLibcError(FE_UNDERFLOW);
        return Zero;
    }
    if (kind == Denormal) return Finite;
    if (kind == NotANumber) return NotANumber;
    if ((raised & FE_INEXACT) != 0) std::feraiseexcept(FE_INEXACT);
    return Finite;
}

}

extern "C" {

double APS5_VABI _Stodx_nid_postfix(const char* text, char** end, std::int64_t pten, int* error) {
    return ScaledFloat<double>(text, end, pten, error, SonyStrtodHost_nid_no_patch);
}

float APS5_VABI _Stofx_nid_postfix(const char* text, char** end, std::int64_t pten, int* error) {
    return ScaledFloat<float>(text, end, pten, error, SonyStrtofHost_nid_no_patch);
}

long double APS5_VABI _Stoldx_nid_postfix(const char* text, char** end, std::int64_t pten, int* error) {
    return ScaledFloat<long double>(text, end, pten, error, SonyStrtoldHost_nid_no_patch);
}

double APS5_VABI _Stod_nid_postfix(const char* text, char** end, std::int64_t pten) {
    return _Stodx_nid_postfix(text, end, pten, nullptr);
}

float APS5_VABI _Stof_nid_postfix(const char* text, char** end, std::int64_t pten) {
    return _Stofx_nid_postfix(text, end, pten, nullptr);
}

long double APS5_VABI _Stold_nid_postfix(const char* text, char** end, std::int64_t pten) {
    return _Stoldx_nid_postfix(text, end, pten, nullptr);
}

long long APS5_VABI _Stollx_nid_postfix(const char* text, char** end, int base, int* error) {
    return ParsedInteger<long long>(text, end, base, error, strtoll_nid_postfix);
}

unsigned long long APS5_VABI _Stoullx_nid_postfix(const char* text, char** end, int base, int* error) {
    return ParsedInteger<unsigned long long>(text, end, base, error, strtoull_nid_postfix);
}

std::uint64_t APS5_VABI _Stoulx_nid_postfix(const char* text, char** end, int base, int* error) {
    return _Stoullx_nid_postfix(text, end, base, error);
}

std::int64_t APS5_VABI _Stolx_nid_postfix(const char* text, char** end, int base, int* error) {
    StoreError(error, 0);
    if (InvalidBase(text, end, base, error)) return 0;
    int& guestErrno = *__error_nid_postfix();
    const int saved = guestErrno;
    guestErrno = 0;
    const long long value = strtoll_nid_postfix(text, end, base);
    StoreError(error, guestErrno);
    guestErrno = 0;
    static_cast<void>(strtoull_nid_postfix(text, nullptr, base));
    if (guestErrno == 0) guestErrno = saved;
    return value;
}

long long APS5_VABI _Stoll_nid_postfix(const char* text, char** end, int base) {
    return _Stollx_nid_postfix(text, end, base, nullptr);
}

long long APS5_VABI _ZNSt8__sce_v27_StollxEPKcPPciPi_nid_postfix(const char* text, char** end, int base, int* error) {
    return static_cast<long long>(VersionedSigned<std::uint64_t>(text, end, base, error));
}

unsigned long long APS5_VABI _ZNSt8__sce_v28_StoullxEPKcPPciPi_nid_postfix(const char* text, char** end, int base, int* error) {
    return VersionedUnsigned<std::uint64_t>(text, end, base, error);
}

std::int64_t APS5_VABI _ZNSt8__sce_v26_StolxEPKcPPciPi_nid_postfix(const char* text, char** end, int base, int* error) {
    return VersionedSigned<std::uint32_t>(text, end, base, error);
}

std::uint64_t APS5_VABI _ZNSt8__sce_v27_StoulxEPKcPPciPi_nid_postfix(const char* text, char** end, int base, int* error) {
    return VersionedUnsigned<std::uint32_t>(text, end, base, error);
}

short APS5_VABI _Exp_nid_postfix(double* value, double y, std::int64_t offset) {
    const double x = ReadExpValue(value, "_Exp");
    offset = std::clamp<std::int64_t>(offset, -200000, 200000);
    std::fexcept_t entryFlags;
    std::fegetexceptflag(&entryFlags, FE_ALL_EXCEPT);
    const int entryErrno = errno;
    constexpr double HugeExp = 1842.0;
    constexpr double Eps = std::numeric_limits<double>::epsilon();
    constexpr double InverseLn2 = 1.4426950408889634073599246810018921;
    constexpr double Ln2High = 0x1.62e42f8p-1;
    constexpr double Ln2Low = 0x1.be8e7bcd5e4f2p-27;
    constexpr double P0 = 0x1.152b741a5e84bp-15;
    constexpr double P1 = 0x1.c70e8daf3bd0bp-7;
    constexpr double Q0 = 0x1.03fa081572e11p-10;
    constexpr double Q1 = 0x1.c718f8c124358p-4;
    constexpr double E = 0x1.5bf0a8b145769p+1;
    const short xKind = ClassifyValue(x);
    const short yKind = ClassifyValue(y);
    if (xKind == NotANumber) return NotANumber;
    if (yKind == NotANumber) return NotANumber;
    double output = x;
    if (xKind == Infinite) {
        if (x > 0.0) {
            if (yKind == Zero) {
                output = std::numeric_limits<double>::quiet_NaN();
                RaiseLibcError(FE_INVALID);
                return WriteExpValue(value, output, NotANumber, "_Exp");
            }
            output = yKind == Infinite ? y : std::copysign(std::numeric_limits<double>::infinity(), y);
            return WriteExpValue(value, output, Infinite, "_Exp");
        }
        if (yKind == Infinite) {
            output = std::numeric_limits<double>::quiet_NaN();
            RaiseLibcError(FE_INVALID);
            return WriteExpValue(value, output, NotANumber, "_Exp");
        }
        output = std::copysign(0.0, y);
        return WriteExpValue(value, output, Zero, "_Exp");
    }
    if (yKind == Zero) return WriteExpValue(value, y, Zero, "_Exp");
    if (yKind == Infinite) return WriteExpValue(value, y, Infinite, "_Exp");
    if (xKind == Zero) {
        if (offset == 0) return WriteExpValue(value, y, Finite, "_Exp");
        const short result = ScaleProduct(output, 1.0, y, offset);
        const short kind = ScaledResult(result, output, entryFlags, entryErrno);
        return WriteExpValue(value, output, kind, "_Exp");
    }
    if (offset == 0 && x == 1.0 && y == 1.0) return WriteExpValue(value, E, Finite, "_Exp");
    if (x < -HugeExp) {
        output = std::copysign(0.0, y);
        return WriteExpValue(value, output, Zero, "_Exp");
    }
    if (x > HugeExp) {
        output = std::copysign(std::numeric_limits<double>::infinity(), y);
        RaiseLibcError(FE_OVERFLOW);
        return WriteExpValue(value, output, Infinite, "_Exp");
    }
    double g = x * InverseLn2;
    long exponent = static_cast<long>(g + (g < 0.0 ? -0.5 : 0.5));
    g = static_cast<double>(exponent);
    g = (x - g * Ln2High) - g * Ln2Low;
    double factor;
    if (-Eps * 0.5 < g && g < Eps * 0.5) {
        factor = 1.0;
    } else {
        const double z = g * g;
        const double w = (Q0 * z + Q1) * z;
        g *= (P0 * z + P1) * z + 0.5;
        factor = (w + g + 1.0) / (w - g + 1.0);
    }
    const short result = ScaleProduct(output, factor, y, exponent + offset);
    const short kind = ScaledResult(result, output, entryFlags, entryErrno);
    return WriteExpValue(value, output, kind, "_Exp");
}

short APS5_VABI _FExp_nid_postfix(float* value, float y, std::int64_t offset) {
    const float x = ReadExpValue(value, "_FExp");
    offset = std::clamp<std::int64_t>(offset, -200000, 200000);
    std::fexcept_t entryFlags;
    std::fegetexceptflag(&entryFlags, FE_ALL_EXCEPT);
    const int entryErrno = errno;
    constexpr float HugeExp = 229.0f;
    constexpr float Eps = std::numeric_limits<float>::epsilon();
    constexpr float InverseLn2 = 1.4426950216f;
    constexpr float Ln2High = 0.69287109375f;
    constexpr float Ln2Low = 0.00027608682f;
    constexpr float Q = 0.09997485578f;
    constexpr float P0 = 0.5f;
    constexpr float P1 = 0.0083208261f;
    constexpr float E = 0x1.5bf0a8p+1f;
    const short xKind = ClassifyValue(x);
    const short yKind = ClassifyValue(y);
    if (xKind == NotANumber) return NotANumber;
    if (yKind == NotANumber) return NotANumber;
    float output = x;
    if (xKind == Infinite) {
        if (x > 0.0f) {
            if (yKind == Zero) {
                output = std::numeric_limits<float>::quiet_NaN();
                RaiseLibcError(FE_INVALID);
                return WriteExpValue(value, output, NotANumber, "_FExp");
            }
            output = yKind == Infinite ? y : std::copysign(std::numeric_limits<float>::infinity(), y);
            return WriteExpValue(value, output, Infinite, "_FExp");
        }
        if (yKind == Infinite) {
            output = std::numeric_limits<float>::quiet_NaN();
            RaiseLibcError(FE_INVALID);
            return WriteExpValue(value, output, NotANumber, "_FExp");
        }
        output = std::copysign(0.0f, y);
        return WriteExpValue(value, output, Zero, "_FExp");
    }
    if (yKind == Zero) return WriteExpValue(value, y, Zero, "_FExp");
    if (yKind == Infinite) return WriteExpValue(value, y, Infinite, "_FExp");
    if (xKind == Zero) {
        if (offset == 0) return WriteExpValue(value, y, Finite, "_FExp");
        const short result = ScaleProduct(output, 1.0f, y, offset);
        const short kind = ScaledResult(result, output, entryFlags, entryErrno);
        return WriteExpValue(value, output, kind, "_FExp");
    }
    if (offset == 0 && x == 1.0f && y == 1.0f) return WriteExpValue(value, E, Finite, "_FExp");
    if (x < -HugeExp) {
        output = std::copysign(0.0f, y);
        return WriteExpValue(value, output, Zero, "_FExp");
    }
    if (x > HugeExp) {
        output = std::copysign(std::numeric_limits<float>::infinity(), y);
        RaiseLibcError(FE_OVERFLOW);
        return WriteExpValue(value, output, Infinite, "_FExp");
    }
    float g = x * InverseLn2;
    long exponent = static_cast<long>(g + (g < 0.0f ? -0.5f : 0.5f));
    g = static_cast<float>(exponent);
    g = (x - g * Ln2High) - g * Ln2Low;
    float factor;
    if (-Eps * 0.5f < g && g < Eps * 0.5f) {
        factor = 1.0f;
    } else {
        const float z = g * g;
        const float w = Q * z;
        g *= P1 * z + P0;
        factor = (w + g + 1.0f) / (w - g + 1.0f);
    }
    const short result = ScaleProduct(output, factor, y, exponent + offset);
    const short kind = ScaledResult(result, output, entryFlags, entryErrno);
    return WriteExpValue(value, output, kind, "_FExp");
}

double APS5_VABI _Sin_nid_postfix(double x, unsigned int quadrant) {
    return quadrant != 0 ? cos_nid_postfix(x) : sin_nid_postfix(x);
}

float APS5_VABI _FSin_nid_postfix(float x, unsigned int quadrant) {
    return quadrant != 0 ? cosf_nid_postfix(x) : sinf_nid_postfix(x);
}

long double APS5_VABI _LSin_nid_postfix(long double x, unsigned int quadrant) {
    return quadrant != 0 ? cosl_nid_postfix(x) : sinl_nid_postfix(x);
}

double APS5_VABI _Divide_nid_postfix(double x, double y) {
    return x / y;
}

float APS5_VABI _FDivide_nid_postfix(float x, float y) {
    return x / y;
}

double APS5_VABI _Recip_nid_postfix(double x) {
    return 1.0 / x;
}

float APS5_VABI _FRecip_nid_postfix(float x) {
    return 1.0f / x;
}

double APS5_VABI _Log_nid_postfix(double x, int base) {
    if (base > 0) return log10_nid_postfix(x);
    return base == 0 ? log_nid_postfix(x) : log2_nid_postfix(x);
}

float APS5_VABI _FLog_nid_postfix(float x, int base) {
    if (base > 0) return log10f_nid_postfix(x);
    return base == 0 ? logf_nid_postfix(x) : log2f_nid_postfix(x);
}

long double APS5_VABI _LLog_nid_postfix(long double x, int base) {
    static_assert(sizeof(long double) == 16 && std::numeric_limits<long double>::digits == 64);
    std::uint64_t mantissa;
    std::uint16_t signExponent;
    std::memcpy(&mantissa, &x, sizeof(mantissa));
    std::memcpy(&signExponent, reinterpret_cast<const unsigned char*>(&x) + sizeof(mantissa), sizeof(signExponent));
    const int exponent = signExponent & 0x7fff;
    const bool negative = (signExponent & 0x8000) != 0;
    if (exponent == 0x7fff) {
        if ((mantissa & 0x7fffffffffffffffull) != 0 || !negative) return x;
    } else if (mantissa == 0) {
        std::feraiseexcept(FE_DIVBYZERO);
        *__error_nid_postfix() = RangeError;
        return -std::numeric_limits<long double>::infinity();
    }
    if (negative) {
        std::feraiseexcept(FE_INVALID);
        *__error_nid_postfix() = DomainError;
        return std::numeric_limits<long double>::quiet_NaN();
    }
    const int shift = std::countl_zero(mantissa);
    int scale = std::max(exponent, 1) - shift - 0x3ffe;
    const std::uint64_t normalized = mantissa << shift;
    const std::uint16_t halfExponent = 0x3ffe;
    long double fraction = 0;
    std::memcpy(&fraction, &normalized, sizeof(normalized));
    std::memcpy(reinterpret_cast<unsigned char*>(&fraction) + sizeof(normalized), &halfExponent, sizeof(halfExponent));
    if (fraction < 0xb504f333f9de6484p-64L) {
        fraction = fraction + fraction;
        --scale;
    }
    const long double y = fraction - 1.0L;
    const long double z = y / (fraction + 1.0L);
    const long double w = z * z;
    long double p = LogPolynomial[0];
    for (std::size_t index = 1; index < std::size(LogPolynomial); ++index) p = p * w + LogPolynomial[index];
    const long double q = z * (y - p * w);
    const long double e = scale;
    if (base == 0) return (y - (q + -0xfbe8e7bcd5e4f1dap-87L * e)) + e * 0x1.62e42cp-1f;
    if (base > 0) return ((0xa937287195355babp-89L * y - (q * 0xde5bd8a937287195p-65L + -0xa13ef3fde623e256p-87L * e)) + y * 0x1.bcb7bp-2f) + e * 0x1.34413p-2f;
    return ((q * -0xb8aa3b295c17f0bcp-63L + 0xa5705fc2eefa1ffbp-89L * y) + y * 0x1.715476p+0f) + e;
}

long double APS5_VABI _LDivide_nid_postfix(long double x, long double y) {
    return x / y;
}

long double APS5_VABI _LRecip_nid_postfix(long double x) {
    return 1.0L / x;
}

}
