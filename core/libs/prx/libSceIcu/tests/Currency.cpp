#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/ucurr.h"
#include "unicode/udata.h"
#include "unicode/uenum.h"
#include "unicode/uloc.h"
#include "uresdata.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using IcuRecoveredTest::Require;

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MissingResource = 2;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t Unsupported = 16;
constexpr std::int32_t FallbackWarning = -128;
constexpr std::int32_t DefaultWarning = -127;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t Standard = 0;
constexpr std::int32_t Cash = 1;
constexpr double Year1950 = -630720000000.0;
constexpr double Year1992 = 693792000000.0;
constexpr double Year2000 = 977616000000.0;
constexpr double Year2023 = 1700000000000.0;
constexpr char16_t Canary = u'#';

static_assert(std::is_same_v<decltype(&ucurr_register_nid_postfix),
                             const void* (APS5_VABI*)(const char16_t*, const char*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ucurr_isAvailable_nid_postfix),
                             std::int8_t (APS5_VABI*)(const char16_t*, double, double, std::int32_t*)>);

std::atomic<std::ptrdiff_t> liveAllocations = 0;

void* APS5_VABI Allocate(std::size_t size) {
    ++liveAllocations;
    return std::malloc(size);
}

void APS5_VABI Free(void* pointer) {
    if (pointer) --liveAllocations;
    std::free(pointer);
}

void* APS5_VABI Unused() {
    std::abort();
}

void RegisterHeap() {
    static std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free),
                                     reinterpret_cast<void*>(Unused),   reinterpret_cast<void*>(Unused),
                                     reinterpret_cast<void*>(Unused),   reinterpret_cast<void*>(Unused),
                                     reinterpret_cast<void*>(Unused)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

template<class TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const GuestFaultError&) {
        Require(errno == 61, location);
        return;
    }
    Require(false, location);
}

