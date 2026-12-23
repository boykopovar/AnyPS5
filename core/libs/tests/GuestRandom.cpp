#include "prx/libSceRandom/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>

static void Require(bool value) { if (!value) std::abort(); }

template<typename TCall>
static bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

int main() {
    constexpr int invalid = static_cast<int>(0x817C0016);
    unsigned char buffer[80];
    auto* const unmapped = reinterpret_cast<void*>(0x10);
    Require(sceRandomGetRandomNumber(nullptr, 16) == invalid);
    Require(Faults([&] { sceRandomGetRandomNumber(unmapped, 8); }));
    Require(Faults([&] { sceRandomGetRandomNumber(unmapped, 64); }));
    Require(sceRandomGetRandomNumber(unmapped, 0) == 0);
    Require(sceRandomGetRandomNumber(unmapped, 65) == invalid);
    Require(sceRandomGetRandomNumber(nullptr, 0) == invalid);
    Require(sceRandomGetRandomNumber(nullptr, 64) == invalid);
    Require(sceRandomGetRandomNumber(nullptr, 65) == invalid);
    Require(sceRandomGetRandomNumber(nullptr, SIZE_MAX) == invalid);
    std::memset(buffer, 0xAA, sizeof(buffer));
    Require(sceRandomGetRandomNumber(buffer, 65) == invalid);
    Require(sceRandomGetRandomNumber(buffer, 66) == invalid);
    Require(sceRandomGetRandomNumber(buffer, 128) == invalid);
    Require(sceRandomGetRandomNumber(buffer, SIZE_MAX) == invalid);
    Require(buffer[0] == 0xAA);
    Require(sceRandomGetRandomNumber(buffer, 0) == 0);
    Require(buffer[0] == 0xAA);
    Require(sceRandomGetRandomNumber(buffer, 1) == 0);
    Require(sceRandomGetRandomNumber(buffer, 7) == 0);
    Require(buffer[7] == 0xAA);
    unsigned char maxBuf[64] = {};
    Require(sceRandomGetRandomNumber(maxBuf, 64) == 0);
    unsigned char first[64] = {};
    unsigned char second[64] = {};
    Require(sceRandomGetRandomNumber(first, sizeof(first)) == 0);
    Require(sceRandomGetRandomNumber(second, sizeof(second)) == 0);
    Require(std::memcmp(first, second, sizeof(first)) != 0);

    *__error_nid_postfix() = 61;
    Require(sceRandomGetRandomNumber(buffer, 0) == 0);
    Require(*__error_nid_postfix() == 61);
    Require(sceRandomGetRandomNumber(buffer, 65) == invalid);
    Require(*__error_nid_postfix() == 61);

    std::memset(buffer, 0xAA, sizeof(buffer));
    Require(sceRandomGetRandomNumber(buffer, 64) == 0);
    Require(*__error_nid_postfix() == 61);
    for (std::size_t index = 64; index < sizeof(buffer); ++index) {
        Require(buffer[index] == 0xAA);
    }
}
