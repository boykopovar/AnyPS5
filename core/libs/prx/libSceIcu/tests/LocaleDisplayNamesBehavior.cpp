#include "prx/libSceIcu/libSceIcu.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "uresdata.h"
#include "unicode/udata.h"
#include "unicode/uldnames.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr char16_t Sentinel = 0x5a5a;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NotTerminated = -124;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU locale display names check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Require(false, location);
}

struct Outcome {
    std::int32_t length;
    std::int32_t status;
    std::array<char16_t, 64> output;

    bool operator==(const Outcome&) const = default;
};

enum class Query { Locale, Script, Region, KeyValue };

Outcome CallNative(const ULocaleDisplayNames* names, Query query, const char* code, const char* value,
                   std::int32_t capacity, std::int32_t incoming) {
    Outcome result{};
    result.output.fill(Sentinel);
    auto status = static_cast<UErrorCode>(incoming);
    char16_t* buffer = capacity < 0 ? nullptr : result.output.data();
    switch (query) {
    case Query::Locale: result.length = uldn_localeDisplayName(names, code, buffer, capacity, &status); break;
    case Query::Script: result.length = uldn_scriptDisplayName(names, code, buffer, capacity, &status); break;
    case Query::Region: result.length = uldn_regionDisplayName(names, code, buffer, capacity, &status); break;
    case Query::KeyValue: result.length = uldn_keyValueDisplayName(names, code, value, buffer, capacity, &status); break;
    }
    result.status = status;
    return result;
}

Outcome CallGuest(const ULocaleDisplayNames* names, Query query, const char* code, const char* value,
                  std::int32_t capacity, std::int32_t incoming) {
    Outcome result{};
    result.output.fill(Sentinel);
    result.status = incoming;
    char16_t* buffer = capacity < 0 ? nullptr : result.output.data();
    errno = 37;
    switch (query) {
    case Query::Locale: result.length = uldn_localeDisplayName_nid_postfix(names, code, buffer, capacity, &result.status); break;
    case Query::Script: result.length = uldn_scriptDisplayName_nid_postfix(names, code, buffer, capacity, &result.status); break;
    case Query::Region: result.length = uldn_regionDisplayName_nid_postfix(names, code, buffer, capacity, &result.status); break;
    case Query::KeyValue:
        result.length = uldn_keyValueDisplayName_nid_postfix(names, code, value, buffer, capacity, &result.status);
        break;
    }
    Require(errno == 37);
    return result;
}

struct Pair {
    ULocaleDisplayNames* native;
    ULocaleDisplayNames* guest;
};

Pair Open(const char* locale, std::vector<UDisplayContext> contexts) {
    auto nativeStatus = U_ZERO_ERROR;
    auto* native = uldn_openForContext(locale, contexts.data(), static_cast<std::int32_t>(contexts.size()), &nativeStatus);
    std::vector<std::int32_t> guestContexts(contexts.begin(), contexts.end());
    std::int32_t guestStatus = U_ZERO_ERROR;
    auto* guest = uldn_openForContext_nid_postfix(locale, guestContexts.data(), static_cast<std::int32_t>(guestContexts.size()),
                                                  &guestStatus);
    Require(native != nullptr && guest != nullptr);
    Require(nativeStatus == U_ZERO_ERROR && guestStatus == U_ZERO_ERROR);
    return {native, guest};
}

void Close(const Pair& pair) {
    uldn_close(pair.native);
    uldn_close_nid_postfix(pair.guest);
}

void Compare(const Pair& pair, Query query, const char* code, const char* value = nullptr) {
    for (const std::int32_t capacity : {-1, 0, 1, 2, 3, 5, 8, 13, 63}) {
        for (const std::int32_t incoming : {0, -128, -124}) {
            const auto native = CallNative(pair.native, query, code, value, capacity, incoming);
            const auto guest = CallGuest(pair.guest, query, code, value, capacity, incoming);
            Require(native == guest);
        }
    }
}

std::u16string Name(const Pair& pair, Query query, const char* code, const char* value = nullptr,
                    std::int32_t expectedStatus = U_ZERO_ERROR) {
    const auto guest = CallGuest(pair.guest, query, code, value, 63, U_ZERO_ERROR);
    Require(guest == CallNative(pair.native, query, code, value, 63, U_ZERO_ERROR));
    Require(guest.status == expectedStatus);
    if (guest.status > 0) return {};
    Require(guest.length >= 0 && guest.length < 63 && guest.output[static_cast<std::size_t>(guest.length)] == 0);
    return std::u16string(guest.output.data(), static_cast<std::size_t>(guest.length));
}

