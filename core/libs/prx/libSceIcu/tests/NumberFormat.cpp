#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <type_traits>

namespace UnumClone {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

constexpr std::int32_t IllegalArgument = 1;

static_assert(std::is_same_v<decltype(&unum_clone_nid_postfix), UNumberFormat* (APS5_VABI*)(const UNumberFormat*, std::int32_t*)>);

namespace {

constexpr std::uint32_t FillerWord = 0xa5a5a5a5;

std::array<std::uint32_t, 4> Filler() {
    std::array<std::uint32_t, 4> storage{};
    storage.fill(FillerWord);
    return storage;
}

bool Unchanged(const std::array<std::uint32_t, 4>& storage) {
    for (const auto word : storage) {
        if (word != FillerWord) return false;
    }
    return true;
}

} // namespace

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    auto formatStorage = Filler();
    const auto* fmt = reinterpret_cast<const UNumberFormat*>(formatStorage.data());

    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(unum_clone_nid_postfix(nullptr, &status) == nullptr);
        Require(status == incoming);

        status = incoming;
        Require(unum_clone_nid_postfix(fmt, &status) == nullptr);
        Require(status == incoming);
        Require(Unchanged(formatStorage));
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        Require(unum_clone_nid_postfix(nullptr, &status) == nullptr);
        Require(status == IllegalArgument || status == incoming);

        status = incoming;
        Require(unum_clone_nid_postfix(fmt, &status) == nullptr);
        Require(status == IllegalArgument || status == incoming);
        Require(Unchanged(formatStorage));
    }

    std::int32_t nullStatus = 0;
    std::int32_t status0 = 0;
    auto* fmt0 = unum_open_nid_postfix(1, nullptr, -1, "en", nullptr, &status0);
    if (fmt0) {
        auto* cloned = unum_clone_nid_postfix(fmt0, &nullStatus);
        Require(cloned != nullptr);
        Require(nullStatus == 0);
        unum_close_nid_postfix(cloned);
        unum_close_nid_postfix(fmt0);
    }
}

} // namespace UnumClone

namespace UnumClose {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&unum_close_nid_postfix), void (APS5_VABI*)(UNumberFormat*)>);

namespace {

template<typename TAction>
bool ThrowsRuntimeError(TAction action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

}

void Run() {
    unum_close_nid_postfix(nullptr);
    UNumberFormat* nullFormat = nullptr;
    unum_close_nid_postfix(nullFormat);

    alignas(8) std::array<std::uint8_t, 64> storage;
    storage.fill(0x5a);
    auto* nonNullFormat = reinterpret_cast<UNumberFormat*>(storage.data());
    Require(ThrowsRuntimeError([&] { unum_close_nid_postfix(nonNullFormat); }), "non-null UNumberFormat must throw");
    for (const std::uint8_t byte : storage) {
        Require(byte == 0x5a, "non-null UNumberFormat must not be modified before throwing");
    }

    auto* unmappedFormat = reinterpret_cast<UNumberFormat*>(std::uintptr_t{1});
    Require(ThrowsRuntimeError([&] { unum_close_nid_postfix(unmappedFormat); }), "unmapped non-null UNumberFormat must throw without dereference");
}

} // namespace UnumClose

namespace UnumFormatDecimal {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&unum_formatDecimal_nid_postfix), std::int32_t (APS5_VABI*)(const UNumberFormat*, const char*, std::int32_t, char16_t*, std::int32_t, UFieldPosition*, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;

constexpr std::uint32_t FillerWord = 0xa5a5a5a5;

std::array<std::uint32_t, 4> Filler() {
    std::array<std::uint32_t, 4> storage{};
    storage.fill(FillerWord);
    return storage;
}

bool Unchanged(const std::array<std::uint32_t, 4>& storage) {
    for (const auto word : storage) {
        if (word != FillerWord) return false;
    }
    return true;
}

} // namespace

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    auto formatStorage = Filler();
    const auto* fmt = reinterpret_cast<const UNumberFormat*>(formatStorage.data());
    std::array<char16_t, 4> result{u'x', u'y', u'z', 0};
    const auto probeResult = result;

    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(unum_formatDecimal_nid_postfix(nullptr, nullptr, 0, nullptr, 0, nullptr, &status) == -1);
        Require(status == incoming);

        status = incoming;
        Require(unum_formatDecimal_nid_postfix(fmt, "123", -1, result.data(), 4, nullptr, &status) == -1);
        Require(status == incoming);
        Require(result == probeResult);
        Require(Unchanged(formatStorage));
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        Require(unum_formatDecimal_nid_postfix(fmt, "123", 3, nullptr, 4, nullptr, &status) == -1);
        Require(status == IllegalArgument);

        status = incoming;
        Require(unum_formatDecimal_nid_postfix(fmt, "123", 3, result.data(), -1, nullptr, &status) == -1);
        Require(status == IllegalArgument);
        Require(result == probeResult);
        Require(Unchanged(formatStorage));
    }

    std::int32_t status0 = 0;
    auto* fmt0 = unum_open_nid_postfix(1, nullptr, -1, "en", nullptr, &status0);
    if (fmt0) {
        char16_t buffer[128]{};
        std::int32_t status = 0;
        std::int32_t len = unum_formatDecimal_nid_postfix(fmt0, "123", 3, buffer, 128, nullptr, &status);
        Require(status == 0);
        Require(len > 0);
        unum_close_nid_postfix(fmt0);
    }
}

} // namespace UnumFormatDecimal

