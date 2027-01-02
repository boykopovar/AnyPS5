#include "prx/libSceIcu/Currency.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "unicode/ucurr.h"
#include "unicode/uloc.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <limits>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr char16_t Sentinel = 0x5a5a;
constexpr std::int32_t LengthSentinel = -77;
constexpr std::int8_t ChoiceSentinel = 0x55;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MissingResource = 2;
constexpr std::int32_t MemoryError = 7;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t Unsupported = 16;
constexpr std::int32_t DefaultWarning = -127;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t Symbol = 0;
constexpr std::int32_t LongName = 1;
constexpr std::int32_t NarrowSymbol = 2;
constexpr std::int32_t Cash = 1;
constexpr double January2020 = 1577836800000.0;

using Buffer = std::array<char16_t, 10>;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU currency check failed at line %u\n", location.line());
    std::abort();
}

template<class TAction>
void RequireFault(std::string_view name, TAction action, std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const std::exception& error) {
        const std::string expected = std::string(name) + "_nid_postfix called with an input the console module faults on";
        Require(std::string_view(error.what()).starts_with(expected) && errno == 61, location);
        return;
    }
    Require(false, location);
}

template<class TValue>
TValue* Unmapped() {
    return reinterpret_cast<TValue*>(std::uintptr_t{2});
}

struct ReadOnlyStatus {
    std::int32_t* status = nullptr;
    std::size_t size = 0;

