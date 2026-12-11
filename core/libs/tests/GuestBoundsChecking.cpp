#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {

extern FileStream* __stdinp_nid_postfix;
}

namespace {

constexpr std::size_t failed = static_cast<std::size_t>(-1);
constexpr std::size_t tooLarge = std::size_t{1} << 61;

int constraintCalls = 0;
int constraintError = 0;
std::string constraintMessage;

void APS5_VABI RecordConstraint(const char* message, void* pointer, int error) {
    ++constraintCalls;
    constraintMessage = message;
    constraintError = error;
    if (pointer != nullptr) {
        std::fprintf(stderr, "constraint handler received a non-null pointer\n");
        std::abort();
    }
}

void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

void RequireViolation(int before, const char* message, int error) {
    if (constraintCalls != before + 1 || constraintMessage != message || constraintError != error) {
        std::fprintf(stderr, "expected one \"%s\" violation, got %d calls (last \"%s\")\n", message, constraintCalls - before, constraintMessage.c_str());
        std::abort();
    }
}

int APS5_VABI CompareInts(const void* left, const void* right, void* context) {
    ++*static_cast<int*>(context);
    const int a = *static_cast<const int*>(left);
    const int b = *static_cast<const int*>(right);
    return (a > b) - (a < b);
}

std::basic_string<std::uint16_t> Wide(const char* text) {
    std::basic_string<std::uint16_t> wide;
    while (*text) wide.push_back(static_cast<unsigned char>(*text++));
    return wide;
}

class Pages {
    unsigned char* allocation = nullptr;
    std::size_t size = 0;

public:
    Pages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        allocation = static_cast<unsigned char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(allocation != nullptr, "allocate guard pages");
        DWORD previous = 0;
        Require(VirtualProtect(allocation + size, size, PAGE_NOACCESS, &previous) != 0, "protect guard page");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "page size");
        size = static_cast<std::size_t>(page);
        allocation = static_cast<unsigned char*>(mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(allocation != MAP_FAILED, "allocate guard pages");
        Require(mprotect(allocation + size, size, PROT_NONE) == 0, "protect guard page");
#endif
        std::memset(allocation, 0xa5, size);
        char value = 0;
        Require(!GuestCopyIn_nid_no_patch(&value, allocation + size, 1), "qualify unreadable page");
        Require(!GuestCopyOut_nid_no_patch(allocation + size, &value, 1), "qualify unwritable page");
    }

    ~Pages() {
#ifdef _WIN32
        Require(VirtualFree(allocation, 0, MEM_RELEASE) != 0, "release guard pages");
#else
        Require(munmap(allocation, size * 2) == 0, "release guard pages");
#endif
    }

    unsigned char* Begin() { return allocation; }
    unsigned char* End() { return allocation + size; }

    void ProtectReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(allocation, size, PAGE_READONLY, &previous) != 0, "protect read-only page");
#else
        Require(mprotect(allocation, size, PROT_READ) == 0, "protect read-only page");
#endif
    }

    void ProtectReadWrite() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(allocation, size, PAGE_READWRITE, &previous) != 0, "protect read-write page");
#else
        Require(mprotect(allocation, size, PROT_READ | PROT_WRITE) == 0, "protect read-write page");
#endif
    }
};

