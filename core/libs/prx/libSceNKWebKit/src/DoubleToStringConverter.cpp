#include "prx/libSceNKWebKit/include/DoubleConversionExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <system_error>

namespace {

constexpr int kEmitPositiveExponentSign = 1;
constexpr int kUniqueZero = 8;
constexpr int kMaxExponentialDigits = 100;

using NKWebKit::WtfAbi::DoubleConversionStringBuilder;
using NKWebKit::WtfAbi::DoubleToStringConverter;

struct HostBuilder {
    DoubleConversionStringBuilder builder;
    std::string text;
};

void ValidateBuilder(const DoubleConversionStringBuilder& builder) {
    if (!builder.buffer.start || builder.buffer.length <= 0 || builder.position < 0)
        throw std::invalid_argument("WTF::double_conversion::StringBuilder: invalid builder state");
}

void AppendCharacter(HostBuilder& host, char ch) {
    auto& builder = host.builder;
    ValidateBuilder(builder);
    if (ch == '\0')
        throw std::invalid_argument("WTF::double_conversion::StringBuilder: NUL character");
    if (builder.position >= builder.buffer.length - 1)
        throw std::out_of_range("WTF::double_conversion::StringBuilder: buffer overflow");
    host.text.push_back(ch);
    ++builder.position;
}

void AppendSubstring(HostBuilder& host, const char* text, int count) {
    auto& builder = host.builder;
    ValidateBuilder(builder);
    if (count < 0)
        throw std::invalid_argument("WTF::double_conversion::StringBuilder: negative substring length");
    if (count == 0)
        return;
    if (!text)
        throw std::invalid_argument("WTF::double_conversion::StringBuilder: null substring");
    if (count >= builder.buffer.length - builder.position)
        throw std::out_of_range("WTF::double_conversion::StringBuilder: buffer overflow");
    host.text.append(text, static_cast<std::size_t>(count));
    builder.position += count;
}

enum class SymbolRead { Unreadable, Complete, TooLong };

SymbolRead CopySymbol(const char* source, std::size_t limit, std::string& destination) {
    char chunk[4096];
    auto current = reinterpret_cast<std::uintptr_t>(source);
    while (destination.size() < limit) {
        std::size_t count = std::min(sizeof(chunk) - current % sizeof(chunk), limit - destination.size());
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(current), count))
            return SymbolRead::Unreadable;
        if (const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count))) {
            destination.append(chunk, static_cast<std::size_t>(end - chunk));
            return SymbolRead::Complete;
        }
        destination.append(chunk, count);
        current += count;
    }
    return SymbolRead::TooLong;
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

bool IsGuestWritable(void* address, std::size_t size) {
    const ErrnoGuard errnoGuard;
    const GuestArena::HostWrite guard(address, size);
    return guard.Open() && GuestWritable_nid_no_patch(address, size);
}

bool StoreBuilder(DoubleConversionStringBuilder* destination, const HostBuilder& host, int position) {
    if (host.text.empty())
        return true;
    return IsGuestWritable(destination, sizeof(host.builder))
        && GuestCopyOut_nid_no_patch(host.builder.buffer.start + position, host.text.data(), host.text.size())
        && GuestCopyOut_nid_no_patch(destination, &host.builder, sizeof(host.builder));
}

void CreateExponentialRepresentation(
    const DoubleToStringConverter& converter,
    const std::string& digits,
    int exponent,
    HostBuilder& builder) {
    AppendCharacter(builder, digits[0]);
    if (digits.size() != 1) {
        AppendCharacter(builder, '.');
        AppendSubstring(builder, digits.data() + 1, static_cast<int>(digits.size() - 1));
    }
    AppendCharacter(builder, converter.exponentCharacter);
    if (exponent < 0) {
        AppendCharacter(builder, '-');
        exponent = -exponent;
    } else if ((converter.flags & kEmitPositiveExponentSign) != 0) {
        AppendCharacter(builder, '+');
    }
    if (exponent == 0) {
        AppendCharacter(builder, '0');
        return;
    }
    std::string expDigits = std::to_string(exponent);
    AppendSubstring(builder, expDigits.data(), static_cast<int>(expDigits.size()));
}

bool HandleSpecialValue(double value, const char* symbol, HostBuilder& builder) {
    if (std::isinf(value) && value < 0.0)
        AppendCharacter(builder, '-');
    const auto& state = builder.builder;
    std::string text;
    switch (CopySymbol(symbol, static_cast<std::size_t>(std::max(state.buffer.length - state.position, 0)), text)) {
    case SymbolRead::Unreadable:
        return false;
    case SymbolRead::TooLong:
        throw std::out_of_range("WTF::double_conversion::StringBuilder: buffer overflow");
    case SymbolRead::Complete:
        break;
    }
    AppendSubstring(builder, text.data(), static_cast<int>(text.size()));
    return true;
}

}  // namespace