namespace UnumFormatDouble {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unum_formatDouble_nid_postfix), std::int32_t (APS5_VABI*)(const UNumberFormat*, double, char16_t*, std::int32_t, UFieldPosition*, std::int32_t*)>);

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    const auto storage = Filler();
    const auto destination = reinterpret_cast<char16_t*>(const_cast<std::uint32_t*>(storage.data()));
    const auto position = reinterpret_cast<UFieldPosition*>(const_cast<std::uint32_t*>(storage.data()));
    const auto format = reinterpret_cast<UNumberFormat*>(const_cast<std::uint32_t*>(storage.data()));

    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(unum_formatDouble_nid_postfix(format, 12.5, destination, 8, position, &status) == -1);
        Require(status == incoming);

        status = incoming;
        Require(unum_formatDouble_nid_postfix(format, -1.0, nullptr, 0, nullptr, &status) == -1);
        Require(status == incoming);

        status = incoming;
        Require(unum_formatDouble_nid_postfix(nullptr, 0.0, destination, -1, position, &status) == -1);
        Require(status == incoming);
    }

    std::int32_t status0 = 0;
    auto* fmt0 = unum_open_nid_postfix(1, nullptr, -1, "en", nullptr, &status0);
    if (fmt0) {
        char16_t buffer[128]{};
        std::int32_t status = 0;
        std::int32_t len = unum_formatDouble_nid_postfix(fmt0, 12.5, buffer, 128, nullptr, &status);
        Require(status == 0);
        Require(len > 0);
        unum_close_nid_postfix(fmt0);
    }

    Require(Unchanged(storage));
}

} // namespace UnumFormatDouble

namespace UnumGetSymbol {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unum_getSymbol_nid_postfix), std::int32_t (APS5_VABI*)(const UNumberFormat*, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t UnsupportedError = 16;

} // namespace

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    const std::array<std::int32_t, 2> usable{0, 27};
    const std::array<std::int32_t, 4> beyond{-1, 28, 29, 0x7fffffff};
    const auto storage = Filler();
    const auto buffer = reinterpret_cast<char16_t*>(const_cast<std::uint32_t*>(storage.data()));
    const auto format = reinterpret_cast<UNumberFormat*>(const_cast<std::uint32_t*>(storage.data()));
    auto nullStatusReturns = std::array<std::int32_t, 3>{-1, -1, -1};

    RequireNoThrow([&] { nullStatusReturns[0] = unum_getSymbol_nid_postfix(format, 0, buffer, 8, nullptr); });
    RequireNoThrow([&] { nullStatusReturns[1] = unum_getSymbol_nid_postfix(nullptr, 0, nullptr, 0, nullptr); });
    RequireNoThrow([&] { nullStatusReturns[2] = unum_getSymbol_nid_postfix(format, 99, buffer, 8, nullptr); });
    Require(nullStatusReturns == std::array<std::int32_t, 3>{0, 0, 0});

    for (const auto incoming : failing) {
        for (const auto symbol : usable) {
            std::int32_t status = incoming;
            Require(unum_getSymbol_nid_postfix(format, symbol, buffer, 8, &status) == 0);
            Require(status == incoming);
        }

        for (const auto symbol : beyond) {
            std::int32_t status = incoming;
            Require(unum_getSymbol_nid_postfix(nullptr, symbol, buffer, 8, &status) == 0);
            Require(status == incoming);
        }
    }

    std::int32_t status0 = 0;
    auto* fmt0 = unum_open_nid_postfix(1, nullptr, -1, "en", nullptr, &status0);
    if (fmt0) {
        char16_t buffer[128]{};
        std::int32_t status = 0;
        std::int32_t len = unum_getSymbol_nid_postfix(fmt0, 0, buffer, 128, &status);
        Require(status == 0);
        Require(len > 0);
        unum_close_nid_postfix(fmt0);
    }

    Require(Unchanged(storage));
}

} // namespace UnumGetSymbol

