#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfTimeTypes.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "GregorianDateTime test failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template <typename Function>
static bool FaultsAsNotImplemented(Function function, const char* name) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) == std::string(name) + " not implemented";
    }
    return false;
}

template <typename Function>
static bool ThrowsOverflow(Function function) {
    try {
        function();
    } catch (const std::overflow_error&) {
        return true;
    }
    return false;
}

static unsigned char* MapPage() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return static_cast<unsigned char*>(page);
}

static void ProtectReadOnly(void* page) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
}

static void UnmapPage(void* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
}

static void RequireDate(const WTF::GregorianDateTime& date, int year, int month, int yearDay, int monthDay, int weekDay, int hour, int minute, int second, int utcOffsetInMinute, int isDST) {
    Require(date.m_year == year);
    Require(date.m_month == month);
    Require(date.m_yearDay == yearDay);
    Require(date.m_monthDay == monthDay);
    Require(date.m_weekDay == weekDay);
    Require(date.m_hour == hour);
    Require(date.m_minute == minute);
    Require(date.m_second == second);
    Require(date.m_utcOffsetInMinute == utcOffsetInMinute);
    Require(date.m_isDST == isDST);
}

int main() {
    WTF::GregorianDateTime epoch{};
    _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(&epoch, 0.0, WTF::LocalTimeOffset{false, 0});
    RequireDate(epoch, 1970, 0, 0, 1, 4, 0, 0, 0, 0, 0);

    WTF::GregorianDateTime leapDay{};
    _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(&leapDay, 1709217347123.0, WTF::LocalTimeOffset{true, 120 * 60000});
    RequireDate(leapDay, 2024, 1, 59, 29, 4, 14, 35, 47, 120, 1);

    WTF::GregorianDateTime centuryLeap{};
    _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(&centuryLeap, 951868800000.0, WTF::LocalTimeOffset{false, -300 * 60000});
    RequireDate(centuryLeap, 2000, 2, 60, 1, 3, 0, 0, 0, -300, 0);

    WTF::GregorianDateTime beforeEpochLastMs{};
    _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(&beforeEpochLastMs, -1.0, WTF::LocalTimeOffset{false, 0});
    RequireDate(beforeEpochLastMs, 1969, 11, 364, 31, 3, 23, 59, 59, 0, 0);

    WTF::GregorianDateTime beforeEpochDayStart{};
    _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(&beforeEpochDayStart, -86400000.0, WTF::LocalTimeOffset{false, 60 * 60000});
    RequireDate(beforeEpochDayStart, 1969, 11, 364, 31, 3, 0, 0, 0, 60, 0);

    WTF::GregorianDateTime maxEcma{};
    _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(&maxEcma, 8640000000000000.0, WTF::LocalTimeOffset{false, 0});
    RequireDate(maxEcma, 275760, 8, 256, 13, 6, 0, 0, 0, 0, 0);

    WTF::GregorianDateTime minEcma{};
    _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(&minEcma, -8640000000000000.0, WTF::LocalTimeOffset{false, 0});
    RequireDate(minEcma, -271821, 3, 109, 20, 2, 0, 0, 0, 0, 0);

    WTF::GregorianDateTime maxSupported{};
    _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(&maxSupported, 12684948019200000.0, WTF::LocalTimeOffset{false, 0});
    RequireDate(maxSupported, 403940, 0, 1, 2, 2, 0, 0, 0, 0, 0);

    WTF::GregorianDateTime minSupported{};
    _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(&minSupported, -12684948019200000.0, WTF::LocalTimeOffset{false, 0});
    RequireDate(minSupported, -400000, 0, 0, 1, 6, 0, 0, 0, 0, 0);

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    for (const double nonFinite : {nan, inf, -inf}) {
        WTF::GregorianDateTime invalid{};
        _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(&invalid, nonFinite, WTF::LocalTimeOffset{true, -480 * 60000});
        RequireDate(invalid, 0, 0, 0, 0, 0, 0, 0, 0, -480, 1);
    }

    for (const double outOfRange : {1e20, -1e20, std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()}) {
        WTF::GregorianDateTime untouched{};
        untouched.m_year = 1234;
        Require(ThrowsOverflow([&] {
            _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(&untouched, outOfRange, WTF::LocalTimeOffset{false, 0});
        }));
        Require(untouched.m_year == 1234);
        Require(ThrowsOverflow([&] {
            _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(nullptr, outOfRange, WTF::LocalTimeOffset{false, 0});
        }));
    }

    auto* unwritable = reinterpret_cast<WTF::GregorianDateTime*>(std::uintptr_t{0x10});
    Require(FaultsAsNotImplemented([&] {
        _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(unwritable, 0.0, WTF::LocalTimeOffset{false, 0});
    }, "_ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE"));
    Require(FaultsAsNotImplemented([&] {
        _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(nullptr, 0.0, WTF::LocalTimeOffset{false, 0});
    }, "_ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE"));

    unsigned char* readOnlyPage = MapPage();
    std::memset(readOnlyPage, 0x5a, 4096);
    ProtectReadOnly(readOnlyPage);
    auto* readOnlyDate = reinterpret_cast<WTF::GregorianDateTime*>(readOnlyPage);
    Require(FaultsAsNotImplemented([&] {
        _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(readOnlyDate, 0.0, WTF::LocalTimeOffset{false, 0});
    }, "_ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE"));
    Require(FaultsAsNotImplemented([&] {
        _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(readOnlyDate, 0.0, WTF::LocalTimeOffset{false, 0});
    }, "_ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE"));
    for (std::size_t index = 0; index < sizeof(WTF::GregorianDateTime); ++index) {
        Require(readOnlyPage[index] == 0x5a);
    }
    UnmapPage(readOnlyPage);
    return 0;
}
