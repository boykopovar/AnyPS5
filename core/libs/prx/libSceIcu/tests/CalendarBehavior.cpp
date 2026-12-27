#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/udata.h"
#include "uresdata.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t Unsupported = 16;
constexpr std::int32_t FallbackWarning = -128;
constexpr std::int32_t DefaultWarning = -127;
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
constexpr char16_t Canary = u'#';

constexpr const char* CoreNames[] = {"en", "fr", "keyTypeData", "langInfo", "metaZones", "numberingSystems", "pool",
                                     "root", "supplementalData", "timezoneTypes", "windowsZones", "zone/en", "zone/fr",
                                     "zone/pool", "zone/root", "zone/tzdbNames", "zoneinfo64"};

std::ptrdiff_t liveAllocations = 0;
bool failAllocations = false;

void* APS5_VABI Allocate(std::size_t size) {
    if (failAllocations) return nullptr;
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

void RegisterData(const std::string& directory, bool zoneNames = true) {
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
        0,
        0,
        {}};
    for (std::size_t index = 0; index < std::size(CoreNames); ++index) {
        if (!zoneNames && std::string_view(CoreNames[index]).starts_with("zone/")) continue;
        names[index] = std::string(U_ICUDATA_NAME "/") + CoreNames[index] + ".res";
        contents[index] = LoadResource(directory + "/" + CoreNames[index] + ".res");
        package.items[package.count++] = {names[index].c_str(), contents[index].data()};
    }
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0);
}

struct WeekRule {
    const char* locale;
    std::int32_t firstDay;
    std::int32_t minimalDays;
};

constexpr WeekRule WeekRules[] = {{"en_US", 1, 1}, {"de_DE", 2, 4}, {"fr_FR", 2, 4},
                                  {"en_GB", 2, 4}, {"ar_EG", 7, 1}, {"ja_JP", 1, 1}};

void WeekRulesMatch() {
    for (const auto& rule : WeekRules) {
        std::int32_t status = 0;
        auto* calendar = ucal_open_nid_postfix(u"UTC", 3, rule.locale, DefaultType, &status);
        Require(calendar && status <= 0, rule.locale);
        Require(ucal_getAttribute_nid_postfix(calendar, 1) == rule.firstDay, rule.locale);
        Require(ucal_getAttribute_nid_postfix(calendar, 2) == rule.minimalDays, rule.locale);
        ucal_close_nid_postfix(calendar);
    }
}

void LateData(const std::string& directory) {
    std::int32_t status = 0;
    try {
        unum_close_nid_postfix(unum_open_nid_postfix(1, nullptr, 0, "fr_FR", nullptr, &status));
    } catch (const std::runtime_error&) {
    }
    RegisterData(directory);
    WeekRulesMatch();
}

void SetGuestZone(const char* zone) {
    Require(setenv_nid_postfix("TZ", zone, 1) == 0);
}

