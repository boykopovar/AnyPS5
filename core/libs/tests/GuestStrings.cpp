#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/GuardedBuffer.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <climits>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <source_location>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" char* suboptarg_nid_postfix;

static std::uintptr_t g_hostWriteAddr = 0;
static std::size_t g_hostWriteBytes = 0;
static std::size_t g_hostWriteHits = 0;
static std::uintptr_t g_hostReadBegin = 0;
static std::uintptr_t g_hostReadEnd = 0;
static std::size_t g_hostReadHits = 0;
static bool g_hostReadUnexpected = false;

static void HostReadHook(std::uintptr_t address, std::size_t bytes) {
    ++g_hostReadHits;
    if (bytes != 1 || address < g_hostReadBegin || address >= g_hostReadEnd) g_hostReadUnexpected = true;
}

static void HostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_hostWriteAddr && bytes == g_hostWriteBytes) ++g_hostWriteHits;
    errno = EIO;
}

static void ThrowingHostWriteHook(std::uintptr_t, std::size_t) {
    throw std::runtime_error("host write hook failure");
}

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "%s:%u: guest string check failed in %s\n", location.file_name(), static_cast<unsigned>(location.line()), location.function_name());
        std::abort();
    }
}

static bool CheckMemcpyOverlap() {
    bool correct = true;
    for (const auto offset : {0, 1, -1, 3, -3}) {
        unsigned char bytes[16];
        std::memset(bytes, 0x5a, sizeof(bytes));
        auto* destination = bytes + 4;
        const auto* source = destination + offset;
        const int error = memcpy_s_nid_postfix(destination, 8, source, 4);
        bool cleared = true;
        for (unsigned i = 4; i < 12; ++i) cleared &= bytes[i] == 0;
        const bool matches = error == 22 && cleared && bytes[3] == 0x5a && bytes[12] == 0x5a;
        if (!matches) std::fprintf(stderr, "memcpy_s overlap %+d: expected EINVAL 22 and eight zero bytes, received %d\n", offset, error);
        correct &= matches;
    }
    unsigned char adjacent[] = {1, 2, 3, 4, 5, 6, 7, 8};
    Require(memcpy_s_nid_postfix(adjacent, 4, adjacent + 4, 4) == 0);
    Require(std::memcmp(adjacent, adjacent + 4, 4) == 0);
    const unsigned char original[] = {1, 2, 3, 4, 5, 6, 7, 8};
    std::memcpy(adjacent, original, sizeof(adjacent));
    Require(memcpy_s_nid_postfix(adjacent + 4, 4, adjacent, 4) == 0);
    const unsigned char unchanged[] = {1, 2, 3, 4, 1, 2, 3, 4};
    Require(std::memcmp(adjacent, unchanged, sizeof(adjacent)) == 0);
    Require(memcpy_s_nid_postfix(adjacent, sizeof(adjacent), adjacent, 0) == 0);
    Require(std::memcmp(adjacent, unchanged, sizeof(adjacent)) == 0);
    return correct;
}

static int Sign(int value) {
    return value < 0 ? -1 : value > 0 ? 1 : 0;
}

static void CheckStandardStrings() {
    Require(strcmp_nid_postfix("abc", "abc") == 0 && Sign(strcmp_nid_postfix("abc", "abd")) == -1 && Sign(strcmp_nid_postfix("abc", "ab")) == 1);
    Require(Sign(strcmp_nid_postfix("\x80", "\x7f")) == 1);
    Require(strncmp_nid_postfix("abcX", "abcY", 3) == 0 && Sign(strncmp_nid_postfix("abcX", "abcY", 4)) == -1 && strncmp_nid_postfix("a", "b", 0) == 0);
    Require(strcoll_nid_postfix("same", "same") == 0 && Sign(strcoll_nid_postfix("B", "a")) == -1);
    Require(strlen_nid_postfix("") == 0 && strlen_nid_postfix("seven 7") == 7);

    char buffer[16];
    std::memset(buffer, 'x', sizeof(buffer));
    Require(strcpy_nid_postfix(buffer, "ab") == buffer && std::memcmp(buffer, "ab\0x", 4) == 0);
    Require(strcat_nid_postfix(buffer, "cd") == buffer && std::strcmp(buffer, "abcd") == 0);

    std::memset(buffer, 'x', sizeof(buffer));
    Require(strncpy_nid_postfix(buffer, "ab", 5) == buffer && std::memcmp(buffer, "ab\0\0\0x", 6) == 0);
    std::memset(buffer, 'x', sizeof(buffer));
    Require(strncpy_nid_postfix(buffer, "abcdef", 3) == buffer && std::memcmp(buffer, "abcx", 4) == 0);

    const char* text = "needle in a haystack";
    Require(strstr_nid_postfix(text, "hay") == text + 12 && strstr_nid_postfix(text, "") == text && strstr_nid_postfix(text, "hey") == nullptr);
    Require(strspn_nid_postfix("aabbc", "ab") == 4 && strspn_nid_postfix("xyz", "ab") == 0 && strspn_nid_postfix("ab", "") == 0);

    unsigned char bytes[6] = {1, 2, 3, 4, 5, 6};
    const unsigned char same[6] = {1, 2, 3, 4, 5, 6};
    Require(bcmp_nid_postfix(bytes, same, 6) == 0 && bcmp_nid_postfix(bytes, "zz", 0) == 0);
    bytes[5] = 9;
    Require(bcmp_nid_postfix(bytes, same, 6) == 1 && bcmp_nid_postfix(same, bytes, 6) == 1 && bcmp_nid_postfix(bytes, same, 5) == 0);
    bzero_nid_postfix(bytes + 1, 4);
    Require(bytes[0] == 1 && bytes[1] == 0 && bytes[4] == 0 && bytes[5] == 9);
}

static void CheckSecureCopySizeLimits() {
    using Copy = int (APS5_VABI*)(void*, std::size_t, const void*, std::size_t);
    constexpr std::size_t RsizeMax = (std::size_t{1} << 61) - 1;
    const std::array<unsigned char, 8> original = {1, 2, 3, 4, 5, 6, 7, 8};
    const unsigned char source[] = {9, 10, 11, 12};
    for (Copy copy : {memcpy_s_nid_postfix, memmove_s_nid_postfix}) {
        for (const auto size : {RsizeMax + 1, SIZE_MAX >> 1, SIZE_MAX}) {
            for (const auto count : {std::size_t{1}, std::size_t{0}, RsizeMax + 1, SIZE_MAX}) {
                for (const void* input : {static_cast<const void*>(source), static_cast<const void*>(nullptr)}) {
                    auto bytes = original;
                    Require(copy(bytes.data() + 2, size, input, count) != 0);
                    Require(bytes == original);
                }
            }
        }
        for (const auto count : {RsizeMax + 1, SIZE_MAX}) {
            auto bytes = original;
            Require(copy(bytes.data() + 2, 4, source, count) != 0);
            const std::array<unsigned char, 8> cleared = {1, 2, 0, 0, 0, 0, 7, 8};
            Require(bytes == cleared);
        }
        auto bytes = original;
        Require(copy(bytes.data() + 2, RsizeMax, source, 1) == 0);
        const std::array<unsigned char, 8> copied = {1, 2, 9, 4, 5, 6, 7, 8};
        Require(bytes == copied);
        Require(copy(bytes.data() + 2, 4, source, 0) == 0 && bytes == copied);
        Require(copy(nullptr, SIZE_MAX, source, 1) == 22);
        bytes = original;
        Require(copy(bytes.data() + 2, 4, nullptr, 1) == 22);
        const std::array<unsigned char, 8> cleared = {1, 2, 0, 0, 0, 0, 7, 8};
        Require(bytes == cleared);
    }
}