    explicit ReadOnlyStatus(std::int32_t value) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        status = static_cast<std::int32_t*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(status != nullptr);
        *status = value;
        DWORD previous = 0;
        Require(VirtualProtect(status, size, PAGE_READONLY, &previous) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        status = static_cast<std::int32_t*>(mapped);
        *status = value;
        Require(mprotect(mapped, size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyStatus() {
#ifdef _WIN32
        VirtualFree(status, 0, MEM_RELEASE);
#else
        munmap(status, size);
#endif
    }

    ReadOnlyStatus(const ReadOnlyStatus&) = delete;
    ReadOnlyStatus& operator=(const ReadOnlyStatus&) = delete;
};

UErrorCode* Host(std::int32_t* status) {
    return reinterpret_cast<UErrorCode*>(status);
}

std::int32_t liveBlocks = 0;
bool refuseAllocations = false;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    if (refuseAllocations) return nullptr;
    ++liveBlocks;
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void* block, std::size_t size) {
    return std::realloc(block, size);
}

void APS5_VABI Release(const void*, void* block) {
    --liveBlocks;
    std::free(block);
}

std::vector<std::u16string> AllCurrencies() {
    std::vector<std::u16string> codes;
    std::int32_t status = 0;
    auto* list = ucurr_openISOCurrencies(UCURR_ALL, Host(&status));
    while (const auto* code = uenum_next(list, nullptr, Host(&status))) codes.emplace_back(code, code + 3);
    uenum_close(list);
    Require(status == 0 && codes.size() > 250);
    codes.insert(codes.end(), {u"zzz", u"usd", u"", u"US", u"USDX", u"1é€"});
    return codes;
}

struct Name {
    const char16_t* text;
    std::int8_t choice = ChoiceSentinel;
    std::int32_t length = LengthSentinel;
    std::int32_t status = 0;
};

void RequireSame(const Name& guest, const Name& host, const std::u16string& code) {
    Require(guest.status == host.status && guest.choice == host.choice && guest.length == host.length);
    Require((guest.text == nullptr) == (host.text == nullptr) && (guest.text == code.data()) == (host.text == code.data()));
    if (guest.text) Require(std::u16string_view(guest.text) == std::u16string_view(host.text));
}

void CheckNames(const std::vector<std::u16string>& codes) {
    for (const char* locale : {"en_US", "de_CH", "ja_JP", "en_GB", "xx_YY", "", "fr_CA@currency=eur", "en@=", "i-default"}) {
        for (const auto& currency : codes) {
            auto code = currency;
            code.resize(std::max<std::size_t>(code.size(), 3));
            for (const std::int32_t style : {-1, 0, 1, 2, 3, 4, 5}) {
                Name guest, host;
                guest.text = ucurr_getName_nid_postfix(code.data(), locale, style, &guest.choice, &guest.length, &guest.status);
                host.text = ucurr_getName(code.data(), locale, static_cast<UCurrNameStyle>(style), &host.choice, &host.length, Host(&host.status));
                RequireSame(guest, host, code);
            }
            for (const char* count : {"one", "other", "many", "xx", ""}) {
                Name guest, host;
                guest.text = ucurr_getPluralName_nid_postfix(code.data(), locale, &guest.choice, count, &guest.length, &guest.status);
                host.text = ucurr_getPluralName(code.data(), locale, &host.choice, count, &host.length, Host(&host.status));
                RequireSame(guest, host, code);
            }
        }
    }
}

std::u16string GuestName(const char16_t* code, const char* locale, std::int32_t style) {
    std::int32_t status = 0, length = 0;
    std::int8_t choice = ChoiceSentinel;
    errno = 23;
    const auto* text = ucurr_getName_nid_postfix(code, locale, style, &choice, &length, &status);
    Require(text && status <= 0 && choice == 0 && errno == 23);
    return std::u16string(text, static_cast<std::size_t>(length));
}

void CheckNameInputs() {
    Require(GuestName(u"USD", "en_US", Symbol) == u"$" && GuestName(u"USD", "en_CA", Symbol) == u"US$");
    Require(GuestName(u"usd", "en_US", LongName) == u"US Dollar" && GuestName(u"CAD", "en_US", NarrowSymbol) == u"$");

    std::int32_t status = 0, length = 0;
    std::int8_t choice = ChoiceSentinel;
    Require(std::u16string_view(ucurr_getPluralName_nid_postfix(u"USD", "en_US", &choice, "one", &length, &status)) == u"US dollar");
    Require(length == 9 && choice == ChoiceSentinel && status <= 0);
    Require(std::u16string_view(ucurr_getPluralName_nid_postfix(u"USD", "en_US", nullptr, "other", nullptr, &status)) == u"US dollars");

    const char16_t unknown[] = u"QQQQQ";
    status = 0;
    Require(ucurr_getName_nid_postfix(unknown, "en_US", Symbol, nullptr, &length, &status) == unknown);
    Require(length == 5 && status == DefaultWarning);
    status = 0;
    Require(ucurr_getPluralName_nid_postfix(unknown, "en_US", &choice, nullptr, &length, &status) == unknown);
    Require(length == 5 && choice == 0 && status == DefaultWarning);

    status = IllegalArgument;
    Require(!ucurr_getName_nid_postfix(nullptr, nullptr, Symbol, nullptr, nullptr, &status) && status == IllegalArgument);
    Require(!ucurr_getPluralName_nid_postfix(nullptr, nullptr, nullptr, nullptr, nullptr, &status) && status == IllegalArgument);
    status = 0;
    Require(!ucurr_getName_nid_postfix(Unmapped<char16_t>(), "en", 5, nullptr, nullptr, &status) && status == IllegalArgument);
    status = 0;
    RequireFault("ucurr_getName", [&] { ucurr_getName_nid_postfix(u"USD", "en", Symbol, nullptr, &length, nullptr); });
    RequireFault("ucurr_getName", [&] { ucurr_getName_nid_postfix(nullptr, "en", Symbol, nullptr, &length, &status); });
    RequireFault("ucurr_getName", [&] { ucurr_getName_nid_postfix(u"USD", Unmapped<char>(), Symbol, nullptr, &length, &status); });
    RequireFault("ucurr_getName", [&] { ucurr_getName_nid_postfix(unknown, "en", Symbol, nullptr, nullptr, &status); });
    RequireFault("ucurr_getName", [&] { ucurr_getName_nid_postfix(u"USD", "en", Symbol, Unmapped<std::int8_t>(), &length, &status); });
    RequireFault("ucurr_getPluralName", [&] { ucurr_getPluralName_nid_postfix(u"USD", "en", nullptr, nullptr, &length, &status); });
    RequireFault("ucurr_getPluralName", [&] { ucurr_getPluralName_nid_postfix(nullptr, "en", nullptr, "one", &length, &status); });
}

void CheckMetadata(const std::vector<std::u16string>& codes) {
    std::int32_t status = 0;
    for (const auto& currency : codes) {
        auto code = currency;
        code.resize(std::max<std::size_t>(code.size(), 3));
        Require(ucurr_getNumericCode_nid_postfix(code.data()) == ucurr_getNumericCode(code.data()));
        for (const std::int32_t usage : {0, 1, 2, -1}) {
            std::int32_t expected = 0;
            status = 0;
            const auto digits = ucurr_getDefaultFractionDigitsForUsage(code.data(), static_cast<UCurrencyUsage>(usage), Host(&expected));
            Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(code.data(), usage, &status) == digits && status == expected);
            expected = status = 0;
            const auto increment = ucurr_getRoundingIncrementForUsage(code.data(), static_cast<UCurrencyUsage>(usage), Host(&expected));
            Require(ucurr_getRoundingIncrementForUsage_nid_postfix(code.data(), usage, &status) == increment && status == expected);
        }
    }
    status = 0;
    errno = 23;
    Require(ucurr_getDefaultFractionDigits_nid_postfix(u"JPY", &status) == 0 && ucurr_getDefaultFractionDigits_nid_postfix(u"KWD", &status) == 3);
    Require(ucurr_getRoundingIncrement_nid_postfix(u"CHF", &status) == 0.0);
    Require(ucurr_getRoundingIncrementForUsage_nid_postfix(u"CHF", Cash, &status) == 0.05);
    Require(ucurr_getNumericCode_nid_postfix(u"USD") == 840 && ucurr_getNumericCode_nid_postfix(u"eur") == 978);
    Require(ucurr_getNumericCode_nid_postfix(nullptr) == 0 && status == 0 && errno == 23);
    Require(ucurr_getDefaultFractionDigits_nid_postfix(nullptr, &status) == 2 && status == IllegalArgument);
    Require(ucurr_getDefaultFractionDigits_nid_postfix(Unmapped<char16_t>(), &status) == 0 && status == IllegalArgument);
    Require(ucurr_getRoundingIncrement_nid_postfix(nullptr, &status) == 0.0 && status == IllegalArgument);
    RequireFault("ucurr_getRoundingIncrement", [&] { ucurr_getRoundingIncrement_nid_postfix(Unmapped<char16_t>(), &status); });
    status = 0;
    Require(ucurr_getRoundingIncrement_nid_postfix(nullptr, &status) == 0.0 && status == IllegalArgument);
    status = 0;
    Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(Unmapped<char16_t>(), 2, &status) == 0 && status == Unsupported);
    status = 0;
    RequireFault("ucurr_getDefaultFractionDigits", [&] { ucurr_getDefaultFractionDigits_nid_postfix(Unmapped<char16_t>(), &status); });
    RequireFault("ucurr_getDefaultFractionDigitsForUsage", [&] { ucurr_getDefaultFractionDigitsForUsage_nid_postfix(u"USD", 0, nullptr); });
    RequireFault("ucurr_getNumericCode", [&] { ucurr_getNumericCode_nid_postfix(Unmapped<char16_t>()); });
}