void HostZoneText(const std::string& directory) {
    RegisterData(directory);
    std::array<char16_t, 32> buffer{};
    std::int32_t status = 0;
    for (const char* zone : {"Etc/Unknown", "Nowhere/Unknown", "JST-9", "EST5EDT4,M3.2.0,M11.1.0", "/nowhere/1/zoneinfo/Europe/Paris"}) {
        SetGuestZone(zone);
        RequireThrows([&] { ucal_getDefaultTimeZone_nid_postfix(buffer.data(), 32, &status); });
        RequireThrows([&] { ucal_open_nid_postfix(nullptr, 0, "en_US", DefaultType, &status); });
        Require(status == 0);
    }
    SetGuestZone("");
    std::array<bool, 8> matches{};
    std::vector<std::thread> threads;
    for (bool& match : matches) {
        threads.emplace_back([&match] {
            std::array<char16_t, 32> text{};
            std::int32_t local = 0;
            match = ucal_getDefaultTimeZone_nid_postfix(text.data(), 32, &local) == 7 && local == 0 &&
                    std::u16string_view(text.data()) == u"Etc/UTC";
        });
    }
    for (auto& thread : threads) thread.join();
    Require(std::all_of(matches.begin(), matches.end(), [](bool match) { return match; }));
    SetGuestZone("Europe/Paris");
    Require(ucal_getDefaultTimeZone_nid_postfix(buffer.data(), 32, &status) == 7 && status == 0);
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

void DateFormatCalendar() {
    constexpr std::int32_t PatternStyle = -2;
    std::int32_t status = 0;
    auto* format = udat_open_nid_postfix(PatternStyle, PatternStyle, "en_US", u"UTC", 3, u"yyyy-MM-dd", 10, &status);
    Require(format && status <= 0);
    auto* calendar = const_cast<UCalendar*>(udat_getCalendar_nid_postfix(format));
    Require(calendar && udat_getCalendar_nid_postfix(format) == calendar);
    SetMillis(calendar, November2023);
    Require(Get(calendar, Year) == 2023 && Get(calendar, DayOfMonth) == 14);
    std::array<char16_t, 16> text{};
    status = 0;
    Require(udat_format_nid_postfix(format, 0.0, text.data(), 16, nullptr, &status) == 10 && status == 0);
    Require(std::u16string_view(text.data()) == u"1970-01-01" && Get(calendar, Year) == 2023);

    auto* clone = ucal_clone_nid_postfix(calendar, &status);
    Require(clone && clone != calendar && status == 0);
    RequireThrows([&] { ucal_close_nid_postfix(calendar); });
    Require(Get(calendar, Year) == 2023);
    udat_close_nid_postfix(format);
    RequireThrows([&] { ucal_get_nid_postfix(calendar, Year, &status); });
    RequireThrows([&] { ucal_close_nid_postfix(calendar); });
    RequireThrows([&] { udat_getCalendar_nid_postfix(format); });
    Require(status == 0 && Get(clone, Year) == 2023);
    ucal_close_nid_postfix(clone);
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
    const std::string unfit(239, 'a');
    status = 0;
    Require(ucal_open_nid_postfix(u"UTC", 3, tooLong.c_str(), GregorianType, &status) == nullptr);
    Require(status == IllegalArgument);
    status = 0;
    Require(ucal_open_nid_postfix(u"UTC", 3, unfit.c_str(), GregorianType, &status) == nullptr);
    Require(status == BufferOverflow);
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
    status = 0;
    ucal_setGregorianChange_nid_postfix(japanese, std::numeric_limits<double>::quiet_NaN(), &status);
    Require(status == Unsupported);
    ucal_close_nid_postfix(japanese);
}

template<class TAction>
void CheckText(std::u16string_view expected, TAction action) {
    const auto length = static_cast<std::int32_t>(expected.size());
    std::vector<char16_t> buffer(expected.size() + 400, Canary);
    const auto reset = [&] { std::fill(buffer.begin(), buffer.end(), Canary); };
    const auto intactFrom = [&](std::size_t index) {
        return std::all_of(buffer.begin() + static_cast<std::ptrdiff_t>(index), buffer.end(),
                           [](char16_t unit) { return unit == Canary; });
    };
    const std::u16string_view text(buffer.data(), expected.size());

    for (const std::int32_t capacity : {length + 1, length + 400}) {
        reset();
        std::int32_t status = 0;
        Require(action(buffer.data(), capacity, &status) == length && status == 0);
        Require(text == expected && buffer[expected.size()] == 0 && intactFrom(expected.size() + 1));
    }
    std::int32_t status = NotTerminated;
    Require(action(buffer.data(), length + 1, &status) == length && status == 0);
    status = FallbackWarning;
    Require(action(buffer.data(), length + 1, &status) == length && status == FallbackWarning);

    reset();
    status = 0;
    Require(action(buffer.data(), length, &status) == length && status == NotTerminated);
    Require(text == expected && intactFrom(expected.size()));

    reset();
    status = 0;
    Require(action(buffer.data(), length - 1, &status) == length && status == BufferOverflow);
    Require(intactFrom(0));

    status = 0;
    RequireThrows([&] { action(reinterpret_cast<char16_t*>(std::uintptr_t{16}), length + 1, &status); });
    Require(status == 0);
}

template<class TAction>
void CheckPreflight(std::int32_t length, TAction action) {
    std::int32_t status = 0;
    Require(action(nullptr, 0, &status) == length && status == BufferOverflow);
    status = 0;
    action(nullptr, 8, &status);
    Require(status == IllegalArgument);
    char16_t unit = Canary;
    status = 0;
    action(&unit, -1, &status);
    Require(status == IllegalArgument && unit == Canary);
}

void DisplayNames() {
    auto* paris = Open(u"Europe/Paris", "en_US");
    auto* newYork = Open(u"America/New_York", "en_US");
    const auto name = [](const UCalendar* calendar, std::int32_t type, const char* locale) {
        return [=](char16_t* result, std::int32_t capacity, std::int32_t* status) {
            return ucal_getTimeZoneDisplayName_nid_postfix(calendar, type, locale, result, capacity, status);
        };
    };
    CheckText(u"Central European Standard Time", name(paris, 0, "en_US"));
    CheckText(u"GMT+1", name(paris, 1, "en_US"));
    CheckText(u"Central European Summer Time", name(paris, 2, "en_US"));
    CheckText(u"EST", name(newYork, 1, "en_US"));
    CheckText(u"EDT", name(newYork, 3, "en_US"));
    CheckText(u"heure normale d\u2019Europe centrale", name(paris, 0, "fr_FR"));
    CheckText(u"Mitteleurop\u00e4ische Normalzeit", name(paris, 0, "de_DE"));
    CheckPreflight(3, name(newYork, 1, "en_US"));

    std::int32_t localeStatus = 0;
    for (const auto& [fallback, locale, expected] : {std::tuple{"fr_FR", "tlh", u"heure normale d\u2019Europe centrale"},
                                                     std::tuple{"en_US", "qaa", u"Central European Standard Time"}}) {
        uloc_setDefault_nid_postfix(fallback, &localeStatus);
        std::array<char16_t, 64> text{};
        std::int32_t status = 0;
        name(paris, 0, locale)(text.data(), 64, &status);
        Require(localeStatus == 0 && status <= 0 && std::u16string_view(text.data()) == expected);
    }

    std::array<char16_t, 4> buffer{Canary, Canary, Canary, Canary};
    std::int32_t status = 0;
    Require(ucal_getTimeZoneDisplayName_nid_postfix(paris, 4, "en_US", buffer.data(), 4, &status) == 0);
    Require(status == 0 && buffer[0] == 0 && buffer[1] == Canary);
    ucal_close_nid_postfix(newYork);
    ucal_close_nid_postfix(paris);
}

void CanonicalZones() {
    const auto canonical = [](std::u16string_view id, std::int32_t length, std::int8_t* systemID) {
        return [=](char16_t* result, std::int32_t capacity, std::int32_t* status) {
            return ucal_getCanonicalTimeZoneID_nid_postfix(id.data(), length, result, capacity, systemID, status);
        };
    };
    std::int8_t systemID = 42;
    std::array<char16_t, 32> buffer{};
    std::int32_t status = 0;
    Require(canonical(u"US/Pacific", -1, &systemID)(buffer.data(), 32, &status) == 19 && status == 0 && systemID == 1);
    systemID = 42;
    Require(canonical(u"US/Pacific", -1, &systemID)(buffer.data(), 4, &status) == 19 && status == BufferOverflow);
    Require(systemID == 1);
    status = FallbackWarning;
    Require(canonical(u"GMT+5", 5, &systemID)(buffer.data(), 32, &status) == 9 && status == 0 && systemID == 0);
    Require(std::u16string_view(buffer.data()) == u"GMT+05:00");
    CheckText(u"America/Los_Angeles", canonical(u"US/Pacific", -1, &systemID));
    CheckText(u"America/Los_Angeles", canonical(u"US/Pacific", -7, nullptr));
    CheckText(u"America/Los_Angeles", canonical(u"US/Pacific/More", 10, &systemID));
    CheckText(u"Asia/Calcutta", canonical(u"Asia/Kolkata", 12, &systemID));
    systemID = 42;
    buffer.fill(Canary);
    status = 0;
    Require(ucal_getCanonicalTimeZoneID_nid_postfix(u"Nowhere/Unknown", -1, buffer.data(), 32, &systemID, &status) == 0);
    Require(status == IllegalArgument && systemID == 0 && buffer[0] == Canary);
}

#ifndef _WIN32
std::filesystem::path HostZoneDirectory() {
    return std::filesystem::temp_directory_path() / ("anyps-icu-calendar-" + std::to_string(getpid()));
}
#endif

void SelectHostZone() {
#ifndef _WIN32
    const auto root = HostZoneDirectory();
    std::filesystem::create_directories(root / "zoneinfo" / "Europe");
    std::ofstream(root / "zoneinfo" / "Europe" / "Paris").put('x');
    std::filesystem::create_symlink(root / "zoneinfo" / "Europe" / "Paris", root / "localtime");
    SetGuestZone((":" + (root / "localtime").string()).c_str());
#endif
}

void DefaultZone() {
    std::array<char16_t, 128> buffer{};
    std::int32_t status = 0;
    const auto length = ucal_getDefaultTimeZone_nid_postfix(buffer.data(), 128, &status);
    Require(length > 1 && length < 128 && status == 0 && buffer[static_cast<std::size_t>(length)] == 0);
    const std::u16string zone(buffer.data(), static_cast<std::size_t>(length));
#ifndef _WIN32
    std::filesystem::remove_all(HostZoneDirectory());
    Require(zone == u"Europe/Paris");
#endif
    std::int8_t systemID = 0;
    std::array<char16_t, 128> canonical{};
    ucal_getCanonicalTimeZoneID_nid_postfix(zone.data(), length, canonical.data(), 128, &systemID, &status);
    Require(status == 0 && systemID == 1);
    CheckText(zone, ucal_getDefaultTimeZone_nid_postfix);
    CheckPreflight(length, ucal_getDefaultTimeZone_nid_postfix);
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

bool Contains(const std::vector<std::u16string>& values, std::u16string_view expected) {
    return std::find(values.begin(), values.end(), expected) != values.end();
}

void ZoneEnumerations() {
    std::int32_t status = 0;
    const auto all = Drain(ucal_openTimeZones_nid_postfix(&status));
    Require(status == 0 && all.size() > 500);
    Require(Contains(all, u"Europe/Paris") && Contains(all, u"US/Pacific"));
    Require(Drain(ucal_openTimeZoneIDEnumeration_nid_postfix(0, nullptr, nullptr, &status)) == all);

    const std::int32_t pacific = -8 * HourMillis;
    const auto american = Drain(ucal_openTimeZoneIDEnumeration_nid_postfix(2, "US", &pacific, &status));
    Require(status == 0 && Contains(american, u"America/Los_Angeles"));
    Require(!Contains(american, u"US/Pacific") && !Contains(american, u"America/New_York"));

    Require(ucal_openTimeZoneIDEnumeration_nid_postfix(99, nullptr, nullptr, &status) == nullptr);
    Require(status == IllegalArgument);
    status = 0;
    RequireThrows([&] {
        ucal_openTimeZoneIDEnumeration_nid_postfix(0, nullptr, reinterpret_cast<const std::int32_t*>(std::uintptr_t{16}), &status);
    });
    RequireThrows([&] {
        ucal_openTimeZoneIDEnumeration_nid_postfix(0, reinterpret_cast<const char*>(std::uintptr_t{16}), nullptr, &status);
    });
    Require(status == 0);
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
    Require(all.size() == 18 && all[0] == u"buddhist" && Contains(all, u"islamic-umalqura"));
    Require(!values(nullptr, 1).empty());
}

void PageBoundaries() {
    constexpr std::size_t PageBytes = 0x4000;
#ifdef _WIN32
    auto* pages = static_cast<std::byte*>(VirtualAlloc(nullptr, PageBytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    Require(pages && VirtualProtect(pages + PageBytes, PageBytes, PAGE_NOACCESS, &previous));
#else
    auto* pages = static_cast<std::byte*>(mmap(nullptr, PageBytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED && mprotect(pages + PageBytes, PageBytes, PROT_NONE) == 0);
#endif
    auto* const end = reinterpret_cast<char16_t*>(pages + PageBytes);
    auto* const id = std::copy_n(u"US/Pacific", 11, end - 11) - 11;
    std::array<char16_t, 32> buffer{};
    std::int32_t status = 0;
    Require(ucal_getCanonicalTimeZoneID_nid_postfix(id, -1, buffer.data(), 32, nullptr, &status) == 19 && status == 0);
    Require(ucal_getCanonicalTimeZoneID_nid_postfix(u"US/Pacific", -1, end - 20, 1000, nullptr, &status) == 19 && status == 0);
    Require(std::u16string_view(end - 20) == u"America/Los_Angeles");
    RequireThrows([&] { ucal_getCanonicalTimeZoneID_nid_postfix(u"US/Pacific", -1, end - 19, 1000, nullptr, &status); });
    end[-1] = u'X';
    RequireThrows([&] { ucal_getCanonicalTimeZoneID_nid_postfix(end - 11, -1, buffer.data(), 32, nullptr, &status); });
    Require(status == 0);
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, PageBytes * 2);
#endif
}

void BundledData() {
    WeekRulesMatch();
    DateFormatCalendar();
    ZoneEnumerations();
    CalendarKeywords();
    CanonicalZones();
    SetGuestZone("Europe/Paris");
    std::array<char16_t, 16> buffer{};
    std::int32_t status = 0;
    Require(ucal_getDefaultTimeZone_nid_postfix(buffer.data(), 16, &status) == 12 && status == 0);
    Require(std::u16string_view(buffer.data()) == u"Europe/Paris");
}

void ZoneNamesComeFromTheBundle(const std::string& directory) {
    RegisterData(directory, false);
    auto* calendar = Open(u"Europe/Paris", "en_US");
    CheckText(u"Central European Standard Time", [=](char16_t* result, std::int32_t capacity, std::int32_t* status) {
        return ucal_getTimeZoneDisplayName_nid_postfix(calendar, 0, "en_US", result, capacity, status);
    });
    ucal_close_nid_postfix(calendar);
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

template<class TOpen>
void RequireStatusFault(std::int32_t incoming, TOpen open) {
    constexpr std::size_t PageBytes = 0x4000;
#ifdef _WIN32
    auto* status = static_cast<std::int32_t*>(VirtualAlloc(nullptr, PageBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(status != nullptr);
    *status = incoming;
    DWORD previous = 0;
    Require(VirtualProtect(status, PageBytes, PAGE_READONLY, &previous));
#else
    void* page = mmap(nullptr, PageBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
    auto* status = static_cast<std::int32_t*>(page);
    *status = incoming;
    Require(mprotect(page, PageBytes, PROT_READ) == 0);
#endif
    const auto allocations = liveAllocations;
    bool faulted = false;
    try {
        open(status);
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted && *status == incoming && liveAllocations == allocations);
#ifdef _WIN32
    VirtualFree(status, 0, MEM_RELEASE);
#else
    munmap(page, PageBytes);
#endif
}

void ReadOnlyEnumerationStatusFaults() {
    std::int32_t status = DefaultWarning;
    auto* enumeration = ucal_getKeywordValuesForLocale_nid_postfix("calendar", "en_GB", 1, &status);
    Require(enumeration && status == 0);
    uenum_close_nid_postfix(enumeration);
    RequireStatusFault(DefaultWarning, [](std::int32_t* readOnly) {
        ucal_getKeywordValuesForLocale_nid_postfix("calendar", "en_GB", 1, readOnly);
    });
    RequireStatusFault(0, [](std::int32_t* readOnly) {
        ucal_openTimeZoneIDEnumeration_nid_postfix(99, nullptr, nullptr, readOnly);
    });
    failAllocations = true;
    RequireStatusFault(0, [](std::int32_t* readOnly) { ucal_openTimeZones_nid_postfix(readOnly); });
    RequireStatusFault(0, [](std::int32_t* readOnly) {
        ucal_openTimeZoneIDEnumeration_nid_postfix(0, nullptr, nullptr, readOnly);
    });
    RequireStatusFault(0, [](std::int32_t* readOnly) {
        ucal_getKeywordValuesForLocale_nid_postfix("calendar", "en_US", 1, readOnly);
    });
    failAllocations = false;
}

}

int main(int argc, char** argv) {
    const std::string_view mode = argc == 3 ? argv[2] : "";
    if (argc != 2 && mode != "late" && mode != "host-zone" && mode != "bundled" && mode != "no-zone-names") {
        std::fprintf(stderr, "usage: %s ICU4J_ICUDATA_DIRECTORY [late|host-zone|bundled|no-zone-names]\n", argv[0]);
        return 1;
    }
    try {
        RegisterHeap();
        if (mode == "late") {
            LateData(argv[1]);
            return 0;
        }
        if (mode == "host-zone") {
            HostZoneText(argv[1]);
            return 0;
        }
        if (mode == "bundled") {
            BundledData();
            return 0;
        }
        if (mode == "no-zone-names") {
            ZoneNamesComeFromTheBundle(argv[1]);
            return 0;
        }
        SelectHostZone();
        RegisterData(argv[1]);
        FieldsFollowTheZone();
        HandlesAreIndependent();
        DateFormatCalendar();
        LocaleSelectsWeekAndType();
        WeekRulesMatch();
        GregorianChange();
        DisplayNames();
        CanonicalZones();
        DefaultZone();
        ZoneEnumerations();
        CalendarKeywords();
        PageBoundaries();
        InaccessibleMemoryThrows();
        ReadOnlyEnumerationStatusFaults();
        Require(liveAllocations == 0);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ICU calendar behavior check threw: %s\n", error.what());
        return 1;
    }
    return 0;
}
