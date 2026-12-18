#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>
#include <type_traits>
#include <vector>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "ImmutableStyleProperties check failed at line %u\n", location.line());
        std::abort();
    }
}

using Destructor = void (APS5_VABI *)(void*);
static_assert(std::is_same_v<decltype(&_ZN7WebCore24ImmutableStylePropertiesD1Ev), Destructor>);
static_assert(std::is_same_v<decltype(&_ZN7WebCore24ImmutableStylePropertiesD2Ev), Destructor>);
constexpr Destructor DestroyD1 = &_ZN7WebCore24ImmutableStylePropertiesD1Ev;
constexpr Destructor DestroyD2 = &_ZN7WebCore24ImmutableStylePropertiesD2Ev;

struct FakeCSSValue {
    std::uint32_t refCount;
    std::uint32_t bitfields;
};

constexpr std::uint32_t kCSSParserModeMask = 0x7u;
constexpr std::uint32_t kIsMutableFlag = 1u << 3;
constexpr std::uint32_t kArraySizeShift = 4;
constexpr std::size_t kStorageOffset = 8;
constexpr std::size_t kMetadataSize = 2;
constexpr std::size_t kPackedPtrSize = 6;

std::array<std::uint8_t, kPackedPtrSize> EncodePackedPtr(const void* pointer) {
    std::array<std::uint8_t, kPackedPtrSize> out{};
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer));
    std::memcpy(out.data(), &address, kPackedPtrSize);
    return out;
}

std::vector<std::uint8_t> BuildObject(std::uint32_t refCount, std::uint32_t mode, bool isMutable, std::uint32_t count, const std::vector<std::uint16_t>& metadata, const std::vector<const void*>& values) {
    const std::size_t totalBytes = kStorageOffset + static_cast<std::size_t>(count) * (kMetadataSize + kPackedPtrSize);
    const std::size_t bufferBytes = totalBytes < 16 ? 16 : totalBytes;
    std::vector<std::uint8_t> bytes(bufferBytes, 0xaa);
    const std::uint32_t flags = (mode & kCSSParserModeMask) | (isMutable ? kIsMutableFlag : 0u) | (count << kArraySizeShift);
    std::memcpy(bytes.data(), &refCount, sizeof(refCount));
    std::memcpy(bytes.data() + 4, &flags, sizeof(flags));
    for (std::size_t i = 0; i < metadata.size(); ++i) {
        std::memcpy(bytes.data() + kStorageOffset + i * kMetadataSize, &metadata[i], sizeof(metadata[i]));
    }
    const std::size_t valueOffset = kStorageOffset + metadata.size() * kMetadataSize;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto packed = EncodePackedPtr(values[i]);
        std::memcpy(bytes.data() + valueOffset + i * kPackedPtrSize, packed.data(), packed.size());
    }
    return bytes;
}

template<typename Fn>
bool Throws(Fn&& fn) {
    try {
        fn();
        return false;
    } catch (const std::exception&) {
        return true;
    }
}

template<typename Fn>
bool ThrowsWith(Fn&& fn, const char* expected) {
    try {
        fn();
        return false;
    } catch (const std::exception& error) {
        return std::strstr(error.what(), expected) != nullptr;
    }
}

} // namespace

int main() {
    try {
        auto empty = BuildObject(1, 5, false, 0, {}, {});
        const auto emptyBefore = empty;
        DestroyD1(empty.data());
        Require(empty == emptyBefore);
        DestroyD2(empty.data());
        Require(empty == emptyBefore);

        FakeCSSValue singleValue{4, 0x12345678u};
        auto single = BuildObject(1, 2, false, 1, {0x4242u}, {&singleValue});
        const auto singleBefore = single;
        DestroyD1(single.data());
        Require(singleValue.refCount == 2);
        Require(singleValue.bitfields == 0x12345678u);
        Require(single == singleBefore);

        FakeCSSValue first{6, 0x11111111u};
        FakeCSSValue second{3, 0x22222222u};
        FakeCSSValue third{7, 0x33333333u};
        auto triple = BuildObject(9, 3, false, 3, {0x0101u, 0x0202u, 0x0303u}, {&first, &second, &third});
        const auto tripleBefore = triple;
        DestroyD2(triple.data());
        Require(first.refCount == 4);
        Require(first.bitfields == 0x11111111u);
        Require(second.refCount == 1);
        Require(second.bitfields == 0x22222222u);
        Require(third.refCount == 5);
        Require(third.bitfields == 0x33333333u);
        Require(triple == tripleBefore);

        FakeCSSValue destroyBefore{4, 0xaaaaaaaau};
        FakeCSSValue destroyTarget{2, 0xbbbbbbbbu};
        FakeCSSValue destroyAfter{8, 0xccccccccu};
        auto hitsDestroy = BuildObject(1, 1, false, 3, {0x11u, 0x22u, 0x33u}, {&destroyBefore, &destroyTarget, &destroyAfter});
        Require(ThrowsWith([&] { DestroyD1(hitsDestroy.data()); }, "_ZN7WebCore8CSSValue7destroyEv"));
        Require(destroyBefore.refCount == 2);
        Require(destroyTarget.refCount == 2);
        Require(destroyAfter.refCount == 8);

        FakeCSSValue mutableValue{4, 0};
        auto mutableObj = BuildObject(1, 0, true, 1, {0x10u}, {&mutableValue});
        Require(Throws([&] { DestroyD1(mutableObj.data()); }));
        Require(Throws([&] { DestroyD2(mutableObj.data()); }));
        Require(mutableValue.refCount == 4);

        auto nullEntry = BuildObject(1, 0, false, 1, {0x10u}, {nullptr});
        Require(Throws([&] { DestroyD1(nullEntry.data()); }));

        auto unmappedLow = BuildObject(1, 0, false, 1, {0x10u}, {reinterpret_cast<const void*>(std::uintptr_t{0x1000u})});
        Require(Throws([&] { DestroyD1(unmappedLow.data()); }));

        const auto highCanonical = std::uint64_t{0xffff800000001000ull};
        auto unmappedHigh = BuildObject(1, 0, false, 1, {0x10u}, {reinterpret_cast<const void*>(static_cast<std::uintptr_t>(highCanonical))});
        Require(Throws([&] { DestroyD1(unmappedHigh.data()); }));

        Require(Throws([] { DestroyD1(nullptr); }));
        Require(Throws([] { DestroyD2(nullptr); }));
        Require(Throws([] { DestroyD1(reinterpret_cast<void*>(std::uintptr_t{0x10u})); }));

        std::vector<std::uint8_t> hugeCount(16, 0);
        const std::uint32_t hugeFlags = 0x0fffffffu << kArraySizeShift;
        std::memcpy(hugeCount.data() + 4, &hugeFlags, sizeof(hugeFlags));
        Require(Throws([&] { DestroyD1(hugeCount.data()); }));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ImmutableStyleProperties test unexpectedly threw: %s\n", error.what());
        return 1;
    }
    return 0;
}
