#include "prx/libpng16/libpng16.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <png.h>

int main() {
    alignas(4) std::array<std::uint8_t, 5> input{};
    auto* bytes = input.data() + 1;
    for (std::uint32_t value = 0; value <= 0xffff; ++value) {
        bytes[0] = static_cast<std::uint8_t>(value >> 8);
        bytes[1] = static_cast<std::uint8_t>(value);
        if (png_get_uint_16_nid_postfix(bytes) != value) {
            std::fputs("16-bit PNG integer mismatch\n", stderr);
            return 1;
        }
    }
    for (const std::uint32_t value : {0u, 1u, 0x12345678u, 0x80000000u, 0x89abcdefu, 0xffffffffu}) {
        bytes[0] = static_cast<std::uint8_t>(value >> 24);
        bytes[1] = static_cast<std::uint8_t>(value >> 16);
        bytes[2] = static_cast<std::uint8_t>(value >> 8);
        bytes[3] = static_cast<std::uint8_t>(value);
        if (png_get_uint_32_nid_postfix(bytes) != value) {
            std::fputs("32-bit PNG integer mismatch\n", stderr);
            return 1;
        }
    }

    for (const std::uint32_t value : {0u, 1u, 0x01020304u, 0x12345678u, 0x7f000001u, 0x7fffffffu}) {
        bytes[0] = static_cast<std::uint8_t>(value >> 24);
        bytes[1] = static_cast<std::uint8_t>(value >> 16);
        bytes[2] = static_cast<std::uint8_t>(value >> 8);
        bytes[3] = static_cast<std::uint8_t>(value);
        if (png_get_uint_31_nid_postfix(nullptr, bytes) != value) {
            std::fputs("31-bit PNG integer mismatch\n", stderr);
            return 1;
        }
    }

    constexpr std::uint8_t Sentinel = 0xa5;
    alignas(4) std::array<std::uint8_t, 6> output{};
    auto* saved = output.data() + 1;
    for (const unsigned int value : {0u, 1u, 0x1234u, 0x8000u, 0xffffu, 0x12345678u}) {
        output.fill(Sentinel);
        png_save_uint_16_nid_postfix(saved, value);
        if (saved[0] != static_cast<std::uint8_t>(value >> 8) || saved[1] != static_cast<std::uint8_t>(value) || output[0] != Sentinel || saved[2] != Sentinel) {
            std::fputs("16-bit PNG integer save mismatch\n", stderr);
            return 1;
        }
    }
    for (const std::uint32_t value : {0u, 1u, 0x12345678u, 0x80000000u, 0x89abcdefu, 0xffffffffu}) {
        output.fill(Sentinel);
        png_save_uint_32_nid_postfix(saved, value);
        const std::array<std::uint8_t, 4> expected{static_cast<std::uint8_t>(value >> 24), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)};
        if (!std::equal(expected.begin(), expected.end(), saved) || output[0] != Sentinel || output[5] != Sentinel || png_get_uint_32_nid_postfix(saved) != value) {
            std::fputs("32-bit PNG integer save mismatch\n", stderr);
            return 1;
        }
    }
    for (const std::int32_t value : {0, 1, -1, -2, 0x12345678, -0x12345678, std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::min() + 1}) {
        output.fill(Sentinel);
        png_save_int_32_nid_postfix(saved, value);
        const auto bits = static_cast<std::uint32_t>(value);
        const std::array<std::uint8_t, 4> expected{static_cast<std::uint8_t>(bits >> 24), static_cast<std::uint8_t>(bits >> 16), static_cast<std::uint8_t>(bits >> 8), static_cast<std::uint8_t>(bits)};
        if (!std::equal(expected.begin(), expected.end(), saved) || output[0] != Sentinel || output[5] != Sentinel || png_get_int_32_nid_postfix(saved) != value) {
            std::fputs("signed 32-bit PNG integer mismatch\n", stderr);
            return 1;
        }
    }
    return 0;
}
