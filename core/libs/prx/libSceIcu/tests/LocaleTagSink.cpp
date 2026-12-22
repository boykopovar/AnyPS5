#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>

static_assert(std::is_same_v<decltype(&ulocimp_toLanguageTag_nid_postfix),
                             void (APS5_VABI*)(const char*, Icu::LocaleByteSink*, std::int8_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ulocimp_forLanguageTag_nid_postfix),
                             void (APS5_VABI*)(const char*, std::int32_t, Icu::LocaleByteSink*, std::int32_t*,
                                               std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ulocimp_getKeywordValue_nid_postfix),
                             void (APS5_VABI*)(const char*, const char*, Icu::LocaleByteSink*, std::int32_t*)>);

namespace {

using IcuRecoveredTest::Require;
using Append = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t ErrorWarningStart = -128;

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size);

constexpr std::array<Append, 3> Vtable = {nullptr, nullptr, AppendBytes};

struct Sink {
    const Append* vtable = Vtable.data();
    std::string bytes = "prefix:";
    std::int32_t appends = 0;

    Icu::LocaleByteSink* Guest() { return reinterpret_cast<Icu::LocaleByteSink*>(this); }
};

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size) {
    auto& output = *reinterpret_cast<Sink*>(sink);
    Require(size > 0);
    output.bytes.append(data, static_cast<std::size_t>(size));
    ++output.appends;
}

std::string Written(const char* buffer, std::int32_t length, std::int32_t capacity) {
    return std::string(buffer, static_cast<std::size_t>(std::clamp(length, 0, capacity)));
}

template <typename TAction>
void RequireGuestFault(TAction action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()).find("faults on") != std::string::npos);
        return;
    }
    Require(false);
}

constexpr std::array Locales{
    "en_US", "sr_Latn_RS", "de_DE@collation=phonebook", "", "@x=abc", "@x=a", "en_US_POSIX",
    "zh_Hant_TW@calendar=chinese;currency=TWD", "abcdefghij", "en_US@foo=bar", "en__TOOLONGVARIANTX",
    "ja_JP@attribute=a;calendar=japanese", "und_US",
};

constexpr std::array Tags{
    "en", "en-US", "sr-Latn-RS", "de-DE-u-co-phonebk", "x-abc", "en-US-x-lvariant-posix", "", "zz-123456789",
    "en-a-bbb-x-ccc", "i-klingon", "en-US-u-attr-ca-japanese", "und-US", "en--US",
};

void CompareToLanguageTag() {
    for (const char* locale : Locales) {
        for (const std::int8_t strict : {std::int8_t{0}, std::int8_t{1}}) {
            for (const std::int32_t incoming : {0, ErrorWarningStart}) {
                char expected[256];
                std::int32_t expectedStatus = incoming;
                const std::int32_t length = uloc_toLanguageTag(locale, expected, sizeof(expected), strict, &expectedStatus);
                Sink sink;
                std::int32_t status = incoming;
                ulocimp_toLanguageTag_nid_postfix(locale, sink.Guest(), strict, &status);
                Require(status == expectedStatus);
                Require(sink.bytes == "prefix:" + Written(expected, length, sizeof(expected)));
            }
        }
    }
}

void CompareForLanguageTag() {
    for (const char* tag : Tags) {
        for (const std::int32_t incoming : {0, ErrorWarningStart}) {
            char expected[256];
            std::int32_t expectedStatus = incoming;
            std::int32_t expectedParsed = -1;
            const std::int32_t length = uloc_forLanguageTag(tag, expected, sizeof(expected), &expectedParsed, &expectedStatus);
            Sink sink;
            std::int32_t status = incoming;
            std::int32_t parsed = -1;
            ulocimp_forLanguageTag_nid_postfix(tag, -1, sink.Guest(), &parsed, &status);
            Require(status == expectedStatus && parsed == expectedParsed);
            Require(sink.bytes == "prefix:" + Written(expected, length, sizeof(expected)));

            const std::string text(tag);
            const std::string padded = text + "-x-tail";
            Sink bounded;
            std::int32_t boundedStatus = incoming;
            std::int32_t boundedParsed = -1;
            ulocimp_forLanguageTag_nid_postfix(padded.c_str(), static_cast<std::int32_t>(text.size()), bounded.Guest(),
                                               &boundedParsed, &boundedStatus);
            Require(bounded.bytes == sink.bytes && boundedStatus == status && boundedParsed == parsed);
        }
    }
}