namespace UnumOpen {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unum_open_nid_postfix), UNumberFormat* (APS5_VABI*)(std::int32_t, const char16_t*, std::int32_t, const char*, UParseError*, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t UnsupportedError = 16;

} // namespace

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    const std::array<std::int32_t, 4> inRange{0, 5, 9, 16};
    const std::array<std::int32_t, 5> outOfRange{-1, -0x7fffffff, 17, 18, 0x7fffffff};
    const auto storage = Filler();
    const auto pattern = reinterpret_cast<char16_t*>(const_cast<std::uint32_t*>(storage.data()));
    const auto parseError = reinterpret_cast<UParseError*>(const_cast<std::uint32_t*>(storage.data()));

    for (const auto incoming : failing) {
        for (const auto style : inRange) {
            std::int32_t status = incoming;
            Require(unum_open_nid_postfix(style, pattern, 4, "en", parseError, &status) == nullptr);
            Require(status == incoming);
        }

        for (const auto style : outOfRange) {
            std::int32_t status = incoming;
            Require(unum_open_nid_postfix(style, nullptr, -1, nullptr, nullptr, &status) == nullptr);
            Require(status == incoming);
        }
    }

    for (const auto incoming : passing) {
        for (const auto style : outOfRange) {
            std::int32_t status = incoming;
            Require(unum_open_nid_postfix(style, pattern, 4, "en", parseError, &status) == nullptr);
            Require(status == UnsupportedError);
        }
    }

    Require(Unchanged(storage));
}

} // namespace UnumOpen

namespace UnumFormatDoubleForFields {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unum_formatDoubleForFields_nid_postfix),
                             std::int32_t (APS5_VABI*)(const UNumberFormat*, double, char16_t*, std::int32_t, UFieldPositionIterator*, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::array<std::int32_t, 7> Failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
constexpr std::array<std::int32_t, 4> Passing{0, -128, -124, -1};

} // namespace

void Run() {
    auto storage = Filler();
    const auto format = reinterpret_cast<const UNumberFormat*>(storage.data());
    const auto iterator = reinterpret_cast<UFieldPositionIterator*>(storage.data());
    char16_t buffer[8]{};
    for (const auto incoming : Failing) {
        std::int32_t status = incoming;
        Require(unum_formatDoubleForFields_nid_postfix(format, 1.5, buffer, 8, iterator, &status) == -1);
        Require(unum_formatDoubleForFields_nid_postfix(nullptr, 1.5, nullptr, -1, nullptr, &status) == -1);
        Require(status == incoming);
    }
    std::int32_t status0 = 0;
    auto* fmt0 = unum_open_nid_postfix(1, nullptr, -1, "en", nullptr, &status0);
    if (fmt0) {
        char16_t buffer[128]{};
        std::int32_t status = 0;
        std::int32_t len = unum_formatDoubleForFields_nid_postfix(fmt0, 1.5, buffer, 128, nullptr, &status);
        Require(status == 0);
        Require(len > 0);
        unum_close_nid_postfix(fmt0);
    }

    for (const auto unit : buffer) Require(unit == 0);
    Require(Unchanged(storage));
}

} // namespace UnumFormatDoubleForFields

namespace UnumGetTextAttribute {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unum_getTextAttribute_nid_postfix), std::int32_t (APS5_VABI*)(const UNumberFormat*, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    std::int32_t status = 0;
    auto* fmt = unum_open_nid_postfix(1, nullptr, -1, "en", nullptr, &status);
    if (fmt != nullptr) {
        Require(status <= 0);
        char16_t buffer[128]{};
        status = 0;
        std::int32_t len = unum_getTextAttribute_nid_postfix(fmt, 0, buffer, 128, &status);
        Require(len >= 0);
        Require(status <= 0);
        unum_close_nid_postfix(fmt);
    } else {
        Require(status == 2);
    }
}

} // namespace UnumGetTextAttribute

namespace UnumSetAttribute {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&unum_setAttribute_nid_postfix), void (APS5_VABI*)(UNumberFormat*, std::int32_t, std::int32_t)>);

void Run() {
    std::int32_t status = 0;
    auto* fmt = unum_open_nid_postfix(1, nullptr, -1, "en", nullptr, &status);
    if (fmt != nullptr) {
        unum_setAttribute_nid_postfix(fmt, 1, 0);
        unum_setAttribute_nid_postfix(fmt, 3, 10);
        unum_setAttribute_nid_postfix(fmt, 10, 4);
        unum_close_nid_postfix(fmt);
    } else {
        Require(status == 2);
    }
}

} // namespace UnumSetAttribute

namespace UnumSetTextAttribute {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&unum_setTextAttribute_nid_postfix), void (APS5_VABI*)(UNumberFormat*, std::int32_t, const char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    std::int32_t status = 0;
    auto* fmt = unum_open_nid_postfix(1, nullptr, -1, "en", nullptr, &status);
    if (fmt != nullptr) {
        const char16_t prefix[] = u"$";
        status = 0;
        unum_setTextAttribute_nid_postfix(fmt, 0, prefix, 1, &status);
        Require(status <= 0);
        unum_close_nid_postfix(fmt);
    } else {
        Require(status == 2);
    }
}

} // namespace UnumSetTextAttribute