void CheckBsearch() {
    const int values[] = {1, 3, 3, 3, 5, 7, 9};
    int calls = 0;
    const int key = 3;
    Require(bsearch_s_nid_postfix(&key, values, 7, sizeof(int), CompareInts, &calls) == &values[3] && calls == 1,
        "bsearch_s did not probe the middle element first");
    const int missing = 4;
    calls = 0;
    Require(bsearch_s_nid_postfix(&missing, values, 7, sizeof(int), CompareInts, &calls) == nullptr && calls == 3,
        "bsearch_s found a missing key");
    const int last = 9;
    Require(bsearch_s_nid_postfix(&last, values, 7, sizeof(int), CompareInts, &calls) == &values[6], "bsearch_s missed the last element");
    int before = constraintCalls;
    Require(bsearch_s_nid_postfix(nullptr, nullptr, 0, sizeof(int), nullptr, nullptr) == nullptr && constraintCalls == before,
        "bsearch_s reported an empty array");
    Require(bsearch_s_nid_postfix(nullptr, values, 7, sizeof(int), CompareInts, &calls) == nullptr, "bsearch_s accepted a null key");
    RequireViolation(before, "bsearch_s: bad argument", 22);
    before = constraintCalls;
    Require(bsearch_s_nid_postfix(&key, values, 0, tooLarge, CompareInts, &calls) == nullptr, "bsearch_s accepted an oversized element");
    RequireViolation(before, "bsearch_s: bad argument", 22);
    struct ZeroStrideCase { std::size_t count; int lessCalls; int greaterCalls; };
    const ZeroStrideCase zeroStrideCases[] = {{0, 0, 0}, {1, 1, 1}, {2, 2, 1}, {3, 2, 2}, {4, 3, 2}, {7, 3, 3}, {8, 4, 3}, {15, 4, 4}, {16, 5, 4}, {1023, 10, 10}, {1024, 11, 10}, {tooLarge - 1, 61, 61}};
    for (const auto& entry : zeroStrideCases) for (const int zeroKey : {0, 1, 2}) {
        before = constraintCalls;
        calls = 0;
        *__error_nid_postfix() = 97;
        void* result = bsearch_s_nid_postfix(&zeroKey, values, entry.count, 0, CompareInts, &calls);
        const void* expected = entry.count != 0 && zeroKey == 1 ? values : nullptr;
        const int expectedCalls = zeroKey == 0 ? entry.lessCalls : zeroKey == 2 ? entry.greaterCalls : entry.count != 0;
        Require(result == expected && calls == expectedCalls, "bsearch_s zero stride result or comparison count");
        Require(constraintCalls == before && *__error_nid_postfix() == 97, "bsearch_s zero stride invoked a constraint or changed errno");
    }
    before = constraintCalls;
    calls = 0;
    Require(bsearch_s_nid_postfix(&key, values, tooLarge, 0, CompareInts, &calls) == nullptr && calls == 0, "bsearch_s searched an oversized count");
    RequireViolation(before, "bsearch_s: bad argument", 22);
    calls = 0;
    Require(bsearch_s_nid_postfix(&values[0], values, 1, tooLarge - 1, CompareInts, &calls) == values && calls == 1, "bsearch_s rejected an RSIZE_MAX element size");
    before = constraintCalls;
    Require(bsearch_s_nid_postfix(nullptr, values, 7, 0, CompareInts, &calls) == nullptr, "bsearch_s zero stride accepted a null key");
    RequireViolation(before, "bsearch_s: bad argument", 22);
    before = constraintCalls;
    calls = 0;
    constexpr std::size_t twoToThe32 = std::size_t{1} << 32;
    Require(bsearch_s_nid_postfix(&key, values, twoToThe32, twoToThe32, CompareInts, &calls) == nullptr && calls == 0,
        "bsearch_s searched a count times size product past SIZE_MAX");
    RequireViolation(before, "bsearch_s: bad argument", 22);
}