void CompareKeywordValue() {
    constexpr std::array Keywords{"collation", "CALENDAR", "currency", "attribute", "missing", "", "bad-key"};
    for (const char* locale : Locales) {
        for (const char* keyword : Keywords) {
            char expected[256];
            std::int32_t expectedStatus = 0;
            const std::int32_t length = uloc_getKeywordValue(locale, keyword, expected, sizeof(expected), &expectedStatus);
            Sink sink;
            std::int32_t status = 0;
            ulocimp_getKeywordValue_nid_postfix(locale, keyword, sink.Guest(), &status);
            Require(status == expectedStatus);
            Require(sink.bytes == "prefix:" + Written(expected, length, sizeof(expected)));
        }
    }
}

void CheckValues() {
    Sink tag;
    std::int32_t status = 0;
    ulocimp_toLanguageTag_nid_postfix("de_DE@collation=phonebook", tag.Guest(), 0, &status);
    Require(status == 0 && tag.bytes == "prefix:de-DE-u-co-phonebk" && tag.appends == 1);

    Sink privateUse;
    ulocimp_toLanguageTag_nid_postfix("@x=abc", privateUse.Guest(), 1, &status);
    Require(status == 0 && privateUse.bytes == "prefix:x-abc");

    Sink locale;
    std::int32_t parsed = -1;
    ulocimp_forLanguageTag_nid_postfix("en-US-x-foo", 5, locale.Guest(), &parsed, &status);
    Require(status == 0 && parsed == 5 && locale.bytes == "prefix:en_US");

    Sink value;
    ulocimp_getKeywordValue_nid_postfix("de_DE@collation=phonebook", "Collation", value.Guest(), &status);
    Require(status == 0 && value.bytes == "prefix:phonebook");

    Sink empty;
    ulocimp_getKeywordValue_nid_postfix("de_DE", "collation", empty.Guest(), &status);
    Require(status == 0 && empty.bytes == "prefix:" && empty.appends == 0);
}

void CheckEdges() {
    const auto* unreadable = reinterpret_cast<const char*>(std::uintptr_t{1});

    std::int32_t failure = IllegalArgument;
    ulocimp_toLanguageTag_nid_postfix("en_US", nullptr, 0, &failure);
    Require(failure == IllegalArgument);
    RequireGuestFault([&] { ulocimp_toLanguageTag_nid_postfix(nullptr, nullptr, 0, &failure); });
    RequireGuestFault([&] { ulocimp_toLanguageTag_nid_postfix("en_US", nullptr, 0, nullptr); });

    std::int32_t parsed = 9;
    ulocimp_forLanguageTag_nid_postfix(unreadable, -1, nullptr, &parsed, &failure);
    Require(parsed == 0 && failure == IllegalArgument);
    parsed = 9;
    RequireGuestFault([&] { ulocimp_forLanguageTag_nid_postfix("en", -1, nullptr, &parsed, nullptr); });
    Require(parsed == 0);
    std::int32_t status = 0;
    RequireGuestFault([&] { ulocimp_forLanguageTag_nid_postfix(nullptr, -1, nullptr, nullptr, &status); });
    RequireGuestFault([&] { ulocimp_forLanguageTag_nid_postfix(unreadable, 3, nullptr, nullptr, &status); });
    Sink emptyTag;
    char expected[16];
    std::int32_t expectedStatus = 0;
    std::int32_t expectedParsed = -1;
    const std::int32_t length = uloc_forLanguageTag("", expected, sizeof(expected), &expectedParsed, &expectedStatus);
    ulocimp_forLanguageTag_nid_postfix(nullptr, 0, emptyTag.Guest(), &parsed, &status);
    Require(status == expectedStatus && parsed == expectedParsed);
    Require(emptyTag.bytes == "prefix:" + Written(expected, length, sizeof(expected)));

    ulocimp_getKeywordValue_nid_postfix(unreadable, unreadable, nullptr, nullptr);
    ulocimp_getKeywordValue_nid_postfix(unreadable, unreadable, nullptr, &failure);
    Require(failure == IllegalArgument);
    status = 0;
    ulocimp_getKeywordValue_nid_postfix(nullptr, unreadable, nullptr, &status);
    Require(status == 0);
}