void CompareAll(const Pair& pair) {
    for (const char* locale : {"ja", "ja_JP", "fr_CA@calendar=buddhist", "zh_Hant_TW", "en_US_POSIX", "", "xx_YY"}) {
        Compare(pair, Query::Locale, locale);
    }
    for (const char* script : {"Latn", "Hant", "Zzzz", "", "Qaaa"}) Compare(pair, Query::Script, script);
    for (const char* region : {"FR", "DE", "419", "ZZ", ""}) Compare(pair, Query::Region, region);
    Compare(pair, Query::KeyValue, "calendar", "gregorian");
    Compare(pair, Query::KeyValue, "currency", "EUR");
    Compare(pair, Query::KeyValue, "collation", "phonebook");
    Compare(pair, Query::KeyValue, "", "");
}

void CheckWithoutData() {
    const Pair english = Open("en", {});
    CompareAll(english);
    Require(Name(english, Query::Locale, "ja_JP") == u"ja (JP)");
    Require(Name(english, Query::Script, "Latn") == u"Latn");
    Require(Name(english, Query::Region, "DE") == u"DE");
    Require(Name(english, Query::KeyValue, "calendar", "gregorian") == u"gregorian");
    Close(english);

    const Pair strict = Open("fr", {UDISPCTX_DIALECT_NAMES, UDISPCTX_LENGTH_SHORT, UDISPCTX_NO_SUBSTITUTE});
    CompareAll(strict);
    Require(Name(strict, Query::Locale, "ja_JP", nullptr, IllegalArgument).empty());
    Close(strict);

    std::int32_t status = U_ZERO_ERROR;
    uloc_setDefault_nid_postfix("fr_CA", &status);
    Require(status == U_ZERO_ERROR);
    status = U_ZERO_ERROR;
    auto* defaulted = uldn_openForContext_nid_postfix(nullptr, nullptr, 0, &status);
    Require(defaulted != nullptr && status == U_ZERO_ERROR);
    auto nativeStatus = U_ZERO_ERROR;
    const Pair canadian{uldn_openForContext("fr_CA", nullptr, 0, &nativeStatus), defaulted};
    Require(nativeStatus == U_ZERO_ERROR);
    CompareAll(canadian);
    Close(canadian);
    uloc_setDefault_nid_postfix(nullptr, &status);
    Require(status == U_ZERO_ERROR);
}

void CheckContexts() {
    std::vector<std::int32_t> mixed{static_cast<std::int32_t>(0xa5a5a5a5), UDISPCTX_NO_SUBSTITUTE, 0x7ff, -1,
                                    UDISPCTX_LENGTH_SHORT, 0x4000};
    std::int32_t status = U_ZERO_ERROR;
    auto* guest = uldn_openForContext_nid_postfix("de", mixed.data(), static_cast<std::int32_t>(mixed.size()), &status);
    Require(guest != nullptr && status == U_ZERO_ERROR);
    std::vector<UDisplayContext> known{UDISPCTX_NO_SUBSTITUTE, UDISPCTX_LENGTH_SHORT};
    auto nativeStatus = U_ZERO_ERROR;
    const Pair pair{uldn_openForContext("de", known.data(), static_cast<std::int32_t>(known.size()), &nativeStatus), guest};
    Require(nativeStatus == U_ZERO_ERROR);
    CompareAll(pair);
    Require(Name(pair, Query::Region, "DE", nullptr, IllegalArgument).empty());
    Close(pair);

    status = U_ZERO_ERROR;
    auto* negative = uldn_openForContext_nid_postfix("de", nullptr, -5, &status);
    Require(negative != nullptr && status == U_ZERO_ERROR);
    uldn_close_nid_postfix(negative);

    status = U_ZERO_ERROR;
    RequireThrows([&] { uldn_openForContext_nid_postfix("de", nullptr, 2, &status); });
    RequireThrows([&] {
        uldn_openForContext_nid_postfix("de", reinterpret_cast<std::int32_t*>(std::uintptr_t{1}), 1, &status);
    });
    RequireThrows([&] { uldn_openForContext_nid_postfix(reinterpret_cast<const char*>(std::uintptr_t{1}), nullptr, 0, &status); });
    Require(status == U_ZERO_ERROR);

    for (const std::int32_t incoming : {1, 2, 15, 0x7fffffff}) {
        status = incoming;
        Require(uldn_openForContext_nid_postfix(reinterpret_cast<const char*>(std::uintptr_t{1}),
                                                reinterpret_cast<std::int32_t*>(std::uintptr_t{1}), 4, &status) == nullptr);
        Require(status == incoming);
    }
}

