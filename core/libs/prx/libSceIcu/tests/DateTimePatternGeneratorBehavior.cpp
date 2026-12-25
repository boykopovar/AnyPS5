#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/udata.h"
#include "uresdata.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr std::size_t PageBytes = 0x1000;
constexpr char16_t Sentinel = 0x5a5a;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t UsingDefault = -127;
constexpr std::int32_t YearField = 1;
constexpr std::int32_t MonthField = 3;
constexpr std::int32_t FieldCount = 16;
constexpr std::int32_t Wide = 0;
constexpr std::int32_t Abbreviated = 1;
constexpr std::int32_t Narrow = 2;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU date-time pattern generator check failed at line %u\n", location.line());
    std::abort();
}

void RequireText(std::u16string_view actual, std::u16string_view expected,
                 std::source_location location = std::source_location::current()) {
    if (actual == expected) return;
    std::fprintf(stderr, "ICU date-time pattern generator text differs at line %u:", location.line());
    for (const auto unit : actual) std::fprintf(stderr, " %04x", static_cast<unsigned>(unit));
    std::fputs("\n", stderr);
    std::abort();
}

template<typename TAction>
void RequireFault(TAction action, std::string_view reason,
                  std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, location);
        Require(errno == 61, location);
        return;
    }
    Require(false, location);
}

constexpr std::string_view Faults = "the console module faults on";
constexpr std::string_view Unknown = "udatpg_";

UDateTimePatternGenerator* Open(const char* locale) {
    std::int32_t status = 0;
    errno = 23;
    auto* generator = udatpg_open_nid_postfix(locale, &status);
    Require(errno == 23);
    if (!generator || status > 0) {
        std::fprintf(stderr, "opening %s gave status %d\n", locale ? locale : "null", status);
        std::abort();
    }
    return generator;
}

template<typename TQuery>
std::u16string Query(TQuery query) {
    std::array<char16_t, 128> buffer;
    buffer.fill(Sentinel);
    std::int32_t status = 0;
    const auto length = query(buffer.data(), 127, &status);
    Require(status <= 0 && length >= 0 && length < 127);
    Require(buffer[static_cast<std::size_t>(length)] == 0 && buffer[static_cast<std::size_t>(length) + 1] == Sentinel);
    return std::u16string(buffer.data(), static_cast<std::size_t>(length));
}

std::u16string Best(UDateTimePatternGenerator* generator, const char16_t* skeleton) {
    const auto terminated = Query([&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getBestPattern_nid_postfix(generator, skeleton, -1, out, capacity, status);
    });
    const std::u16string padded = std::u16string(skeleton) + u"QQQ";
    const auto counted = Query([&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getBestPattern_nid_postfix(generator, padded.c_str(), static_cast<std::int32_t>(padded.size()) - 3,
                                                 out, capacity, status);
    });
    Require(terminated == counted);
    return terminated;
}

std::u16string BestWith(UDateTimePatternGenerator* generator, const char16_t* skeleton, UDateTimePatternMatchOptions options) {
    return Query([&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getBestPatternWithOptions_nid_postfix(generator, skeleton, -1, options, out, capacity, status);
    });
}

std::u16string Name(const UDateTimePatternGenerator* generator, std::int32_t field, std::int32_t width) {
    return Query([&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getFieldDisplayName_nid_postfix(generator, field, width, out, capacity, status);
    });
}

std::u16string Skeleton(const char16_t* pattern, std::int32_t length = -1) {
    return Query([&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getSkeleton_nid_postfix(nullptr, pattern, length, out, capacity, status);
    });
}

template<typename TQuery>
void CheckCapacities(std::u16string_view expected, TQuery query) {
    const auto size = static_cast<std::int32_t>(expected.size());
    std::vector<char16_t> buffer(expected.size() + 3);
    const auto run = [&](std::int32_t capacity, std::int32_t incoming, std::int32_t expectedStatus) {
        std::fill(buffer.begin(), buffer.end(), Sentinel);
        std::int32_t status = incoming;
        Require(query(buffer.data(), capacity, &status) == size);
        Require(status == expectedStatus);
    };
    const auto untouchedFrom = [&](std::size_t start) {
        return std::all_of(buffer.begin() + static_cast<std::ptrdiff_t>(start), buffer.end(),
                           [](char16_t unit) { return unit == Sentinel; });
    };
    for (const std::int32_t capacity : {0, 1, size - 1}) {
        run(capacity, 0, BufferOverflow);
        Require(untouchedFrom(0));
    }
    run(size, 0, NotTerminated);
    RequireText({buffer.data(), expected.size()}, expected);
    Require(untouchedFrom(expected.size()));
    run(size + 1, NotTerminated, 0);
    RequireText({buffer.data(), expected.size()}, expected);
    Require(buffer[expected.size()] == 0 && untouchedFrom(expected.size() + 1));
}