extern "C" {

const DoubleToStringConverter* APS5_VABI
_ZN3WTF17double_conversion23DoubleToStringConverter19EcmaScriptConverterEv() {
    static constexpr DoubleToStringConverter converter{
        kUniqueZero | kEmitPositiveExponentSign,
        "Infinity",
        "NaN",
        'e',
        -6,
        21,
        6,
        0,
    };
    return &converter;
}

const DoubleToStringConverter* APS5_VABI
_ZN3WTF17double_conversion23DoubleToStringConverter12CSSConverterEv() {
    static constexpr DoubleToStringConverter converter{
        kUniqueZero | kEmitPositiveExponentSign,
        "infinity",
        "NaN",
        'e',
        -6,
        21,
        6,
        0,
    };
    return &converter;
}

bool APS5_VABI
_ZNK3WTF17double_conversion23DoubleToStringConverter13ToExponentialEdiPNS0_13StringBuilderE(
    const DoubleToStringConverter* self,
    double value,
    int requestedDigits,
    DoubleConversionStringBuilder* resultBuilder) {
    if (!self || !resultBuilder)
        throw std::invalid_argument("WTF::double_conversion::DoubleToStringConverter::ToExponential: null pointer");
    DoubleToStringConverter converter;
    HostBuilder builder;
    if (!std::isfinite(value)) {
        if (!GuestCopyIn_nid_no_patch(&converter, self, sizeof(converter)))
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        const char* symbol = std::isinf(value) ? converter.infinitySymbol : converter.nanSymbol;
        if (!symbol)
            return false;
        if (!GuestCopyIn_nid_no_patch(&builder.builder, resultBuilder, sizeof(builder.builder)))
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        ValidateBuilder(builder.builder);
        int position = builder.builder.position;
        if (!HandleSpecialValue(value, symbol, builder) || !StoreBuilder(resultBuilder, builder, position))
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        return true;
    }
    if (requestedDigits < -1 || requestedDigits > kMaxExponentialDigits)
        return false;

    std::string digits;
    int exponent = 0;
    bool sign = std::signbit(value);

    if (value == 0.0) {
        int totalDigits = requestedDigits == -1 ? 1 : requestedDigits + 1;
        digits.assign(static_cast<std::size_t>(totalDigits), '0');
        exponent = 0;
    } else {
        char buffer[1024];
        double absValue = std::fabs(value);
        constexpr int kExactPrecision = 800;
        auto converted = requestedDigits == -1
            ? std::to_chars(buffer, buffer + sizeof(buffer), absValue, std::chars_format::scientific)
            : std::to_chars(buffer, buffer + sizeof(buffer), absValue, std::chars_format::scientific, kExactPrecision);
        if (converted.ec != std::errc{})
            throw std::runtime_error("WTF::double_conversion::DoubleToStringConverter::ToExponential: conversion failed");

        const char* ePtr = buffer;
        while (ePtr != converted.ptr && *ePtr != 'e')
            ++ePtr;
        digits.reserve(static_cast<std::size_t>(ePtr - buffer));
        for (const char* it = buffer; it != ePtr; ++it) {
            if (*it != '.')
                digits.push_back(*it);
        }
        const char* expStart = ePtr + 1;
        if (expStart < converted.ptr && *expStart == '+')
            ++expStart;
        if (ePtr == converted.ptr || std::from_chars(expStart, converted.ptr, exponent).ec != std::errc{})
            throw std::runtime_error("WTF::double_conversion::DoubleToStringConverter::ToExponential: exponent conversion failed");

        if (requestedDigits >= 0) {
            std::size_t keepCount = static_cast<std::size_t>(requestedDigits + 1);
            bool roundUp = digits.size() > keepCount && digits[keepCount] >= '5';
            digits.resize(keepCount, '0');
            if (roundUp) {
                bool carry = true;
                for (std::size_t i = keepCount; i > 0; --i) {
                    if (digits[i - 1] < '9') {
                        ++digits[i - 1];
                        carry = false;
                        break;
                    }
                    digits[i - 1] = '0';
                }
                if (carry) {
                    digits[0] = '1';
                    ++exponent;
                }
            }
        }
    }

    if (!GuestCopyIn_nid_no_patch(&converter, self, sizeof(converter))
        || !GuestCopyIn_nid_no_patch(&builder.builder, resultBuilder, sizeof(builder.builder)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    int position = builder.builder.position;
    bool uniqueZero = (converter.flags & kUniqueZero) != 0;
    if (sign && (value != 0.0 || !uniqueZero))
        AppendCharacter(builder, '-');

    CreateExponentialRepresentation(converter, digits, exponent, builder);
    if (!StoreBuilder(resultBuilder, builder, position))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return true;
}

}