static void CheckBoundsCheckedFunctions() {
    char small[4] = "zz";
    Require(strcpy_s_nid_postfix(small, sizeof(small), "abc") == 0 && std::strcmp(small, "abc") == 0);
    Require(strcpy_s_nid_postfix(small, sizeof(small), "abcd") == 34 && small[0] == '\0');
    Require(strcpy_s_nid_postfix(nullptr, 4, "a") == 22);
    char joined[8] = "ab";
    Require(strcat_s_nid_postfix(joined, sizeof(joined), "cd") == 0 && std::strcmp(joined, "abcd") == 0);
    Require(strncat_s_nid_postfix(joined, sizeof(joined), "efgh", 2) == 0 && std::strcmp(joined, "abcdef") == 0);
    Require(strcat_s_nid_postfix(joined, sizeof(joined), "gh") == 34 && joined[0] == '\0');
    char bytes[4] = {1, 2, 3, 4};
    const char source[4] = {5, 6, 7, 8};
    Require(memcpy_s_nid_postfix(bytes, sizeof(bytes), source, 2) == 0 && bytes[0] == 5 && bytes[2] == 3);
    Require(memcpy_s_nid_postfix(bytes, 2, source, 4) == 34 && bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 3);
    char overlap[6] = "abcde";
    Require(memmove_s_nid_postfix(overlap + 1, 5, overlap, 3) == 0 && std::strcmp(overlap, "aabce") == 0);
    char strOverlap[16] = "abcdef";
    Require(strncpy_s_nid_postfix(strOverlap + 1, 10, strOverlap, 3) == 22 && strOverlap[1] == '\0');
    char catOverlap[16] = "abcdef";
    Require(strncat_s_nid_postfix(catOverlap + 3, 10, catOverlap, 3) == 0 && std::strcmp(catOverlap + 3, "defabc") == 0);
    char nonOverlap[16] = {};
    std::strcpy(nonOverlap + 8, "cd");
    Require(strcpy_s_nid_postfix(nonOverlap, (std::size_t{1} << 61) - 1, nonOverlap + 8) == 0 && std::strcmp(nonOverlap, "cd") == 0);
    Require(strnstr_nid_postfix("haystack", "st", 4) == nullptr);
    const char haystack[] = "haystack";
    Require(strnstr_nid_postfix(haystack, "st", 6) == haystack + 3);
    char formatted[8];
    Require(snprintf_s_nid_postfix(formatted, sizeof(formatted), "%d-%s", 42, "x") == 4 && std::strcmp(formatted, "42-x") == 0);
}

static void CheckSecureStringSizeLimits() {
    constexpr std::size_t RsizeMax = (std::size_t{1} << 61) - 1;
    const std::array<char, 8> original = {'!', 'a', 'b', '\0', 'x', 'y', 'z', '!'};
    for (const auto size : {RsizeMax + 1, SIZE_MAX >> 1, SIZE_MAX}) {
        for (const char* source : {"cd", "", static_cast<const char*>(nullptr)}) {
            for (const auto copy : {strcpy_s_nid_postfix, strcat_s_nid_postfix}) {
                auto bytes = original;
                Require(copy(bytes.data() + 1, size, source) == 22);
                Require(bytes == original);
            }
            for (const auto copy : {strncpy_s_nid_postfix, strncat_s_nid_postfix}) {
                for (const auto count : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) {
                    auto bytes = original;
                    Require(copy(bytes.data() + 1, size, source, count) == 22);
                    Require(bytes == original);
                }
            }
        }
    }
    auto bytes = original;
    Require(strcpy_s_nid_postfix(bytes.data() + 1, RsizeMax, "cd") == 0);
    Require(bytes[0] == '!' && std::strcmp(bytes.data() + 1, "cd") == 0 && bytes[4] == 'x');
    bytes = original;
    Require(strcat_s_nid_postfix(bytes.data() + 1, RsizeMax, "cd") == 0);
    Require(bytes[0] == '!' && std::strcmp(bytes.data() + 1, "abcd") == 0 && bytes[6] == 'z');
    char counted[4] = "zz";
    Require(strncpy_s_nid_postfix(counted, sizeof(counted), "abc", RsizeMax + 1) == 22 && counted[0] == '\0');
    char unterminated[4] = {'x', 'x', 'x', 'x'};
    Require(strcat_s_nid_postfix(unterminated, sizeof(unterminated), "c") == 22 && unterminated[0] == '\0');
    std::array<char, 4> memory = {'z', 'z', 'z', 'z'};
    Require(memcpy_s_nid_postfix(memory.data(), RsizeMax + 1, "ab", 2) == 22 && memory[0] == 'z');
    Require(memcpy_s_nid_postfix(memory.data(), memory.size(), "ab", RsizeMax + 1) == 22 && memory[0] == 0 && memory[3] == 0);
}

static int handlerCalls = 0;
static int handlerError = 0;
static void* handlerPointer = nullptr;
static std::string handlerMessage;

static void APS5_VABI CountViolation(const char* message, void* pointer, int error) {
    ++handlerCalls;
    handlerError = error;
    handlerPointer = pointer;
    handlerMessage = message;
}

static void CheckConstraintHandlerCalls() {
    void* previous = set_constraint_handler_s_nid_postfix(reinterpret_cast<void*>(&CountViolation));
    char small[4] = "zz";
    handlerCalls = 0;
    Require(strcpy_s_nid_postfix(small, sizeof(small), "abcd") == 34 && handlerCalls == 1 && handlerError == 34);
    Require(handlerMessage == "strcpy_s: buffer too small" && handlerPointer == nullptr);
    Require(strcpy_s_nid_postfix(small, 0, "a") == 22 && handlerCalls == 2 && handlerError == 22);
    Require(handlerMessage == "strcpy_s: bad destination argument" && handlerPointer == nullptr);
    Require(strcpy_s_nid_postfix(small, sizeof(small), "abc") == 0 && handlerCalls == 2);
    char bytes[4] = {};
    Require(memcpy_s_nid_postfix(bytes, 2, "abcd", 4) == 34 && handlerCalls == 3 && handlerError == 34);
    Require(memmove_s_nid_postfix(bytes, 2, nullptr, 1) == 22 && handlerCalls == 4 && handlerError == 22);
    Require(handlerMessage == "memmove_s: bad argument");
    Require(strncat_s_nid_postfix(nullptr, 4, "a", 1) == 22 && handlerCalls == 5);
    char overlap[8] = "abcdef";
    Require(strcpy_s_nid_postfix(overlap, sizeof(overlap), overlap + 1) == 22 && overlap[0] == '\0' && overlap[1] == 'b');
    Require(handlerMessage == "strcpy_s: buffer overlap" && handlerPointer == nullptr);
    char appended[8] = "ab";
    Require(strncat_s_nid_postfix(appended, sizeof(appended), appended, 2) == 0 && std::strcmp(appended, "abab") == 0);
    std::strcpy(appended, "ab");
    Require(strcat_s_nid_postfix(appended, sizeof(appended), appended + 1) == 22 && appended[0] == '\0');
    Require(handlerMessage == "strcat_s: buffer overlap");
    char split[8] = {'a', 'b', 0, 'c', 0};
    Require(strncat_s_nid_postfix(split, sizeof(split), split + 3, 2) == 0 && std::strcmp(split, "abc") == 0);
    char unterminated[1] = {'x'};
    handlerCalls = 0;
    Require(strncat_s_nid_postfix(unterminated, sizeof(unterminated), "a", 1) == 34 && unterminated[0] == '\0');
    Require(handlerCalls == 1 && handlerError == 34 && handlerMessage == "strncat_s: buffer too small");
    unterminated[0] = 'x';
    Require(strcat_s_nid_postfix(unterminated, sizeof(unterminated), "a") == 22 && unterminated[0] == '\0');
    Require(handlerCalls == 2 && handlerError == 22 && handlerMessage == "strcat_s: bad argument");
    set_constraint_handler_s_nid_postfix(previous);
}

static void CheckCaseInsensitiveComparison() {
    Require(strcoll_nid_postfix("a", "z") == -25 && strcoll_nid_postfix("z", "a") == 25 && strcoll_nid_postfix("ab", "abc") == -99);
    Require(strcoll_nid_postfix("A", "a") == -32 && strcoll_nid_postfix("same", "same") == 0 && strcoll_nid_postfix("\xff", "\x01") == 254);
    Require(strcasecmp_nid_postfix("", "") == 0 && strcasecmp_nid_postfix("AbC", "aBc") == 0);
    Require(strcasecmp_nid_postfix("A", "b") == -1 && strcasecmp_nid_postfix("b", "A") == 1);
    Require(strcasecmp_nid_postfix("ab", "A") == 1 && strcasecmp_nid_postfix("AB", "a") == 1);
    Require(strcasecmp_nid_postfix("A", "aB") == -1 && strcasecmp_nid_postfix("a", "AB") == -1);
    Require(strcasecmp_nid_postfix("", "Z") == -1 && strcasecmp_nid_postfix("Z", "") == 1);
    Require(strncasecmp_nid_postfix("abc", "ABD", 2) == 0 && strncasecmp_nid_postfix("abc", "ABD", 3) == -1);
    Require(strncasecmp_nid_postfix("Ab", "a", 2) == 1 && strncasecmp_nid_postfix("a", "AB", 5) == -1);
    Require(strncasecmp_nid_postfix("Q", "", 1) == 1 && strncasecmp_nid_postfix("", "Q", 1) == -1);
    Require(strncasecmp_nid_postfix("x", "y", 0) == 0 && strncasecmp_nid_postfix("same", "SAME", 99) == 0);
}

