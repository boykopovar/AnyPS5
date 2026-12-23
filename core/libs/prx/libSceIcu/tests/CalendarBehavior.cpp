#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/udata.h"
#include "uresdata.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t Unsupported = 16;
constexpr std::int32_t FallbackWarning = -128;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t DefaultType = 0;
constexpr std::int32_t GregorianType = 1;
constexpr std::int32_t Year = 1;
constexpr std::int32_t Month = 2;
constexpr std::int32_t DayOfMonth = 5;
constexpr std::int32_t DayOfWeek = 7;
constexpr std::int32_t HourOfDay = 11;
constexpr std::int32_t Minute = 12;
constexpr std::int32_t Second = 13;
constexpr std::int32_t ZoneOffset = 15;
constexpr std::int32_t DstOffset = 16;
constexpr std::int32_t FirstUnknownField = 23;
constexpr std::int32_t HourMillis = 3600000;
constexpr double November2023 = 1700000000000.0;
constexpr double July2023 = 1689000000000.0;
constexpr double DayBeforeCutover = -12219379200000.0;

constexpr const char* CoreNames[] = {"en", "fr", "keyTypeData", "langInfo", "metaZones", "numberingSystems", "pool",
                                     "root", "supplementalData", "timezoneTypes", "windowsZones", "zone/en", "zone/fr",
                                     "zone/pool", "zone/root", "zone/tzdbNames", "zoneinfo64"};

std::ptrdiff_t liveAllocations = 0;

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

void RegisterData(const std::string& directory) {
    struct Item {
        const char* name;
        const void* data;
    };
    struct Package {
        DataHeader header;
        std::uint32_t count;
        std::uint32_t reserved;
        Item items[std::size(CoreNames)];
    };
    static std::array<std::string, std::size(CoreNames)> names;
    static std::array<std::vector<char>, std::size(CoreNames)> contents;
    alignas(16) static Package package{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        std::size(CoreNames),
        0,
        {}};
    for (std::size_t index = 0; index < std::size(CoreNames); ++index) {
        names[index] = std::string(U_ICUDATA_NAME "/") + CoreNames[index] + ".res";
        contents[index] = LoadResource(directory + "/" + CoreNames[index] + ".res");
        package.items[index] = {names[index].c_str(), contents[index].data()};
    }
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0);
}

bool HasBundledZones() {
    UErrorCode status = U_ZERO_ERROR;
    UDataMemory* memory = udata_open(nullptr, "res", "zoneinfo64", &status);
    if (U_FAILURE(status)) return false;
    udata_close(memory);
    return true;
}

void MissingDataThrows() {
    if (HasBundledZones()) return;
    for (const std::int32_t incoming : {0, FallbackWarning, NotTerminated}) {
        std::int32_t status = incoming;
        RequireThrows([&] { ucal_open_nid_postfix(nullptr, -1, nullptr, DefaultType, &status); });
        RequireThrows([&] { ucal_open_nid_postfix(u"UTC", 3, "en_US", GregorianType, &status); });
        RequireThrows([&] { ucal_getKeywordValuesForLocale_nid_postfix("calendar", "en_US", 0, &status); });
        Require(status == incoming);
    }
}

UCalendar* Open(const char16_t* zone, const char* locale, std::int32_t type = DefaultType) {
    std::int32_t status = 0;
    auto* calendar = ucal_open_nid_postfix(zone, -1, locale, type, &status);
    Require(calendar && status <= 0);
    return calendar;
}

std::int32_t Get(const UCalendar* calendar, std::int32_t field) {
    std::int32_t status = 0;
    const auto value = ucal_get_nid_postfix(calendar, field, &status);
    Require(status == 0);
    return value;
}

void SetMillis(UCalendar* calendar, double millis) {
    std::int32_t status = 0;
    ucal_setMillis_nid_postfix(calendar, millis, &status);
    Require(status == 0);
}

