#include "prx/libSceIcu/include/StringPieceInline.hpp"
#include "unicode/stringpiece.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using Text = void (APS5_VABI*)(Icu::StringPiece*, const char*);
using From = void (APS5_VABI*)(Icu::StringPiece*, const Icu::StringPiece*, std::int32_t);
using Part = void (APS5_VABI*)(Icu::StringPiece*, const Icu::StringPiece*, std::int32_t, std::int32_t);

constexpr Text Texts[] = {_ZN6icu_6811StringPieceC1EPKc_nid_postfix, _ZN6icu_6811StringPieceC2EPKc_nid_postfix, _ZN6icu_6811StringPiece3setEPKc_nid_postfix};
constexpr From Froms[] = {_ZN6icu_6811StringPieceC1ERKS0_i_nid_postfix, _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix};
constexpr Part Parts[] = {_ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix, _ZN6icu_6811StringPieceC2ERKS0_ii_nid_postfix};
constexpr auto Compare = &_ZN6icu_6811StringPiece7compareES0__nid_postfix;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition && errno == EDOM) return;
    std::fprintf(stderr, "ICU StringPiece member check failed at line %u\n", location.line());
    std::abort();
}

template <typename Call>
bool Rejects(Call call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        errno = EDOM;
        return true;
    }
    return false;
}

struct GuardedPage {
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = static_cast<char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE, PAGE_NOACCESS));
        const bool ready = base && VirtualAlloc(base, size, MEM_COMMIT, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, size * 2, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        base = mapped == MAP_FAILED ? nullptr : static_cast<char*>(mapped);
        const bool ready = base && mprotect(base, size, PROT_READ | PROT_WRITE) == 0;
#endif
        errno = EDOM;
        Require(ready);
    }

    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size * 2);
#endif
    }

    char* Place(const std::string& bytes) const {
        auto* start = base + size - bytes.size();
        bytes.copy(start, bytes.size());
        return start;
    }

    char* base = nullptr;
    std::size_t size = 0;
};

bool Same(const Icu::StringPiece& value, const icu::StringPiece& expected) {
    return value.data == expected.data() && value.length == expected.length();
}

void TestText(const GuardedPage& page) {
    for (const auto construct : Texts) {
        Icu::StringPiece value{"x", 9};
        construct(&value, nullptr);
        Require(!value.data && value.length == 0);
        for (const std::size_t length : {0, 1, 255, 256, 257, 4095}) {
            const auto* text = page.Place(std::string(length, 'a') + '\0');
            construct(&value, text);
            Require(Same(value, icu::StringPiece(text)));
        }
        const std::string large(70000, 'b');
        construct(&value, large.c_str() + 3);
        Require(value.data == large.c_str() + 3 && value.length == 69997);
        const auto* open = page.Place("abc");
        Require(Rejects([&] { construct(&value, open); }) && value.length == 69997);
        Require(Rejects([&] { construct(nullptr, "a"); }));
    }
}

void TestParts() {
    static const char text[16] = "abcdef";
    constexpr auto max = std::numeric_limits<std::int32_t>::max();
    constexpr auto min = std::numeric_limits<std::int32_t>::min();
    for (const std::int32_t size : {0, 1, 6, -3}) {
        const Icu::StringPiece source{text + 4, size};
        const icu::StringPiece native(text + 4, size);
        for (const std::int32_t position : {min, -4, -3, -2, -1, 0, 1, 3, 5, 6, 7, max}) {
            Icu::StringPiece value{};
            for (const auto construct : Froms) {
                construct(&value, &source, position);
                Require(Same(value, icu::StringPiece(native, position)));
            }
            for (const std::int32_t length : {min, -1, 0, 1, 3, 6, 7, max}) {
                for (const auto construct : Parts) {
                    construct(&value, &source, position, length);
                    Require(Same(value, icu::StringPiece(native, position, length)));
                }
            }
        }
    }
    Icu::StringPiece value{text, 1};
    for (const auto construct : Froms) {
        Require(Rejects([&] { construct(&value, nullptr, 0); }) && Rejects([&] { construct(nullptr, &value, 0); }));
    }
    for (const auto construct : Parts) {
        Require(Rejects([&] { construct(&value, nullptr, 0, 1); }) && Rejects([&] { construct(nullptr, &value, 0, 1); }));
    }
    Require(value.data == text && value.length == 1);
}

void CheckCompare(const std::string& left, const std::string& right, std::int32_t leftLength, std::int32_t rightLength,
                  std::source_location location = std::source_location::current()) {
    Icu::StringPiece value{left.data(), leftLength};
    icu::StringPiece native(left.data(), leftLength);
    Require(Compare(&value, {right.data(), rightLength}) == native.compare(icu::StringPiece(right.data(), rightLength)), location);
    Require(value.data == left.data() && value.length == leftLength, location);
}

void TestCompare(const GuardedPage& page) {
    std::mt19937 random(68);
    for (int round = 0; round < 20000; ++round) {
        std::string left(random() % (round % 2 ? 6 : 700), 'a');
        std::string right = left.substr(0, random() % (left.size() + 1)) + std::string(random() % 3, 'a');
        if (!left.empty() && random() % 3) left[random() % left.size()] = static_cast<char>(random());
        CheckCompare(left, right, static_cast<std::int32_t>(left.size()), static_cast<std::int32_t>(right.size()));
    }
    CheckCompare("ab", "ac", 2, -1);
    CheckCompare("ab", "ab", -1, 2);
    CheckCompare("ab", "ab", -1, 0);
    CheckCompare("ab", "ab", -1, -2);

    const auto* text = page.Place("abc");
    Icu::StringPiece value{text, 4};
    Require(Compare(&value, {"abd", 3}) == -1);
    Require(Compare(&value, {"abc", 3}) == 1);
    Require(Rejects([&] { Compare(&value, {"abcd", 4}); }));
    Require(Rejects([&] { Compare(&value, {nullptr, 1}); }));
    Require(Rejects([&] { Compare(nullptr, {"a", 1}); }));
    const auto* unreadable = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    value = {unreadable, 0};
    Require(Compare(&value, {unreadable, 0}) == 0 && Compare(&value, {unreadable, 5}) == -1);
    value = {unreadable, 5};
    Require(Compare(&value, {unreadable, 0}) == 1);
}

}

int main() {
    errno = EDOM;
    const GuardedPage page;
    TestText(page);
    TestParts();
    TestCompare(page);
    return 0;
}