void CheckSkeletons() {
    RequireText(Skeleton(u"dd-MMM-yy"), u"yyMMMdd");
    RequireText(Skeleton(u"EEEE, MMMM d, y 'at' h:mm a"), u"yMMMMEEEEdahmm");
    RequireText(Skeleton(u"dd-MMMXX", 6), u"MMMdd");
    RequireText(Skeleton(u"", 0), u"");
    RequireText(Skeleton(nullptr, 0), u"");
    RequireText(Skeleton(u"dd", -5), u"");
    CheckCapacities(u"yyMMMdd", [](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getSkeleton_nid_postfix(nullptr, u"dd-MMM-yy", -1, out, capacity, status);
    });

    std::int32_t status = 0;
    Require(udatpg_getSkeleton_nid_postfix(nullptr, u"dd", -1, nullptr, 0, &status) == 2 && status == BufferOverflow);
    status = 0;
    Require(udatpg_getSkeleton_nid_postfix(nullptr, u"dd", -1, nullptr, 4, &status) == 2 && status == IllegalArgument);
    std::array<char16_t, 4> buffer;
    buffer.fill(Sentinel);
    status = 0;
    Require(udatpg_getSkeleton_nid_postfix(nullptr, u"dd", -1, buffer.data(), -1, &status) == 2);
    Require(status == IllegalArgument && buffer[0] == Sentinel);

    status = 0;
    const auto* unreadable = reinterpret_cast<const char16_t*>(std::uintptr_t{2});
    RequireFault([&] { udatpg_getSkeleton_nid_postfix(nullptr, unreadable, 4, buffer.data(), 4, &status); }, Faults);
    RequireFault([&] { udatpg_getSkeleton_nid_postfix(nullptr, unreadable, -1, buffer.data(), 4, &status); }, Faults);
    RequireFault([&] { udatpg_getSkeleton_nid_postfix(nullptr, u"dd", -1, const_cast<char16_t*>(unreadable), 4, &status); },
                 Faults);
    RequireFault([&] { udatpg_getSkeleton_nid_postfix(nullptr, u"dd", -1, buffer.data(), 4, nullptr); }, Faults);
    Require(status == 0);
}

char* GuardedPage() {
#ifdef _WIN32
    auto* pages = static_cast<char*>(VirtualAlloc(nullptr, PageBytes * 2, MEM_RESERVE, PAGE_NOACCESS));
    Require(pages && VirtualAlloc(pages, PageBytes, MEM_COMMIT, PAGE_READWRITE));
    return pages;
#else
    void* pages = mmap(nullptr, PageBytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED);
    Require(mprotect(static_cast<char*>(pages) + PageBytes, PageBytes, PROT_NONE) == 0);
    return static_cast<char*>(pages);
#endif
}

void CheckPageEdges() {
    char* const end = GuardedPage() + PageBytes;
    constexpr char16_t Pattern[] = u"dd-MMM-yy";
    for (const std::size_t gap : {std::size_t{0}, std::size_t{1}}) {
        char* const start = end - sizeof(Pattern) - gap;
        std::memcpy(start, Pattern, sizeof(Pattern));
        RequireText(Skeleton(reinterpret_cast<const char16_t*>(start)), u"yyMMMdd");
    }
    auto* const out = reinterpret_cast<char16_t*>(end) - 8;
    std::int32_t status = 0;
    Require(udatpg_getSkeleton_nid_postfix(nullptr, Pattern, -1, out, 1000, &status) == 7 && status == 0);
    RequireText(out, u"yyMMMdd");
}

