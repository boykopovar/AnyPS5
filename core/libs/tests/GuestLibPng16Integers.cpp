#include "prx/libpng16/libpng16.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/GuardedBuffer.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <png.h>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

int failures = 0;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fputs(message, stderr);
        std::fputc('\n', stderr);
        ++failures;
    }
}

template<typename TCall>
void RequireGuestFault(TCall call, const char* name, const char* message) {
    *__error_nid_postfix() = 71;
    try {
        call();
    } catch (const GuestFaultError& error) {
        const std::string text = error.what();
        Require(text.starts_with(name) && text.find("faults on") != std::string::npos && *__error_nid_postfix() == 71, message);
        return;
    }
    Require(false, message);
}

class GuardPages {
public:
    GuardPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        allocation = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(allocation != nullptr, "PNG integer guard pages were not allocated");
        DWORD previous = 0;
        Require(VirtualProtect(allocation + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "PNG integer guard page was not protected");
#else
        const long nativePageSize = sysconf(_SC_PAGESIZE);
        Require(nativePageSize > 0, "PNG integer page size is unknown");
        pageSize = static_cast<std::size_t>(nativePageSize);
        allocation = static_cast<std::uint8_t*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(allocation != MAP_FAILED, "PNG integer guard pages were not allocated");
        Require(mprotect(allocation + pageSize, pageSize, PROT_NONE) == 0, "PNG integer guard page was not protected");
#endif
    }

    ~GuardPages() {
#ifdef _WIN32
        if (allocation != nullptr) VirtualFree(allocation, 0, MEM_RELEASE);
#else
        if (allocation != nullptr && allocation != MAP_FAILED) munmap(allocation, pageSize * 2);
#endif
    }

    GuardPages(const GuardPages&) = delete;
    GuardPages& operator=(const GuardPages&) = delete;

    std::uint8_t* End() const { return allocation + pageSize; }

    void MapSecondPage() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(allocation + pageSize, pageSize, PAGE_READWRITE, &previous) != 0, "PNG integer second page was not mapped");
#else
        Require(mprotect(allocation + pageSize, pageSize, PROT_READ | PROT_WRITE) == 0, "PNG integer second page was not mapped");
#endif
    }

