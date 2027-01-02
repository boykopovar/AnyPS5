#include "GuardedBuffer.hpp"
#include "prx/libc/include/LibcxxStringSearch.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

constexpr std::uint64_t Npos = std::numeric_limits<std::uint64_t>::max();

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

std::uint64_t Find(const void* object, char value, std::uint64_t position) {
    return _ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE4findEcm_nid_postfix(object, value, position);
}

std::uint64_t Rfind(const void* object, char value, std::uint64_t position) {
    return _ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE5rfindEcm_nid_postfix(object, value, position);
}

std::uint64_t FindFirstOf(const void* object, std::string_view characters, std::uint64_t position) {
    return _ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE13find_first_ofEPKcmm_nid_postfix(
        object, characters.data(), position, characters.size());
}

template <typename TAction>
void RequireInvalid(TAction&& action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, message);
}

}

int main() {
    std::array<unsigned char, 24> shortString{8, 'x', 0, 'y', 'x'};
    Require(Find(shortString.data(), 'x', 1) == 3, "find must start at the requested position");
    Require(Find(shortString.data(), '\0', 0) == 1, "find missed an embedded zero byte");
    Require(Find(shortString.data(), '\0', 2) == Npos, "find searched the terminator");
    Require(Find(shortString.data(), 'x', 4) == Npos, "find accepted a position at the end");
    Require(Rfind(shortString.data(), 'x', 2) == 0 && Rfind(shortString.data(), 'x', Npos) == 3,
            "rfind did not clamp to the last allowed position");
    Require(Rfind(shortString.data(), 'x', 0) == 0, "rfind excluded index zero");

    const std::array<unsigned char, 24> empty{};
    Require(Find(empty.data(), 'x', 0) == Npos && Rfind(empty.data(), 'x', Npos) == Npos,
            "search on an empty string must return npos");

    std::array<char, 9008> bytes{};
    bytes.fill('a');
    bytes[4098] = 'b';
    bytes[8194] = 'b';
    bytes[9000] = 0;
    const std::array<std::uint64_t, 3> longString{
        9009, 9000, reinterpret_cast<std::uintptr_t>(bytes.data()),
    };
    Require(Find(longString.data(), 'b', 0) == 4098 && Find(longString.data(), 'b', 4099) == 8194,
            "long find missed a match across a copy boundary");
    Require(Rfind(longString.data(), 'b', Npos) == 8194 && Rfind(longString.data(), 'b', 8193) == 4098,
            "long rfind missed a match across a copy boundary");

    Require(FindFirstOf(shortString.data(), "zyx", 0) == 0 && FindFirstOf(shortString.data(), "zyx", 1) == 2,
            "find_first_of must return the first accepted character");
    Require(FindFirstOf(shortString.data(), std::string_view("\0", 1), 0) == 1, "find_first_of missed an embedded zero byte");
    Require(FindFirstOf(shortString.data(), "ab", 0) == Npos && FindFirstOf(shortString.data(), "x", 4) == Npos &&
                FindFirstOf(shortString.data(), "x", Npos) == Npos,
            "find_first_of searched past the string");
    Require(FindFirstOf(shortString.data(), {nullptr, 0}, 0) == Npos && FindFirstOf(empty.data(), {nullptr, 1}, 0) == Npos,
            "find_first_of read an unused character set");
    bytes[8999] = static_cast<char>(0xff);
    Require(FindFirstOf(longString.data(), "zb", 0) == 4098 && FindFirstOf(longString.data(), "zb", 4099) == 8194 &&
                FindFirstOf(longString.data(), "zb", 8195) == Npos && FindFirstOf(longString.data(), "\xff", 4100) == 8999,
            "long find_first_of missed a match across a copy boundary");
    std::string characters(5000, 'z');
    characters += 'b';
    Require(FindFirstOf(longString.data(), characters, 0) == 4098, "find_first_of missed the end of a long character set");
    Require(_ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE4nposE_nid_postfix == Npos, "npos must be the largest value");

    GuardedBuffer guarded;
    auto* const last = guarded.At<char>(1);
    *last = 'x';
    Require(FindFirstOf(shortString.data(), {last, 1}, 0) == 0, "find_first_of read past the character set");
    RequireInvalid([&] { FindFirstOf(shortString.data(), {last, 2}, 0); }, "find_first_of accepted an unreadable character set");
    RequireInvalid([&] { FindFirstOf(shortString.data(), {nullptr, 1}, 0); }, "find_first_of accepted a null character set");
    RequireInvalid([&] { FindFirstOf(nullptr, "x", 0); }, "find_first_of accepted a null string");
    const std::array<std::uint64_t, 3> unreadable{33, 2, reinterpret_cast<std::uintptr_t>(last)};
    Require(FindFirstOf(unreadable.data(), "x", 0) == 0, "find_first_of read past the match");
    RequireInvalid([&] { FindFirstOf(unreadable.data(), "y", 0); }, "find_first_of accepted unreadable string data");
    shortString[0] = 46;
    RequireInvalid([&] { FindFirstOf(shortString.data(), "x", 0); }, "find_first_of accepted overflowing short string size");
    bool rejected = false;
    try {
        Find(shortString.data(), 'x', 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, "search accepted overflowing short string size");
    std::puts("libc++ string find and rfind guest ABI checks passed");
    return 0;
}