std::vector<const char*> Locales() {
    std::vector<const char*> locales{"", "xx_YY", "en", "US", "de_DE@currency=usd", "de_DE@currency=toolong", "en_US@rg=gbzzzz", "de-AT-u-cu-chf",
                                     "en_US_POSIX", "en_150", "en@="};
    for (std::int32_t index = 0; index < uloc_countAvailable(); ++index) locales.push_back(uloc_getAvailable(index));
    return locales;
}

bool HasUndatedCurrency(const char* locale) {
    if (std::string_view(locale).find("@rg=") != std::string_view::npos) return false;
    char region[ULOC_COUNTRY_CAPACITY];
    UErrorCode status = U_ZERO_ERROR;
    uloc_getCountry(locale, region, sizeof(region), &status);
    constexpr std::array<std::string_view, 12> Regions{"AQ", "BO", "CH", "CL", "CN", "CO", "CP", "MX", "US", "UY", "VE", "ZZ"};
    return std::ranges::find(Regions, std::string_view(region)) != Regions.end();
}

void CheckLocaleCurrencies() {
    for (const char* locale : Locales()) {
        for (const std::int32_t capacity : {-1, 0, 2, 3, 4, 9}) {
            Buffer guest, host;
            guest.fill(Sentinel);
            host.fill(Sentinel);
            std::int32_t status = 0, expected = 0;
            const auto length = ucurr_forLocale(locale, host.data(), capacity, Host(&expected));
            Require(ucurr_forLocale_nid_postfix(locale, guest.data(), capacity, &status) == length && status == expected && guest == host);
        }
        for (const double date : {-2208988800000.0, 0.0, January2020, std::numeric_limits<double>::quiet_NaN()}) {
            std::int32_t status = 0, expected = 0;
            if (HasUndatedCurrency(locale)) {
                RequireFault("ucurr_countCurrencies", [&] { ucurr_countCurrencies_nid_postfix(locale, date, &status); });
                continue;
            }
            const auto count = ucurr_countCurrencies(locale, date, Host(&expected));
            Require(ucurr_countCurrencies_nid_postfix(locale, date, &status) == count && status == expected);
            for (const std::int32_t index : {-1, 0, 1, 2, 3, 99}) {
                for (const std::int32_t capacity : {-1, 0, 3, 4}) {
                    Buffer guest, host;
                    guest.fill(Sentinel);
                    host.fill(Sentinel);
                    status = expected = 0;
                    const auto length = ucurr_forLocaleAndDate(locale, date, index, host.data(), capacity, Host(&expected));
                    Require(ucurr_forLocaleAndDate_nid_postfix(locale, date, index, guest.data(), capacity, &status) == length);
                    Require(status == expected && guest == host);
                }
            }
        }
    }
}

