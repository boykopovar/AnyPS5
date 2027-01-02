#include "prx/libcurl/src/CurlHost.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(__clang__) && !defined(_WIN32)
#define __builtin_sysv_va_list va_list
#define __builtin_sysv_va_start va_start
#define __builtin_sysv_va_end va_end
#endif

static void Require(bool condition) {
    if (!condition) std::abort();
}

static bool Equals(const char* actual, const char* expected) {
    return actual != nullptr && std::strcmp(actual, expected) == 0;
}

struct AllocationTracker {
    std::vector<size_t> reallocSizes;
    std::size_t freeCalls = 0;
    std::size_t nullFrees = 0;
    std::size_t strdupCalls = 0;
    bool failRealloc = false;
    std::map<void*, std::size_t> live;
};

static AllocationTracker tracker;

static void* APS5_VABI TrackedMalloc(size_t size) {
    void* pointer = std::malloc(size);
    if (pointer) tracker.live[pointer] = size;
    return pointer;
}

static void APS5_VABI TrackedFree(void* pointer) {
    ++tracker.freeCalls;
    if (!pointer) {
        ++tracker.nullFrees;
        return;
    }
    Require(tracker.live.erase(pointer) == 1);
    std::free(pointer);
}

static void* APS5_VABI TrackedRealloc(void* pointer, size_t size) {
    tracker.reallocSizes.push_back(size);
    if (tracker.failRealloc) return nullptr;
    if (pointer) Require(tracker.live.erase(pointer) == 1);
    void* grown = std::realloc(pointer, size);
    Require(grown != nullptr);
    tracker.live[grown] = size;
    return grown;
}

static char* APS5_VABI TrackedStrdup(const char* text) {
    ++tracker.strdupCalls;
    const std::size_t size = std::strlen(text) + 1;
    auto* copy = static_cast<char*>(TrackedMalloc(size));
    if (copy) std::memcpy(copy, text, size);
    return copy;
}

static void* APS5_VABI TrackedCalloc(size_t count, size_t size) {
    void* pointer = std::calloc(count, size);
    if (pointer) tracker.live[pointer] = count * size;
    return pointer;
}

static void ResetTracker() {
    tracker.reallocSizes.clear();
    tracker.freeCalls = 0;
    tracker.nullFrees = 0;
    tracker.strdupCalls = 0;
    tracker.failRealloc = false;
}

static int APS5_VABI BoundedList(char* buffer, size_t size, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const VaList original = list;
    const int result = curl_mvsnprintf_nid_postfix(buffer, size, format, &list);
    Require(std::memcmp(&list, &original, sizeof(list)) == 0);
    __builtin_sysv_va_end(args);
    return result;
}

static int APS5_VABI UnboundedList(char* buffer, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const int result = curl_mvsprintf_nid_postfix(buffer, format, &list);
    __builtin_sysv_va_end(args);
    return result;
}

static char* APS5_VABI AllocatedList(const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    char* result = curl_mvaprintf_nid_postfix(format, &list);
    __builtin_sysv_va_end(args);
    return result;
}

