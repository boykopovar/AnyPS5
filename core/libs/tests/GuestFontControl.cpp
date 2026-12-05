#include "prx/libSceFont/include/Api.hpp"
#include "prx/libSceFont/include/FontDriver.hpp"
#include "prx/libSceFontFt/include/Api.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "GuestFontControl check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

template<typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static void* APS5_VABI Allocate(void*, std::uint32_t size) {
    return std::malloc(size);
}

static void APS5_VABI Release(void*, void* pointer) {
    std::free(pointer);
}

struct AliasRequest {
    std::uint64_t destination;
    std::uint64_t end;
    std::uint32_t fontId;
    std::uint32_t written;
};

}

int main() {
    Require(Throws([] { sceFontControl(0x46fa00, reinterpret_cast<void*>(std::uintptr_t{0x20}), 0); }));
    Require(sceFontControl(0x46fa00, nullptr, 0) == SCE_FONT_ERROR_INVALID_PARAMETER);

    AliasRequest nullRequest{};
    Require(sceFontControl(0x46fa00, nullptr, reinterpret_cast<std::uintptr_t>(&nullRequest)) == SCE_FONT_ERROR_INVALID_PARAMETER);

    char buffer[64] = {};
    AliasRequest small{reinterpret_cast<std::uintptr_t>(buffer), reinterpret_cast<std::uintptr_t>(buffer), 0x18070043u, 0};
    Require(sceFontControl(0x46fa00, nullptr, reinterpret_cast<std::uintptr_t>(&small)) == SCE_FONT_ERROR_INVALID_PARAMETER);

    AliasRequest unknown{reinterpret_cast<std::uintptr_t>(buffer), reinterpret_cast<std::uintptr_t>(buffer + sizeof(buffer)), 3u, 0};
    Require(sceFontControl(0x46fa00, nullptr, reinterpret_cast<std::uintptr_t>(&unknown)) == SCE_FONT_ERROR_NO_SUPPORT_FONTSET);

    AliasRequest unsupported{reinterpret_cast<std::uintptr_t>(buffer), reinterpret_cast<std::uintptr_t>(buffer + sizeof(buffer)), 0x18070444u, 0};
    Require(sceFontControl(0x46fa00, nullptr, reinterpret_cast<std::uintptr_t>(&unsupported)) == SCE_FONT_ERROR_NO_SUPPORT_FONTSET);

    AliasRequest shortBuffer{reinterpret_cast<std::uintptr_t>(buffer), reinterpret_cast<std::uintptr_t>(buffer + 10), 0x18070043u, 0};
    Require(sceFontControl(0x46fa00, nullptr, reinterpret_cast<std::uintptr_t>(&shortBuffer)) == SCE_FONT_ERROR_FUNCTIONAL_LIMIT);
    Require(buffer[0] == 0 && shortBuffer.written == 0);

    AliasRequest valid{reinterpret_cast<std::uintptr_t>(buffer), reinterpret_cast<std::uintptr_t>(buffer + sizeof(buffer)), 0x18070043u, 0};
    Require(sceFontControl(0x46fa00, nullptr, reinterpret_cast<std::uintptr_t>(&valid)) == SCE_FONT_OK);
    Require(std::strcmp(buffer, "/:dev_font:/SST-EU-ROMAN-L.OTF") == 0);
    Require(valid.written == 31);

    Require(sceFontControl(0x1234, nullptr, 0) == SCE_FONT_OK);
    Require(sceFontControl(0x460000, nullptr, 0) == SCE_FONT_OK);
    Require(sceFontControl(0x460100, nullptr, 0) == SCE_FONT_OK);
    Require(sceFontControl(0x460001, nullptr, 0) == SCE_FONT_OK);
    Require(sceFontControl(0x460001, nullptr, reinterpret_cast<std::uintptr_t>("xyz")) == SCE_FONT_OK);

    const FontMemoryInterface iface{Allocate, Release, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, nullptr, nullptr, nullptr) == SCE_FONT_OK);
    FontLibrary library = nullptr;
    Require(sceFontCreateLibrary(&memory, sceFontSelectLibraryFt(0), &library) == SCE_FONT_OK);
    auto* native = static_cast<Font::FontLibNative*>(library);

    Font::FontLibNative bad{};
    Require(sceFontControl(0x460000, &bad, 0x1234) == SCE_FONT_ERROR_INVALID_LIBRARY);

    Require(sceFontControl(0x460000, library, 0x1111) == SCE_FONT_OK);
    std::uint64_t slot = 0;
    std::memcpy(&slot, native->reserved_0x90, sizeof(slot));
    Require(slot == 0x1111);
    std::memcpy(&slot, native->reserved_0x90 + 8, sizeof(slot));
    Require(slot == 0x1111);

    Require(sceFontControl(0x460100, library, 0x2222) == SCE_FONT_OK);
    std::memcpy(&slot, native->reserved_0x90, sizeof(slot));
    Require(slot == 0x1111);
    std::memcpy(&slot, native->reserved_0x90 + 8, sizeof(slot));
    Require(slot == 0x2222);

    Require((static_cast<std::uint8_t*>(library)[0xb] & 0x80) == 0);
    Require(sceFontControl(0x460001, library, reinterpret_cast<std::uintptr_t>("xyz")) == SCE_FONT_OK);
    Require((static_cast<std::uint8_t*>(library)[0xb] & 0x80) == 0);
    Require(sceFontControl(0x460001, library, reinterpret_cast<std::uintptr_t>("all")) == SCE_FONT_OK);
    Require((static_cast<std::uint8_t*>(library)[0xb] & 0x80) != 0);

    char exact[31] = {};
    AliasRequest exactFit{reinterpret_cast<std::uintptr_t>(exact), reinterpret_cast<std::uintptr_t>(exact + sizeof(exact)), 0x18070043u, 0};
    Require(sceFontControl(0x46fa00, nullptr, reinterpret_cast<std::uintptr_t>(&exactFit)) == SCE_FONT_OK);
    Require(exactFit.written == sizeof(exact));
    Require(std::strcmp(exact, "/:dev_font:/SST-EU-ROMAN-L.OTF") == 0);
    std::puts("GuestFontControl passed");
    return 0;
}