class GuardedPage {
public:
    static constexpr std::size_t PageBytes = 0x4000;
    GuardedPage() {
#ifdef _WIN32
        pages = static_cast<std::byte*>(VirtualAlloc(nullptr, PageBytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        DWORD previous = 0;
        Require(pages && VirtualProtect(pages + PageBytes, PageBytes, PAGE_NOACCESS, &previous));
#else
        void* mapped = mmap(nullptr, PageBytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        pages = static_cast<std::byte*>(mapped);
        Require(mprotect(pages + PageBytes, PageBytes, PROT_NONE) == 0);
#endif
    }
    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;
    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(pages, 0, MEM_RELEASE);
#else
        munmap(pages, PageBytes * 2);
#endif
    }
    template<class T>
    T* End() const { return reinterpret_cast<T*>(pages + PageBytes); }

private:
    std::byte* pages = nullptr;
};

std::u16string ForLocale(const char* locale, std::int32_t expectedStatus = 0,
                         std::source_location location = std::source_location::current()) {
    std::array<char16_t, 8> buffer;
    buffer.fill(Canary);
    std::int32_t status = 0;
    const auto length = ucurr_forLocale_nid_postfix(locale, buffer.data(), 8, &status);
    Require(status == expectedStatus, location);
    if (status > 0) {
        Require(length == 0 && buffer[0] == Canary, location);
        return {};
    }
    Require(length == 3 && buffer[3] == 0 && buffer[4] == Canary, location);
    return {buffer.data(), 3};
}

void LocaleCurrencies() {
    Require(ForLocale("en_US") == u"USD");
    Require(ForLocale("de_CH") == u"CHF");
    Require(ForLocale("ja-JP") == u"JPY");
    Require(ForLocale("en_US@currency=eur") == u"EUR");
    Require(ForLocale("en_US@currency=euro") == u"USD");
    Require(ForLocale("en-US-u-cu-gbp") == u"GBP");
    Require(ForLocale("en_US@rg=gbzzzz") == u"GBP");
    Require(ForLocale("en", MissingResource).empty());
    Require(ForLocale("", MissingResource).empty());
    Require(ForLocale("en_QQ", MissingResource).empty());
}

void LocaleBuffers() {
    std::array<char16_t, 8> buffer;
    const auto run = [&](const char* locale, char16_t* target, std::int32_t capacity, std::int32_t incoming,
                         std::int32_t expectedLength, std::int32_t expectedStatus) {
        buffer.fill(Canary);
        std::int32_t status = incoming;
        Require(ucurr_forLocale_nid_postfix(locale, target, capacity, &status) == expectedLength);
        Require(status == expectedStatus);
    };
    for (const char* locale : {"en_US", "fr_FR@currency=usd"}) {
        run(locale, nullptr, 0, 0, 3, BufferOverflow);
        run(locale, buffer.data(), 2, 0, 3, BufferOverflow);
        Require(buffer[0] == Canary);
        run(locale, buffer.data(), 3, 0, 3, NotTerminated);
        Require(buffer[0] == Canary);
        run(locale, buffer.data(), 4, NotTerminated, 3, 0);
        Require(std::u16string_view(buffer.data()) == u"USD" && buffer[4] == Canary);
        run(locale, buffer.data(), std::numeric_limits<std::int32_t>::max(), 0, 3, 0);
        Require(std::u16string_view(buffer.data()) == u"USD" && buffer[4] == Canary);
        run(locale, buffer.data(), 8, IllegalArgument, 0, IllegalArgument);
        Require(buffer[0] == Canary);
    }
    run("en_US", nullptr, 4, 0, 0, IllegalArgument);
    run("en_US", buffer.data(), -1, 0, 0, IllegalArgument);
    run(reinterpret_cast<const char*>(std::uintptr_t{1}), buffer.data(), -1, 0, 0, IllegalArgument);
    run("en_US@=x", buffer.data(), 8, 0, 0, IllegalArgument);
}

void DefaultLocaleIsTheGuests() {
    std::int32_t status = 0;
    const std::string previous = uloc_getDefault();
    uloc_setDefault_nid_postfix("ja_JP@currency=EUR", &status);
    Require(status == 0 && ForLocale(nullptr) == u"JPY");
    Require(ucurr_countCurrencies_nid_postfix(nullptr, Year2023, &status) == 1 && status == 0);
    std::array<char16_t, 4> buffer{};
    Require(ucurr_forLocaleAndDate_nid_postfix(nullptr, Year2023, 1, buffer.data(), 4, &status) == 3 && status == 0);
    Require(std::u16string_view(buffer.data()) == u"JPY");
    auto* values = ucurr_getKeywordValuesForLocale_nid_postfix("currency", nullptr, 1, &status);
    Require(values && uenum_count_nid_postfix(values, &status) == 1);
    Require(std::string_view(uenum_next_nid_postfix(values, nullptr, &status)) == "JPY" && status == 0);
    uenum_close_nid_postfix(values);
    const auto key = ucurr_register_nid_postfix(u"XTS", nullptr, &status);
    Require(key && status == 0 && ForLocale("en_JP") == u"XTS");
    Require(ucurr_unregister_nid_postfix(key, &status) == 1 && ForLocale("en_JP") == u"JPY");
    uloc_setDefault_nid_postfix("fr_FR", &status);
    Require(status == 0 && ForLocale(nullptr) == u"EUR");
    uloc_setDefault_nid_postfix(previous.c_str(), &status);
    Require(status == 0);
}

std::int32_t Count(const char* locale, double date) {
    std::int32_t status = 0;
    const auto count = ucurr_countCurrencies_nid_postfix(locale, date, &status);
    Require(status == 0);
    return count;
}

void DatedCurrencies() {
    Require(Count("eo_AM", Year1950) == 0 && Count("eo_AM", 0.0) == 1);
    Require(Count("eo_AM", Year1992) == 1 && Count("eo_AM", Year2000) == 1);
    Require(Count("eo_AD", Year2000) == 4 && Count("eo_AD", Year2023) == 1);

    std::array<char16_t, 8> buffer;
    const auto run = [&](const char* locale, double date, std::int32_t index, char16_t* target, std::int32_t capacity,
                         std::int32_t expectedLength, std::int32_t expectedStatus) {
        buffer.fill(Canary);
        std::int32_t status = 0;
        Require(ucurr_forLocaleAndDate_nid_postfix(locale, date, index, target, capacity, &status) == expectedLength);
        Require(status == expectedStatus);
        return std::u16string_view(buffer.data(), 3);
    };
    Require(run("eo_AM", 0.0, 1, buffer.data(), 4, 3, 0) == u"SUR" && buffer[3] == 0 && buffer[4] == Canary);
    Require(run("eo_AM", Year1992, 1, buffer.data(), 8, 3, 0) == u"RUR");
    Require(run("eo_AM", Year2000, 1, buffer.data(), 8, 3, 0) == u"AMD");
    Require(run("eo_AD", Year2000, 1, buffer.data(), 8, 3, 0) == u"EUR");
    Require(run("eo_AD", Year2000, 2, buffer.data(), 8, 3, 0) == u"ESP");
    Require(run("eo_AD", Year2000, 3, buffer.data(), 8, 3, 0) == u"FRF");
    Require(run("eo_AD", Year2000, 4, buffer.data(), 8, 3, 0) == u"ADP");
    Require(run("eo_AD@currency=JPY", Year2000, 1, buffer.data(), 8, 3, 0) == u"EUR");
    for (const std::int32_t index : {-1, 0, 5, std::numeric_limits<std::int32_t>::max()}) {
        Require(run("eo_AD", Year2000, index, buffer.data(), 8, 0, 0) == u"###");
    }
    Require(run("eo_AD", Year2023, 2, buffer.data(), 8, 0, 0) == u"###");
    Require(run("eo_AD", Year2000, 1, buffer.data(), 3, 0, 0) == u"###");
    Require(run("eo_AD", Year2000, 1, buffer.data(), -1, 0, 0) == u"###");
    run("eo_AD", Year2000, 1, nullptr, 0, 0, 0);
    run("eo_AD", Year2000, 1, nullptr, 4, 0, IllegalArgument);
    run("eo_AD", Year2000, 1, nullptr, -1, 0, IllegalArgument);
    run("eo", Year2000, 1, buffer.data(), 8, 0, MissingResource);

    std::int32_t status = 0;
    Require(ucurr_countCurrencies_nid_postfix("eo", Year2000, &status) == 0 && status == MissingResource);
    status = Unsupported;
    Require(ucurr_countCurrencies_nid_postfix("eo_AD", Year2000, &status) == 0 && status == Unsupported);
    Require(ucurr_forLocaleAndDate_nid_postfix("eo_AD", Year2000, 1, buffer.data(), 8, &status) == 0 && status == Unsupported);
    Require(ucurr_countCurrencies_nid_postfix("eo_AD", Year2000, nullptr) == 0);
    Require(ucurr_forLocaleAndDate_nid_postfix("eo_AD", Year2000, 1, buffer.data(), 8, nullptr) == 0);
}

void MissingDatesFault() {
    std::array<char16_t, 4> buffer{};
    std::int32_t status = 0;
    for (const char* locale : {"en_US", "de_CH", "es_MX", "zh_CN", "es_VE"}) {
        RequireFault([&] { ucurr_countCurrencies_nid_postfix(locale, Year2023, &status); });
        Require(ucurr_forLocaleAndDate_nid_postfix(locale, Year2023, 1, buffer.data(), 4, &status) == 3 && status == 0);
        RequireFault([&] { ucurr_forLocaleAndDate_nid_postfix(locale, Year2023, 2, buffer.data(), 4, &status); });
        Require(ucurr_forLocaleAndDate_nid_postfix(locale, Year2023, 9, buffer.data(), 4, &status) == 0 && status == 0);
    }
    Require(status == 0);
}

void Metadata() {
    struct Expected {
        const char16_t* code;
        std::int32_t digits;
        double increment;
        std::int32_t cashDigits;
        double cashIncrement;
    };
    constexpr Expected table[] = {{u"USD", 2, 0.0, 2, 0.0},  {u"JPY", 0, 0.0, 0, 0.0},  {u"KWD", 3, 0.0, 3, 0.0},
                                  {u"CLF", 4, 0.0, 4, 0.0},  {u"CHF", 2, 0.0, 2, 0.05}, {u"CAD", 2, 0.0, 2, 0.05},
                                  {u"DKK", 2, 0.0, 2, 0.5},  {u"CZK", 2, 0.0, 0, 0.0},  {u"SEK", 2, 0.0, 0, 0.0},
                                  {u"QQQ", 2, 0.0, 2, 0.0},  {u"chf", 2, 0.0, 2, 0.0},  {u"CHFX", 2, 0.0, 2, 0.05}};
    for (const auto& row : table) {
        std::int32_t status = 0;
        Require(ucurr_getDefaultFractionDigits_nid_postfix(row.code, &status) == row.digits);
        Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(row.code, Standard, &status) == row.digits);
        Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(row.code, Cash, &status) == row.cashDigits);
        Require(ucurr_getRoundingIncrement_nid_postfix(row.code, &status) == row.increment);
        Require(ucurr_getRoundingIncrementForUsage_nid_postfix(row.code, Standard, &status) == row.increment);
        Require(ucurr_getRoundingIncrementForUsage_nid_postfix(row.code, Cash, &status) == row.cashIncrement);
        Require(status == 0);
    }
    for (const char16_t* code : {static_cast<const char16_t*>(nullptr), u""}) {
        std::int32_t status = 0;
        Require(ucurr_getDefaultFractionDigits_nid_postfix(code, &status) == 2 && status == IllegalArgument);
        status = 0;
        Require(ucurr_getRoundingIncrement_nid_postfix(code, &status) == 0.0 && status == IllegalArgument);
        status = 0;
        Require(ucurr_getRoundingIncrementForUsage_nid_postfix(code, 2, &status) == 0.0 && status == IllegalArgument);
        status = 0;
        Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(code, 2, &status) == 0 && status == Unsupported);
    }
    const auto* invalid = reinterpret_cast<const char16_t*>(std::uintptr_t{2});
    std::int32_t status = 0;
    Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(invalid, -1, &status) == 0 && status == Unsupported);
    Require(ucurr_getDefaultFractionDigits_nid_postfix(invalid, &status) == 0 && status == Unsupported);
    Require(ucurr_getRoundingIncrement_nid_postfix(u"CHF", &status) == 0.0 && status == Unsupported);
    status = 0;
    Require(ucurr_getRoundingIncrementForUsage_nid_postfix(u"CHF", 2, &status) == 0.0 && status == Unsupported);
    status = FallbackWarning;
    Require(ucurr_getDefaultFractionDigits_nid_postfix(u"JPY", &status) == 0 && status == FallbackWarning);
}