std::u16string GuestCurrencyAt(const char* locale, double date, std::int32_t index) {
    Buffer buffer{};
    std::int32_t status = 0;
    const auto length = ucurr_forLocaleAndDate_nid_postfix(locale, date, index, buffer.data(), 4, &status);
    Require(status == 0 && (length == 0 || length == 3));
    return buffer.data();
}

void CheckUndatedCurrencies() {
    std::int32_t status = 0;
    for (const char* locale : {"en_AQ", "es_BO", "de_CH", "es_CL", "zh_CN", "es_CO", "en_CP", "es_MX", "en_US", "es_UY", "es_VE", "en_ZZ"})
        RequireFault("ucurr_countCurrencies", [&] { ucurr_countCurrencies_nid_postfix(locale, January2020, &status); });
    Require(GuestCurrencyAt("en_US", January2020, 1) == u"USD" && GuestCurrencyAt("en_US", January2020, 4).empty() && GuestCurrencyAt("en_US", January2020, 0).empty());
    Require(GuestCurrencyAt("es_MX", January2020, 1) == u"MXN" && GuestCurrencyAt("es_MX", 0.0, 1) == u"MXP");
    Require(GuestCurrencyAt("zh_CN", January2020, 1) == u"CNY" && GuestCurrencyAt("zh_CN", 500000000000.0, 2) == u"CNX");
    Buffer buffer{};
    RequireFault("ucurr_forLocaleAndDate", [&] { ucurr_forLocaleAndDate_nid_postfix("zh_CN", January2020, 2, buffer.data(), 4, &status); });
    RequireFault("ucurr_forLocaleAndDate", [&] { ucurr_forLocaleAndDate_nid_postfix("en_US", January2020, 2, buffer.data(), 4, &status); });
    RequireFault("ucurr_forLocaleAndDate", [&] { ucurr_forLocaleAndDate_nid_postfix("es_MX", January2020, 2, buffer.data(), 4, &status); });
    RequireFault("ucurr_forLocaleAndDate", [&] { ucurr_forLocaleAndDate_nid_postfix("en_AQ", January2020, 1, buffer.data(), 4, &status); });
    Require(ucurr_countCurrencies_nid_postfix("en_US@rg=gbzzzz", January2020, &status) == 1 && status == 0 && buffer[0] == 0);
}

std::u16string GuestCurrency(const char* locale) {
    Buffer buffer{};
    std::int32_t status = 0;
    errno = 23;
    const auto length = ucurr_forLocale_nid_postfix(locale, buffer.data(), static_cast<std::int32_t>(buffer.size()), &status);
    Require(status <= 0 && errno == 23 && length == 3);
    return buffer.data();
}

