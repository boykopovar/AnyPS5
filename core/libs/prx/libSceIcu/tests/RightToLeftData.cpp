#include "prx/libSceIcu/include/Availability.hpp"
#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "uresdata.h"
#undef uloc_getCharacterOrientation
#include "prx/libSceIcu/libSceIcu.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

struct SingleResourcePackage {
    DataHeader header;
    std::uint32_t count;
    std::uint32_t reserved;
    const char* name;
    const void* resource;
};

struct DirectionCase {
    const char* locale;
    bool rtl;
};

template <typename TAction>
void ExpectInvalidArgument(TAction action, const char* label) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    std::fprintf(stderr, "RightToLeft guarded check did not throw invalid_argument: %s\n", label);
    std::abort();
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!base) std::abort();
        DWORD previous = 0;
        if (VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) == 0) std::abort();
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped == MAP_FAILED) std::abort();
        base = static_cast<unsigned char*>(mapped);
        if (mprotect(base + pageSize, pageSize, PROT_NONE) != 0) std::abort();
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    unsigned char* Guard() const { return base + pageSize; }
};

void GuardedPointers() {
    GuardedPages pages;
    auto* guardText = reinterpret_cast<const char*>(pages.Guard());
    auto* guardStatus = reinterpret_cast<std::int32_t*>(pages.Guard());
    auto* straddlingStatus = reinterpret_cast<std::int32_t*>(pages.Guard() - 2);
    unsigned char* unterminated = pages.Guard() - 4;
    std::memcpy(unterminated, "en_A", 4);

    errno = EAGAIN;
    ExpectInvalidArgument([&] { (void)uloc_isRightToLeft_nid_postfix(guardText); }, "isRightToLeft guard locale");
    ExpectInvalidArgument([&] { (void)uloc_isRightToLeft_nid_postfix(reinterpret_cast<const char*>(unterminated)); }, "isRightToLeft unterminated locale");

    std::int32_t status = 0;
    ExpectInvalidArgument([&] { (void)uloc_getCharacterOrientation("en", guardStatus); }, "orientation guard status");
    ExpectInvalidArgument([&] { (void)uloc_getCharacterOrientation("en", straddlingStatus); }, "orientation straddling status");
    ExpectInvalidArgument([&] { (void)uloc_getCharacterOrientation(guardText, &status); }, "orientation guard locale");
    ExpectInvalidArgument([&] { (void)uloc_getCharacterOrientation(reinterpret_cast<const char*>(unterminated), &status); }, "orientation unterminated locale");

    if (errno != EAGAIN || status != 0) {
        std::fprintf(stderr, "RightToLeft guarded check altered errno or status\n");
        std::abort();
    }

    unsigned char* boundaryRtl = pages.Guard() - 3;
    boundaryRtl[0] = 'a';
    boundaryRtl[1] = 'r';
    boundaryRtl[2] = '\0';
    if (uloc_isRightToLeft_nid_postfix(reinterpret_cast<const char*>(boundaryRtl)) != 1 ||
        uloc_getCharacterOrientation(reinterpret_cast<const char*>(boundaryRtl), &status) != 1 ||
        status != 0) {
        std::fprintf(stderr, "RightToLeft boundary-terminated locale failed\n");
        std::abort();
    }
}

}

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    std::ifstream input(argv[1], std::ios::binary);
    static std::vector<char> resource{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (resource.empty()) {
        std::fprintf(stderr, "Could not read %s\n", argv[1]);
        return 1;
    }
    const auto length = static_cast<std::int32_t>(resource.size());
    UErrorCode status = U_ZERO_ERROR;
    auto* swapper = udata_openSwapperForInputData(resource.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    if (U_SUCCESS(status)) {
        ures_swap(swapper, resource.data(), length, resource.data(), &status);
        udata_closeSwapper(swapper);
    }
    if (U_FAILURE(status)) {
        std::fprintf(stderr, "Could not swap langInfo.res: %s\n", u_errorName(status));
        return 1;
    }
    alignas(16) static const SingleResourcePackage package{
        {{sizeof(DataHeader), 0xda, 0x27}, {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR,
          0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        1, 0, U_ICUDATA_NAME "/langInfo.res", resource.data()
    };
    std::int32_t guestStatus = 0;
    udata_setCommonData_nid_postfix(&package, &guestStatus);
    if (guestStatus != 0) {
        std::fprintf(stderr, "Could not register langInfo.res: %d\n", guestStatus);
        return 1;
    }

    constexpr DirectionCase cases[] = {
        {"ur_PK", true}, {"dv", true}, {"yi", true}, {"pa_PK", true}, {"pa_IN", false},
        {"az_IR", true}, {"az_AZ", false}, {"und_IL", true}, {"und_US", false}, {"ur_Latn", false}
    };
    for (const auto& [locale, rtl] : cases) {
        const auto actual = uloc_isRightToLeft_nid_postfix(locale);
        if (actual != rtl) {
            std::fprintf(stderr, "%s: expected direction %d, got %d\n", locale, rtl, actual);
            return 1;
        }
    }
    GuardedPointers();
    return 0;
}