static void TestIntegers() {
    char buffer[128];
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%d|%5d|%-5d|%05d|%+d|% d", 42, 42, 42, 42, 42, 42) == 28);
    Require(Equals(buffer, "42|   42|42   |00042|+42| 42"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%ld %lu %lld %zu %lx %qd", std::int64_t{-5000000000}, std::uint64_t{5000000000}, std::int64_t{-9000000000}, std::uint64_t{6000000000}, std::uint64_t{0x123456789}, std::int64_t{7000000000}) == 66);
    Require(Equals(buffer, "-5000000000 5000000000 -9000000000 6000000000 123456789 7000000000"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%d %u %x %X %#x %#o %o", std::int64_t{0x100000005}, -1, -1, 255, 255, 8, 8) == 36);
    Require(Equals(buffer, "5 4294967295 ffffffff FF 0xff 010 10"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%.4d|%8.3d|%-+6d|%d", 7, -7, 7, std::int64_t{-2147483648}) == 32);
    Require(Equals(buffer, "0007|    -007|+7    |-2147483648"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%c|%3c|%-3c|", 'A', 'B', 'C') == 10);
    Require(Equals(buffer, "A|  B|C  |"));
}

static void TestStringsAndPointers() {
    char buffer[128];
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%s|%.3s|%8s|%-8s|%s|%.2s|%S", "hello", "hello", "hi", "hi", static_cast<const char*>(nullptr), static_cast<const char*>(nullptr), "q") == 38);
    Require(Equals(buffer, "hello|hel|      hi|hi      |(nil)||\"q\""));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%p|%p|%8p|", static_cast<void*>(nullptr), reinterpret_cast<void*>(std::uintptr_t{0x1234}), static_cast<void*>(nullptr)) == 22);
    Require(Equals(buffer, "(nil)|0x1234|(nil)   |"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "100%% %y%d", static_cast<void*>(nullptr), 5) == 6);
    Require(Equals(buffer, "100% 5"));
}

static void TestParameters() {
    char buffer[128];
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%2$s %1$s", "a", "b") == 3);
    Require(Equals(buffer, "b a"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*d|%-*d|%.*d|%*d|", 4, 7, 4, 7, 3, 7, -4, 7) == 19);
    Require(Equals(buffer, "   7|7   |007|7   |"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%2$*1$d|", 5, 9) == 6);
    Require(Equals(buffer, "    9|"));
}

static void TestFloatingPoint() {
    char buffer[128];
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%f|%.2f|%e|%g|%8.3f|%-8.1f|%+E|%05.1f", 1.5, 3.14159, 12345.678, 0.0001, 2.5, 2.5, 1.0, 2.5) == 71);
    Require(Equals(buffer, "1.500000|3.14|1.234568e+04|0.0001|   2.500|2.5     |+1.000000E+00|  2.5"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%d %f %d", 1, 0.5, 2) == 12);
    Require(Equals(buffer, "1 0.500000 2"));
}

static void TestFloatingPointDynamicWidth() {
    char buffer[512];
    const double infinity = std::numeric_limits<double>::infinity();
    const double notNumber = std::numeric_limits<double>::quiet_NaN();
    const std::string expectedWide = "1.500000" + std::string(317, ' ');
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*f|%-*f|%0*f|", -10, 1.5, -10, 1.5, -10, 1.5) == 33);
    Require(Equals(buffer, "1.500000  |1.500000  |1.500000  |"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*e|%*E|%*g|%*G|", -14, 12.5, -14, 12.5, -8, 2.5, -8, 2.5) == 48);
    Require(Equals(buffer, "1.250000e+01  |1.250000E+01  |2.5     |2.5     |"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*.*f|%*.*f|%*.*f|", -10, 2, 1.5, -10, -3, 1.5, -10, std::numeric_limits<std::int32_t>::min(), 1.5) == 33);
    Require(Equals(buffer, "1.50      |1.500000  |1.500000  |"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%3$*1$.*2$f|", -10, 2, 1.5) == 11);
    Require(Equals(buffer, "1.50      |"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*f|%0f|%*.*f|", 0, 1.5, 1.5, 0, 2, 1.5) == 23);
    Require(Equals(buffer, "1.500000|1.500000|1.50|"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*f|%+*f|%#*.*f|", -11, -1.5, -11, 1.5, -6, 0, 2.25) == 31);
    Require(Equals(buffer, "-1.500000  |+1.500000  |2.    |"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*f|%*f|%*g|", -6, infinity, -6, -infinity, -6, notNumber) == 21);
    Require(Equals(buffer, "inf   |-inf  |nan   |"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*f", std::numeric_limits<std::int32_t>::min(), 1.5) == 325);
    Require(Equals(buffer, expectedWide.c_str()));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*f", -400, 1.5) == 325);
    Require(Equals(buffer, expectedWide.c_str()));
    const std::string expectedPrecision324 = "1.25" + std::string(320, ' ');
    const std::string expectedPrecision325 = "1.25" + std::string(321, ' ');
    const std::string expectedPositivePrecision325 = std::string(321, ' ') + "1.25";
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*.*f", -324, 2, 1.25) == 324);
    Require(Equals(buffer, expectedPrecision324.c_str()));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*.*f", -325, 2, 1.25) == 325);
    Require(Equals(buffer, expectedPrecision325.c_str()));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*.*f", -400, 2, 1.25) == 325);
    Require(Equals(buffer, expectedPrecision325.c_str()));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*.*f", 400, 2, 1.25) == 325);
    Require(Equals(buffer, expectedPositivePrecision325.c_str()));
    const std::string expectedLongPrecision = "1234.5" + std::string(319, '0');
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*.*f", -325, 320, 1234.5) == 325);
    Require(Equals(buffer, expectedLongPrecision.c_str()));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%*f", 10, 1.5) == 10);
    Require(Equals(buffer, "  1.500000"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%2$*1$f", -10, 1.5) == 10);
    Require(Equals(buffer, "1.500000  "));
    Require(curl_msprintf_nid_postfix(buffer, "%*f", -10, 1.5) == 10);
    Require(Equals(buffer, "1.500000  "));
    char* allocated = curl_maprintf_nid_postfix("%*.*f", -10, 2, 1.5);
    Require(Equals(allocated, "1.50      "));
    curl_free(allocated);
    Require(BoundedList(buffer, sizeof(buffer), "%*f", -10, 1.5) == 10);
    Require(Equals(buffer, "1.500000  "));
    Require(UnboundedList(buffer, "%*f", -10, 1.5) == 10);
    Require(Equals(buffer, "1.500000  "));
    char* allocatedList = AllocatedList("%*.*f", -10, 2, 1.5);
    Require(Equals(allocatedList, "1.50      "));
    curl_free(allocatedList);
}

static void TestCounts() {
    char buffer[64];
    std::int32_t count = -1;
    std::int64_t wide = -1;
    std::int16_t narrow = -1;
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "abc%n%sxy%ln%hn", &count, "de", &wide, &narrow) == 7);
    Require(Equals(buffer, "abcdexy"));
    Require(count == 3);
    Require(wide == 7);
    Require(narrow == 7);
}

static void TestBounds() {
    char buffer[16];
    Require(curl_msnprintf_nid_postfix(buffer, 5, "%s", "abcdefgh") == 4);
    Require(Equals(buffer, "abcd"));
    Require(curl_msnprintf_nid_postfix(buffer, 4, "abc") == 3);
    Require(Equals(buffer, "abc"));
    buffer[0] = 'Z';
    Require(curl_msnprintf_nid_postfix(buffer, 0, "abc") == 0);
    Require(buffer[0] == 'Z');
    std::int32_t count = -1;
    Require(curl_msnprintf_nid_postfix(buffer, 3, "abcdef%n", &count) == 2);
    Require(Equals(buffer, "ab"));
    Require(count == -1);
    std::string tooMany;
    for (int index = 0; index < 129; ++index) tooMany += "%d";
    buffer[0] = 'Z';
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), tooMany.c_str()) == -1);
    Require(buffer[0] == 'Z');
    Require(curl_msprintf_nid_postfix(buffer, tooMany.c_str()) == -1);
    Require(buffer[0] == '\0');
    Require(curl_maprintf_nid_postfix(tooMany.c_str()) == nullptr);
}

static void TestLists() {
    char buffer[64];
    Require(BoundedList(buffer, sizeof(buffer), "%s=%ld", "key", std::int64_t{-8000000000}) == 15);
    Require(Equals(buffer, "key=-8000000000"));
    Require(BoundedList(buffer, 4, "%d", 123456) == 3);
    Require(Equals(buffer, "123"));
    Require(UnboundedList(buffer, "%03d:%s", 5, "ok") == 6);
    Require(Equals(buffer, "005:ok"));
    char* text = AllocatedList("%s-%lu", "id", std::uint64_t{10000000000});
    Require(Equals(text, "id-10000000000"));
    curl_free(text);
}

static void TestUnboundedAndAllocated() {
    char buffer[64];
    std::memset(buffer, 'x', sizeof(buffer));
    Require(curl_msprintf_nid_postfix(buffer, "%d-%s", 7, "x") == 3);
    Require(Equals(buffer, "7-x"));
    char* text = curl_maprintf_nid_postfix("%s=%ld", "k", std::int64_t{9000000000});
    Require(Equals(text, "k=9000000000"));
    curl_free(text);
    char* empty = curl_maprintf_nid_postfix("");
    Require(Equals(empty, ""));
    curl_free(empty);
    std::string large(7999998, 'a');
    char* fits = curl_maprintf_nid_postfix("%s%c", large.c_str(), 'b');
    Require(fits != nullptr && std::strlen(fits) == 7999999);
    curl_free(fits);
    Require(curl_maprintf_nid_postfix("%s%s", large.c_str(), "bc") == nullptr);
}

static void TestGuestAllocators() {
    Require(curl_global_init_mem_nid_postfix(CURL_GLOBAL_DEFAULT, TrackedMalloc, TrackedFree, TrackedRealloc, TrackedStrdup, TrackedCalloc) == CURLE_OK);
    const std::size_t baseline = tracker.live.size();
    ResetTracker();
    const std::string forty(40, 'r');
    char* text = curl_maprintf_nid_postfix("%s", forty.c_str());
    Require(Equals(text, forty.c_str()));
    Require(tracker.reallocSizes == std::vector<size_t>{32, 64});
    Require(tracker.live.count(text) == 1 && tracker.live[text] == 64);
    curl_free(text);
    Require(tracker.freeCalls == 1 && tracker.live.size() == baseline);
    ResetTracker();
    char* empty = curl_maprintf_nid_postfix("");
    Require(Equals(empty, ""));
    Require(tracker.strdupCalls == 1 && tracker.reallocSizes.empty());
    curl_free(empty);
    Require(tracker.live.size() == baseline);
    ResetTracker();
    tracker.failRealloc = true;
    Require(curl_maprintf_nid_postfix("abc") == nullptr);
    Require(tracker.reallocSizes == std::vector<size_t>{32});
    Require(tracker.freeCalls == 0 && tracker.nullFrees == 0);
    ResetTracker();
    std::string tooMany;
    for (int index = 0; index < 129; ++index) tooMany += "%d";
    Require(curl_maprintf_nid_postfix(tooMany.c_str()) == nullptr);
    Require(tracker.reallocSizes.empty() && tracker.freeCalls == 0 && tracker.nullFrees == 0);
    ResetTracker();
    const std::string large(7999998, 'a');
    Require(curl_maprintf_nid_postfix("%s%s", large.c_str(), "bc") == nullptr);
    Require(tracker.freeCalls == 1 && tracker.nullFrees == 0);
    Require(tracker.live.size() == baseline);
    curl_global_cleanup_nid_postfix();
    Require(tracker.live.empty());
}

static void TestCurlQuirks() {
    char buffer[64];
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%06.3d", 7) == 6);
    Require(Equals(buffer, "000007"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%#x|%#.0x|%.0d", 0, 0, 0) == 7);
    Require(Equals(buffer, "0x0|0x|"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%1$*2$d", 9, 5) == 9);
    Require(Equals(buffer, "        5"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%o", -1) == 22);
    Require(Equals(buffer, "1777777777777777777777"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%129$d", 5) == 1);
    Require(Equals(buffer, "d"));
}

static bool ThrowsInvalidArgument(const char* format, int first, int second, int third) {
    char buffer[64];
    try {
        curl_msnprintf_nid_postfix(buffer, sizeof(buffer), format, first, second, third);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static void TestUnreadArguments() {
    Require(ThrowsInvalidArgument("%3$d %1$d", 1, 2, 3));
    Require(ThrowsInvalidArgument("%2$d", 1, 2, 3));
    Require(ThrowsInvalidArgument("%*1$d", 7, 8, 9));
    Require(ThrowsInvalidArgument("%1$*1$d", 7, 8, 9));
    Require(ThrowsInvalidArgument("%1$*2$d %*1$d", 7, 8, 9));
    char buffer[64];
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%1$*2$d %2$d", 9, 5, 3) == 5);
    Require(Equals(buffer, "  5 3"));
}

template <typename TFunction>
static bool Faults(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

struct GuardedPages {
    char* base = nullptr;
    std::size_t page = 0;
};

static GuardedPages MapGuardedPages(std::size_t pages) {
    GuardedPages mapped;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    mapped.page = info.dwPageSize;
    mapped.base = static_cast<char*>(VirtualAlloc(nullptr, mapped.page * pages, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    if (mapped.base == nullptr || VirtualProtect(mapped.base + mapped.page * (pages - 1), mapped.page, PAGE_NOACCESS, &previous) == 0) {
        std::abort();
    }
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    mapped.page = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 0;
    void* memory = mapped.page != 0 ? mmap(nullptr, mapped.page * pages, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : MAP_FAILED;
    mapped.base = static_cast<char*>(memory);
    if (memory == MAP_FAILED || mprotect(mapped.base + mapped.page * (pages - 1), mapped.page, PROT_NONE) != 0) {
        std::abort();
    }
#endif
    return mapped;
}

static void UnmapGuardedPages(const GuardedPages& mapped, std::size_t pages) {
#ifdef _WIN32
    Require(VirtualFree(mapped.base, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(mapped.base, mapped.page * pages) == 0);
#endif
}

static void MakeReadOnly(void* address, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(address, bytes, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(address, bytes, PROT_READ) == 0);
#endif
}

static void TestGuestPointers() {
    char buffer[64];
    Require(curl_msprintf_nid_postfix(buffer, "%d-%s", 7, "x") == 3);
    Require(Equals(buffer, "7-x"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%s", "ok") == 2);
    Require(Equals(buffer, "ok"));
    Require(curl_msnprintf_nid_postfix(nullptr, 0, "abc") == 0);

    auto* unmapped = reinterpret_cast<char*>(0x10);
    const auto* unmappedFormat = reinterpret_cast<const char*>(0x10);
    Require(Faults([&] { curl_msprintf_nid_postfix(unmapped, "x"); }));
    Require(Faults([&] { UnboundedList(unmapped, "x"); }));
    Require(Faults([&] { curl_msnprintf_nid_postfix(unmapped, 4, "x"); }));
    Require(Faults([&] { BoundedList(unmapped, 4, "x"); }));
    Require(Faults([&] { curl_msprintf_nid_postfix(nullptr, "x"); }));
    Require(Faults([&] { curl_msnprintf_nid_postfix(nullptr, 4, "x"); }));
    Require(Faults([&] { curl_msprintf_nid_postfix(buffer, unmappedFormat); }));
    Require(Faults([&] { curl_msnprintf_nid_postfix(buffer, sizeof(buffer), unmappedFormat); }));
    Require(Faults([&] { curl_msprintf_nid_postfix(buffer, nullptr); }));
    Require(Faults([&] { curl_msnprintf_nid_postfix(buffer, sizeof(buffer), nullptr); }));

    const GuardedPages pages = MapGuardedPages(3);
    char* const straddling = pages.base + pages.page - 2;
    Require(curl_msprintf_nid_postfix(straddling, "abcd") == 4);
    Require(Equals(straddling, "abcd"));
    Require(curl_msnprintf_nid_postfix(straddling, 8, "abcd") == 4);
    Require(Equals(straddling, "abcd"));

    char* const crossing = pages.base + pages.page * 2 - 2;
    crossing[0] = 'Z';
    crossing[1] = 'Y';
    Require(Faults([&] { curl_msprintf_nid_postfix(crossing, "abcd"); }));
    Require(crossing[0] == 'Z' && crossing[1] == 'Y');
    Require(Faults([&] { curl_msnprintf_nid_postfix(crossing, 8, "abcd"); }));
    Require(crossing[0] == 'Z' && crossing[1] == 'Y');
    Require(Faults([&] { UnboundedList(crossing, "abcd"); }));
    Require(crossing[0] == 'Z' && crossing[1] == 'Y');
    Require(Faults([&] { BoundedList(crossing, 8, "abcd"); }));
    Require(crossing[0] == 'Z' && crossing[1] == 'Y');

    char* const formatTail = pages.base + pages.page - 3;
    std::memcpy(formatTail, "%d", 3);
    Require(curl_msprintf_nid_postfix(buffer, formatTail, 9) == 1);
    Require(Equals(buffer, "9"));
    char* const unterminated = pages.base + pages.page * 2 - 2;
    unterminated[0] = 'x';
    unterminated[1] = 'y';
    Require(Faults([&] { curl_msprintf_nid_postfix(buffer, unterminated); }));

    MakeReadOnly(pages.base, pages.page);
    Require(Faults([&] { curl_msprintf_nid_postfix(pages.base, "x"); }));
    Require(Faults([&] { curl_msnprintf_nid_postfix(pages.base, 4, "x"); }));
    UnmapGuardedPages(pages, 3);
}

static void TestNonFinite() {
    const double infinity = std::numeric_limits<double>::infinity();
    const double notNumber = std::numeric_limits<double>::quiet_NaN();
    char buffer[512];
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%f|%.2f|%.2f|%.2f", infinity, infinity, -infinity, notNumber) == 16);
    Require(Equals(buffer, "inf|inf|-inf|nan"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%8.2f|%-8.2f|%+.1e|%.3G|%8f", infinity, infinity, infinity, infinity, -infinity) == 35);
    Require(Equals(buffer, "     inf|inf     |+inf|INF|    -inf"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%10.3f|%-6.1g|%.0e", notNumber, notNumber, -infinity) == 22);
    Require(Equals(buffer, "       nan|nan   |-inf"));
    Require(curl_msnprintf_nid_postfix(buffer, sizeof(buffer), "%400.2f", infinity) == 325);
    Require(std::strlen(buffer) == 325 && std::strcmp(buffer + 322, "inf") == 0 && buffer[0] == ' ');
}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestIntegers();
    TestStringsAndPointers();
    TestParameters();
    TestFloatingPoint();
    TestFloatingPointDynamicWidth();
    TestCounts();
    TestBounds();
    TestLists();
    TestUnboundedAndAllocated();
    TestGuestAllocators();
    TestCurlQuirks();
    TestNonFinite();
    TestGuestPointers();
    TestUnreadArguments();
    return 0;
}