void FieldsFollowTheZone() {
    auto* paris = Open(u"Europe/Paris", "en_US");
    SetMillis(paris, November2023);
    Require(Get(paris, Year) == 2023 && Get(paris, Month) == 10 && Get(paris, DayOfMonth) == 14);
    Require(Get(paris, DayOfWeek) == 3 && Get(paris, HourOfDay) == 23);
    Require(Get(paris, Minute) == 13 && Get(paris, Second) == 20);
    Require(Get(paris, ZoneOffset) == HourMillis && Get(paris, DstOffset) == 0);
    SetMillis(paris, July2023);
    Require(Get(paris, HourOfDay) == 16 && Get(paris, Minute) == 40 && Get(paris, DstOffset) == HourMillis);

    std::int32_t status = FallbackWarning;
    Require(ucal_get_nid_postfix(paris, Year, &status) == 2023 && status == FallbackWarning);
    for (const std::int32_t field : {-1, FirstUnknownField, 24, std::numeric_limits<std::int32_t>::max()}) {
        status = 0;
        RequireThrows([&] { ucal_get_nid_postfix(paris, field, &status); });
        Require(status == 0);
    }
    status = 0;
    RequireThrows([&] { ucal_setMillis_nid_postfix(paris, std::numeric_limits<double>::quiet_NaN(), &status); });
    Require(Get(paris, Year) == 2023);
    for (const double millis : {1e300, -1e300, std::numeric_limits<double>::infinity()}) {
        status = 0;
        ucal_setMillis_nid_postfix(paris, millis, &status);
        Require(status == 0);
    }
    ucal_close_nid_postfix(paris);

    status = 0;
    const char16_t bounded[] = u"Asia/TokyoXYZ";
    auto* tokyo = ucal_open_nid_postfix(bounded, 10, "en_US", DefaultType, &status);
    Require(tokyo && status <= 0);
    SetMillis(tokyo, November2023);
    Require(Get(tokyo, ZoneOffset) == 9 * HourMillis && Get(tokyo, DayOfMonth) == 15);
    ucal_close_nid_postfix(tokyo);

    auto* unknown = Open(u"Nowhere/Unknown", "en_US");
    Require(Get(unknown, ZoneOffset) == 0);
    ucal_close_nid_postfix(unknown);

    auto* defaults = Open(nullptr, nullptr);
    ucal_close_nid_postfix(defaults);
}

void HandlesAreIndependent() {
    auto* original = Open(u"UTC", "en_US");
    SetMillis(original, November2023);
    std::int32_t status = 0;
    auto* clone = ucal_clone_nid_postfix(original, &status);
    Require(clone && clone != original && status == 0);
    SetMillis(original, 0.0);
    Require(Get(original, Year) == 1970 && Get(clone, Year) == 2023);
    ucal_close_nid_postfix(original);
    Require(Get(clone, DayOfMonth) == 14);
    ucal_close_nid_postfix(clone);
    RequireThrows([&] { ucal_close_nid_postfix(clone); });
    RequireThrows([&] { ucal_get_nid_postfix(clone, Year, &status); });
    RequireThrows([&] { ucal_clone_nid_postfix(clone, &status); });
    RequireThrows([&] { ucal_clone_nid_postfix(nullptr, &status); });
    Require(status == 0);
}

void LocaleSelectsWeekAndType() {
    auto* american = Open(u"UTC", "en_US");
    auto* french = Open(u"UTC", "fr_FR");
    auto* egyptian = Open(u"UTC", "ar_EG");
    Require(ucal_getAttribute_nid_postfix(american, 0) == 1);
    Require(ucal_getAttribute_nid_postfix(american, 1) == 1 && ucal_getAttribute_nid_postfix(american, 2) == 1);
    Require(ucal_getAttribute_nid_postfix(french, 1) == 2 && ucal_getAttribute_nid_postfix(french, 2) == 4);
    Require(ucal_getAttribute_nid_postfix(american, 3) == 0 && ucal_getAttribute_nid_postfix(american, 4) == 0);
    Require(ucal_getAttribute_nid_postfix(american, 5) == -1);

    std::int32_t status = 0;
    for (const auto& [day, us, eg] : {std::array{1, 1, 0}, std::array{2, 0, 0}, std::array{6, 0, 1}, std::array{7, 1, 1}}) {
        Require(ucal_getDayOfWeekType_nid_postfix(american, day, &status) == us && status == 0);
        Require(ucal_getDayOfWeekType_nid_postfix(egyptian, day, &status) == eg && status == 0);
    }
    for (const std::int32_t day : {-1, 0, 8}) {
        status = 0;
        Require(ucal_getDayOfWeekType_nid_postfix(american, day, &status) == 0 && status == IllegalArgument);
    }
    ucal_close_nid_postfix(egyptian);
    ucal_close_nid_postfix(french);
    ucal_close_nid_postfix(american);

    auto* thai = Open(u"UTC", "th_TH");
    auto* thaiGregorian = Open(u"UTC", "th_TH", GregorianType);
    SetMillis(thai, November2023);
    SetMillis(thaiGregorian, November2023);
    Require(Get(thai, Year) == 2566 && Get(thaiGregorian, Year) == 2023);
    ucal_close_nid_postfix(thaiGregorian);
    ucal_close_nid_postfix(thai);

    const std::string tooLong(258, 'a');
    const std::string unfit(240, 'a');
    status = 0;
    Require(ucal_open_nid_postfix(u"UTC", 3, tooLong.c_str(), GregorianType, &status) == nullptr);
    Require(status == IllegalArgument);
    status = 0;
    RequireThrows([&] { ucal_open_nid_postfix(u"UTC", 3, unfit.c_str(), GregorianType, &status); });
    Require(status == 0);
}

