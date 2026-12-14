#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "ulocimp.h"
#include "unicode/udata.h"
#include "uresdata.h"
#include "unicode/bytestream.h"
#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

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

void AddLikelySubtags(std::string_view locale, icu::ByteSink& sink, UErrorCode& status) {
    const std::string text(locale);
    ulocimp_addLikelySubtags(text.c_str(), sink, status);
}

void MinimizeSubtags(std::string_view locale, icu::ByteSink& sink, UErrorCode& status) {
    const std::string text(locale);
    ulocimp_minimizeSubtags(text.c_str(), sink, false, status);
}

std::vector<char> LoadResource(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.is_open());
    const std::vector<char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Require(!raw.empty() && raw.size() <= INT32_MAX);
    auto status = U_ZERO_ERROR;
    const auto length = static_cast<std::int32_t>(raw.size());
    auto* swapper = udata_openSwapperForInputData(raw.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    Require(swapper && U_SUCCESS(status));
    std::vector<char> data(raw.size());
    const auto written = ures_swap(swapper, raw.data(), length, data.data(), &status);
    udata_closeSwapper(swapper);
    Require(written > 0 && written <= length && U_SUCCESS(status));
    return data;
}

std::string Read(GuestOperation operation, const char* locale) {
    Sink sink;
    std::int32_t error = 0;
    operation(locale, sink.Guest(), &error);
    Require(error == U_ZERO_ERROR);
    return sink.bytes;
}

}

void CheckWithLikelySubtagsData(const std::string& directory) {
    static const auto langInfo = LoadResource(directory + "/langInfo.res");
    struct Entry { const char* name; const void* data; };
    struct Package { DataHeader header; std::uint32_t count; std::uint32_t reserved; Entry entries[1]; };
    static const Package data{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0,
          {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        1, 0, {{U_ICUDATA_NAME "/langInfo.res", langInfo.data()}}};
    auto native = U_ZERO_ERROR;
    udata_setCommonData(&data, &native);
    std::int32_t guest = U_ZERO_ERROR;
    udata_setCommonData_nid_postfix(&data, &guest);
    Require(native == U_ZERO_ERROR && guest == U_ZERO_ERROR);

    Require(Read(ulocimp_addLikelySubtags_nid_postfix, "en") == "en_Latn_US");
    Require(Read(ulocimp_addLikelySubtags_nid_postfix, "zh_TW") == "zh_Hant_TW");
    Require(Read(ulocimp_minimizeSubtags_nid_postfix, "en_Latn_US") == "en");
    Require(Read(ulocimp_minimizeSubtags_nid_postfix, "zh_Hant_TW") == "zh_TW");
    CompareWithIcu(ulocimp_addLikelySubtags_nid_postfix, AddLikelySubtags);
    CompareWithIcu(ulocimp_minimizeSubtags_nid_postfix, MinimizeSubtags);
}

int main(int argc, char** argv) {
    if (argc > 1) {
        CheckWithLikelySubtagsData(argv[1]);
        return 0;
    }
    CompareWithIcu(ulocimp_getName_nid_postfix, ulocimp_getName);
    CompareWithIcu(ulocimp_getBaseName_nid_postfix, ulocimp_getBaseName);
    CompareWithIcu(ulocimp_canonicalize_nid_postfix, ulocimp_canonicalize);
    CompareWithIcu(ulocimp_addLikelySubtags_nid_postfix, AddLikelySubtags);
    CompareWithIcu(ulocimp_minimizeSubtags_nid_postfix, MinimizeSubtags);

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