void NumericCodes() {
    Require(ucurr_getNumericCode_nid_postfix(u"USD") == 840 && ucurr_getNumericCode_nid_postfix(u"jpy") == 392);
    Require(ucurr_getNumericCode_nid_postfix(u"XXX") == 999);
    for (const char16_t* code : {static_cast<const char16_t*>(nullptr), u"", u"US", u"USDX", u"QQQ"}) {
        Require(ucurr_getNumericCode_nid_postfix(code) == 0);
    }
}

void Availability() {
    constexpr double Lowest = -std::numeric_limits<double>::max();
    constexpr double Highest = std::numeric_limits<double>::max();
    const auto available = [](const char16_t* code, double from, double to, std::int32_t expectedStatus = 0) {
        std::int32_t status = 0;
        const auto result = ucurr_isAvailable_nid_postfix(code, from, to, &status);
        Require(status == expectedStatus);
        return result != 0;
    };
    Require(available(u"USD", Lowest, Highest) && available(u"USD", Year2023, Year2023));
    Require(available(u"FIM", 0.0, 0.0) && !available(u"FIM", Year2023, Year2023));
    Require(!available(u"EUR", 0.0, 0.0) && available(u"EUR", 0.0, Year2023));
    Require(!available(u"QQQ", Lowest, Highest) && !available(u"usd", Lowest, Highest) && !available(u"", Lowest, Highest));
    Require(!available(nullptr, 1.0, 0.0) && !available(u"QQQ", 1.0, 0.0));
    Require(!available(u"USD", 1.0, 0.0, IllegalArgument));
    std::int32_t status = MissingResource;
    Require(ucurr_isAvailable_nid_postfix(u"USD", Lowest, Highest, &status) == 0 && status == MissingResource);
}