void CheckLongInput() {
    const std::u16string expected = std::u16string(120, u'y') + std::u16string(120, u'd') + std::u16string(120, u'S');
    const std::u16string pattern = expected + std::u16string(5000, u'-');
    std::vector<char16_t> buffer(6000, Sentinel);
    std::int32_t status = 0;
    Require(udatpg_getSkeleton_nid_postfix(nullptr, pattern.c_str(), -1, buffer.data(), 6000, &status) == 360);
    Require(status == 0 && buffer[360] == 0 && buffer[361] == Sentinel);
    RequireText(buffer.data(), expected);
    const std::u16string boundary = expected.substr(0, 256);
    std::fill(buffer.begin(), buffer.end(), Sentinel);
    Require(udatpg_getSkeleton_nid_postfix(nullptr, boundary.c_str(), -1, buffer.data(), 6000, &status) == 256);
    Require(status == 0 && buffer[256] == 0 && buffer[257] == Sentinel);
    RequireText(buffer.data(), boundary);
    CheckCapacities(expected, [&](char16_t* out, std::int32_t capacity, std::int32_t* code) {
        return udatpg_getSkeleton_nid_postfix(nullptr, pattern.c_str(), static_cast<std::int32_t>(pattern.size()), out,
                                              capacity, code);
    });
}

void CheckBundledData() {
    for (const char* locale : {"en_US", "fr_FR", "de_DE", "ja_JP", "ar_EG", "th_TH", "zh_Hant_TW", "root", "", "xx_XX",
                               "en_US@hours=h23", "en_US@calendar=buddhist", "ja_JP@calendar=japanese",
                               "ja_JP_TRADITIONAL", static_cast<const char*>(nullptr)}) {
        udatpg_close_nid_postfix(Open(locale));
    }
}

std::vector<char> LoadResource(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) std::fprintf(stderr, "cannot open %s\n", path.c_str());
    Require(file.is_open());
    std::vector<char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Require(!raw.empty());
    const auto length = static_cast<std::int32_t>(raw.size());
    UErrorCode status = U_ZERO_ERROR;
    auto* swapper = udata_openSwapperForInputData(raw.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    Require(swapper && U_SUCCESS(status));
    ures_swap(swapper, raw.data(), length, raw.data(), &status);
    udata_closeSwapper(swapper);
    Require(U_SUCCESS(status));
    return raw;
}

void RegisterData(const std::string& core, const std::string& currency) {
    struct Item {
        const char* name;
        const void* data;
    };
    constexpr std::size_t Count = 14;
    struct Package {
        DataHeader header;
        std::uint32_t count;
        std::uint32_t reserved;
        Item items[Count];
    };
    static const std::array<const char*, Count> names{
        U_ICUDATA_NAME "/ar.res",         U_ICUDATA_NAME "/curr/pool.res",       U_ICUDATA_NAME "/curr/root.res",
        U_ICUDATA_NAME "/de.res",         U_ICUDATA_NAME "/en.res",              U_ICUDATA_NAME "/en_001.res",
        U_ICUDATA_NAME "/en_GB.res",      U_ICUDATA_NAME "/ja.res",              U_ICUDATA_NAME "/ko.res",
        U_ICUDATA_NAME "/numberingSystems.res", U_ICUDATA_NAME "/pool.res",      U_ICUDATA_NAME "/root.res",
        U_ICUDATA_NAME "/supplementalData.res", U_ICUDATA_NAME "/th.res"};
    static std::array<std::vector<char>, Count> resources;
    alignas(16) static Package package{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        Count,
        0,
        {}};
    constexpr std::string_view currencyPrefix = U_ICUDATA_NAME "/curr/";
    constexpr std::string_view corePrefix = U_ICUDATA_NAME "/";
    for (std::size_t index = 0; index < Count; ++index) {
        const std::string_view name = names[index];
        resources[index] = name.starts_with(currencyPrefix)
            ? LoadResource(currency + "/" + std::string(name.substr(currencyPrefix.size())))
            : LoadResource(core + "/" + std::string(name.substr(corePrefix.size())));
        package.items[index] = {names[index], resources[index].data()};
    }
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0);
}