void CheckHandles() {
    const Pair pair = Open("en", {});
    std::array<char16_t, 8> buffer{};
    buffer.fill(Sentinel);
    std::int32_t status = U_ZERO_ERROR;
    RequireThrows([&] { uldn_localeDisplayName_nid_postfix(pair.guest, reinterpret_cast<const char*>(std::uintptr_t{1}), buffer.data(), 8, &status); });
    RequireThrows([&] { uldn_keyValueDisplayName_nid_postfix(pair.guest, "calendar", reinterpret_cast<const char*>(std::uintptr_t{1}), buffer.data(), 8, &status); });
    RequireThrows([&] { uldn_regionDisplayName_nid_postfix(pair.guest, "DE", reinterpret_cast<char16_t*>(std::uintptr_t{2}), 8, &status); });
    Require(status == U_ZERO_ERROR);

    status = U_ZERO_ERROR;
    Require(uldn_regionDisplayName_nid_postfix(pair.guest, "DE", buffer.data(), 1, &status) == 2);
    Require(status == BufferOverflow);
    for (const auto unit : buffer) Require(unit == Sentinel);
    status = U_ZERO_ERROR;
    Require(uldn_regionDisplayName_nid_postfix(pair.guest, "DE", buffer.data(), 2, &status) == 2);
    Require(status == NotTerminated && buffer[0] == u'D' && buffer[1] == u'E' && buffer[2] == Sentinel);

    std::array<std::uint32_t, 8> foreign{};
    foreign.fill(0xa5a5a5a5);
    auto* stranger = reinterpret_cast<ULocaleDisplayNames*>(foreign.data());
    status = U_ZERO_ERROR;
    RequireThrows([&] { uldn_scriptDisplayName_nid_postfix(stranger, "Latn", buffer.data(), 8, &status); });
    RequireThrows([&] { uldn_close_nid_postfix(stranger); });
    Require(status == U_ZERO_ERROR);
    for (const auto word : foreign) Require(word == 0xa5a5a5a5);

    uldn_close_nid_postfix(nullptr);
    Close(pair);
    RequireThrows([&] { uldn_close_nid_postfix(pair.guest); });
    status = U_ZERO_ERROR;
    RequireThrows([&] { uldn_localeDisplayName_nid_postfix(pair.guest, "ja", buffer.data(), 8, &status); });
    Require(status == U_ZERO_ERROR);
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

void CheckWithData(const std::string& languages, const std::string& regions) {
    static const auto languageFrench = LoadResource(languages + "/fr.res");
    static const auto languagePool = LoadResource(languages + "/pool.res");
    static const auto regionFrench = LoadResource(regions + "/fr.res");
    static const auto regionPool = LoadResource(regions + "/pool.res");
    struct Entry { const char* name; const void* data; };
    struct Package { DataHeader header; std::uint32_t count; std::uint32_t reserved; Entry entries[4]; };
    static const Package data{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0,
          {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        4, 0, {{U_ICUDATA_NAME "/lang/fr.res", languageFrench.data()},
               {U_ICUDATA_NAME "/lang/pool.res", languagePool.data()},
               {U_ICUDATA_NAME "/region/fr.res", regionFrench.data()},
               {U_ICUDATA_NAME "/region/pool.res", regionPool.data()}}};
    auto native = U_ZERO_ERROR;
    udata_setCommonData(&data, &native);
    std::int32_t guest = U_ZERO_ERROR;
    udata_setCommonData_nid_postfix(&data, &guest);
    Require(native == U_ZERO_ERROR && guest == U_ZERO_ERROR);

    const Pair french = Open("fr", {});
    CompareAll(french);
    Require(Name(french, Query::Locale, "ja_JP") == u"japonais (Japon)");
    Require(Name(french, Query::Script, "Latn") == u"latin");
    Require(Name(french, Query::Region, "DE") == u"Allemagne");
    Require(Name(french, Query::KeyValue, "calendar", "gregorian") == u"calendrier grégorien");
    Close(french);

    const Pair strict = Open("fr", {UDISPCTX_NO_SUBSTITUTE});
    CompareAll(strict);
    Require(Name(strict, Query::Locale, "ja_JP") == u"japonais (Japon)");
    Require(Name(strict, Query::Locale, "xx_YY", nullptr, IllegalArgument).empty());
    Close(strict);
}

}

int main(int argc, char** argv) {
    if (argc > 2) {
        CheckWithData(argv[1], argv[2]);
        return 0;
    }
    CheckWithoutData();
    CheckContexts();
    CheckHandles();
}