static void CheckSscanfS() {
    int number = 0;
    char word[4] = "zz";
    char letter = 0;
    char value[8] = {};
    Require(sscanf_s_nid_postfix(" 12 abc x", "%d %s %c", &number, word, 4u, &letter, 1u) == 3 && number == 12 && std::strcmp(word, "abc") == 0 && letter == 'x');
    Require(sscanf_s_nid_postfix("12 abcd", "%d %s", &number, word, 4u) == 1 && word[0] == '\0');
    Require(sscanf_s_nid_postfix("key=val", "%3[a-z]=%3s", word, 4u, value, 8u) == 2 && std::strcmp(word, "key") == 0 && std::strcmp(value, "val") == 0);
    Require(sscanf_s_nid_postfix("abcdef", "%3s", word, 4u) == 1 && std::strcmp(word, "abc") == 0);
    Require(sscanf_s_nid_postfix("abcdef", "%3s", value, 8u) == 1 && std::strcmp(value, "abc") == 0);
    Require(sscanf_s_nid_postfix("abcdef", "%3[a-z]", value, 8u) == 1 && std::strcmp(value, "abc") == 0);
    Require(sscanf_s_nid_postfix("2024ABCD 7", "%4s%s", word, 4u, value, 8u) == 0 && word[0] == '\0');
    Require(sscanf_s_nid_postfix("2024ABCD", "%3s%4s", word, 4u, value, 8u) == 2 && std::strcmp(word, "202") == 0 && std::strcmp(value, "4ABC") == 0);
    int position = 0;
    Require(sscanf_s_nid_postfix("7 %", "%d %%%n", &number, &position) == 1 && position == 3);
    Require(sscanf_s_nid_postfix("   ", "%d", &number) == EOF);
    Require(sscanf_s_nid_postfix("x", "%d", &number) == 0);
}

namespace {
std::uintptr_t dirnameReadBegin = 0;
std::size_t dirnameReadHits = 0;
bool dirnameReadUnexpected = false;
}

static void CheckDirnameGuestPath() {
    std::size_t page = 0;
    char* memory = nullptr;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    page = info.dwPageSize;
    memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    page = static_cast<std::size_t>(size);
    memory = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    char* path = memory + page - 3;
    std::memcpy(path, "/a", 3);
    *__error_nid_postfix() = 71;
    dirnameReadBegin = reinterpret_cast<std::uintptr_t>(path);
    dirnameReadHits = 0;
    dirnameReadUnexpected = false;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch([](std::uintptr_t address, std::size_t bytes) {
        if (bytes != 1 || dirnameReadHits >= 3 || address != dirnameReadBegin + dirnameReadHits) dirnameReadUnexpected = true;
        ++dirnameReadHits;
        errno = EIO;
    });
    const char* result = dirname_nid_postfix(path);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(dirnameReadHits == 3 && !dirnameReadUnexpected);
    Require(std::strcmp(result, "/") == 0 && *__error_nid_postfix() == 71);
    const std::string deep = std::string(500, 'd') + "/leaf";
    Require(std::strcmp(dirname_nid_postfix(deep.c_str()), std::string(500, 'd').c_str()) == 0);
    const char* previousResult = dirname_nid_postfix("keep/value");
    path[2] = 'b';
    *__error_nid_postfix() = 0;
    Require(dirname_nid_postfix(path) == nullptr && *__error_nid_postfix() == 14 && std::strcmp(previousResult, "keep") == 0);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch([](std::uintptr_t, std::size_t) {
        throw std::runtime_error("host read hook failure");
    });
    *__error_nid_postfix() = 0;
    const char* failed = dirname_nid_postfix("throwing/read");
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(failed == nullptr && *__error_nid_postfix() == 14 && std::strcmp(previousResult, "keep") == 0);
    *__error_nid_postfix() = 0;
    Require(dirname_nid_postfix(reinterpret_cast<const char*>(0x10)) == nullptr && *__error_nid_postfix() == 14 && std::strcmp(previousResult, "keep") == 0);
#ifdef _WIN32
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, 2 * page);
#endif
}

static bool CheckDirnameLengths() {
    const std::string longLeaf(4096, 'x');
    const std::string longestParent(1023, 'p');
    const std::string tooLongParent(1024, 'q');
    struct Case {
        std::string path;
        const char* expected;
    };
    const Case cases[] = {
        {std::string(1023, 'x'), "."},
        {std::string(1024, 'x'), "."},
        {longLeaf, "."},
        {"/" + longLeaf, "/"},
        {"one/" + longLeaf, "one"},
        {"/one/" + longLeaf, "/one"},
        {"one//" + longLeaf + "///", "one"},
        {"/one//" + longLeaf + "///", "/one"},
        {longLeaf + "///", "."},
        {std::string(4096, '/'), "/"},
        {longestParent + "/leaf", longestParent.c_str()},
        {longestParent + "//leaf///", longestParent.c_str()},
        {longestParent + "/", "."},
        {tooLongParent + "/leaf", nullptr},
        {tooLongParent + "//leaf///", nullptr},
        {longLeaf + "/leaf", nullptr},
    };
    bool passed = true;
    for (const auto& test : cases) {
        const std::string original = test.path;
        *__error_nid_postfix() = 77;
        const char* result = dirname_nid_postfix(test.path.c_str());
        const bool matches = test.expected
            ? result != nullptr && std::strcmp(result, test.expected) == 0 && *__error_nid_postfix() == 77
            : result == nullptr && *__error_nid_postfix() == 63;
        if (!matches || test.path != original) {
            std::fprintf(stderr, "dirname input length %zu: expected output length %zu, received %s, errno %d\n",
                test.path.size(), test.expected ? std::strlen(test.expected) : 0,
                result ? "a directory" : "null", *__error_nid_postfix());
            passed = false;
        }
    }
    return passed;
}

static void CheckBasenameGuestPath() {
    std::size_t page = 0;
    char* memory = nullptr;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    page = info.dwPageSize;
    memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    page = static_cast<std::size_t>(size);
    memory = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    char* path = memory + page - 4;
    std::memcpy(path, "a/b", 4);
    char buffer[1024];
    *__error_nid_postfix() = 71;
    g_hostReadBegin = reinterpret_cast<std::uintptr_t>(path);
    g_hostReadEnd = g_hostReadBegin + 4;
    g_hostReadHits = 0;
    g_hostReadUnexpected = false;
    g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(buffer);
    g_hostWriteBytes = 2;
    g_hostWriteHits = 0;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&HostReadHook);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    const char* result = basename_r_nid_postfix(path, buffer);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(g_hostReadHits == 4 && !g_hostReadUnexpected);
    Require(g_hostWriteHits == 1);
    Require(result == buffer && std::strcmp(buffer, "b") == 0 && *__error_nid_postfix() == 71);
    std::strcpy(buffer, "kept");
    *__error_nid_postfix() = 71;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ThrowingHostWriteHook);
    result = basename_r_nid_postfix(path, buffer);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(result == nullptr && *__error_nid_postfix() == 14 && std::strcmp(buffer, "kept") == 0);
    char* partial = memory + page - 2;
    std::memcpy(partial, "ke", 2);
    *__error_nid_postfix() = 0;
    Require(basename_r_nid_postfix("abc", partial) == nullptr && *__error_nid_postfix() == 14 && std::memcmp(partial, "ke", 2) == 0);
#ifdef _WIN32
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, 2 * page);
#endif
}

static void CheckBcopy() {
    constexpr std::array<unsigned char, 12> original = {0, 17, 34, 51, 68, 85, 102, 119, 136, 153, 170, 187};
    for (std::size_t source = 0; source < original.size(); ++source) {
        for (std::size_t destination = 0; destination < original.size(); ++destination) {
            for (std::size_t count = 0; count <= original.size() - std::max(source, destination); ++count) {
                auto actual = original;
                auto expected = original;
                for (std::size_t i = 0; i < count; ++i) expected[destination + i] = original[source + i];
                bcopy_nid_postfix(actual.data() + source, actual.data() + destination, count);

                Require(actual == expected);
            }
        }
    }
    auto destination = original;
    destination.fill(0xff);
    bcopy_nid_postfix(original.data(), destination.data(), original.size());

    Require(destination == original);
    bcopy_nid_postfix(nullptr, nullptr, 0);

}