std::vector<std::string> Values(UEnumeration* values) {
    std::int32_t status = 0;
    Require(values != nullptr);
    const auto count = uenum_count_nid_postfix(values, &status);
    std::vector<std::string> result;
    std::int32_t length = 0;
    while (const char* value = uenum_next_nid_postfix(values, &length, &status)) {
        Require(status == 0 && length == static_cast<std::int32_t>(std::char_traits<char>::length(value)));
        result.emplace_back(value);
    }
    Require(status == 0 && count == static_cast<std::int32_t>(result.size()));
    return result;
}

void KeywordValues() {
    std::int32_t status = 0;
    auto* common = ucurr_getKeywordValuesForLocale_nid_postfix("currency", "en_US", 1, &status);
    Require(status == 0 && Values(common) == std::vector<std::string>{"USD", "USN"});
    uenum_reset_nid_postfix(common, &status);
    std::int32_t length = 0;
    const char16_t* first = uenum_unext_nid_postfix(common, &length, &status);
    Require(status == 0 && length == 3 && std::u16string_view(first) == u"USD");
    uenum_close_nid_postfix(common);

    auto* inferred = ucurr_getKeywordValuesForLocale_nid_postfix(nullptr, "ja", 1, &status);
    Require(status == 0 && Values(inferred) == std::vector<std::string>{"JPY"});
    uenum_close_nid_postfix(inferred);

    auto* all = ucurr_getKeywordValuesForLocale_nid_postfix("ignored", "de_DE", 0, &status);
    const auto values = Values(all);
    uenum_close_nid_postfix(all);
    Require(status == 0 && values.size() > 200 && values.front() == "EUR");
    Require(std::set<std::string>(values.begin(), values.end()).size() == values.size());
    Require(std::find(values.begin(), values.end(), "USD") != values.end());

    status = IllegalArgument;
    Require(!ucurr_getKeywordValuesForLocale_nid_postfix("currency", "en_US", 1, &status) && status == IllegalArgument);
}

