#include "prx/libSceIcu/include/StringPiece.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <vector>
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

constexpr auto Equal = &_ZN6icu_68eqERKNS_11StringPieceES2__nid_postfix;
static_assert(std::is_same_v<decltype(+Equal), std::int8_t (APS5_VABI*)(const Icu::StringPiece*, const Icu::StringPiece*)>);

void Check(Icu::StringPiece left, Icu::StringPiece right, int expected) {
    errno = EDOM;
    if (Equal(&left, &right) != expected || errno != EDOM || Equal(&right, &left) != expected || errno != EDOM) {
        std::fprintf(stderr, "StringPiece equality failed: lengths %d/%d, expected %d\n", left.length, right.length, expected);
        std::abort();
    }
}

constexpr auto Find = &_ZN6icu_6811StringPiece4findES0_i_nid_postfix;
static_assert(std::is_same_v<decltype(+Find), std::int32_t (APS5_VABI*)(Icu::StringPiece*, Icu::StringPiece, std::int32_t)>);

void Require(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "StringPiece find failed: %s\n", what);
        std::abort();
    }
}

void CheckFind(Icu::StringPiece text, Icu::StringPiece needle, std::int32_t offset, std::int32_t expected, const char* what) {
    errno = EDOM;
    const auto before = text;
    Require(Find(&text, needle, offset) == expected, what);
    Require(errno == EDOM && text.data == before.data && text.length == before.length, what);
}

template <typename Action>
void CheckFault(Action action, const char* what) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("called with an input the console module faults on") != std::string_view::npos, what);
        return;
    }
    Require(false, what);
}

class GuardedPages {
public:
    GuardedPages() {
#ifdef _WIN32
        size = 4096;
        pages = static_cast<char*>(VirtualAlloc(nullptr, size * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(pages != nullptr, "allocate pages");
        DWORD old = 0;
        Require(VirtualProtect(pages + size, size, PAGE_NOACCESS, &old) != 0, "protect second page");
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
        void* mapping = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "allocate pages");
        pages = static_cast<char*>(mapping);
        Require(mprotect(pages + size, size, PROT_NONE) == 0, "protect second page");
#endif
    }

    ~GuardedPages() {
#ifdef _WIN32
        VirtualFree(pages, 0, MEM_RELEASE);
#else
        munmap(pages, size * 2);
#endif
    }

    char* End() const {
        return pages + size;
    }

private:
    char* pages = nullptr;
    std::size_t size = 0;
};

void CheckFindExport() {
    CheckFind({nullptr, 0}, {nullptr, 0}, 7, 0, "two empty pieces match at 0 for any offset");
    CheckFind({nullptr, 0}, {nullptr, 1}, 0, -1, "an empty text reads nothing");
    CheckFind({"abc", 3}, {nullptr, 0}, 1, 1, "an empty needle matches at the offset");
    CheckFind({"abc", 3}, {nullptr, 0}, -7, -7, "an empty needle matches at a negative offset");
    CheckFind({"abc", 3}, {nullptr, -4}, 2, 2, "a negative needle length matches at the offset");
    CheckFind({"abc", 3}, {nullptr, 0}, 3, -1, "an offset at the end finds nothing");
    CheckFind({"abc", 3}, {nullptr, 1}, 3, -1, "an offset at the end reads no needle byte");
    CheckFind({"abcabd", 6}, {"abd", 3}, 0, 3, "needle after a partial match");
    CheckFind({"aab", 3}, {"ab", 2}, 0, 1, "restart after a mismatch");
    CheckFind({"abcabc", 6}, {"abc", 3}, 1, 3, "search starts at the offset");
    CheckFind({"abc", 3}, {"abd", 3}, 0, -1, "missing needle");
    CheckFind({"abcdef", 4}, {"de", 2}, 0, 3, "the needle may run past the text length as in ICU 68.2");
    CheckFind({"abcdef", 4}, {"de", 2}, 3, 3, "the last text byte may start a match");
    const char prefixed[] = "xyabc";
    CheckFind({prefixed + 2, 3}, {"xy", 2}, -2, -2, "a negative offset reads before the text");
    CheckFind({"a\0b\0c", 5}, {"\0c", 2}, 0, 3, "embedded zero bytes compare as bytes");

    std::vector<char> large(10000, 'a');
    large[9997] = 'b';
    CheckFind({large.data(), 10000}, {"ab", 2}, 0, 9996, "a match across page sized blocks");
    CheckFind({large.data(), 10000}, {"aab", 3}, 5000, 9995, "a later offset in a long text");

    GuardedPages guarded;
    char* end = guarded.End();
    end[-2] = 'a';
    end[-1] = 'b';
    CheckFind({end - 2, 2}, {"b", 1}, 0, 1, "a match that ends at the last readable byte");
    CheckFault([&] {
        Icu::StringPiece text{end - 2, 2};
        Find(&text, {"bc", 2}, 0);
    }, "a needle running into an unreadable page faults");
    CheckFault([&] {
        Icu::StringPiece text{"a", 1};
        Find(&text, {end, 1}, 0);
    }, "an unreadable needle faults");
    CheckFind({"b", 1}, {end, 1}, 1, -1, "an unreadable needle is not read when the loop does not run");
    CheckFault([&] {
        Icu::StringPiece text{nullptr, 1};
        Find(&text, {"a", 1}, 0);
    }, "a null text with a length faults");
    CheckFault([&] { Find(reinterpret_cast<Icu::StringPiece*>(end), {nullptr, 0}, 0); }, "an unreadable piece faults");
    CheckFault([] { Find(nullptr, {nullptr, 0}, 0); }, "a null piece faults");
    CheckFault([] {
        Icu::StringPiece text{nullptr, 0};
        Find(&text, {"a", 1}, -1);
    }, "an empty null text with a negative offset reads before it and faults");
}

}

int main() {
    CheckFindExport();
    const Icu::StringPiece negative{nullptr, -1};
    try {
        Equal(&negative, &negative);
        return EXIT_FAILURE;
    } catch (const std::invalid_argument&) {
    }
    const Icu::StringPiece missing{nullptr, 1};
    try {
        Equal(&missing, &missing);
        return EXIT_FAILURE;
    } catch (const std::invalid_argument&) {
    }
    Check({nullptr, 0}, {"ignored", 0}, 1);
    Check({nullptr, 0}, {"x", 1}, 0);
    Check({"prefixA", 6}, {"prefixB", 6}, 1);
    Check({"prefix", 6}, {"prefix", 5}, 0);
    Check({"x", 1}, {"y", 1}, 0);
    Check({"a\0bZ", 4}, {"a\0xZ", 4}, 0);
    std::array<char, 3074> a{}, b{};
    for (std::size_t i = 0; i < a.size(); ++i) a[i] = static_cast<char>(i % 251);
    b = a;
    const auto size = static_cast<std::int32_t>(a.size());
    Check({a.data(), size}, {b.data(), size}, 1);
    for (const int i : {0, 1023, 1024, 2048, size - 1}) {
        b[i] ^= 1;
        Check({a.data(), size}, {b.data(), size}, 0);
        b[i] ^= 1;
    }
}