void CheckLocaleInputs() {
    Require(GuestCurrency("ja_JP") == u"JPY" && GuestCurrency("de_CH") == u"CHF" && GuestCurrency("en_US@currency=eur") == u"EUR");
    Require(GuestCurrency("hr_HR") == u"EUR");
    std::int32_t status = 0;
    Require(ucurr_forLocale_nid_postfix("ja_JP", nullptr, 0, &status) == 3 && status == BufferOverflow);
    status = 0;
    Buffer buffer{};
    Require(ucurr_forLocale_nid_postfix("ja_JP", buffer.data(), 3, &status) == 3 && status == NotTerminated && buffer[0] == 0);
    status = 0;
    Require(ucurr_forLocale_nid_postfix("ja_JP", nullptr, 4, &status) == 0 && status == IllegalArgument);
    Require(ucurr_forLocale_nid_postfix(Unmapped<char>(), nullptr, 4, &status) == 0 && status == IllegalArgument);
    status = 0;
    Require(ucurr_forLocaleAndDate_nid_postfix("ja_JP", 0.0, 1, nullptr, 4, &status) == 0 && status == IllegalArgument);
    status = 0;
    Require(ucurr_forLocale_nid_postfix("en", buffer.data(), 4, &status) == 0 && status == MissingResource);
    Require(ucurr_countCurrencies_nid_postfix(Unmapped<char>(), 0.0, nullptr) == 0);
    Require(ucurr_forLocaleAndDate_nid_postfix(Unmapped<char>(), 0.0, 1, nullptr, 4, nullptr) == 0);
    status = 0;
    RequireFault("ucurr_forLocale", [&] { ucurr_forLocale_nid_postfix("ja_JP", buffer.data(), 4, nullptr); });
    RequireFault("ucurr_forLocale", [&] { ucurr_forLocale_nid_postfix(Unmapped<char>(), buffer.data(), 4, &status); });
    RequireFault("ucurr_forLocale", [&] { ucurr_forLocale_nid_postfix("ja_JP", Unmapped<char16_t>(), 4, &status); });
    RequireFault("ucurr_forLocaleAndDate", [&] { ucurr_forLocaleAndDate_nid_postfix("ja_JP", 0.0, 1, Unmapped<char16_t>(), 4, &status); });
    Require(status == 0);
}

void CheckAvailability(const std::vector<std::u16string>& codes) {
    const double infinity = std::numeric_limits<double>::infinity();
    const std::array<std::array<double, 2>, 5> ranges{{{-infinity, infinity}, {January2020, January2020}, {1.0, 0.0}, {-1e15, -1e14},
                                                       {std::numeric_limits<double>::quiet_NaN(), 0.0}}};
    for (const auto& code : codes) {
        for (const auto& [from, to] : ranges) {
            std::int32_t status = 0, expected = 0;
            const auto available = ucurr_isAvailable(code.c_str(), from, to, Host(&expected));
            Require(ucurr_isAvailable_nid_postfix(code.c_str(), from, to, &status) == available && status == expected);
        }
    }
    std::int32_t status = 0;
    Require(ucurr_isAvailable_nid_postfix(u"GRD", 0.0, 1.0, &status) == 1 && ucurr_isAvailable_nid_postfix(u"GRD", January2020, January2020, &status) == 0);
    Require(ucurr_isAvailable_nid_postfix(nullptr, 0.0, 1.0, &status) == 0 && status == 0);
    RequireFault("ucurr_isAvailable", [&] { ucurr_isAvailable_nid_postfix(u"GRD", 0.0, 1.0, nullptr); });
    RequireFault("ucurr_isAvailable", [&] { ucurr_isAvailable_nid_postfix(Unmapped<char16_t>(), 0.0, 1.0, &status); });
    status = IllegalArgument;
    Require(ucurr_isAvailable_nid_postfix(Unmapped<char16_t>(), 0.0, 1.0, &status) == 0 && status == IllegalArgument);
}