namespace UnumBehavior {

using IcuRecoveredTest::Require;

struct FieldPos {
    std::int32_t field;
    std::int32_t beginIndex;
    std::int32_t endIndex;
};

bool EqualsU16(const char16_t* actual, std::int32_t len, const char16_t* expected) {
    std::int32_t expectedLen = 0;
    while (expected[expectedLen] != 0) ++expectedLen;
    if (len != expectedLen) return false;
    for (std::int32_t i = 0; i < len; ++i) {
        if (actual[i] != expected[i]) return false;
    }
    return actual[len] == 0;
}

void Run() {
    std::int32_t status = 0;
    auto* dec = unum_open_nid_postfix(1, nullptr, -1, "en_US", nullptr, &status);
    if (dec != nullptr) {
        Require(status <= 0);
        char16_t buf[64]{};
        FieldPos fp{0, -1, -1};
        status = 0;
        std::int32_t len = unum_formatDouble_nid_postfix(dec, 1234.56, buf, 64, reinterpret_cast<UFieldPosition*>(&fp), &status);
        Require(status <= 0 && EqualsU16(buf, len, u"1,234.56"));
        Require(fp.beginIndex == 0 && fp.endIndex == 5);

        status = 0;
        len = unum_formatDouble_nid_postfix(dec, -42.0, buf, 64, nullptr, &status);
        Require(status <= 0 && EqualsU16(buf, len, u"-42"));

        status = 0;
        len = unum_formatDouble_nid_postfix(dec, 1234.56, nullptr, 0, nullptr, &status);
        Require(len == 8 && status == 15);

        status = 0;
        auto* iter = ufieldpositer_open_nid_postfix(&status);
        Require(iter != nullptr && status <= 0);
        len = unum_formatDoubleForFields_nid_postfix(dec, 1234.56, buf, 64, iter, &status);
        Require(status <= 0 && EqualsU16(buf, len, u"1,234.56"));
        std::int32_t b = 0, e = 0;
        int fieldCount = 0;
        while (ufieldpositer_next_nid_postfix(iter, &b, &e) >= 0) ++fieldCount;
        Require(fieldCount >= 3);
        ufieldpositer_close_nid_postfix(iter);

        unum_setAttribute_nid_postfix(dec, 6, 2);
        unum_setAttribute_nid_postfix(dec, 7, 2);
        unum_setAttribute_nid_postfix(dec, 11, 4);
        status = 0;
        len = unum_formatDouble_nid_postfix(dec, 2.675, buf, 64, nullptr, &status);
        Require(status <= 0 && EqualsU16(buf, len, u"2.68"));

        unum_setAttribute_nid_postfix(dec, 11, 1);
        status = 0;
        len = unum_formatDouble_nid_postfix(dec, 2.675, buf, 64, nullptr, &status);
        Require(status <= 0 && EqualsU16(buf, len, u"2.67"));
        unum_close_nid_postfix(dec);
    } else {
        Require(status == 2);
    }

    status = 0;
    const char16_t pat[] = u"00.00";
    auto* patFmt = unum_open_nid_postfix(0, pat, -1, "en_US", nullptr, &status);
    if (patFmt != nullptr) {
        Require(status <= 0);
        char16_t buf[64]{};
        status = 0;
        std::int32_t len = unum_formatDouble_nid_postfix(patFmt, 3.5, buf, 64, nullptr, &status);
        Require(status <= 0 && EqualsU16(buf, len, u"03.50"));

        unum_setAttribute_nid_postfix(patFmt, 11, 4);
        status = 0;
        len = unum_formatDouble_nid_postfix(patFmt, 2.675, buf, 64, nullptr, &status);
        Require(status <= 0 && EqualsU16(buf, len, u"02.68"));

        unum_setAttribute_nid_postfix(patFmt, 11, 1);
        status = 0;
        len = unum_formatDouble_nid_postfix(patFmt, 2.675, buf, 64, nullptr, &status);
        Require(status <= 0 && EqualsU16(buf, len, u"02.67"));
        unum_close_nid_postfix(patFmt);
    } else {
        Require(status == 2);
    }
}

}

void CheckIcuNumberFormat() {
    UnumClone::Run();
    UnumClose::Run();
    UnumFormatDecimal::Run();
    UnumFormatDouble::Run();
    UnumFormatDoubleForFields::Run();
    UnumGetSymbol::Run();
    UnumOpen::Run();
    UnumGetTextAttribute::Run();
    UnumSetAttribute::Run();
    UnumSetTextAttribute::Run();
    UnumBehavior::Run();
}