static void CheckStrtonum() {
    struct Valid {
        const char* text;
        long long value;
    };
    for (const auto& test : {Valid{"0", 0}, Valid{"-0", 0}, Valid{"  +42", 42}, Valid{"010", 10},
             Valid{"9223372036854775807", LLONG_MAX}, Valid{"-9223372036854775808", LLONG_MIN}}) {
        const char* error = "unchanged";
        *__error_nid_postfix() = 13;
        Require(strtonum_nid_postfix(test.text, LLONG_MIN, LLONG_MAX, &error) == test.value);
        Require(error == nullptr && *__error_nid_postfix() == 13);
    }
    for (const auto& test : {Valid{"-5", -5}, Valid{"5", 5}, Valid{"0", 0}}) {
        const char* error = "unchanged";
        Require(strtonum_nid_postfix(test.text, -5, 5, &error) == test.value && error == nullptr);
        Require(strtonum_nid_postfix(test.text, test.value, test.value, &error) == test.value && error == nullptr);
    }
    const auto fails = [](const char* text, long long minimum, long long maximum, const char* expected, int number) {
        const char* error = nullptr;
        *__error_nid_postfix() = 13;
        Require(strtonum_nid_postfix(text, minimum, maximum, &error) == 0);
        Require(error != nullptr && std::strcmp(error, expected) == 0 && *__error_nid_postfix() == number);
        *__error_nid_postfix() = 13;
        Require(strtonum_nid_postfix(text, minimum, maximum, nullptr) == 0 && *__error_nid_postfix() == number);
    };
    for (const char* text : {"", " ", "+", "-", "--1", "0x10", "0b10", "1x", "42 ", "1\n",
             "9223372036854775808x", "-9223372036854775809x"})
        fails(text, LLONG_MIN, LLONG_MAX, "invalid", 22);
    fails("0", 1, -1, "invalid", 22);
    fails(nullptr, 1, -1, "invalid", 22);
    fails("9223372036854775808", 1, -1, "invalid", 22);
    fails("-6", -5, 5, "too small", 34);
    fails("6", -5, 5, "too large", 34);
    fails("0", 1, 5, "too small", 34);
    fails("0", -5, -1, "too large", 34);
    fails("-9223372036854775809", LLONG_MIN, LLONG_MAX, "too small", 34);
    fails("9223372036854775808", LLONG_MIN, LLONG_MAX, "too large", 34);
    fails("-9999999999999999999999999999999999", LLONG_MIN, LLONG_MAX, "too small", 34);
    fails("9999999999999999999999999999999999", LLONG_MIN, LLONG_MAX, "too large", 34);
    fails(nullptr, 0, 100, "invalid", 14);
    const auto paddedNumber = std::string(8192, '0') + "42";
    *__error_nid_postfix() = 34;
    errno = 34;
    Require(strtonum_nid_postfix("42", 0, 100, nullptr) == 42 && *__error_nid_postfix() == 34 && errno == 34);
    Require(strtonum_nid_postfix(paddedNumber.c_str(), 0, 100, nullptr) == 42 && errno == 34);
    std::size_t page = 0;
    char* memory = nullptr;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    page = info.dwPageSize;
    memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    page = static_cast<std::size_t>(size);
    memory = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    char* edgeNumber = memory + page - 3;
    std::memcpy(edgeNumber, "42", 3);
    Require(strtonum_nid_postfix(edgeNumber, 0, 100, nullptr) == 42);
    edgeNumber[2] = '0';
    fails(edgeNumber, 0, 100, "invalid", 14);
    const std::array<const char**, 2> badErrors = {
        reinterpret_cast<const char**>(std::uintptr_t{0x10}),
        reinterpret_cast<const char**>(memory + page)
    };
    for (const char** badError : badErrors) {
        *__error_nid_postfix() = 71;
        errno = 71;
        Require(strtonum_nid_postfix("42", 0, 100, badError) == 0);
        Require(*__error_nid_postfix() == 14 && errno == 14);
        *__error_nid_postfix() = 71;
        errno = 71;
        Require(strtonum_nid_postfix("invalid", 0, 100, badError) == 0);
        Require(*__error_nid_postfix() == 14 && errno == 14);
    }
#ifdef _WIN32
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, 2 * page);
#endif
}

static void CheckStrnlenSBounds() {
    const char bounded[] = {'a', 'b', 'c'};
    Require(strnlen_s_nid_postfix("abc", 0) == 0);
    Require(strnlen_s_nid_postfix("", 4) == 0);
    Require(strnlen_s_nid_postfix(bounded, sizeof(bounded)) == 3);
    Require(strnlen_s_nid_postfix("abc", 2) == 2);
    Require(strnlen_s_nid_postfix("ab\0cd", 5) == 2);
    Require(strnlen_s_nid_postfix(nullptr, 0) == 0);
}

static void CheckCharacterConversionInSearches() {
    const char bytes[] = "a\xe9" "b\xe9" "c";
    Require(strchr_nid_postfix(bytes, 0xe9) == bytes + 1);
    Require(strchr_nid_postfix(bytes, 0x1e9) == bytes + 1);
    Require(strchr_nid_postfix(bytes, -23) == bytes + 1);
    Require(strrchr_nid_postfix(bytes, 0xe9) == bytes + 3);
    Require(strrchr_nid_postfix(bytes, 0x1e9) == bytes + 3);
    Require(strrchr_nid_postfix(bytes, -23) == bytes + 3);
    const char path[] = "a/b/c";
    Require(strrchr_nid_postfix(path, 0x12f) == path + 3);
    Require(strrchr_nid_postfix(path, 0) == path + 5);
    Require(strrchr_nid_postfix(path, 'z') == nullptr);
}

