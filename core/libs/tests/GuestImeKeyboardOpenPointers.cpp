#include "prx/libSceIme/include/Api.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(sizeof(KeyboardParam) == 32);

constexpr int AlreadyOpened = static_cast<int>(0x80bc0001u);
constexpr int InvalidUserId = static_cast<int>(0x80bc0010u);
constexpr int InvalidAddress = static_cast<int>(0x80bc0031u);

static void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

struct GuardedPair {
    std::uint8_t* data = nullptr;
    std::size_t page = 0;

    GuardedPair() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr, "VirtualAlloc failed");
        DWORD previous = 0;
        Require(VirtualProtect(data + page, page, PAGE_NOACCESS, &previous) != 0, "VirtualProtect guard failed");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "sysconf page size failed");
        page = static_cast<std::size_t>(pageSize);
        void* mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "mmap failed");
        data = static_cast<std::uint8_t*>(mapping);
        Require(mprotect(data + page, page, PROT_NONE) == 0, "mprotect guard failed");
#endif
    }

    ~GuardedPair() {
#ifdef _WIN32
        if (data) VirtualFree(data, 0, MEM_RELEASE);
#else
        if (data) munmap(data, page * 2);
#endif
    }
};

int main() {
    KeyboardParam param{};
    Require(sceImeKeyboardOpen(1, nullptr) == InvalidAddress, "null param");
    errno = 71;
    Require(sceImeKeyboardOpen(1, reinterpret_cast<const KeyboardParam*>(0x10)) == InvalidAddress, "unmapped param");
    Require(errno == 71, "preserve errno on unmapped param");
    Require(sceImeKeyboardClose(1) != 0, "unmapped param opened a keyboard");
    errno = 71;
    Require(sceImeKeyboardOpen(-1, reinterpret_cast<const KeyboardParam*>(0x10)) == InvalidAddress, "unmapped param before invalid user");
    Require(errno == 71, "preserve errno on unmapped param with invalid user");

    GuardedPair guarded;
    auto* straddling = reinterpret_cast<KeyboardParam*>(guarded.data + guarded.page - 16);
    std::memset(guarded.data + guarded.page - 16, 0, 16);
    errno = 71;
    Require(sceImeKeyboardOpen(1, straddling) == InvalidAddress, "page-straddling param");
    Require(errno == 71, "preserve errno on page-straddling param");
    Require(sceImeKeyboardClose(1) != 0, "page-straddling param opened a keyboard");

    auto* readable = reinterpret_cast<KeyboardParam*>(guarded.data + guarded.page - sizeof(KeyboardParam));
    std::memset(readable, 0, sizeof(KeyboardParam));
    Require(sceImeKeyboardOpen(1, readable) == 0, "readable param at the end of a mapped page");
    Require(sceImeKeyboardOpen(1, readable) == AlreadyOpened, "duplicate open after a readable param");
    Require(sceImeKeyboardClose(1) == 0, "close after a readable param");
    Require(sceImeKeyboardOpen(-1, &param) == InvalidUserId, "invalid user with a readable param");
}