void CheckToLanguageTagFailureStatus() {
    const auto* unreadable = reinterpret_cast<const char*>(std::uintptr_t{1});
    auto* unwritableError = reinterpret_cast<std::int32_t*>(std::uintptr_t{1});

    for (const char* locale : {"@x=abc", "x-abc"}) {
        for (const std::int8_t strict : {std::int8_t{0}, std::int8_t{1}}) {
            for (const std::int32_t incoming : {IllegalArgument, BufferOverflow}) {
                Sink sink;
                std::int32_t status = incoming;
                ulocimp_toLanguageTag_nid_postfix(locale, sink.Guest(), strict, &status);
                Require(status == incoming && sink.bytes == "prefix:x-abc" && sink.appends == 1);
            }
        }
    }

    Sink nullStatusPrivateUse;
    ulocimp_toLanguageTag_nid_postfix("@x=abc", nullStatusPrivateUse.Guest(), 1, nullptr);
    Require(nullStatusPrivateUse.bytes == "prefix:x-abc" && nullStatusPrivateUse.appends == 1);

    std::int32_t failure = IllegalArgument;
    RequireGuestFault([&] { ulocimp_toLanguageTag_nid_postfix("@x=abc", nullptr, 0, &failure); });
    Require(failure == IllegalArgument);

    Sink invalidStrictPrivateUse;
    std::int32_t status = BufferOverflow;
    ulocimp_toLanguageTag_nid_postfix("@x=123456789", invalidStrictPrivateUse.Guest(), 1, &status);
    Require(status == IllegalArgument && invalidStrictPrivateUse.bytes == "prefix:" &&
            invalidStrictPrivateUse.appends == 0);
    RequireGuestFault([&] { ulocimp_toLanguageTag_nid_postfix("@x=123456789", invalidStrictPrivateUse.Guest(), 1, nullptr); });
    RequireGuestFault([&] {
        ulocimp_toLanguageTag_nid_postfix("@x=123456789", invalidStrictPrivateUse.Guest(), 1, unwritableError);
    });

    Sink invalidLoosePrivateUse;
    status = BufferOverflow;
    ulocimp_toLanguageTag_nid_postfix("@x=123456789", invalidLoosePrivateUse.Guest(), 0, &status);
    Require(status == BufferOverflow && invalidLoosePrivateUse.bytes == "prefix:" &&
            invalidLoosePrivateUse.appends == 0);

    for (const std::int8_t strict : {std::int8_t{0}, std::int8_t{1}}) {
        Sink malformedValue;
        status = BufferOverflow;
        ulocimp_toLanguageTag_nid_postfix("@x=a b", malformedValue.Guest(), strict, &status);
        Require(status == IllegalArgument && malformedValue.bytes == "prefix:" && malformedValue.appends == 0);
    }

    Sink emptyPrivateUseValue;
    status = BufferOverflow;
    ulocimp_toLanguageTag_nid_postfix("@x=", emptyPrivateUseValue.Guest(), 1, &status);
    Require(status == BufferOverflow && emptyPrivateUseValue.bytes == "prefix:" && emptyPrivateUseValue.appends == 0);

    std::string overlongTypeTag = "en-u-ca";
    for (int index = 0; index < 26; ++index) overlongTypeTag += "-abcd";
    Sink failedCanonical;
    status = BufferOverflow;
    ulocimp_toLanguageTag_nid_postfix(overlongTypeTag.c_str(), failedCanonical.Guest(), 0, &status);
    Require(status == IllegalArgument && failedCanonical.bytes == "prefix:" && failedCanonical.appends == 0);
    RequireGuestFault([&] {
        ulocimp_toLanguageTag_nid_postfix(overlongTypeTag.c_str(), failedCanonical.Guest(), 0, nullptr);
    });

    for (const char* locale : {"en_US", "", "de_DE@collation=phonebook", "@colcaselevel=yes;x=abc"}) {
        for (const std::int8_t strict : {std::int8_t{0}, std::int8_t{1}}) {
            Sink skipped;
            status = BufferOverflow;
            ulocimp_toLanguageTag_nid_postfix(locale, skipped.Guest(), strict, &status);
            Require(status == BufferOverflow && skipped.bytes == "prefix:" && skipped.appends == 0);
        }
    }

    for (const char* locale : {"en_US", "@x=abc"}) {
        Sink warningSink;
        status = NotTerminated;
        ulocimp_toLanguageTag_nid_postfix(locale, warningSink.Guest(), 0, &status);
        Require(status == NotTerminated && warningSink.appends == 1);
    }

    errno = 42;
    failure = IllegalArgument;
    RequireGuestFault([&] { ulocimp_toLanguageTag_nid_postfix(unreadable, nullptr, 0, &failure); });
    Require(errno == 42 && failure == IllegalArgument);
    RequireGuestFault([&] { ulocimp_toLanguageTag_nid_postfix(unreadable, nullptr, 0, nullptr); });
    Require(errno == 42);
}

}

int main() {
    CompareToLanguageTag();
    CompareForLanguageTag();
    CompareKeywordValue();
    CheckValues();
    CheckEdges();
    CheckToLanguageTagFailureStatus();
}