void GregorianChange() {
    auto* calendar = Open(u"UTC", "en_US", GregorianType);
    SetMillis(calendar, DayBeforeCutover);
    Require(Get(calendar, DayOfMonth) == 4);
    std::int32_t status = 0;
    ucal_setGregorianChange_nid_postfix(calendar, -8.64e15, &status);
    Require(status == 0);
    SetMillis(calendar, DayBeforeCutover);
    Require(Get(calendar, DayOfMonth) == 14);
    RequireThrows([&] { ucal_setGregorianChange_nid_postfix(calendar, std::numeric_limits<double>::quiet_NaN(), &status); });
    Require(status == 0);
    ucal_close_nid_postfix(calendar);

    auto* iso = Open(u"UTC", "en_US@calendar=iso8601");
    ucal_setGregorianChange_nid_postfix(iso, 0.0, &status);
    Require(status == 0);
    ucal_close_nid_postfix(iso);

    auto* japanese = Open(u"UTC", "ja_JP@calendar=japanese");
    SetMillis(japanese, November2023);
    Require(Get(japanese, Year) == 5);
    ucal_setGregorianChange_nid_postfix(japanese, 0.0, &status);
    Require(status == Unsupported);
    ucal_close_nid_postfix(japanese);
}

std::vector<std::u16string> Drain(UEnumeration* enumeration) {
    std::int32_t status = 0;
    const auto count = uenum_count_nid_postfix(enumeration, &status);
    std::vector<std::u16string> values;
    std::int32_t length = 0;
    while (const char16_t* value = uenum_unext_nid_postfix(enumeration, &length, &status)) {
        values.emplace_back(value, static_cast<std::size_t>(length));
    }
    Require(status == 0 && static_cast<std::size_t>(count) == values.size());
    uenum_close_nid_postfix(enumeration);
    return values;
}

void CalendarKeywords() {
    const auto values = [](const char* locale, std::int8_t commonlyUsed) {
        std::int32_t status = 0;
        auto* enumeration = ucal_getKeywordValuesForLocale_nid_postfix("calendar", locale, commonlyUsed, &status);
        Require(enumeration && status == 0);
        return Drain(enumeration);
    };
    Require(values("en_US", 1) == std::vector<std::u16string>{u"gregorian"});
    Require(values("th", 1) == std::vector<std::u16string>{u"buddhist", u"gregorian"});
    const auto all = values("th_TH", 0);
    Require(all.size() == 18 && all[0] == u"buddhist" && std::find(all.begin(), all.end(), u"islamic-umalqura") != all.end());
    Require(!values(nullptr, 1).empty());
}

void InaccessibleMemoryThrows() {
    auto* calendar = Open(u"UTC", "en_US");
    auto* badStatus = reinterpret_cast<std::int32_t*>(std::uintptr_t{16});
    std::int32_t status = 0;
    RequireThrows([&] { ucal_get_nid_postfix(calendar, Year, badStatus); });
    RequireThrows([&] { ucal_setMillis_nid_postfix(calendar, 0.0, badStatus); });
    RequireThrows([&] { ucal_open_nid_postfix(u"UTC", 3, "en_US", DefaultType, badStatus); });
    RequireThrows([&] { ucal_open_nid_postfix(reinterpret_cast<const char16_t*>(std::uintptr_t{16}), 3, "en_US", DefaultType, &status); });
    RequireThrows([&] { ucal_open_nid_postfix(u"UTC", 3, reinterpret_cast<const char*>(std::uintptr_t{16}), DefaultType, &status); });
    Require(status == 0);
    ucal_close_nid_postfix(calendar);
}

}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s ICU4J_ICUDATA_DIRECTORY\n", argv[0]);
        return 1;
    }
    try {
        RegisterHeap();
        MissingDataThrows();
        RegisterData(argv[1]);
        FieldsFollowTheZone();
        HandlesAreIndependent();
        LocaleSelectsWeekAndType();
        GregorianChange();
        CalendarKeywords();
        InaccessibleMemoryThrows();
        Require(liveAllocations == 0);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ICU calendar behavior check threw: %s\n", error.what());
        return 1;
    }
    return 0;
}