void CheckWcstok() {
    auto text = Wide(",,ab;c,,;");
    const auto delimiters = Wide(",;");
    std::size_t remaining = text.size() + 1;
    std::uint16_t* context = nullptr;
    std::uint16_t* token = wcstok_s_nid_postfix(text.data(), &remaining, delimiters.c_str(), &context);
    Require(token == text.data() + 2 && token[0] == 'a' && token[1] == 'b' && token[2] == 0 && remaining == 5 && context == text.data() + 5,
        "wcstok_s did not return the first token");
    token = wcstok_s_nid_postfix(nullptr, &remaining, delimiters.c_str(), &context);
    Require(token == text.data() + 5 && token[1] == 0 && remaining == 3 && context == text.data() + 7, "wcstok_s did not return the second token");
    token = wcstok_s_nid_postfix(nullptr, &remaining, delimiters.c_str(), &context);
    Require(token == nullptr && remaining == 1 && context == text.data() + 9, "wcstok_s did not stop at the end of the string");

    int before = constraintCalls;
    auto unterminated = Wide("abc");
    remaining = 2;
    Require(wcstok_s_nid_postfix(unterminated.data(), &remaining, delimiters.c_str(), &context) == nullptr, "wcstok_s read past s1max");
    RequireViolation(before, "wcstok_s: missing delimiter", 22);
    before = constraintCalls;
    auto separators = Wide(",,,x");
    remaining = 3;
    Require(wcstok_s_nid_postfix(separators.data(), &remaining, delimiters.c_str(), &context) == nullptr, "wcstok_s skipped past s1max");
    RequireViolation(before, "wcstok_s: missing token", 22);
    before = constraintCalls;
    remaining = 0;
    Require(wcstok_s_nid_postfix(separators.data(), &remaining, delimiters.c_str(), &context) == nullptr, "wcstok_s accepted a zero s1max");
    RequireViolation(before, "wcstok_s: missing token", 22);
    before = constraintCalls;
    context = nullptr;
    remaining = 4;
    Require(wcstok_s_nid_postfix(nullptr, &remaining, delimiters.c_str(), &context) == nullptr, "wcstok_s accepted a null context string");
    RequireViolation(before, "wcstok_s: bad argument", 22);

    Pages pages;
    auto checkBadPointer = [&](auto&& fn, const char* msg) {
        const int prevCalls = constraintCalls;
        errno = 73;
        *__error_nid_postfix() = 73;
        Require(fn() == nullptr, msg);
        RequireViolation(prevCalls, "wcstok_s: bad argument", 22);
        Require(errno == 73 && *__error_nid_postfix() == 73, msg);
    };

    auto writableText = Wide("ab,c");
    std::size_t writableRemaining = writableText.size() + 1;
    std::uint16_t* writableContext = writableText.data();
    auto* const guardSize = reinterpret_cast<std::size_t*>(pages.End());
    auto* const guardContext = reinterpret_cast<std::uint16_t**>(pages.End());
    auto* const guardChars = reinterpret_cast<std::uint16_t*>(pages.End());

    checkBadPointer([&] {
        return wcstok_s_nid_postfix(writableText.data(), guardSize, delimiters.c_str(), &writableContext);
    }, "wcstok_s accepted a guard remaining pointer");
    checkBadPointer([&] {
        return wcstok_s_nid_postfix(writableText.data(), reinterpret_cast<std::size_t*>(0x10), delimiters.c_str(), &writableContext);
    }, "wcstok_s accepted an unmapped remaining pointer");
    checkBadPointer([&] {
        writableRemaining = writableText.size() + 1;
        return wcstok_s_nid_postfix(nullptr, &writableRemaining, delimiters.c_str(), guardContext);
    }, "wcstok_s accepted an unreadable context pointer");
    checkBadPointer([&] {
        writableRemaining = writableText.size() + 1;
        return wcstok_s_nid_postfix(writableText.data(), &writableRemaining, guardChars, &writableContext);
    }, "wcstok_s accepted a guard delimiters pointer");
    checkBadPointer([&] {
        writableRemaining = writableText.size() + 1;
        return wcstok_s_nid_postfix(guardChars, &writableRemaining, delimiters.c_str(), &writableContext);
    }, "wcstok_s accepted a guard string pointer");

    auto* const partialDelim = reinterpret_cast<std::uint16_t*>(pages.End() - sizeof(std::uint16_t));
    partialDelim[0] = ',';
    checkBadPointer([&] {
        writableRemaining = writableText.size() + 1;
        return wcstok_s_nid_postfix(writableText.data(), &writableRemaining, partialDelim, &writableContext);
    }, "wcstok_s read delimiters past a page boundary");

    auto* const partialStr = reinterpret_cast<std::uint16_t*>(pages.End() - 2 * sizeof(std::uint16_t));
    partialStr[0] = 'a';
    partialStr[1] = 'b';
    checkBadPointer([&] {
        writableRemaining = 8;
        return wcstok_s_nid_postfix(partialStr, &writableRemaining, delimiters.c_str(), &writableContext);
    }, "wcstok_s read string past a page boundary");

    auto* const roStr = reinterpret_cast<std::uint16_t*>(pages.Begin());
    const auto withDelim = Wide("ab,c");
    std::memcpy(roStr, withDelim.c_str(), (withDelim.size() + 1) * sizeof(std::uint16_t));
    pages.ProtectReadOnly();
    writableRemaining = withDelim.size() + 1;
    writableContext = nullptr;
    checkBadPointer([&] {
        return wcstok_s_nid_postfix(roStr, &writableRemaining, delimiters.c_str(), &writableContext);
    }, "wcstok_s accepted a read-only string containing a delimiter");
    Require(writableRemaining == withDelim.size() + 1 && writableContext == nullptr, "wcstok_s mutated outputs on read-only string failure");

    pages.ProtectReadWrite();
    const auto noDelim = Wide("ab");
    std::memcpy(roStr, noDelim.c_str(), (noDelim.size() + 1) * sizeof(std::uint16_t));
    pages.ProtectReadOnly();
    writableRemaining = noDelim.size() + 1;
    writableContext = nullptr;
    before = constraintCalls;
    errno = 73;
    *__error_nid_postfix() = 73;
    Require(wcstok_s_nid_postfix(roStr, &writableRemaining, delimiters.c_str(), &writableContext) == roStr &&
                writableRemaining == 1 && writableContext == roStr + 2 && constraintCalls == before &&
                errno == 73 && *__error_nid_postfix() == 73,
        "wcstok_s failed on a read-only string without a delimiter");

    pages.ProtectReadWrite();
    auto* const roRemaining = reinterpret_cast<std::size_t*>(pages.Begin());
    *roRemaining = writableText.size() + 1;
    pages.ProtectReadOnly();
    writableText = Wide("ab,c");
    writableContext = nullptr;
    checkBadPointer([&] {
        return wcstok_s_nid_postfix(writableText.data(), roRemaining, delimiters.c_str(), &writableContext);
    }, "wcstok_s accepted a read-only remaining pointer");
    Require(writableText[2] == ',' && writableContext == nullptr, "wcstok_s modified string or context on read-only remaining failure");

    pages.ProtectReadWrite();
    auto** const roContext = reinterpret_cast<std::uint16_t**>(pages.Begin());
    *roContext = writableText.data();
    pages.ProtectReadOnly();
    writableText = Wide("ab,c");
    writableRemaining = writableText.size() + 1;
    checkBadPointer([&] {
        return wcstok_s_nid_postfix(writableText.data(), &writableRemaining, delimiters.c_str(), roContext);
    }, "wcstok_s accepted a read-only context pointer");
    Require(writableText[2] == ',' && writableRemaining == writableText.size() + 1, "wcstok_s modified string or remaining on read-only context failure");

    pages.ProtectReadWrite();
    *roRemaining = 2;
    pages.ProtectReadOnly();
    auto missingDelimText = Wide("abcd");
    writableContext = nullptr;
    checkBadPointer([&] {
        return wcstok_s_nid_postfix(missingDelimText.data(), roRemaining, delimiters.c_str(), &writableContext);
    }, "wcstok_s accepted a read-only remaining pointer on missing delimiter");
    Require(writableContext == nullptr && *roRemaining == 2, "wcstok_s mutated state on read-only missing-delimiter failure");

    auto duplicateText = Wide("ab,c;d");
    const auto repeatedDelims = Wide((std::string(200, ',') + std::string(100, ';')).c_str());
    writableRemaining = duplicateText.size() + 1;
    writableContext = nullptr;
    token = wcstok_s_nid_postfix(duplicateText.data(), &writableRemaining, repeatedDelims.c_str(), &writableContext);
    Require(token == duplicateText.data() && token[0] == 'a' && token[1] == 'b' && token[2] == 0 && writableRemaining == 4 && writableContext == duplicateText.data() + 3,
        "wcstok_s failed with repeated duplicate delimiters");
}