void RequireSameList(UEnumeration* guest, UEnumeration* host) {
    Require(guest && host);
    std::int32_t status = 0, expected = 0;
    Require(uenum_count_nid_postfix(guest, &status) == uenum_count(host, Host(&expected)) && status == expected);
    for (int pass = 0; pass < 2; ++pass) {
        for (;;) {
            std::int32_t guestLength = LengthSentinel, hostLength = LengthSentinel;
            const auto* guestText = uenum_next_nid_postfix(guest, &guestLength, &status);
            const auto* hostText = uenum_next(host, &hostLength, Host(&expected));
            Require((guestText == nullptr) == (hostText == nullptr) && status == expected);
            if (!guestText) break;
            Require(std::string_view(guestText) == hostText && guestLength == hostLength);
        }
        uenum_reset_nid_postfix(guest, &status);
        uenum_reset(host, Host(&expected));
    }
    std::int32_t length = 0;
    const auto* first = uenum_unext_nid_postfix(guest, &length, &status);
    Require(status == 0 && (!first || (length == 3 && first[3] == 0)));
    uenum_close_nid_postfix(guest);
    uenum_close(host);
}

void CheckEnumerations() {
    for (const std::uint32_t type : {0x7fffffffu, 1u, 2u, 4u, 8u, 9u, 0u, 16u}) {
        std::int32_t status = IllegalArgument, expected = 0;
        auto* guest = ucurr_openISOCurrencies_nid_postfix(type, &status);
        Require(status == IllegalArgument);
        RequireSameList(guest, ucurr_openISOCurrencies(type, Host(&expected)));
        RequireSameList(ucurr_openISOCurrencies_nid_postfix(type, nullptr), ucurr_openISOCurrencies(type, Host(&expected)));
    }
    for (const char* locale : {"en_US", "de", "ja_JP", "xx_YY", "", "en_US@rg=gbzzzz"}) {
        for (const std::int8_t common : {std::int8_t{0}, std::int8_t{1}, std::int8_t{-1}}) {
            std::int32_t status = 0, expected = 0;
            auto* guest = ucurr_getKeywordValuesForLocale_nid_postfix(Unmapped<char>(), locale, common, &status);
            auto* host = ucurr_getKeywordValuesForLocale("currency", locale, common, Host(&expected));
            Require(status == expected);
            RequireSameList(guest, host);
        }
    }
    Require(liveBlocks == 0);
    std::int32_t status = IllegalArgument;
    Require(!ucurr_getKeywordValuesForLocale_nid_postfix("currency", Unmapped<char>(), 1, &status) && status == IllegalArgument);
    status = 0;
    refuseAllocations = true;
    Require(!ucurr_openISOCurrencies_nid_postfix(UCURR_COMMON, &status) && status == MemoryError);
    RequireFault("ucurr_openISOCurrencies", [&] { ucurr_openISOCurrencies_nid_postfix(UCURR_COMMON, nullptr); });
    status = 0;
    Require(!ucurr_getKeywordValuesForLocale_nid_postfix("currency", "en_US", 1, &status) && status == MemoryError);
    refuseAllocations = false;
    status = 0;
    RequireFault("ucurr_getKeywordValuesForLocale", [&] { ucurr_getKeywordValuesForLocale_nid_postfix("currency", "en", 1, nullptr); });
    RequireFault("ucurr_getKeywordValuesForLocale", [&] { ucurr_getKeywordValuesForLocale_nid_postfix("currency", Unmapped<char>(), 1, &status); });
    status = DefaultWarning;
    auto* values = ucurr_getKeywordValuesForLocale_nid_postfix("currency", "en_US", 1, &status);
    Require(values && status == 0);
    uenum_close_nid_postfix(values);
    const ReadOnlyStatus readOnly(DefaultWarning);
    RequireFault("ucurr_getKeywordValuesForLocale", [&] { ucurr_getKeywordValuesForLocale_nid_postfix("currency", "en_US", 1, readOnly.status); });
    Require(liveBlocks == 0);
}

