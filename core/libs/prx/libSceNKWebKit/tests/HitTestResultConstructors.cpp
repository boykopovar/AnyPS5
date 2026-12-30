#include "prx/libSceNKWebKit/include/HitTestResultExports.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

using Result = NKWebKit::WebCoreAbi::HitTestResultStorage;
using Location = NKWebKit::WebCoreAbi::LegacyHitTestLocation;
using Members = std::array<unsigned char, 66>;
static_assert(sizeof(Result) == 136 && alignof(Result) == 8);
static_assert(sizeof(Location) == 68);

void Require(bool condition, std::source_location where = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "HitTestResult constructor check failed at line %u\n", static_cast<unsigned>(where.line()));
    std::abort();
}

void ExpectInvalid(auto action, std::source_location where = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, where);
}

void ExpectFault(auto action, std::string_view name, std::source_location where = std::source_location::current()) {
    try {
        action();
    } catch (const GuestFaultError& error) {
        Require(std::string_view(error.what()).find(name) != std::string_view::npos, where);
        return;
    }
    Require(false, where);
}

std::uint64_t Word(const unsigned char* bytes, std::size_t offset) {
    std::uint64_t value;
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

void CheckConstruction(auto construct, const Members& location, std::string_view name) {
    GuestPages output;
    auto* bytes = output.LastBytes(sizeof(Result));
    auto* target = reinterpret_cast<Result*>(bytes);
    construct(target);
    Require(bytes[-1] == 0xaa);
    Require(std::memcmp(bytes, location.data(), location.size()) == 0);
    Require(Word(bytes, 72) == 0 && Word(bytes, 80) == 0);
    Require(Word(bytes, 88) == Word(location.data(), 0));
    Require(Word(bytes, 96) == 0);
    Require(Word(bytes, 104) == 0 && Word(bytes, 112) == 0);
    Require(bytes[120] == 0);
    Require(Word(bytes, 128) == 0);

    ExpectInvalid([&] { construct(nullptr); });
    auto* truncated = output.LastBytes(128);
    std::memset(truncated, 0x5a, 128);
    ExpectFault([&] { construct(reinterpret_cast<Result*>(truncated)); }, name);
    for (unsigned i = 0; i < 128; ++i) Require(truncated[i] == 0x5a);
    output.MakeReadOnly();
    ExpectFault([&] { construct(target); }, name);
}

void CheckFromLocation(auto construct, std::string_view name) {
    constexpr std::int32_t geometry[] = {-97, 153, -131, 21, 435, 881};
    constexpr float transformed[] = {3.25f, -7.5f, 1, -2, 8, 3, 7, 9, -1, 6};
    Members original{};
    std::memcpy(original.data(), geometry, sizeof(geometry));
    std::memcpy(original.data() + 24, transformed, sizeof(transformed));
    original[64] = 1;
    original[65] = 0;
    GuestPages input;
    auto* bytes = input.LastBytes(sizeof(Location));
    std::memcpy(bytes, original.data(), original.size());
    input.MakeReadOnly();
    const auto* source = reinterpret_cast<const Location*>(bytes);
    CheckConstruction([&](Result* target) { construct(target, source); }, original, name);
    Require(std::memcmp(bytes, original.data(), original.size()) == 0);

    GuestPages output;
    auto* result = output.LastBytes(sizeof(Result));
    auto* target = reinterpret_cast<Result*>(result);
    ExpectInvalid([&] { construct(target, nullptr); });
    const auto* truncated = reinterpret_cast<const Location*>(input.LastBytes(64));
    ExpectFault([&] { construct(target, truncated); }, name);
    for (unsigned i = 0; i < sizeof(Result); ++i) Require(result[i] == 0xaa);
}

}

int main() {
    Members empty{};
    empty[65] = 1;
    CheckConstruction(_ZN7WebCore13HitTestResultC1Ev, empty, "_ZN7WebCore13HitTestResultC1Ev");
    CheckConstruction(_ZN7WebCore13HitTestResultC2Ev, empty, "_ZN7WebCore13HitTestResultC2Ev");
    CheckFromLocation(_ZN7WebCore13HitTestResultC1ERKNS_15HitTestLocationE, "_ZN7WebCore13HitTestResultC1ERKNS_15HitTestLocationE");
    CheckFromLocation(_ZN7WebCore13HitTestResultC2ERKNS_15HitTestLocationE, "_ZN7WebCore13HitTestResultC2ERKNS_15HitTestLocationE");
    return 0;
}
