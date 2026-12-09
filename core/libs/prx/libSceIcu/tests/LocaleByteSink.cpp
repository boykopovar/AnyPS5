#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "ulocimp.h"
#include "unicode/bytestream.h"
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
using Append = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);
using GuestOperation = void (APS5_VABI*)(const char*, Icu::LocaleByteSink*, std::int32_t*);
using NativeOperation = void (*)(std::string_view, icu::ByteSink&, UErrorCode&);

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size);

constexpr std::array<Append, 3> Vtable = {nullptr, nullptr, AppendBytes};

struct Sink {
    const Append* vtable = Vtable.data();
    std::string bytes;

    Icu::LocaleByteSink* Guest() { return reinterpret_cast<Icu::LocaleByteSink*>(this); }
};

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size) {
    auto& output = *reinterpret_cast<Sink*>(sink);
    Require(size >= 0);
    output.bytes.append(data, static_cast<std::size_t>(size));
}

void CompareWithIcu(GuestOperation guest, NativeOperation native) {
    constexpr std::array locales{
        "", "EN-us", "sr-latn-rs", "es-419", "en-US-u-ca-gregory",
        "de_DE.UTF-8@currency=EUR;calendar=gregorian", "en_US@calendar=",
        "de__PHONEBOOK", "zh-hant-tw@collation=stroke"
    };
    for (const char* locale : locales) {
        for (const std::int32_t incoming : {0, -128, 1}) {
            std::string expected = "prefix:";
            icu::StringByteSink<std::string> nativeSink(&expected);
            auto expectedStatus = static_cast<UErrorCode>(incoming);
            native(locale, nativeSink, expectedStatus);
            Sink sink;
            sink.bytes = "prefix:";
            auto actualStatus = incoming;
            guest(locale, sink.Guest(), &actualStatus);
            Require(sink.bytes == expected && actualStatus == expectedStatus);
        }
    }
}

std::string Read(GuestOperation operation, const char* locale) {
    Sink sink;
    std::int32_t error = 0;
    operation(locale, sink.Guest(), &error);
    Require(error == U_ZERO_ERROR);
    return sink.bytes;
}

}

int main() {
    CompareWithIcu(ulocimp_getName_nid_postfix, ulocimp_getName);
    CompareWithIcu(ulocimp_getBaseName_nid_postfix, ulocimp_getBaseName);
    CompareWithIcu(ulocimp_canonicalize_nid_postfix, ulocimp_canonicalize);

    const char* locale = "EN-us.UTF-8@numbers=latn";
    Require(Read(ulocimp_getName_nid_postfix, locale) == "en_US.UTF-8@numbers=latn");
    Require(Read(ulocimp_getBaseName_nid_postfix, locale) == "en_US.UTF-8");
    Require(Read(ulocimp_canonicalize_nid_postfix, locale) == "en_US@numbers=latn");

    std::int32_t status = 0;
    uloc_setDefault_nid_postfix("fr_CA", &status);
    Require(status == 0);
    for (const GuestOperation operation : {ulocimp_getName_nid_postfix, ulocimp_getBaseName_nid_postfix,
                                          ulocimp_canonicalize_nid_postfix}) {
        Require(Read(operation, nullptr) == "fr_CA");
        Require(Read(operation, "i-default") == "fr_CA");
        std::int32_t failure = U_ILLEGAL_ARGUMENT_ERROR;
        operation(reinterpret_cast<const char*>(std::uintptr_t{1}), nullptr, &failure);
        Require(failure == U_ILLEGAL_ARGUMENT_ERROR);
        RequireThrows([&] { operation("en", nullptr, &status); });
        RequireThrows([&] { operation("en", nullptr, nullptr); });
    }
    Require(Read(ulocimp_getName_nid_postfix, "i-default.UTF-8@numbers=latn") == "fr_CA.UTF-8@numbers=latn");
}