void CheckRegistration() {
    std::int32_t status = 0;
    const char16_t code[] = u"XTS";
    const void* first = ucurr_register_nid_postfix(code, "ja_JP", &status);
    Require(first && status == 0 && GuestCurrency("ja_JP") == u"XTS" && GuestCurrency("en_JP") == u"XTS");
    const void* second = ucurr_register_nid_postfix(u"XXXY", "ja_JP", &status);
    Require(second && second != first && GuestCurrency("ja_JP") == u"XXX" && GuestCurrency("ja_JP@currency=usd") == u"USD");
    Require(ucurr_unregister_nid_postfix(second, &status) == 1 && GuestCurrency("ja_JP") == u"XTS");
    Require(ucurr_unregister_nid_postfix(second, &status) == 0 && ucurr_unregister_nid_postfix(Unmapped<void>(), &status) == 0);
    Require(ucurr_unregister_nid_postfix(first, nullptr) == 0);
    status = IllegalArgument;
    Require(ucurr_unregister_nid_postfix(first, &status) == 0 && !ucurr_register_nid_postfix(code, "ja_JP", &status) && status == IllegalArgument);
    status = 0;
    Require(ucurr_unregister_nid_postfix(first, &status) == 1 && GuestCurrency("ja_JP") == u"JPY" && status == 0);
    Require(!ucurr_register_nid_postfix(nullptr, "ja_JP", &status) && !ucurr_register_nid_postfix(code, "ja_JP", nullptr) && status == 0);
    RequireFault("ucurr_register", [&] { ucurr_register_nid_postfix(Unmapped<char16_t>(), "ja_JP", &status); });
    RequireFault("ucurr_register", [&] { ucurr_register_nid_postfix(code, Unmapped<char>(), &status); });
    RequireFault("ucurr_unregister", [&] { ucurr_unregister_nid_postfix(first, Unmapped<std::int32_t>()); });
}

void CheckConcurrentRegistration() {
    std::atomic<bool> finished = false;
    std::thread registrar([&] {
        for (int round = 0; round < 2000; ++round) {
            std::int32_t status = 0;
            const void* key = ucurr_register_nid_postfix(u"XTS", "ja_JP", &status);
            Require(key && ucurr_unregister_nid_postfix(key, &status) == 1 && status == 0);
        }
        finished = true;
    });
    while (!finished) {
        const auto code = GuestCurrency("ja_JP");
        Require(code == u"JPY" || code == u"XTS");
    }
    registrar.join();
    Require(GuestCurrency("ja_JP") == u"JPY");
}

void CheckDefaultLocale() {
    std::int32_t status = 0;
    uloc_setDefault_nid_postfix("fr_FR@rg=gbzzzz", &status);
    Require(status == 0 && GuestCurrency(nullptr) == u"EUR");
    Require(GuestName(u"USD", nullptr, LongName) == u"dollar des États-Unis" && GuestName(u"USD", "xx_YY", LongName) == u"dollar des États-Unis");
    Buffer buffer{};
    Require(ucurr_countCurrencies_nid_postfix(nullptr, January2020, &status) == 1 && status == 0);
    Require(ucurr_forLocaleAndDate_nid_postfix(nullptr, January2020, 1, buffer.data(), 4, &status) == 3 && status == 0);
    Require(std::u16string_view(buffer.data()) == u"EUR");
    auto* values = ucurr_getKeywordValuesForLocale_nid_postfix("currency", nullptr, 1, &status);
    Require(values && status == 0 && std::string_view(uenum_next_nid_postfix(values, nullptr, &status)) == "EUR");
    uenum_close_nid_postfix(values);
    const void* key = ucurr_register_nid_postfix(u"XTS", nullptr, &status);
    Require(key && GuestCurrency("fr_FR") == u"XTS" && ucurr_unregister_nid_postfix(key, &status) == 1);
    uloc_setDefault_nid_postfix("ja_JP", &status);
    Require(GuestCurrency(nullptr) == u"JPY" && GuestName(u"JPY", nullptr, Symbol) == u"￥");
}

}

int main() {
    std::int32_t status = 0;
    uloc_setDefault("en_US", Host(&status));
    uloc_setDefault_nid_postfix("en_US", &status);
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    const auto codes = AllCurrencies();
    CheckNames(codes);
    CheckNameInputs();
    CheckMetadata(codes);
    CheckLocaleCurrencies();
    CheckLocaleInputs();
    CheckUndatedCurrencies();
    CheckAvailability(codes);
    CheckEnumerations();
    CheckRegistration();
    CheckConcurrentRegistration();
    CheckDefaultLocale();
    return 0;
}