void CheckMemset() {
    unsigned char bytes[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    Require(memset_s_nid_postfix(bytes, sizeof(bytes), 9, 4) == 0 && bytes[0] == 9 && bytes[3] == 9 && bytes[4] == 5, "memset_s did not fill count bytes");
    Require(memset_s_nid_postfix(bytes, 0, 7, 0) == 0 && bytes[0] == 9, "memset_s rejected an empty fill");
    Require(memset_s_nid_postfix(bytes, tooLarge - 1, 6, 1) == 0 && bytes[0] == 6 && bytes[1] == 9, "memset_s rejected the largest size");
    struct Violation {
        bool null;
        std::size_t size;
        std::size_t count;
    };
    constexpr Violation violations[] = {{false, 4, 8}, {false, 0, 1}, {true, 8, 4}, {true, 0, 0}, {false, tooLarge, 4}, {false, 8, tooLarge}, {false, SIZE_MAX, 0}};
    for (const auto& violation : violations) {
        unsigned char sentinel[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        const int before = constraintCalls;
        Require(memset_s_nid_postfix(violation.null ? nullptr : sentinel, violation.size, 0, violation.count) == 34, "memset_s accepted a violation");
        RequireViolation(before, "memset_s: bad destination argument", 34);
        Require(sentinel[0] == 1 && sentinel[7] == 8, "memset_s wrote on a violation");
    }
}

void CheckStrtok() {
    char text[] = ",,ab;c,,;";
    std::size_t remaining = sizeof(text);
    char* context = nullptr;
    char* token = strtok_s_nid_postfix(text, &remaining, ",;", &context);
    Require(token == text + 2 && std::strcmp(token, "ab") == 0 && remaining == 5 && context == text + 5, "strtok_s did not return the first token");
    token = strtok_s_nid_postfix(nullptr, &remaining, ",;", &context);
    Require(token == text + 5 && std::strcmp(token, "c") == 0 && remaining == 3 && context == text + 7, "strtok_s did not return the second token");
    token = strtok_s_nid_postfix(nullptr, &remaining, ",;", &context);
    Require(token == nullptr && remaining == 1 && context == text + 9, "strtok_s did not stop at the end of the string");

    int before = constraintCalls;
    char unterminated[] = "abc";
    remaining = 2;
    Require(strtok_s_nid_postfix(unterminated, &remaining, ",;", &context) == nullptr, "strtok_s read past s1max");
    RequireViolation(before, "strtok_s: missing delimiter", 22);
    before = constraintCalls;
    char separators[] = ",,,x";
    remaining = 3;
    Require(strtok_s_nid_postfix(separators, &remaining, ",;", &context) == nullptr, "strtok_s skipped past s1max");
    RequireViolation(before, "strtok_s: missing token", 22);
    before = constraintCalls;
    remaining = 0;
    Require(strtok_s_nid_postfix(separators, &remaining, ",;", &context) == nullptr, "strtok_s accepted a zero s1max");
    RequireViolation(before, "strtok_s: missing token", 22);
    before = constraintCalls;
    remaining = tooLarge;
    Require(strtok_s_nid_postfix(separators, &remaining, ",;", &context) == nullptr, "strtok_s accepted an oversized s1max");
    RequireViolation(before, "strtok_s: bad argument", 22);
    before = constraintCalls;
    context = nullptr;
    remaining = 4;
    Require(strtok_s_nid_postfix(nullptr, &remaining, ",;", &context) == nullptr, "strtok_s accepted a null context string");
    RequireViolation(before, "strtok_s: bad argument", 22);
    before = constraintCalls;
    Require(strtok_s_nid_postfix(separators, &remaining, nullptr, &context) == nullptr, "strtok_s accepted null delimiters");
    RequireViolation(before, "strtok_s: bad argument", 22);
    before = constraintCalls;
    Require(strtok_s_nid_postfix(separators, nullptr, ",;", &context) == nullptr, "strtok_s accepted a null s1max");
    RequireViolation(before, "strtok_s: bad argument", 22);
    before = constraintCalls;
    Require(strtok_s_nid_postfix(separators, &remaining, ",;", nullptr) == nullptr && remaining == 4, "strtok_s accepted a null ptr");
    RequireViolation(before, "strtok_s: bad argument", 22);
    before = constraintCalls;
    char exact[] = "ab,";
    remaining = 2;
    context = nullptr;
    Require(strtok_s_nid_postfix(exact, &remaining, ",;", &context) == nullptr && remaining == 2 && context == nullptr, "strtok_s accepted a token that fills s1max");
    RequireViolation(before, "strtok_s: missing delimiter", 22);
    before = constraintCalls;
    char largest[] = ",x";
    remaining = tooLarge - 1;
    Require(strtok_s_nid_postfix(largest, &remaining, ",;", &context) == largest + 1 && remaining == tooLarge - 3 && context == largest + 2 && constraintCalls == before, "strtok_s rejected the largest s1max");
    remaining = 3;
    Require(strtok_s_nid_postfix(separators, &remaining, ",;", &context) == nullptr && remaining == 3 && context == largest + 2, "strtok_s changed its state on a missing token");
    RequireViolation(before, "strtok_s: missing token", 22);
}

void CheckWideToMultibyte() {
    int status = 7;
    char bytes[4] = {'x', 'x', 'x', 'x'};
    Require(wctomb_s_nid_postfix(&status, bytes, sizeof(bytes), 'A') == 0 && status == 1 && bytes[0] == 'A', "wctomb_s did not convert");
    Require(wctomb_s_nid_postfix(&status, bytes, sizeof(bytes), 0x263a) == 0 && status == 3 && std::memcmp(bytes, "\xE2\x98\xBA", 3) == 0,
        "wctomb_s did not convert U+263A to UTF-8");
    std::memset(bytes, 'x', sizeof(bytes));
    status = 7;
    int smallBefore = constraintCalls;
    Require(wctomb_s_nid_postfix(&status, bytes, 2, 0x263a) == 34 && status == 7 && std::memcmp(bytes, "xxxx", 4) == 0,
        "wctomb_s wrote past a two-byte buffer");
    RequireViolation(smallBefore, "wctomb_s: buffer too small", 34);
    Require(wctomb_s_nid_postfix(&status, nullptr, 0, 'A') == 0 && status == 0, "wctomb_s reported state dependence");
    status = 7;
    int before = constraintCalls;
    Require(wctomb_s_nid_postfix(&status, bytes, 0, 'A') == 34 && status == 7, "wctomb_s wrote into a zero-size buffer");
    RequireViolation(before, "wctomb_s: buffer too small", 34);
    before = constraintCalls;
    Require(wctomb_s_nid_postfix(nullptr, bytes, sizeof(bytes), 'A') == 22, "wctomb_s accepted a null status");
    RequireViolation(before, "wctomb_s: bad argument", 22);
    before = constraintCalls;
    Require(wctomb_s_nid_postfix(reinterpret_cast<int*>(0x10), bytes, sizeof(bytes), 'A') == 22, "wctomb_s accepted an unwritable status");
    RequireViolation(before, "wctomb_s: bad argument", 22);
    status = 7;
    before = constraintCalls;
    Require(wctomb_s_nid_postfix(&status, reinterpret_cast<char*>(0x10), sizeof(bytes), 'A') == 22 && status == 7, "wctomb_s accepted an unwritable buffer");
    RequireViolation(before, "wctomb_s: bad argument", 22);

    unsigned char state[128]{};
    std::size_t result = 7;
    Require(wcrtomb_s_nid_postfix(&result, bytes, sizeof(bytes), 'B', state) == 0 && result == 1 && bytes[0] == 'B', "wcrtomb_s did not convert");
    Require(wcrtomb_s_nid_postfix(&result, nullptr, 0, 'B', state) == 0 && result == 1, "wcrtomb_s did not measure the reset sequence");
    Require(wcrtomb_s_nid_postfix(&result, bytes, sizeof(bytes), 0x263a, state) == 0 && result == 3 && std::memcmp(bytes, "\xE2\x98\xBA", 3) == 0,
        "wcrtomb_s did not convert U+263A to UTF-8");
    std::memset(bytes, 'x', sizeof(bytes));
    before = constraintCalls;
    Require(wcrtomb_s_nid_postfix(&result, bytes, 2, 0x263a, state) == 34 && result == failed && bytes[0] == 0 && std::memcmp(bytes + 1, "xxx", 3) == 0,
        "wcrtomb_s wrote past a two-byte buffer");
    RequireViolation(before, "wcrtomb_s: buffer too small", 34);
    before = constraintCalls;
    bytes[0] = 'x';
    Require(wcrtomb_s_nid_postfix(&result, bytes, sizeof(bytes), 'B', nullptr) == 22 && result == failed && bytes[0] == 0, "wcrtomb_s accepted a null state");
    RequireViolation(before, "wcrtomb_s: bad argument", 22);
    before = constraintCalls;
    Require(wcrtomb_s_nid_postfix(reinterpret_cast<std::size_t*>(0x10), bytes, sizeof(bytes), 'B', state) == 22, "wcrtomb_s accepted an unwritable result");
    RequireViolation(before, "wcrtomb_s: bad argument", 22);
    result = 7;
    before = constraintCalls;
    Require(wcrtomb_s_nid_postfix(&result, reinterpret_cast<char*>(0x10), sizeof(bytes), 'B', state) == 22 && result == failed, "wcrtomb_s accepted an unwritable buffer");
    RequireViolation(before, "wcrtomb_s: bad argument", 22);
    before = constraintCalls;
    bytes[0] = 'x';
    Require(wcrtomb_s_nid_postfix(&result, bytes, 0, 'B', state) == 22 && result == failed && bytes[0] == 'x', "wcrtomb_s accepted a zero-size buffer");
    RequireViolation(before, "wcrtomb_s: bad argument", 22);
}

void CheckMultibyteToWide() {
    std::uint16_t wide[8];
    std::size_t result = 0;
    Require(mbstowcs_s_nid_postfix(&result, nullptr, 0, "hello", 0) == 0 && result == 5, "mbstowcs_s did not count the characters");
    Require(mbstowcs_s_nid_postfix(&result, wide, 8, "hello", 8) == 0 && result == 5 && wide[0] == 'h' && wide[4] == 'o' && wide[5] == 0,
        "mbstowcs_s did not convert the string");
    Require(mbstowcs_s_nid_postfix(&result, wide, 8, "hello", 3) == 0 && result == 3 && wide[2] == 'l' && wide[3] == 0,
        "mbstowcs_s did not stop at len");
    wide[0] = 'x';
    Require(mbstowcs_s_nid_postfix(&result, wide, 8, "hello", 0) == 0 && result == 0 && wide[0] == 0, "mbstowcs_s did not handle a zero len");
    int before = constraintCalls;
    wide[0] = 'x';
    Require(mbstowcs_s_nid_postfix(&result, wide, 5, "hello", 8) == 34 && result == failed && wide[0] == 0, "mbstowcs_s overflowed the buffer");
    RequireViolation(before, "mbstowcs_s: buffer overflow", 34);
    Require(wide[1] == 'e' && wide[4] == 'o', "mbstowcs_s did not keep the converted characters after an overflow");
    before = constraintCalls;
    wide[0] = 'x';
    Require(mbstowcs_s_nid_postfix(&result, wide, 8, nullptr, 8) == 22 && result == failed && wide[0] == 0, "mbstowcs_s accepted a null source");
    RequireViolation(before, "mbstowcs_s: bad argument", 22);
    before = constraintCalls;
    Require(mbstowcs_s_nid_postfix(reinterpret_cast<std::size_t*>(0x10), wide, 8, "hello", 8) == 22, "mbstowcs_s accepted an unwritable result");
    RequireViolation(before, "mbstowcs_s: bad argument", 22);
    result = 7;
    before = constraintCalls;
    Require(mbstowcs_s_nid_postfix(&result, reinterpret_cast<std::uint16_t*>(0x10), 8, "hello", 8) == 22 && result == failed, "mbstowcs_s accepted an unwritable buffer");
    RequireViolation(before, "mbstowcs_s: bad argument", 22);
    std::uint16_t longWide[400];
    std::memset(longWide, 0x5a, sizeof(longWide));
    const std::string longText(300, 'x');
    Require(mbstowcs_s_nid_postfix(&result, longWide, 400, longText.c_str(), 399) == 0 && result == 300 && longWide[0] == 'x' && longWide[299] == 'x' &&
                longWide[300] == 0 && longWide[301] == 0x5a5a,
        "mbstowcs_s did not convert a long string");

    unsigned char state[128]{};
    const char* source = "world";
    Require(mbsrtowcs_s_nid_postfix(&result, nullptr, 0, &source, 0, state) == 0 && result == 5 && std::strcmp(source, "world") == 0,
        "mbsrtowcs_s did not count the characters");
    Require(mbsrtowcs_s_nid_postfix(&result, wide, 8, &source, 8, state) == 0 && result == 5 && wide[4] == 'd' && wide[5] == 0 && source == nullptr,
        "mbsrtowcs_s did not convert the string");
    const char* text = "world";
    source = text;
    Require(mbsrtowcs_s_nid_postfix(&result, wide, 8, &source, 2, state) == 0 && result == 2 && wide[2] == 0 && source == text + 2,
        "mbsrtowcs_s did not stop at len");
    before = constraintCalls;
    source = text;
    Require(mbsrtowcs_s_nid_postfix(&result, wide, 3, &source, 8, state) == 34 && result == failed && wide[0] == 0 && source == text + 3,
        "mbsrtowcs_s overflowed the buffer");
    RequireViolation(before, "mbsrtowcs_s: buffer too small", 34);
    Require(wide[1] == 'o' && wide[2] == 'r', "mbsrtowcs_s did not keep the converted characters after an overflow");
    const char* longSource = longText.c_str();
    std::memset(longWide, 0x5a, sizeof(longWide));
    Require(mbsrtowcs_s_nid_postfix(&result, longWide, 400, &longSource, 399, state) == 0 && result == 300 && longSource == nullptr && longWide[299] == 'x' &&
                longWide[300] == 0 && longWide[301] == 0x5a5a,
        "mbsrtowcs_s did not convert a long string");
    before = constraintCalls;
    source = nullptr;
    Require(mbsrtowcs_s_nid_postfix(&result, wide, 8, &source, 8, state) == 22 && result == failed, "mbsrtowcs_s accepted a null source string");
    RequireViolation(before, "mbsrtowcs_s: bad argument", 22);
    before = constraintCalls;
    source = text;
    Require(mbsrtowcs_s_nid_postfix(&result, wide, tooLarge, &source, 8, state) == 22 && result == failed, "mbsrtowcs_s accepted an oversized buffer");
    RequireViolation(before, "mbsrtowcs_s: bad argument", 22);
    result = 7;
    before = constraintCalls;
    Require(mbsrtowcs_s_nid_postfix(&result, wide, 8, reinterpret_cast<const char**>(0x10), 8, state) == 22 && result == failed, "mbsrtowcs_s accepted an unreadable source pointer");
    RequireViolation(before, "mbsrtowcs_s: bad argument", 22);
    result = 7;
    before = constraintCalls;
    source = text;
    Require(mbsrtowcs_s_nid_postfix(&result, reinterpret_cast<std::uint16_t*>(0x10), 8, &source, 8, state) == 22 && result == failed, "mbsrtowcs_s accepted an unwritable buffer");
    RequireViolation(before, "mbsrtowcs_s: bad argument", 22);
    before = constraintCalls;
    source = text;
    Require(mbsrtowcs_s_nid_postfix(reinterpret_cast<std::size_t*>(0x10), wide, 8, &source, 8, state) == 22, "mbsrtowcs_s accepted an unwritable result");
    RequireViolation(before, "mbsrtowcs_s: bad argument", 22);
    const char multibyteText[] = "\xC3\xA9x";
    const char* multibyte = multibyteText;
    Require(mbstowcs_s_nid_postfix(&result, nullptr, 0, multibyte, 0) == 0 && result == 2, "mbstowcs_s did not count a multibyte string");
    std::memset(wide, 0x5a, sizeof(wide));
    Require(mbstowcs_s_nid_postfix(&result, wide, 8, multibyte, 8) == 0 && result == 2 && wide[0] == 0xe9 && wide[1] == 'x' && wide[2] == 0 &&
                wide[3] == 0x5a5a,
        "mbstowcs_s did not convert a multibyte string");
    wide[0] = 'x';
    Require(mbstowcs_s_nid_postfix(&result, wide, 8, "\xff", 8) == 86 && result == failed && wide[0] == 0, "mbstowcs_s accepted invalid UTF-8");
    Require(mbsrtowcs_s_nid_postfix(&result, nullptr, 0, &multibyte, 0, state) == 0 && result == 2 && multibyte == multibyteText,
        "mbsrtowcs_s did not count a multibyte string");
    multibyte = multibyteText;
    std::memset(wide, 0x5a, sizeof(wide));
    Require(mbsrtowcs_s_nid_postfix(&result, wide, 8, &multibyte, 8, state) == 0 && result == 2 && wide[0] == 0xe9 && wide[1] == 'x' && wide[2] == 0 &&
                multibyte == nullptr,
        "mbsrtowcs_s did not convert a multibyte string");
    const char invalidText[] = "\xff";
    const char* invalid = invalidText;
    wide[0] = 'x';
    Require(mbsrtowcs_s_nid_postfix(&result, wide, 8, &invalid, 8, state) == 86 && result == failed && wide[0] == 0 && invalid == invalidText,
        "mbsrtowcs_s accepted invalid UTF-8");
    invalid = invalidText;
    Require(mbsrtowcs_s_nid_postfix(&result, nullptr, 0, &invalid, 0, state) == 86 && result == failed && invalid == invalidText,
        "mbsrtowcs_s did not reject invalid UTF-8 while counting");
    Require(mbstowcs_s_nid_postfix(&result, nullptr, 0, invalidText, 0) == 86 && result == failed,
        "mbstowcs_s did not reject invalid UTF-8 while counting");
}

void CheckGets(const char* path) {
    {
        std::ofstream input(path, std::ios::binary | std::ios::trunc);
        input << "short\nfits\nunmapped\nx\nexactly8\nrest";
        Require(input.good(), "could not write the gets_s input");
    }
    FileStream* const saved = __stdinp_nid_postfix;
    FileStream* const stream = fopen_nid_postfix(path, "r");
    Require(stream != nullptr, "could not open the gets_s input");
    __stdinp_nid_postfix = stream;
    char buffer[8];
    Require(gets_s_nid_postfix(buffer, sizeof(buffer)) == buffer && std::strcmp(buffer, "short") == 0, "gets_s did not read a line");
    int before = constraintCalls;
    Require(gets_s_nid_postfix(reinterpret_cast<char*>(0x10), sizeof(buffer)) == nullptr, "gets_s accepted an unwritable buffer for a line that fits");
    RequireViolation(before, "gets_s: bad argument", 22);
    before = constraintCalls;
    Require(gets_s_nid_postfix(reinterpret_cast<char*>(0x10), sizeof(buffer)) == nullptr, "gets_s accepted an unwritable buffer");
    RequireViolation(before, "gets_s: bad argument", 22);
    before = constraintCalls;
    Require(gets_s_nid_postfix(reinterpret_cast<char*>(0x10), 1) == nullptr, "gets_s accepted an unwritable one-byte buffer");
    RequireViolation(before, "gets_s: bad argument", 22);
    before = constraintCalls;
    Require(gets_s_nid_postfix(buffer, sizeof(buffer)) == nullptr && buffer[0] == 0, "gets_s accepted a line longer than the buffer");
    RequireViolation(before, "gets_s: short buffer", 34);
    Require(std::memcmp(buffer + 1, "xactly", 6) == 0, "gets_s did not keep the read characters behind the cleared first byte");
    Require(gets_s_nid_postfix(buffer, sizeof(buffer)) == buffer && std::strcmp(buffer, "rest") == 0, "gets_s did not discard the rest of a long line");
    buffer[0] = 'x';
    Require(gets_s_nid_postfix(buffer, sizeof(buffer)) == nullptr && buffer[0] == 0, "gets_s did not report end of file");
    before = constraintCalls;
    Require(gets_s_nid_postfix(reinterpret_cast<char*>(0x10), sizeof(buffer)) == nullptr, "gets_s accepted an unwritable buffer at end of file");
    RequireViolation(before, "gets_s: bad argument", 22);
    before = constraintCalls;
    Require(gets_s_nid_postfix(buffer, 0) == nullptr, "gets_s accepted a zero size");
    RequireViolation(before, "gets_s: zero buffer size", 22);
    before = constraintCalls;
    Require(gets_s_nid_postfix(nullptr, sizeof(buffer)) == nullptr, "gets_s accepted a null buffer");
    RequireViolation(before, "gets_s: bad argument", 22);
    __stdinp_nid_postfix = saved;
    fclose_nid_postfix(stream);

    std::remove(path);
}

}  // namespace

int main(int argc, char** argv) {
    Require(argc > 1, "usage: guest_bounds_checking_tests <scratch file>");
    set_constraint_handler_s_nid_postfix(reinterpret_cast<void*>(RecordConstraint));

    CheckBsearch();
    CheckWcstok();
    CheckMemset();
    CheckStrtok();
    CheckWideToMultibyte();
    CheckMultibyteToWide();
    CheckGets(argv[1]);
    return 0;
}
