#include "prx/libSceNKWebKit/include/HitTestLocationExports.hpp"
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

using Location = NKWebKit::WebCoreAbi::LegacyHitTestLocation;
using Members = std::array<unsigned char, 66>;
static_assert(sizeof(Location) == 68);

void Require(bool condition, std::source_location where = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "HitTestLocation constructor check failed at line %u\n", static_cast<unsigned>(where.line()));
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

void CheckDefault(auto construct, std::string_view name) {
    GuestPages pages;
    auto* bytes = pages.LastBytes(sizeof(Location));
    auto* target = reinterpret_cast<Location*>(bytes);
    Members expected{};
    expected[65] = 1;
    construct(target);
    Require(std::memcmp(bytes, expected.data(), expected.size()) == 0);
    Require(bytes[-1] == 0xaa);

    ExpectInvalid([&] { construct(nullptr); });
    auto* truncated = pages.LastBytes(64);
    std::memset(truncated, 0x5a, 64);
    ExpectFault([&] { construct(reinterpret_cast<Location*>(truncated)); }, name);
    for (unsigned i = 0; i < 64; ++i) Require(truncated[i] == 0x5a);
    pages.MakeReadOnly();
    ExpectFault([&] { construct(target); }, name);
}

void CheckCopy(auto copy, std::string_view name) {
    constexpr std::uint32_t geometry[] = {
        0xfffffff1, 0x42, 0x81, 0xffffffc1, 0x282, 0x143,
        0x80000000, 0x7fc01234, 0x3f800000, 0xc0000000, 0x40400000, 0x40800000,
        0x40a00000, 0xc0c00000, 0x40e00000, 0x41000000
    };
    Members original{};
    std::memcpy(original.data(), geometry, sizeof(geometry));
    original[64] = 1;
    original[65] = 0;
    GuestPages input;
    auto* bytes = input.LastBytes(sizeof(Location));
    std::memcpy(bytes, original.data(), original.size());
    input.MakeReadOnly();
    const auto* source = reinterpret_cast<const Location*>(bytes);

    GuestPages output;
    auto* result = output.LastBytes(sizeof(Location));
    auto* target = reinterpret_cast<Location*>(result);
    copy(target, source);
    Require(std::memcmp(result, original.data(), original.size()) == 0);
    Require(result[-1] == 0xaa);

    Location pointLocation{};
    const WebCore::FloatPoint point{-0.5f, -1.75f};
    _ZN7WebCore15HitTestLocationC1ERKNS_10FloatPointE(&pointLocation, &point);
    copy(target, &pointLocation);
    Require(target->point.m_x.m_value == -32 && target->point.m_y.m_value == -112);
    Require(target->boundingBox.m_location.m_x == -1 && target->boundingBox.m_location.m_y == -2);
    Require(target->boundingBox.m_size.m_width == 1 && target->boundingBox.m_size.m_height == 1);
    Require(target->transformedPoint.m_x == point.m_x && target->transformedPoint.m_y == point.m_y);
    const auto& quad = target->transformedRect;
    Require(quad.m_p1.m_x == -1 && quad.m_p1.m_y == -2 && quad.m_p3.m_x == 0 && quad.m_p3.m_y == -1);
    Require(!target->isRectBased && target->isRectilinear);

    ExpectInvalid([&] { copy(nullptr, source); });
    ExpectInvalid([&] { copy(target, nullptr); });
    std::memset(result, 0x5a, original.size());
    const auto* truncated = reinterpret_cast<const Location*>(input.LastBytes(64));
    ExpectFault([&] { copy(target, truncated); }, name);
    for (unsigned i = 0; i < original.size(); ++i) Require(result[i] == 0x5a);
    auto* shortTarget = output.LastBytes(64);
    std::memset(shortTarget, 0x5a, 64);
    ExpectFault([&] { copy(reinterpret_cast<Location*>(shortTarget), source); }, name);
    for (unsigned i = 0; i < 64; ++i) Require(shortTarget[i] == 0x5a);
    output.MakeReadOnly();
    ExpectFault([&] { copy(target, source); }, name);
}

}

int main() {
    CheckDefault(_ZN7WebCore15HitTestLocationC1Ev, "_ZN7WebCore15HitTestLocationC1Ev");
    CheckDefault(_ZN7WebCore15HitTestLocationC2Ev, "_ZN7WebCore15HitTestLocationC2Ev");
    CheckCopy(_ZN7WebCore15HitTestLocationC1ERKS0_, "_ZN7WebCore15HitTestLocationC1ERKS0_");
    CheckCopy(_ZN7WebCore15HitTestLocationC2ERKS0_, "_ZN7WebCore15HitTestLocationC2ERKS0_");
    return 0;
}
