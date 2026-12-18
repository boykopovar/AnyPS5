#include "prx/libSceNKWebKit/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "scale operation check failed at %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

struct GuardedPages {
    unsigned char* mapping;
    std::size_t pageSize;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        mapping = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(mapping != nullptr);
        DWORD old{};
        Require(VirtualProtect(mapping, pageSize, PAGE_NOACCESS, &old));
        Require(VirtualProtect(mapping + pageSize * 2, pageSize, PAGE_NOACCESS, &old));
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* result = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(result != MAP_FAILED);
        mapping = static_cast<unsigned char*>(result);
        Require(mprotect(mapping, pageSize, PROT_NONE) == 0);
        Require(mprotect(mapping + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
#ifdef _WIN32
        Require(VirtualFree(mapping, 0, MEM_RELEASE));
#else
        Require(munmap(mapping, pageSize * 3) == 0);
#endif
    }

    unsigned char* Begin() const { return mapping + pageSize; }
    unsigned char* End() const { return mapping + pageSize * 2; }
};

static constexpr std::array<std::uint64_t, 9> Patterns{
    0, 0x8000000000000000ull, 0x3ff0000000000000ull, 0xc004000000000000ull,
    1, 0x7ff0000000000000ull, 0xfff0000000000000ull,
    0x7ff8123456789abcull, 0x7ff0123456789abcull
};

static bool Throws(const WebCore::ScaleTransformOperation* self) {
    errno = 123;
    try {
        static_cast<void>(_ZNK7WebCore23ScaleTransformOperation1yEv(self));
    } catch (const GuestFaultError&) {
        Require(errno == 123);
        return true;
    }
    return false;
}

int main() {
    constexpr std::size_t offset = offsetof(WebCore::ScaleTransformOperation, m_y);
    for (auto bits : Patterns) {
        WebCore::ScaleTransformOperation value{};
        std::memset(value.m_base, 0xab, sizeof(value.m_base));
        value.m_x = 17;
        value.m_y = 29;
        value.m_z = 43;
        std::memcpy(reinterpret_cast<unsigned char*>(&value) + offset, &bits, sizeof(bits));
        const auto before = value;
        errno = 123;
        Require(std::bit_cast<std::uint64_t>(_ZNK7WebCore23ScaleTransformOperation1yEv(&value)) == bits);
        Require(errno == 123 && std::memcmp(&before, &value, sizeof(value)) == 0);
        std::array<unsigned char, sizeof(value) + 1> unaligned{};
        std::memcpy(unaligned.data() + 1, &value, sizeof(value));
        Require(std::bit_cast<std::uint64_t>(_ZNK7WebCore23ScaleTransformOperation1yEv(reinterpret_cast<const WebCore::ScaleTransformOperation*>(unaligned.data() + 1))) == bits);
    }
    GuardedPages pages;
    constexpr double factor = -3.25;
    for (auto* position : {pages.Begin(), pages.End() - sizeof(double)}) {
        std::memcpy(position, &factor, sizeof(factor));
        auto* self = reinterpret_cast<const WebCore::ScaleTransformOperation*>(position - offset);
        Require(_ZNK7WebCore23ScaleTransformOperation1yEv(self) == factor);
    }
    for (std::size_t accessible = 0; accessible < sizeof(double); ++accessible) {
        auto* self = reinterpret_cast<const WebCore::ScaleTransformOperation*>(pages.End() - accessible - offset);
        Require(Throws(self));
    }
    Require(Throws(nullptr));
    Require(Throws(reinterpret_cast<const WebCore::ScaleTransformOperation*>((std::numeric_limits<std::uintptr_t>::max)() - offset + 1)));
}