void Registration() {
    std::int32_t status = 0;
    const auto first = ucurr_register_nid_postfix(u"XTS", "en_GB", &status);
    const auto second = ucurr_register_nid_postfix(u"XAU?", "cy_GB", &status);
    Require(first && second && first != second && status == 0);
    Require(ForLocale("en_GB") == u"XAU" && ForLocale("en_GB@currency=USD") == u"USD");
    Require(ucurr_unregister_nid_postfix(nullptr, &status) == 0 && ucurr_unregister_nid_postfix(&status, &status) == 0);
    status = Unsupported;
    Require(ucurr_unregister_nid_postfix(second, &status) == 0 && status == Unsupported);
    Require(ucurr_unregister_nid_postfix(second, nullptr) == 0);
    status = 0;
    Require(ucurr_unregister_nid_postfix(second, &status) == 1 && ucurr_unregister_nid_postfix(second, &status) == 0);
    Require(ForLocale("en_GB") == u"XTS" && ucurr_unregister_nid_postfix(first, &status) == 1 && ForLocale("en_GB") == u"GBP");

    Require(!ucurr_register_nid_postfix(nullptr, "en_GB", &status) && status == 0);
    Require(!ucurr_register_nid_postfix(u"XTS", "en_GB", nullptr));
    const auto* invalid = reinterpret_cast<const char16_t*>(std::uintptr_t{2});
    Require(!ucurr_register_nid_postfix(invalid, "en_GB@=x", &status) && status == IllegalArgument);
    status = MissingResource;
    Require(!ucurr_register_nid_postfix(u"XTS", "en_GB", &status) && status == MissingResource);
    Require(ForLocale("en_GB") == u"GBP");

    status = 0;
    const char16_t empty[] = {0, u'A', u'B'};
    const auto blank = ucurr_register_nid_postfix(empty, "en_GB", &status);
    std::array<char16_t, 4> buffer;
    buffer.fill(Canary);
    Require(blank && ucurr_forLocale_nid_postfix("en_GB", buffer.data(), 4, &status) == 0 && status == 0);
    Require(buffer[0] == 0 && buffer[1] == Canary && ucurr_unregister_nid_postfix(blank, &status) == 1);
}

void CleanupDropsRegistrations() {
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    const auto first = ucurr_register_nid_postfix(u"XTS", "en_GB", &status);
    const auto removed = ucurr_register_nid_postfix(u"XTA", "en_GB", &status);
    const auto last = ucurr_register_nid_postfix(u"XTB", "en_NZ", &status);
    Require(first && removed && last && ucurr_unregister_nid_postfix(removed, &status) == 1 && status == 0);
    Require(ForLocale("en_GB") == u"XTS" && ForLocale("en_NZ") == u"XTB");
    u_cleanup_nid_postfix();
    Require(ForLocale("en_GB") == u"GBP" && ForLocale("en_NZ") == u"NZD");
    Require(ucurr_unregister_nid_postfix(first, &status) == 0 && ucurr_unregister_nid_postfix(last, &status) == 0);
    u_cleanup_nid_postfix();
    const auto again = ucurr_register_nid_postfix(u"XTS", "en_GB", &status);
    Require(again && ForLocale("en_GB") == u"XTS" && ucurr_unregister_nid_postfix(again, &status) == 1);
    Require(status == 0 && ForLocale("en_GB") == u"GBP");
}

const void* cleanupKey = nullptr;
bool cleanupValid = false;

std::int8_t APS5_VABI ReplaceCurrencyDuringCleanup() {
    std::int32_t status = 0;
    std::array<char16_t, 4> code{};
    const auto length = ucurr_forLocale_nid_postfix("en_GB", code.data(), 4, &status);
    cleanupValid = length == 3 && std::u16string_view(code.data(), 3) == u"XTS" &&
                   ucurr_unregister_nid_postfix(cleanupKey, &status) == 1 &&
                   ucurr_register_nid_postfix(u"XTA", "en_GB", &status) && status == 0;
    return 1;
}