void CheckLocales() {
    struct Case {
        const char* locale;
        const char16_t* skeleton;
        const char16_t* pattern;
    };
    for (const Case& item : {
             Case{"en_US", u"yMMMd", u"MMM d, y"},
             Case{"en_US", u"yMd", u"M/d/y"},
             Case{"en_US", u"jm", u"h:mm\u202fa"},
             Case{"en_US", u"Hm", u"HH:mm"},
             Case{"en_US", u"yMMMMEEEEdjm", u"EEEE, MMMM d, y 'at' h:mm\u202fa"},
             Case{"en_US", u"yMdjm", u"M/d/y, h:mm\u202fa"},
             Case{"en_US@hours=h23", u"jm", u"HH:mm"},
             Case{"en_GB", u"yMMMd", u"d MMM y"},
             Case{"en_GB", u"jm", u"HH:mm"},
             Case{"de_DE", u"yMMMd", u"d. MMM y"},
             Case{"de_DE", u"jm", u"HH:mm"},
             Case{"de_DE", u"yMMMMEEEEd", u"EEEE, d. MMMM y"},
             Case{"ja_JP", u"yMMMd", u"y\u5e74M\u6708d\u65e5"},
             Case{"ja_JP", u"jm", u"H:mm"},
             Case{"ko_KR", u"yMMMd", u"y\ub144 MMM d\uc77c"},
             Case{"ko_KR", u"jm", u"a h:mm"},
             Case{"ar_EG", u"yMMMd", u"d MMM y"},
             Case{"th_TH", u"yMMMd", u"d MMM y"},
             Case{"en_US@calendar=buddhist", u"yMMMd", u"MMM d, y G"},
             Case{"root", u"yMMMd", u"y MMM d"},
         }) {
        auto* generator = Open(item.locale);
        const auto actual = Best(generator, item.skeleton);
        if (actual != item.pattern) std::fprintf(stderr, "%s\n", item.locale);
        RequireText(actual, item.pattern);
        udatpg_close_nid_postfix(generator);
    }
}

void CheckQueries() {
    auto* english = Open("en_US");
    auto* german = Open("de_DE");
    Require(english != german);

    RequireText(BestWith(english, u"hhmm", UDATPG_MATCH_NO_OPTIONS), u"h:mm\u202fa");
    RequireText(BestWith(english, u"hhmm", UDATPG_MATCH_HOUR_FIELD_LENGTH), u"hh:mm\u202fa");
    RequireText(BestWith(english, u"hhmm", UDATPG_MATCH_ALL_FIELDS_LENGTH), u"hh:mm\u202fa");
    RequireText(Best(english, u""), u"");
    RequireText(Query([&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getBestPattern_nid_postfix(english, nullptr, 0, out, capacity, status);
    }), u"");

    CheckCapacities(u"MMM d, y", [&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getBestPattern_nid_postfix(english, u"yMMMd", 5, out, capacity, status);
    });
    CheckCapacities(u"d. MMM y", [&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getBestPatternWithOptions_nid_postfix(german, u"yMMMd", -1, UDATPG_MATCH_NO_OPTIONS, out, capacity,
                                                           status);
    });
    CheckCapacities(u"Monat", [&](char16_t* out, std::int32_t capacity, std::int32_t* status) {
        return udatpg_getFieldDisplayName_nid_postfix(german, MonthField, Wide, out, capacity, status);
    });

    std::array<char16_t, 16> shared{u'y', u'M', u'M', u'M', u'd'};
    std::int32_t status = 0;
    Require(udatpg_getBestPattern_nid_postfix(english, shared.data(), -1, shared.data(), 16, &status) == 8 && status <= 0);
    RequireText(shared.data(), u"MMM d, y");

    RequireText(Name(english, YearField, Wide), u"year");
    RequireText(Name(english, YearField, Abbreviated), u"yr.");
    RequireText(Name(english, MonthField, Narrow), u"mo");
    RequireText(Name(german, YearField, Wide), u"Jahr");
    status = 0;
    Require(udatpg_getFieldDisplayName_nid_postfix(german, MonthField, Wide, nullptr, 0, &status) == 5 && status == 0);

    std::array<char16_t, 8> buffer;
    buffer.fill(Sentinel);
    for (const auto& [field, width] : {std::pair{-1, Wide}, {FieldCount, Wide}, {YearField, -1}, {YearField, Narrow + 1}}) {
        RequireFault([&] { udatpg_getFieldDisplayName_nid_postfix(english, field, width, buffer.data(), 8, &status); },
                     Unknown);
    }
    Require(status == 0 && buffer[0] == Sentinel);

    udatpg_close_nid_postfix(english);
    RequireFault([&] { udatpg_close_nid_postfix(english); }, Unknown);
    RequireFault([&] { udatpg_getBestPattern_nid_postfix(english, u"y", 1, buffer.data(), 8, &status); }, Unknown);
    RequireFault([&] { udatpg_getBestPattern_nid_postfix(nullptr, u"y", 1, buffer.data(), 8, &status); }, Faults);
    RequireFault([&] { udatpg_getFieldDisplayName_nid_postfix(nullptr, YearField, Wide, buffer.data(), 8, &status); }, Faults);
    RequireFault([&] {
        udatpg_getBestPattern_nid_postfix(german, u"y", 1, reinterpret_cast<char16_t*>(std::uintptr_t{2}), 8, &status);
    }, Faults);
    Require(status == 0 && buffer[0] == Sentinel);
    RequireText(Best(german, u"yMMMd"), u"d. MMM y");
    udatpg_close_nid_postfix(german);

    RequireFault([&] { udatpg_open_nid_postfix(reinterpret_cast<const char*>(std::uintptr_t{2}), &status); }, Faults);
    RequireFault([&] { udatpg_open_nid_postfix("en", reinterpret_cast<std::int32_t*>(std::uintptr_t{4})); }, Faults);
}