private:
    std::uint8_t* allocation = nullptr;
    std::size_t pageSize = 0;
};

}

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

    const auto* unmapped = reinterpret_cast<const std::uint8_t*>(std::uintptr_t{0x10});
    RequireGuestFault([] { png_get_uint_16_nid_postfix(nullptr); }, "png_get_uint_16_nid_postfix", "png_get_uint_16 did not fault on a null buffer");
    RequireGuestFault([unmapped] { png_get_uint_16_nid_postfix(unmapped); }, "png_get_uint_16_nid_postfix", "png_get_uint_16 did not fault on an unmapped buffer");
    RequireGuestFault([] { png_get_uint_32_nid_postfix(nullptr); }, "png_get_uint_32_nid_postfix", "png_get_uint_32 did not fault on a null buffer");
    RequireGuestFault([unmapped] { png_get_uint_32_nid_postfix(unmapped); }, "png_get_uint_32_nid_postfix", "png_get_uint_32 did not fault on an unmapped buffer");

    GuardPages pages;
    auto* straddling16 = pages.End() - 1;
    straddling16[0] = 0x12;
    RequireGuestFault([straddling16] { png_get_uint_16_nid_postfix(straddling16); }, "png_get_uint_16_nid_postfix", "png_get_uint_16 did not fault on a straddling buffer");
    auto* straddling32 = pages.End() - 3;
    straddling32[0] = 0x12;
    straddling32[1] = 0x34;
    straddling32[2] = 0x56;
    RequireGuestFault([straddling32] { png_get_uint_32_nid_postfix(straddling32); }, "png_get_uint_32_nid_postfix", "png_get_uint_32 did not fault on a straddling buffer");

    pages.MapSecondPage();
    auto* crossing16 = pages.End() - 1;
    crossing16[0] = 0x12;
    crossing16[1] = 0x34;
    Require(png_get_uint_16_nid_postfix(crossing16) == 0x1234u, "png_get_uint_16 failed on a mapped page boundary");
    auto* crossing32 = pages.End() - 2;
    crossing32[0] = 0x12;
    crossing32[1] = 0x34;
    crossing32[2] = 0x56;
    crossing32[3] = 0x78;
    Require(png_get_uint_32_nid_postfix(crossing32) == 0x12345678u, "png_get_uint_32 failed on a mapped page boundary");

    RequireGuestFault([] { png_get_int_32_nid_postfix(nullptr); }, "png_get_int_32_nid_postfix", "png_get_int_32 did not fault on a null buffer");
    RequireGuestFault([unmapped] { png_get_int_32_nid_postfix(unmapped); }, "png_get_int_32_nid_postfix", "png_get_int_32 did not fault on an unmapped buffer");

    GuardPages intPages;
    auto* straddlingInt = intPages.End() - 3;
    const std::uint8_t straddlingIntBytes[] = {0x12, 0x34, 0x56};
    std::memcpy(straddlingInt, straddlingIntBytes, sizeof(straddlingIntBytes));
    RequireGuestFault([straddlingInt] { png_get_int_32_nid_postfix(straddlingInt); }, "png_get_int_32_nid_postfix", "png_get_int_32 did not fault on a straddling buffer");
    intPages.MapSecondPage();
    auto* crossingInt = intPages.End() - 2;
    const std::uint8_t crossingIntBytes[] = {0xff, 0xff, 0xff, 0xfe};
    std::memcpy(crossingInt, crossingIntBytes, sizeof(crossingIntBytes));
    Require(png_get_int_32_nid_postfix(crossingInt) == -2, "png_get_int_32 failed on a mapped page boundary");

    struct SaveCase {
        const char* exportName;
        std::size_t width;
        void (*save)(png_bytep);
        std::array<std::uint8_t, 4> expected;
        const char* nullMessage;
        const char* unmappedMessage;
        const char* readOnlyMessage;
        const char* straddlingMessage;
        const char* intactMessage;
        const char* crossingMessage;
    };
    const std::array<SaveCase, 3> saveCases{{
        {"png_save_int_32_nid_postfix", 4, [](png_bytep buf) { png_save_int_32_nid_postfix(buf, -2); }, {0xff, 0xff, 0xff, 0xfe},
            "png_save_int_32 did not fault on a null buffer",
            "png_save_int_32 did not fault on an unmapped buffer",
            "png_save_int_32 did not fault on a read-only buffer",
            "png_save_int_32 did not fault on a straddling buffer",
            "png_save_int_32 wrote a rejected buffer",
            "png_save_int_32 failed on a mapped page boundary"},
        {"png_save_uint_16_nid_postfix", 2, [](png_bytep buf) { png_save_uint_16_nid_postfix(buf, 0x1234u); }, {0x12, 0x34, 0, 0},
            "png_save_uint_16 did not fault on a null buffer",
            "png_save_uint_16 did not fault on an unmapped buffer",
            "png_save_uint_16 did not fault on a read-only buffer",
            "png_save_uint_16 did not fault on a straddling buffer",
            "png_save_uint_16 wrote a rejected buffer",
            "png_save_uint_16 failed on a mapped page boundary"},
        {"png_save_uint_32_nid_postfix", 4, [](png_bytep buf) { png_save_uint_32_nid_postfix(buf, 0x12345678u); }, {0x12, 0x34, 0x56, 0x78},
            "png_save_uint_32 did not fault on a null buffer",
            "png_save_uint_32 did not fault on an unmapped buffer",
            "png_save_uint_32 did not fault on a read-only buffer",
            "png_save_uint_32 did not fault on a straddling buffer",
            "png_save_uint_32 wrote a rejected buffer",
            "png_save_uint_32 failed on a mapped page boundary"},
    }};
    auto* unmappedOut = reinterpret_cast<png_bytep>(std::uintptr_t{0x10});
    for (const SaveCase& item : saveCases) {
        RequireGuestFault([&] { item.save(nullptr); }, item.exportName, item.nullMessage);
        RequireGuestFault([&] { item.save(unmappedOut); }, item.exportName, item.unmappedMessage);

        GuardedBuffer readOnly;
        std::memset(readOnly.Front(), Sentinel, item.width);
        readOnly.ReadOnly();
        RequireGuestFault([&] { item.save(readOnly.Front()); }, item.exportName, item.readOnlyMessage);
        bool intact = true;
        for (std::size_t i = 0; i < item.width; ++i) intact = intact && readOnly.Front()[i] == Sentinel;
        Require(intact, item.intactMessage);

        GuardedBuffer straddling;
        auto* straddlingOut = straddling.At(item.width) + 1;
        std::memset(straddlingOut, Sentinel, item.width - 1);
        RequireGuestFault([&] { item.save(straddlingOut); }, item.exportName, item.straddlingMessage);
        intact = true;
        for (std::size_t i = 0; i < item.width - 1; ++i) intact = intact && straddlingOut[i] == Sentinel;
        Require(intact, item.intactMessage);

        GuardPages crossing;
        crossing.MapSecondPage();
        auto* crossingOut = crossing.End() - item.width / 2;
        item.save(crossingOut);
        Require(std::equal(item.expected.begin(), item.expected.begin() + static_cast<std::ptrdiff_t>(item.width), crossingOut), item.crossingMessage);
    }

    return failures == 0 ? 0 : 1;
}