int main() {
    CheckStandardStrings();
    CheckStrtonum();
    CheckBcopy();
    if (!CheckDirnameLengths()) return 1;
    CheckBasenameGuestPath();
    CheckCharacterConversionInSearches();
    CheckStrnlenSBounds();
    CheckBoundsCheckedFunctions();
    CheckCaseInsensitiveComparison();
    CheckSscanfS();
    Require(std::strcmp(dirname_nid_postfix(nullptr), ".") == 0);
    char emptyPath[] = "";
    Require(std::strcmp(dirname_nid_postfix(emptyPath), ".") == 0);
    Require(std::strcmp(dirname_nid_postfix("file"), ".") == 0);
    const char nested[] = "one/two///";
    Require(std::strcmp(dirname_nid_postfix(nested), "one") == 0 && std::strcmp(nested, "one/two///") == 0);
    char repeatedSeparators[] = "one//two";
    Require(std::strcmp(dirname_nid_postfix(repeatedSeparators), "one") == 0);
    char absoluteRepeatedSeparators[] = "/one//two";
    Require(std::strcmp(dirname_nid_postfix(absoluteRepeatedSeparators), "/one") == 0);
    char rootPath[] = "/";
    Require(std::strcmp(dirname_nid_postfix(rootPath), "/") == 0);
    char trailingSlash[] = "foo/";
    Require(std::strcmp(dirname_nid_postfix(trailingSlash), ".") == 0);
    char absolute[] = "/one/two";
    Require(std::strcmp(dirname_nid_postfix(absolute), "/one") == 0);
    char rootChild[] = "/file";
    Require(std::strcmp(dirname_nid_postfix(rootChild), "/") == 0);
    const char* parent = dirname_nid_postfix("a/long/parent/child");
    Require(std::strcmp(dirname_nid_postfix(parent + 2), "long") == 0);
    char onlySlashes[] = "////";
    Require(std::strcmp(dirname_nid_postfix(onlySlashes), "/") == 0);
    CheckDirnameGuestPath();
    Require(std::strcmp(basename_nid_postfix(nullptr), ".") == 0);
    Require(std::strcmp(basename_nid_postfix(""), ".") == 0);
    Require(std::strcmp(basename_nid_postfix("////"), "/") == 0);
    const char path[] = "/one/two///";
    Require(std::strcmp(basename_nid_postfix(path), "two") == 0);
    Require(std::strcmp(path, "/one/two///") == 0);
    Require(std::strcmp(basename_nid_postfix("one\\two"), "one\\two") == 0);
    const std::string longName(1024, 'x');
    Require(basename_nid_postfix(longName.c_str()) == nullptr && *__error_nid_postfix() == 63);
    char baseBuffer[1024];
    Require(basename_r_nid_postfix(path, baseBuffer) == baseBuffer && std::strcmp(baseBuffer, "two") == 0);
    Require(basename_r_nid_postfix(nullptr, baseBuffer) == baseBuffer && std::strcmp(baseBuffer, ".") == 0);
    Require(basename_r_nid_postfix("///", baseBuffer) == baseBuffer && std::strcmp(baseBuffer, "/") == 0);
    Require(basename_r_nid_postfix("plain", baseBuffer) == baseBuffer && std::strcmp(baseBuffer, "plain") == 0);
    const std::string longest(1023, 'y');
    Require(basename_r_nid_postfix(("/a/" + longest).c_str(), baseBuffer) == baseBuffer && std::strlen(baseBuffer) == 1023);
    *__error_nid_postfix() = 0;
    Require(basename_r_nid_postfix(longName.c_str(), baseBuffer) == nullptr && *__error_nid_postfix() == 63);
    *__error_nid_postfix() = 0;
    Require(basename_r_nid_postfix("/one/plain", reinterpret_cast<char*>(0x10)) == nullptr && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    std::memcpy(baseBuffer, "kept", 5);
    Require(basename_r_nid_postfix(reinterpret_cast<const char*>(0x10), baseBuffer) == nullptr && *__error_nid_postfix() == 14 && std::strcmp(baseBuffer, "kept") == 0);
    const std::string deep = std::string(5000, 'd') + "/leaf";
    Require(basename_r_nid_postfix(deep.c_str(), baseBuffer) == baseBuffer && std::strcmp(baseBuffer, "leaf") == 0);
    const unsigned char loopbackBytes[4] = {127, 0, 0, 1};
    unsigned int loopback;
    std::memcpy(&loopback, loopbackBytes, sizeof(loopback));
    char* const dotted = __inet_ntoa_nid_postfix(loopback);
    Require(std::strcmp(dotted, "127.0.0.1") == 0);
    Require(__inet_ntoa_nid_postfix(0xffffffffu) == dotted && std::strcmp(dotted, "255.255.255.255") == 0);
    Require(std::strcmp(__inet_ntoa_nid_postfix(0), "0.0.0.0") == 0);
    const unsigned char mixedBytes[4] = {10, 200, 3, 45};
    unsigned int mixed;
    std::memcpy(&mixed, mixedBytes, sizeof(mixed));
    Require(std::strcmp(__inet_ntoa_nid_postfix(mixed), "10.200.3.45") == 0);
    const unsigned char paddingBytes[4] = {100, 9, 99, 0};
    unsigned int padding;
    std::memcpy(&padding, paddingBytes, sizeof(padding));
    Require(std::strcmp(__inet_ntoa_nid_postfix(padding), "100.9.99.0") == 0);
    const char bounded[] = {'a', 'b', 'c'};
    Require(strnlen_nid_postfix(bounded, 0) == 0);
    Require(strnlen_nid_postfix(bounded, sizeof(bounded)) == 3);
    Require(strnlen_nid_postfix("a", 8) == 1);
    Require(strnlen_s_nid_postfix(nullptr, 8) == 0);
    Require(strnlen_s_nid_postfix("abc", 8) == 3 && strnlen_s_nid_postfix("abcdef", 4) == 4);
    char truncated[] = "abXX";
    Require(strlcat_nid_postfix(truncated, "cd", 2) == 4);
    Require(std::strcmp(truncated, "abXX") == 0);
    char buffer[8] = "ab";
    Require(strlcat_nid_postfix(buffer, "cdefgh", sizeof(buffer)) == 8);
    Require(std::strcmp(buffer, "abcdefg") == 0);
    Require(strlcat_nid_postfix(buffer, "xyz", 0) == 3);
    buffer[0] = '\0';
    Require(strlcat_nid_postfix(buffer, "x", 1) == 1 && buffer[0] == '\0');
    char copied[8] = "zzzzzzz";
    Require(strlcpy_nid_postfix(copied, "abc", sizeof(copied)) == 3);
    Require(std::memcmp(copied, "abc\0zzz", sizeof(copied)) == 0);
    std::memset(copied, 'z', sizeof(copied));
    Require(strlcpy_nid_postfix(copied, "abcdefghij", 4) == 10);
    Require(std::memcmp(copied, "abc\0zzzz", sizeof(copied)) == 0);
    std::memset(copied, 'z', sizeof(copied));
    Require(strlcpy_nid_postfix(copied, "abcdefg", sizeof(copied)) == 7 && std::strcmp(copied, "abcdefg") == 0);
    std::memset(copied, 'z', sizeof(copied));
    Require(strlcpy_nid_postfix(copied, "abc", 0) == 3 && copied[0] == 'z');
    Require(strlcpy_nid_postfix(copied, "abc", 1) == 3 && copied[0] == '\0' && copied[1] == 'z');
    std::memset(copied, 'z', sizeof(copied));
    Require(strlcpy_nid_postfix(copied, "", sizeof(copied)) == 0 && copied[0] == '\0' && copied[1] == 'z');
    char chained[8] = "zzzzzzz";
    char* end = stpcpy_nid_postfix(chained, "ab");
    Require(end == chained + 2 && *end == '\0' && chained[3] == 'z');
    end = stpcpy_nid_postfix(end, "cd");
    Require(end == chained + 4 && std::strcmp(chained, "abcd") == 0);
    Require(stpcpy_nid_postfix(end, "") == end && chained[5] == 'z');
    char shortBuffer[8];
    std::memset(shortBuffer, 'z', sizeof(shortBuffer));
    char* shortEnd = stpncpy_nid_postfix(shortBuffer, "ab", 5);
    Require(shortEnd == shortBuffer + 2);
    Require(shortBuffer[0] == 'a' && shortBuffer[1] == 'b');
    Require(shortBuffer[2] == '\0' && shortBuffer[3] == '\0' && shortBuffer[4] == '\0');
    Require(shortBuffer[5] == 'z' && shortBuffer[6] == 'z' && shortBuffer[7] == 'z');
    char equalBuffer[8];
    std::memset(equalBuffer, 'z', sizeof(equalBuffer));
    char* equalEnd = stpncpy_nid_postfix(equalBuffer, "abcde", 5);
    Require(equalEnd == equalBuffer + 5);
    Require(std::memcmp(equalBuffer, "abcde", 5) == 0);
    Require(equalBuffer[5] == 'z' && equalBuffer[6] == 'z' && equalBuffer[7] == 'z');
    char longerBuffer[8];
    std::memset(longerBuffer, 'z', sizeof(longerBuffer));
    char* longerEnd = stpncpy_nid_postfix(longerBuffer, "abcdefgh", 3);
    Require(longerEnd == longerBuffer + 3);
    Require(std::memcmp(longerBuffer, "abc", 3) == 0);
    Require(longerBuffer[3] == 'z' && longerBuffer[4] == 'z' && longerBuffer[5] == 'z' && longerBuffer[6] == 'z' && longerBuffer[7] == 'z');
    char zeroBuffer[8];
    std::memset(zeroBuffer, 'z', sizeof(zeroBuffer));
    const char originalZero[8] = {'z', 'z', 'z', 'z', 'z', 'z', 'z', 'z'};
    char* zeroEnd = stpncpy_nid_postfix(zeroBuffer, "test", 0);
    Require(zeroEnd == zeroBuffer);
    Require(std::memcmp(zeroBuffer, originalZero, sizeof(zeroBuffer)) == 0);
    Require(strncat_nid_postfix(buffer, "xyz", 2) == buffer);
    Require(std::strcmp(buffer, "xy") == 0);
    char transformed[8] = "zzzzzzz";
    Require(strxfrm_nid_postfix(transformed, "abc", sizeof(transformed)) == 3);
    Require(std::strcmp(transformed, "abc") == 0 && transformed[4] == 'z');
    std::memset(transformed, 'z', sizeof(transformed));
    Require(strxfrm_nid_postfix(transformed, "abcdefgh", 4) == 8);
    Require(std::memcmp(transformed, "abcd", 4) == 0 && transformed[4] == 'z');
    std::memset(transformed, 'z', sizeof(transformed));
    Require(strxfrm_nid_postfix(transformed, "abcdefg", sizeof(transformed)) == 7 && std::strcmp(transformed, "abcdefg") == 0);
    std::memset(transformed, 'z', sizeof(transformed));
    Require(strxfrm_nid_postfix(transformed, "abcdefgh", sizeof(transformed)) == 8 && std::memcmp(transformed, "abcdefgh", 8) == 0);
    std::memset(transformed, 'z', sizeof(transformed));
    Require(strxfrm_nid_postfix(transformed, "", sizeof(transformed)) == 0 && transformed[0] == '\0' && transformed[1] == 'z');
    Require(strxfrm_nid_postfix(transformed, "abc", 1) == 3 && transformed[0] == 'a' && transformed[1] == 'z');
    Require(strxfrm_nid_postfix(nullptr, "abc", 0) == 3);
    Require(strpbrk_nid_postfix(buffer, "ay") == buffer + 1);
    Require(strpbrk_nid_postfix(buffer, "") == nullptr);
    Require(strcspn_nid_postfix(buffer, "y") == 1);
    const auto inetAton = [](const char* text, const char* expected) {
        unsigned char address[4] = {0xA5, 0xA5, 0xA5, 0xA5};
        if (__inet_aton_nid_postfix(text, address) != 1) return false;
        char formatted[16];
        std::snprintf(formatted, sizeof(formatted), "%u.%u.%u.%u", address[0], address[1], address[2], address[3]);
        return std::strcmp(formatted, expected) == 0;
    };
    Require(inetAton("192.0.2.42", "192.0.2.42"));
    Require(inetAton("10.1.2", "10.1.0.2"));
    Require(inetAton("127.1", "127.0.0.1"));
    Require(inetAton("3232235777", "192.168.1.1"));
    Require(inetAton("0x7f.0.0.0x1", "127.0.0.1"));
    Require(inetAton("0377.0.0.010", "255.0.0.8"));
    Require(inetAton("1.2.3.4 trailing", "1.2.3.4"));
    Require(inetAton("1.2.3.4\n", "1.2.3.4"));
    Require(__inet_aton_nid_postfix("1.2.3.4", nullptr) == 1);
    errno = 71;
    Require(__inet_aton_nid_postfix("1.2.3.4", reinterpret_cast<void*>(0x10)) == 0 && errno == 71);
    const auto inetFaults = [](auto&& call) {
        errno = 71;
        try {
            call();
        } catch (const std::runtime_error& error) {
            const std::string message = error.what();
            return message.starts_with("__inet_aton_nid_postfix") && message.find("faults on") != std::string::npos && errno == 71;
        }
        return false;
    };
    unsigned char nullTextAddress[4] = {0xA5, 0xA5, 0xA5, 0xA5};
    Require(inetFaults([&] { __inet_aton_nid_postfix(nullptr, nullTextAddress); }));
    Require(nullTextAddress[0] == 0xA5 && nullTextAddress[3] == 0xA5);
    Require(inetFaults([] { __inet_addr_nid_postfix(nullptr); }));
    for (const char* invalid : {"", " 1.2.3.4", "1.2.3.4.5", "256.1.1.1", "1.2.3.256", "1.2.65536", "08", "1..2", "a.b.c.d",
             "1.2.3.4x", "0x", "1.2.3.", "-1"}) {
        unsigned char address[4] = {0xA5, 0xA5, 0xA5, 0xA5};
        Require(__inet_aton_nid_postfix(invalid, address) == 0);
        Require(address[0] == 0xA5 && address[3] == 0xA5);
        Require(__inet_addr_nid_postfix(invalid) == 0xffffffff);
    }
    const auto inetAddr = [](const char* text, std::array<unsigned char, 4> expected) {
        const std::uint32_t value = __inet_addr_nid_postfix(text);
        std::array<unsigned char, 4> bytes{};
        std::memcpy(bytes.data(), &value, sizeof(value));
        return bytes == expected;
    };
    Require(inetAddr("192.0.2.42", {192, 0, 2, 42}));
    Require(inetAddr("127.1", {127, 0, 0, 1}));
    Require(inetAddr("0x7f.0.0.0x1", {127, 0, 0, 1}));
    Require(inetAddr("0.0.0.0", {0, 0, 0, 0}));
    Require(inetAddr("255.255.255.255", {255, 255, 255, 255}));
    Require(inetAddr("4294967296", {0, 0, 0, 0}));
    Require(inetAddr("18446744073709551617", {0, 0, 0, 1}));
    char first[] = ",a,,b,";
    char second[] = "x:y";
    char* firstState = nullptr;
    char* secondState = nullptr;
    Require(std::strcmp(strtok_r_nid_postfix(first, ",", &firstState), "a") == 0);
    Require(firstState == first + 3);
    Require(std::strcmp(strtok_r_nid_postfix(second, ":", &secondState), "x") == 0);
    Require(secondState == second + 2);
    Require(std::strcmp(strtok_r_nid_postfix(nullptr, ",", &firstState), "b") == 0);
    Require(firstState == first + 6);
    Require(strtok_r_nid_postfix(nullptr, ",", &firstState) == nullptr);
    Require(firstState != nullptr && *firstState == '\0' && (std::less<>()(firstState, first) || !std::less<>()(firstState, first + sizeof(first))));
    char* const exhausted = firstState;
    Require(strtok_r_nid_postfix(nullptr, ",", &firstState) == nullptr && firstState == exhausted);
    Require(std::strcmp(strtok_r_nid_postfix(nullptr, "", &secondState), "y") == 0);
    Require(secondState == second + 3);
    char tokenEnd[8] = "last";
    char* finishedState = first;
    *__error_nid_postfix() = 77;
    Require(strtok_r_nid_postfix(tokenEnd, ",", &finishedState) == tokenEnd && finishedState == tokenEnd + 4);
    tokenEnd[4] = 'x';
    tokenEnd[5] = '\0';
    Require(strtok_r_nid_postfix(nullptr, ",", &finishedState) == tokenEnd + 4 && finishedState == tokenEnd + 5);
    for (const char* input : {"", ",", ",,,"}) {
        char noTokens[8];
        std::strcpy(noTokens, input);
        finishedState = first;
        Require(strtok_r_nid_postfix(noTokens, ",", &finishedState) == nullptr && finishedState == exhausted);
        Require(strtok_r_nid_postfix(nullptr, ",", &finishedState) == nullptr);
    }
    Require(*__error_nid_postfix() == 77);
    char hostTokens[] = "host:next";
    Require(std::strcmp(std::strtok(hostTokens, ":"), "host") == 0);
    char guestTokens[] = ",one,,two:three";
    Require(std::strcmp(strtok_nid_postfix(guestTokens, ","), "one") == 0);
    Require(std::strcmp(strtok_nid_postfix(nullptr, ":,"), "two") == 0);
    Require(std::strcmp(strtok_nid_postfix(nullptr, ""), "three") == 0);
    Require(strtok_nid_postfix(nullptr, ",") == nullptr);
    Require(strtok_nid_postfix(nullptr, ",") == nullptr);
    Require(std::strcmp(std::strtok(nullptr, ":"), "next") == 0);
    char fields[] = ",a,,b;c";
    char* cursor = fields;
    Require(strsep_nid_postfix(&cursor, ",;") == fields && fields[0] == '\0' && cursor == fields + 1);
    Require(std::strcmp(strsep_nid_postfix(&cursor, ",;"), "a") == 0);
    Require(std::strcmp(strsep_nid_postfix(&cursor, ",;"), "") == 0);
    Require(std::strcmp(strsep_nid_postfix(&cursor, ",;"), "b") == 0);
    char* last = cursor;
    Require(strsep_nid_postfix(&cursor, ",;") == last && std::strcmp(last, "c") == 0 && cursor == nullptr);
    Require(strsep_nid_postfix(&cursor, ",;") == nullptr && cursor == nullptr);
    char whole[] = "a,b";
    cursor = whole;
    Require(strsep_nid_postfix(&cursor, "") == whole && std::strcmp(whole, "a,b") == 0 && cursor == nullptr);
    char empty[] = "";
    cursor = empty;
    Require(strsep_nid_postfix(&cursor, ",") == empty && cursor == nullptr);
    const char text[] = "aABAbC";
    Require(strcasestr_nid_postfix(text, "ababc") == text + 1);
    Require(strcasestr_nid_postfix(text, "") == text);
    Require(strcasestr_nid_postfix(text, "abcdef") == nullptr);
    Require(strcasestr_nid_postfix("", "a") == nullptr);
    const char highBytes[] = {static_cast<char>(0xff), 'A', 0};
    Require(strcasestr_nid_postfix(highBytes, "a") == highBytes + 1);
    const char hay[] = "hello world";
    Require(memmem_nid_postfix(hay, 11, "world", 5) == hay + 6);
    Require(memmem_nid_postfix(hay, 11, "world", 0) == hay);
    Require(memmem_nid_postfix(hay, 5, "world", 5) == nullptr);
    Require(memmem_nid_postfix(hay, 11, "xyz", 3) == nullptr);
    std::uint32_t seed = 12345;
    const auto next = [&seed](std::uint32_t bound) {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 16) % bound;
    };
    for (int round = 0; round < 4000; ++round) {
        const std::uint32_t alphabet = 1 + next(3);
        unsigned char haystack[1536];
        unsigned char needle[40];
        const std::size_t haystackLength = next(2) == 0 ? next(64) : next(sizeof(haystack) + 1);
        const std::size_t needleLength = next(sizeof(needle) + 1);
        for (std::size_t i = 0; i < haystackLength; ++i) haystack[i] = static_cast<unsigned char>(next(alphabet) * 0x7f);
        for (std::size_t i = 0; i < needleLength; ++i) needle[i] = static_cast<unsigned char>(next(alphabet) * 0x7f);
        if (needleLength != 0 && needleLength <= haystackLength && next(2) == 0) {
            std::memcpy(haystack + next(static_cast<std::uint32_t>(haystackLength - needleLength + 1)), needle, needleLength);
        }
        const void* expected = needleLength == 0 ? haystack : nullptr;
        for (std::size_t i = 0; expected == nullptr && i + needleLength <= haystackLength; ++i) {
            if (std::memcmp(haystack + i, needle, needleLength) == 0) expected = haystack + i;
        }
        Require(memmem_nid_postfix(haystack, haystackLength, needle, needleLength) == expected);
    }
    for (int round = 0; round < 4000; ++round) {
        unsigned char word[4];
        const std::size_t wordLength = 1 + next(4);
        for (std::size_t i = 0; i < wordLength; ++i) word[i] = static_cast<unsigned char>(next(3));
        std::string needle;
        const std::size_t needleLength = 2 + next(60);
        for (std::size_t i = 0; i < needleLength; ++i) needle.push_back(static_cast<char>(word[i % wordLength]));
        needle.back() = static_cast<char>(next(4));
        std::string haystack;
        const std::size_t haystackLength = 300 + next(3000);
        while (haystack.size() < haystackLength) {
            if (next(64) == 0) {
                haystack += needle;
            } else if (next(16) == 0) {
                haystack.push_back(static_cast<char>(next(4)));
            } else {
                haystack.push_back(static_cast<char>(word[haystack.size() % wordLength]));
            }
        }
        const void* expected = nullptr;
        for (std::size_t i = 0; expected == nullptr && i + needle.size() <= haystack.size(); ++i) {
            if (std::memcmp(haystack.data() + i, needle.data(), needle.size()) == 0) expected = haystack.data() + i;
        }
        Require(memmem_nid_postfix(haystack.data(), haystack.size(), needle.data(), needle.size()) == expected);
    }
    for (int round = 0; round < 8000; ++round) {
        const bool adversarial = round % 2 == 1;
        char word[4];
        const std::size_t wordLength = 1 + next(4);
        for (std::size_t i = 0; i < wordLength; ++i) word[i] = static_cast<char>('a' + next(3));
        std::string needle;
        const std::size_t needleLength = 1 + next(adversarial ? 60 : 12);
        for (std::size_t i = 0; i < needleLength; ++i) needle.push_back(adversarial ? word[i % wordLength] : static_cast<char>('a' + next(1 + next(3))));
        if (adversarial) needle.back() = static_cast<char>('a' + next(4));
        std::string haystack;
        const std::size_t haystackLength = adversarial ? 300 + next(3000) : next(80);
        while (haystack.size() < haystackLength) {
            if (next(64) == 0) {
                haystack += needle;
            } else if (adversarial && next(16) != 0) {
                haystack.push_back(word[haystack.size() % wordLength]);
            } else {
                haystack.push_back(static_cast<char>('a' + next(4)));
            }
        }
        if (!haystack.empty() && next(4) == 0) haystack[next(static_cast<std::uint32_t>(haystack.size()))] = '\0';
        const std::size_t limit = next(static_cast<std::uint32_t>(haystack.size() + 2));
        const char* expected = nullptr;
        for (std::size_t i = 0; expected == nullptr && i < limit && haystack[i] != '\0' && needle.size() <= limit - i; ++i) {
            if (std::strncmp(haystack.c_str() + i, needle.c_str(), needle.size()) == 0) expected = haystack.c_str() + i;
        }
        Require(strnstr_nid_postfix(haystack.c_str(), needle.c_str(), limit) == expected);
    }
    std::string boundedHaystack(2000, 'a');
    boundedHaystack.push_back('b');
    const std::string tail = std::string(40, 'a') + "b";
    Require(memmem_nid_postfix(boundedHaystack.data(), boundedHaystack.size() - 1, tail.data(), tail.size()) == nullptr);
    Require(memmem_nid_postfix(boundedHaystack.data(), boundedHaystack.size(), tail.data(), tail.size()) == boundedHaystack.data() + boundedHaystack.size() - tail.size());
    std::string periodic(1 << 20, 'a');
    std::string periodicNeedle(1 << 12, 'a');
    periodicNeedle.back() = 'b';
    Require(memmem_nid_postfix(periodic.data(), periodic.size(), periodicNeedle.data(), periodicNeedle.size()) == nullptr);
    periodic.back() = 'b';
    Require(memmem_nid_postfix(periodic.data(), periodic.size(), periodicNeedle.data(), periodicNeedle.size()) == periodic.data() + periodic.size() - periodicNeedle.size());
    char dest[16] = {};
    Require(memccpy_nid_postfix(dest, "abc:def", ':', 8) == dest + 4);
    Require(std::memcmp(dest, "abc:", 4) == 0);
    Require(memccpy_nid_postfix(dest, "abcdef", ':', 6) == nullptr);
    Require(memccpy_nid_postfix(dest, "abcdef", ':', 0) == nullptr);
    const char safeA[] = "abcdef";
    const char safeB[] = "abcdeg";
    const char safeC[] = "abcdef";
    Require(timingsafe_memcmp_nid_postfix(safeA, safeC, 6) == 0);
    Require(timingsafe_memcmp_nid_postfix(safeA, safeB, 6) < 0);
    Require(timingsafe_memcmp_nid_postfix(safeB, safeA, 6) > 0);
    Require(timingsafe_memcmp_nid_postfix(safeA, safeB, 5) == 0);
    Require(timingsafe_memcmp_nid_postfix(safeA, safeB, 0) == 0);
    const unsigned char highA[] = {0x00, 0x80};
    const unsigned char highB[] = {0x00, 0x7f};
    Require(timingsafe_memcmp_nid_postfix(highA, highB, 2) > 0);
    Require(timingsafe_memcmp_nid_postfix(highB, highA, 2) < 0);
    const char safeD[] = "xbcdef";
    const char safeMid[] = "abxdef";
    Require(timingsafe_bcmp_nid_postfix(safeA, safeC, 6) == 0);
    Require(timingsafe_bcmp_nid_postfix(safeA, safeB, 6) != 0);
    Require(timingsafe_bcmp_nid_postfix(safeB, safeA, 6) != 0);
    Require(timingsafe_bcmp_nid_postfix(safeA, safeD, 6) != 0);
    Require(timingsafe_bcmp_nid_postfix(safeD, safeA, 6) != 0);
    Require(timingsafe_bcmp_nid_postfix(safeA, safeMid, 6) != 0);
    Require(timingsafe_bcmp_nid_postfix(safeMid, safeA, 6) != 0);
    Require(timingsafe_bcmp_nid_postfix(safeA, safeB, 5) == 0);
    Require(timingsafe_bcmp_nid_postfix(safeA, safeB, 0) == 0);
    Require(timingsafe_bcmp_nid_postfix(highA, highB, 2) != 0);
    Require(timingsafe_bcmp_nid_postfix(highB, highA, 2) != 0);
    Require(timingsafe_bcmp_nid_postfix(safeA, safeB, 6) == 1);
    Require(timingsafe_bcmp_nid_postfix(highA, highB, 2) == 1);
    char* const tokens[] = {const_cast<char*>("ro"), const_cast<char*>("rw"), const_cast<char*>("size"), const_cast<char*>("name"), nullptr};
    char options[] = "ro,size=1024,name=test,rw";
    cursor = options;
    char* value = nullptr;
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 0 && value == nullptr && cursor == options + 3);
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 2 && std::strcmp(value, "1024") == 0);
    Require(suboptarg_nid_postfix != nullptr && std::strcmp(suboptarg_nid_postfix, "size") == 0);
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 3 && std::strcmp(value, "test") == 0);
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 1 && value == nullptr && *cursor == '\0');
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == -1 && value == nullptr && *cursor == '\0');
    char emptyValue[] = "size=";
    cursor = emptyValue;
    value = nullptr;
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 2 && value != nullptr && *value == '\0' && *cursor == '\0');
    char unmatched[] = "unknown=val,ro";
    cursor = unmatched;
    value = nullptr;
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == -1 && std::strcmp(value, "val") == 0 && std::strcmp(cursor, "ro") == 0);
    Require(suboptarg_nid_postfix != nullptr && std::strcmp(suboptarg_nid_postfix, "unknown") == 0);
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 0 && value == nullptr && *cursor == '\0');
    Require(suboptarg_nid_postfix != nullptr && std::strcmp(suboptarg_nid_postfix, "ro") == 0);
    char leadingEqual[] = "=val,ro";
    cursor = leadingEqual;
    value = nullptr;
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == -1 && value == nullptr && std::strcmp(leadingEqual, "=val") == 0 && std::strcmp(cursor, "ro") == 0);
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 0 && value == nullptr && *cursor == '\0');
    char delimiters[] = " \t,,ro, \trw,, ";
    cursor = delimiters;
    value = nullptr;
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 0 && value == nullptr);
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == 1 && value == nullptr && *cursor == '\0');
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == -1 && value == nullptr);
    suboptarg_nid_postfix = options;
    Require(getsubopt_nid_postfix(nullptr, tokens, &value) == -1 && suboptarg_nid_postfix == nullptr);
    char* nullCursor = nullptr;
    suboptarg_nid_postfix = options;
    Require(getsubopt_nid_postfix(&nullCursor, tokens, &value) == -1 && suboptarg_nid_postfix == nullptr);
    char emptyStr[] = "";
    cursor = emptyStr;
    suboptarg_nid_postfix = options;
    Require(getsubopt_nid_postfix(&cursor, tokens, &value) == -1 && cursor == emptyStr && suboptarg_nid_postfix == nullptr);
    CheckSecureCopySizeLimits();
    CheckSecureStringSizeLimits();
    CheckConstraintHandlerCalls();
    char modeBuffer[12];
    std::memset(modeBuffer, '!', sizeof(modeBuffer));
    strmode_nid_postfix(0040755, modeBuffer);
    Require(std::memcmp(modeBuffer, "drwxr-xr-x ", 11) == 0 && modeBuffer[11] == '\0');
    strmode_nid_postfix(0100644, modeBuffer);
    Require(std::memcmp(modeBuffer, "-rw-r--r-- ", 11) == 0);
    strmode_nid_postfix(0120777, modeBuffer);
    Require(std::memcmp(modeBuffer, "lrwxrwxrwx ", 11) == 0);
    strmode_nid_postfix(0104755, modeBuffer);
    Require(std::memcmp(modeBuffer, "-rwsr-xr-x ", 11) == 0);
    strmode_nid_postfix(0104644, modeBuffer);
    Require(std::memcmp(modeBuffer, "-rwSr--r-- ", 11) == 0);
    strmode_nid_postfix(0106755, modeBuffer);
    Require(std::memcmp(modeBuffer, "-rwsr-sr-x ", 11) == 0);
    strmode_nid_postfix(0102644, modeBuffer);
    Require(std::memcmp(modeBuffer, "-rw-r-Sr-- ", 11) == 0);
    strmode_nid_postfix(0041777, modeBuffer);
    Require(std::memcmp(modeBuffer, "drwxrwxrwt ", 11) == 0);
    strmode_nid_postfix(0041666, modeBuffer);
    Require(std::memcmp(modeBuffer, "drw-rw-rwT ", 11) == 0);
    strmode_nid_postfix(0020000, modeBuffer);
    Require(modeBuffer[0] == 'c');
    strmode_nid_postfix(0060000, modeBuffer);
    Require(modeBuffer[0] == 'b');
    strmode_nid_postfix(0010000, modeBuffer);
    Require(modeBuffer[0] == 'p');
    strmode_nid_postfix(0140000, modeBuffer);
    Require(modeBuffer[0] == 's');
    strmode_nid_postfix(0160000, modeBuffer);
    Require(modeBuffer[0] == 'w');
    strmode_nid_postfix(0, modeBuffer);
    Require(std::memcmp(modeBuffer, "?--------- ", 11) == 0);
    *__error_nid_postfix() = 71;
    strmode_nid_postfix(0100644, reinterpret_cast<char*>(std::uintptr_t{0x10}));
    Require(*__error_nid_postfix() == 71);
    char modeRow[16];
    std::memset(modeRow, '!', sizeof(modeRow));
    strmode_nid_postfix(0106755, modeRow + 1);
    Require(modeRow[0] == '!' && std::memcmp(modeRow + 1, "-rwsr-sr-x ", 12) == 0 && modeRow[13] == '!');
    {
        GuardedBuffer output;
        char* const full = output.At<char>(sizeof(modeBuffer));
        strmode_nid_postfix(0100644, full);
        Require(std::memcmp(full, "-rw-r--r-- ", sizeof(modeBuffer)) == 0);
        for (std::size_t available = 1; available < sizeof(modeBuffer); ++available) {
            *__error_nid_postfix() = 71;
            strmode_nid_postfix(0040755, output.At<char>(available));
            Require(*__error_nid_postfix() == 71);
            Require(std::memcmp(full, "-rw-r--r-- ", sizeof(modeBuffer)) == 0);
        }
    }
    {
        auto rejects = [](auto&& call) {
            errno = 71;
            try {
                call();
            } catch (const std::runtime_error&) {
                Require(errno == 71);
                return;
            }
            Require(false);
        };
        const std::size_t pageSize =
#ifdef _WIN32
            4096;
#else
            static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
#endif
        void* roPage = nullptr;
        char* roCursor = nullptr;
#ifdef _WIN32
        roPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(roPage != nullptr);
#else
        roPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(roPage != MAP_FAILED);
#endif
        std::memcpy(roPage, "ro,rw", 6);
        roCursor = static_cast<char*>(roPage);
        auto* roPtrSlot = reinterpret_cast<char**>(static_cast<char*>(roPage) + 64);
        *roPtrSlot = roCursor;
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(roPage, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(roPage, pageSize, PROT_READ) == 0);
#endif
        char* const roTokens[] = {const_cast<char*>("ro"), const_cast<char*>("rw"), nullptr};
        char opts[] = "ro,rw";
        char* cur = opts;
        char* val = opts;
        auto* badPtr = reinterpret_cast<char*>(std::uintptr_t{0x10});
        auto* badPtrPtr = reinterpret_cast<char**>(std::uintptr_t{0x10});
        auto* badTokens = reinterpret_cast<char* const*>(std::uintptr_t{0x10});
        char* badTokArray[] = {badPtr, nullptr};
        rejects([&] { getsubopt_nid_postfix(badPtrPtr, roTokens, &val); });
        Require(val == opts);
        rejects([&] { getsubopt_nid_postfix(&badPtr, roTokens, &val); });
        Require(val == opts && badPtr == reinterpret_cast<char*>(std::uintptr_t{0x10}));
        rejects([&] { getsubopt_nid_postfix(&cur, roTokens, badPtrPtr); });
        Require(cur == opts && std::strcmp(opts, "ro,rw") == 0);
        rejects([&] { getsubopt_nid_postfix(&cur, badTokens, &val); });
        Require(cur == opts && val == opts && std::strcmp(opts, "ro,rw") == 0);
        rejects([&] { getsubopt_nid_postfix(&cur, badTokArray, &val); });
        Require(cur == opts && val == opts && std::strcmp(opts, "ro,rw") == 0);
        rejects([&] { getsubopt_nid_postfix(roPtrSlot, roTokens, &val); });
        Require(val == opts);
        rejects([&] { getsubopt_nid_postfix(&cur, roTokens, roPtrSlot); });
        Require(cur == opts && std::strcmp(opts, "ro,rw") == 0);
        char* roOptCur = roCursor;
        rejects([&] { getsubopt_nid_postfix(&roOptCur, roTokens, &val); });
        Require(roOptCur == roCursor && val == opts);

#ifdef _WIN32
        void* rwPage = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(rwPage != nullptr);
#else
        void* rwPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(rwPage != MAP_FAILED);
#endif
        struct SubOptState {
            char* cursor;
            char* value;
            char text[32];
        };
        char* const rwTokens[] = {const_cast<char*>("size"), const_cast<char*>("ro"), nullptr};
        auto* state = static_cast<SubOptState*>(rwPage);
        std::strcpy(state->text, "ro,rw");
        state->cursor = state->text;
        state->value = state->text;

        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(roPtrSlot);
        g_hostWriteBytes = sizeof(*roPtrSlot);
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        rejects([&] { getsubopt_nid_postfix(&state->cursor, roTokens, roPtrSlot); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(errno == 71 && g_hostWriteHits == 1);

        state->cursor = roCursor;
        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(roCursor + 2);
        g_hostWriteBytes = 1;
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        rejects([&] { getsubopt_nid_postfix(&state->cursor, roTokens, &state->value); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(errno == 71 && g_hostWriteHits == 1);

        std::strcpy(state->text, "size=1024,ro");
        state->cursor = state->text;
        state->value = nullptr;
        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(&state->value);
        g_hostWriteBytes = sizeof(state->value);
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        Require(getsubopt_nid_postfix(&state->cursor, rwTokens, &state->value) == 0);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(errno == EINVAL && g_hostWriteHits == 2);
        Require(state->value != nullptr && std::strcmp(state->value, "1024") == 0 && std::strcmp(state->cursor, "ro") == 0);
#ifndef _WIN32
        if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
            std::strcpy(state->text, "size=2048,ro");
            state->cursor = state->text;
            state->value = nullptr;
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(rwPage, pageSize);
            if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage), pageSize)) {
                const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage), pageSize, ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage), pageSize, ignore, nullptr);
                Require(getsubopt_nid_postfix(&state->cursor, rwTokens, &state->value) == 0);
                Require(state->value != nullptr && std::strcmp(state->value, "2048") == 0 && std::strcmp(state->cursor, "ro") == 0);
            }
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(rwPage, pageSize);
        }
#endif
#ifdef _WIN32
        VirtualFree(rwPage, 0, MEM_RELEASE);
        VirtualFree(roPage, 0, MEM_RELEASE);
#else
        munmap(rwPage, pageSize);
        munmap(roPage, pageSize);
#endif
    }
    return CheckMemcpyOverlap() ? 0 : 1;
}