void CheckUnregisteredLocale() {
    auto* generator = Open("fr_FR");
    RequireText(Best(generator, u"yMMMd"), u"d MMM y");
    RequireText(Name(generator, YearField, Wide), u"ann\u00e9e");
    udatpg_close_nid_postfix(generator);
}

void CheckDefaultLocale() {
    std::int32_t status = 0;
    uloc_setDefault_nid_postfix("ja_JP", &status);
    Require(status <= 0);
    auto* generator = Open(nullptr);
    RequireText(Best(generator, u"yMMMd"), u"y\u5e74M\u6708d\u65e5");
    udatpg_close_nid_postfix(generator);
    generator = Open("xx_XX");
    RequireText(Best(generator, u"yMMMd"), u"y\u5e74M\u6708d\u65e5");
    udatpg_close_nid_postfix(generator);
}

void CheckStatuses() {
    std::int32_t status = 0;
    auto* generator = udatpg_open_nid_postfix("root", &status);
    Require(generator && status == 0);
    udatpg_close_nid_postfix(generator);
    generator = udatpg_open_nid_postfix("en_US", &status);
    Require(generator && status == UsingDefault);
    std::array<char16_t, 64> buffer;
    Require(udatpg_getBestPattern_nid_postfix(generator, u"yMMMd", -1, buffer.data(), 64, &status) == 8);
    Require(status == UsingDefault);
    Require(udatpg_getBestPattern_nid_postfix(generator, u"yMdjm", -1, buffer.data(), 64, &status) > 0);
    Require(status == 0);
    udatpg_close_nid_postfix(generator);
}

void CheckThreads() {
    auto* shared = Open("de_DE");
    std::vector<std::thread> threads;
    for (int index = 0; index < 4; ++index) {
        threads.emplace_back([shared] {
            for (int round = 0; round < 50; ++round) {
                RequireText(Best(shared, u"yMMMd"), u"d. MMM y");
                RequireText(Best(shared, u"jm"), u"HH:mm");
                udatpg_close_nid_postfix(Open("ko_KR"));
            }
        });
    }
    for (auto& thread : threads) thread.join();
    udatpg_close_nid_postfix(shared);
}

}

int main(int argc, char** argv) {
    CheckSkeletons();
    CheckPageEdges();
    CheckLongInput();
    if (argc == 1) {
        CheckBundledData();
        CheckLocales();
        return 0;
    }
    Require(argc == 3);
    RegisterData(argv[1], argv[2]);
    CheckLocales();
    CheckUnregisteredLocale();
    CheckQueries();
    CheckStatuses();
    CheckThreads();
    CheckDefaultLocale();
}