void CleanupCallbacksSeeRegistrations() {
    constexpr std::int32_t I18nLibrary = 7;
    std::int32_t status = 0;
    cleanupKey = ucurr_register_nid_postfix(u"XTS", "en_GB", &status);
    Require(cleanupKey && ucurr_register_nid_postfix(u"XTB", "en_NZ", &status) && status == 0);
    ucln_registerCleanup_nid_postfix(I18nLibrary, ReplaceCurrencyDuringCleanup);
    u_cleanup_nid_postfix();
    Require(cleanupValid && ForLocale("en_GB") == u"GBP" && ForLocale("en_NZ") == u"NZD");
}

void ConcurrentRegistration() {
    std::atomic<bool> failed = false;
    std::vector<std::thread> threads;
    for (std::int32_t worker = 0; worker < 4; ++worker) {
        threads.emplace_back([&failed, worker] {
            const char16_t code[] = {u'X', u'T', static_cast<char16_t>(u'A' + worker), 0};
            for (std::int32_t round = 0; round < 2000; ++round) {
                std::int32_t status = 0;
                std::array<char16_t, 4> buffer{};
                const auto key = ucurr_register_nid_postfix(code, "en_NZ", &status);
                const auto length = ucurr_forLocale_nid_postfix("en_NZ", buffer.data(), 4, &status);
                const bool valid = key && length == 3 && status == 0 && buffer[0] == u'X' && buffer[1] == u'T';
                if (!valid || ucurr_unregister_nid_postfix(key, &status) != 1) failed = true;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(!failed && ForLocale("en_NZ") == u"NZD");
}

void MatchesIcu() {
    for (const char* const* country = uloc_getISOCountries(); *country; ++country) {
        const std::string locale = std::string("und_") + *country;
        std::array<char16_t, 4> expected{};
        std::array<char16_t, 4> actual{};
        UErrorCode hostStatus = U_ZERO_ERROR;
        std::int32_t status = 0;
        const auto length = ucurr_forLocale(locale.c_str(), expected.data(), 4, &hostStatus);
        Require(ucurr_forLocale_nid_postfix(locale.c_str(), actual.data(), 4, &status) == length);
        Require(status == hostStatus && actual == expected);
        if (U_FAILURE(hostStatus)) continue;
        for (const std::int32_t usage : {Standard, Cash}) {
            const auto hostUsage = static_cast<UCurrencyUsage>(usage);
            Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(actual.data(), usage, &status) ==
                    ucurr_getDefaultFractionDigitsForUsage(expected.data(), hostUsage, &hostStatus));
            Require(ucurr_getRoundingIncrementForUsage_nid_postfix(actual.data(), usage, &status) ==
                    ucurr_getRoundingIncrementForUsage(expected.data(), hostUsage, &hostStatus));
        }
        Require(ucurr_getNumericCode_nid_postfix(actual.data()) == ucurr_getNumericCode(expected.data()));
        Require(status == hostStatus);
    }
}

void InaccessibleMemoryFaults() {
    const GuardedPage page;
    std::int32_t status = 0;
    std::array<char16_t, 4> buffer{};
    auto* const units = page.End<char16_t>();
    auto* const chars = page.End<char>();
    std::copy_n(u"CHF", 3, units - 3);
    Require(ucurr_getRoundingIncrementForUsage_nid_postfix(units - 3, Cash, &status) == 0.05);
    Require(ucurr_getDefaultFractionDigits_nid_postfix(units - 3, &status) == 2);
    const auto key = ucurr_register_nid_postfix(units - 3, "en_GB", &status);
    Require(ForLocale("en_GB") == u"CHF" && ucurr_unregister_nid_postfix(key, &status) == 1);
    RequireFault([&] { ucurr_getDefaultFractionDigits_nid_postfix(units - 2, &status); });
    RequireFault([&] { ucurr_getRoundingIncrement_nid_postfix(units - 2, &status); });
    RequireFault([&] { ucurr_register_nid_postfix(units - 2, "en_GB", &status); });
    RequireFault([&] { ucurr_getNumericCode_nid_postfix(units - 3); });
    RequireFault([&] { ucurr_isAvailable_nid_postfix(units - 3, 0.0, 0.0, &status); });
    units[-1] = 0;
    Require(ucurr_getDefaultFractionDigits_nid_postfix(units - 1, &status) == 2 && status == IllegalArgument);
    RequireFault([&] { ucurr_getRoundingIncrement_nid_postfix(units, &status); });
    status = 0;

    std::copy_n("en_US", 6, chars - 6);
    Require(ForLocale(chars - 6) == u"USD");
    Require(ucurr_forLocale_nid_postfix("en_US", units - 4, 100, &status) == 3 && status == 0);
    Require(std::u16string_view(units - 4) == u"USD");
    RequireFault([&] { ucurr_forLocale_nid_postfix("en_US", units - 3, 100, &status); });
    RequireFault([&] { ucurr_forLocaleAndDate_nid_postfix("en_US", Year2023, 1, units - 3, 100, &status); });
    std::copy_n("en_US", 5, chars - 5);
    RequireFault([&] { ucurr_forLocale_nid_postfix(chars - 5, buffer.data(), 4, &status); });
    RequireFault([&] { ucurr_countCurrencies_nid_postfix(chars - 5, Year2023, &status); });
    RequireFault([&] { ucurr_forLocaleAndDate_nid_postfix(chars - 5, Year2023, 1, buffer.data(), 4, &status); });
    RequireFault([&] { ucurr_getKeywordValuesForLocale_nid_postfix("currency", chars - 5, 1, &status); });
    RequireFault([&] { ucurr_register_nid_postfix(u"XTS", chars - 5, &status); });
    Require(status == 0);

    auto* const unreadable = page.End<std::int32_t>();
    for (std::int32_t* target : {static_cast<std::int32_t*>(nullptr), unreadable}) {
        RequireFault([&] { ucurr_forLocale_nid_postfix("en_US", buffer.data(), 4, target); });
        RequireFault([&] { ucurr_getDefaultFractionDigits_nid_postfix(u"USD", target); });
        RequireFault([&] { ucurr_getDefaultFractionDigitsForUsage_nid_postfix(u"USD", Cash, target); });
        RequireFault([&] { ucurr_getRoundingIncrement_nid_postfix(u"USD", target); });
        RequireFault([&] { ucurr_getRoundingIncrementForUsage_nid_postfix(u"USD", Cash, target); });
        RequireFault([&] { ucurr_isAvailable_nid_postfix(u"USD", 0.0, 0.0, target); });
        RequireFault([&] { ucurr_getKeywordValuesForLocale_nid_postfix("currency", "en_US", 1, target); });
        RequireFault([&] { ucurr_getPluralName_nid_postfix(u"USD", "en", nullptr, "one", nullptr, target); });
    }
    RequireFault([&] { ucurr_countCurrencies_nid_postfix("eo_AD", Year2023, unreadable); });
    RequireFault([&] { ucurr_forLocaleAndDate_nid_postfix("eo_AD", Year2023, 1, buffer.data(), 4, unreadable); });
    RequireFault([&] { ucurr_register_nid_postfix(u"XTS", "en_GB", unreadable); });
    RequireFault([&] { ucurr_unregister_nid_postfix(nullptr, unreadable); });
}

void PluralNamesNeedData() {
    std::int32_t status = 0;
    std::int32_t length = 77;
    bool threw = false;
    try {
        ucurr_getPluralName_nid_postfix(u"USD", "en", nullptr, "one", &length, &status);
    } catch (const GuestFaultError&) {
        Require(false);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw && status == 0 && length == 77);
    Require(!ucurr_getPluralName_nid_postfix(nullptr, "en@=x", nullptr, nullptr, nullptr, &status) && status == IllegalArgument);
}

std::vector<char> LoadResource(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.is_open(), path.c_str());
    std::vector<char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto length = static_cast<std::int32_t>(raw.size());
    UErrorCode status = U_ZERO_ERROR;
    auto* swapper = udata_openSwapperForInputData(raw.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    Require(swapper && U_SUCCESS(status));
    ures_swap(swapper, raw.data(), length, raw.data(), &status);
    udata_closeSwapper(swapper);
    Require(U_SUCCESS(status));
    return raw;
}

void RegisterNames(const std::string& directory) {
    struct Item {
        const char* name;
        const void* data;
    };
    struct Package {
        DataHeader header;
        std::uint32_t count;
        std::uint32_t reserved;
        Item items[4];
    };
    static const auto english = LoadResource(directory + "/en.res");
    static const auto japanese = LoadResource(directory + "/ja.res");
    static const auto pool = LoadResource(directory + "/pool.res");
    static const auto root = LoadResource(directory + "/root.res");
    alignas(16) static const Package package{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        4,
        0,
        {{U_ICUDATA_NAME "/curr/en.res", english.data()},
         {U_ICUDATA_NAME "/curr/ja.res", japanese.data()},
         {U_ICUDATA_NAME "/curr/pool.res", pool.data()},
         {U_ICUDATA_NAME "/curr/root.res", root.data()}}};
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0);
}

void PluralNames() {
    std::int32_t status = 0;
    uloc_setDefault_nid_postfix("ja_JP", &status);
    Require(status == 0);
    const auto run = [](const char16_t* currency, const char* locale, const char* count, std::int32_t expectedStatus,
                        std::int8_t expectedChoice) {
        std::int32_t local = 0;
        std::int32_t length = 0;
        std::int8_t choice = 7;
        const auto* name = ucurr_getPluralName_nid_postfix(currency, locale, &choice, count, &length, &local);
        Require(name && local == expectedStatus && choice == expectedChoice);
        Require(length == static_cast<std::int32_t>(std::char_traits<char16_t>::length(name)));
        return name;
    };
    using Text = std::u16string_view;
    const auto* dollar = run(u"USD", "en", "one", 0, 7);
    const auto* dollars = run(u"USD", "en", "other", 0, 7);
    Require(Text(dollar) == u"US dollar" && Text(dollars) == u"US dollars");
    Require(run(u"USD", "en", "few", 0, 7) == dollars && run(u"USD", "en", "", 0, 7) == dollars);
    Require(run(u"USD", "en", nullptr, 0, 7) == dollars);
    Require(Text(run(u"USD", "en_US", "one", FallbackWarning, 7)) == u"US dollar");
    Require(Text(run(u"JPY", nullptr, "other", FallbackWarning, 7)) == u"\u5186");
    Require(Text(run(u"JPY", "sv", "other", DefaultWarning, 7)) == u"\u5186");
    Require(run(u"USD", "en", "one", 0, 7) == dollar);

    const char16_t unknown[] = u"QQQ";
    Require(run(unknown, "en", "one", DefaultWarning, 0) == unknown);
    const char16_t extended[] = u"QQQQQ";
    Require(run(extended, "en", nullptr, DefaultWarning, 0) == extended);

    const GuardedPage page;
    auto* const units = page.End<char16_t>();
    std::copy_n(u"USD", 3, units - 3);
    Require(run(units - 3, "en", "one", 0, 7) == dollar);
    Require(ucurr_getPluralName_nid_postfix(u"USD", "en", nullptr, "one", nullptr, &status) == dollar && status == 0);
    status = DefaultWarning;
    Require(ucurr_getPluralName_nid_postfix(u"USD", "en_US", nullptr, "one", nullptr, &status) == dollar);
    Require(status == DefaultWarning);
    status = Unsupported;
    std::int32_t length = 77;
    Require(!ucurr_getPluralName_nid_postfix(nullptr, "en", nullptr, "one", &length, &status));
    Require(status == Unsupported && length == 77);
    status = 0;
    Require(!ucurr_getPluralName_nid_postfix(nullptr, "en@=x", nullptr, nullptr, &length, &status) && status == IllegalArgument);
    Require(length == 77);
    status = 0;
    RequireFault([&] { ucurr_getPluralName_nid_postfix(nullptr, "en", nullptr, "one", &length, &status); });
    RequireFault([&] { ucurr_getPluralName_nid_postfix(units - 2, "en", nullptr, "one", &length, &status); });
    RequireFault([&] { ucurr_getPluralName_nid_postfix(unknown, "en", nullptr, "one", nullptr, &status); });
    std::copy_n(u"QQQ", 3, units - 3);
    RequireFault([&] { ucurr_getPluralName_nid_postfix(units - 3, "en", nullptr, "one", &length, &status); });
    Require(status == 0 && length == 77);
}

}

int main(int argc, char** argv) {
    if (argc > 2) {
        std::fprintf(stderr, "usage: %s [ICU4J_CURRENCY_DIRECTORY]\n", argv[0]);
        return 1;
    }
    try {
        RegisterHeap();
        if (argc == 2) {
            char16_t code[4]{};
            std::int32_t status = 0;
            Require(ucurr_forLocale_nid_postfix("en_US", code, 4, &status) == 3 && status == 0);
            RegisterNames(argv[1]);
            PluralNames();
            return 0;
        }
        LocaleCurrencies();
        LocaleBuffers();
        DefaultLocaleIsTheGuests();
        DatedCurrencies();
        MissingDatesFault();
        Metadata();
        NumericCodes();
        Availability();
        KeywordValues();
        Registration();
        CleanupDropsRegistrations();
        CleanupCallbacksSeeRegistrations();
        ConcurrentRegistration();
        MatchesIcu();
        InaccessibleMemoryFaults();
        PluralNamesNeedData();
        Require(liveAllocations == 0);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ICU currency check threw: %s\n", error.what());
        return 1;
    }
    return 0;
}
