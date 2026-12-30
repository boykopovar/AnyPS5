#include "prx/libSceVideoArbitration/libSceVideoArbitration.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool value);

struct PartialParamBlock {
    void* base = nullptr;
    std::size_t pageSize = 0;
    void* param = nullptr;
};

PartialParamBlock MakePartialParam() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(base != nullptr);
    const std::uint64_t size = 0x18;
    std::memcpy(base + pageSize - sizeof(size), &size, sizeof(size));
    DWORD previous = 0;
    Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
    return PartialParamBlock{base, pageSize, base + pageSize - sizeof(size)};
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    const std::size_t pageSize = static_cast<std::size_t>(size);
    auto* base = static_cast<std::uint8_t*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
    const std::uint64_t paramSize = 0x18;
    std::memcpy(base + pageSize - sizeof(paramSize), &paramSize, sizeof(paramSize));
    Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
    return PartialParamBlock{base, pageSize, base + pageSize - sizeof(paramSize)};
#endif
}

void FreePartialParam(PartialParamBlock& block) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(static_cast<std::uint8_t*>(block.base) + block.pageSize, block.pageSize, PAGE_READWRITE, &previous) != 0);
    Require(VirtualFree(block.base, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(block.base, block.pageSize * 2) == 0);
#endif
    block = PartialParamBlock{};
}

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = EACCES;
}

void Require(bool value) {
    if (!value) std::abort();
}

template <typename TCall>
bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

struct ArbitrationParam {
    std::uint64_t size;
    std::uint32_t value;
    std::uint64_t extra;
};

} // namespace

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    constexpr int notInitialized = static_cast<int>(0x819E0001u);
    constexpr int invalidArgument = static_cast<int>(0x819E0002u);
    constexpr int alreadyInitialized = static_cast<int>(0x819E0003u);
    int callbackTarget = 0;
    int otherCallbackTarget = 0;
    for (int call = 0; call < 2; ++call) {
        Require(sceVideoArbitrationEnable(0, &callbackTarget) == notInitialized);
        Require(sceVideoArbitrationEnable(1, nullptr) == notInitialized);
        Require(sceVideoArbitrationAcceptEvent(0) == notInitialized);
        Require(sceVideoArbitrationAcceptEvent(1) == notInitialized);
        Require(sceVideoArbitrationInitialize(nullptr) == invalidArgument);
        errno = EAGAIN;
        Require(Faults([] { static_cast<void>(sceVideoArbitrationInitialize(reinterpret_cast<const void*>(std::uintptr_t{1}))); }, "sceVideoArbitrationInitialize"));
        Require(errno == EAGAIN);
        PartialParamBlock partial = MakePartialParam();
        errno = EAGAIN;
        Require(Faults([&] { static_cast<void>(sceVideoArbitrationInitialize(partial.param)); }, "sceVideoArbitrationInitialize"));
        Require(errno == EAGAIN);
        Require(sceVideoArbitrationEnable(0, &callbackTarget) == notInitialized);
        FreePartialParam(partial);
        for (std::uint64_t size : std::array<std::uint64_t, 5>{std::uint64_t{0}, std::uint64_t{0x10}, std::uint64_t{0x17}, std::uint64_t{0x19},
                                   std::uint64_t{0x100000018}}) {
            ArbitrationParam param{size, 0x200, 1};
            errno = EAGAIN;
            Require(sceVideoArbitrationInitialize(&param) == invalidArgument);
            Require(errno == EAGAIN);
        }
    }
    ArbitrationParam validParam{0x18, 0x200, 1};
    errno = EAGAIN;
    Require(sceVideoArbitrationInitialize(&validParam) == 0);
    Require(errno == EAGAIN);
    Require(sceVideoArbitrationInitialize(nullptr) == invalidArgument);
    ArbitrationParam badSizeParam{0x10, 0x200, 1};
    errno = EAGAIN;
    Require(sceVideoArbitrationInitialize(&badSizeParam) == invalidArgument);
    Require(errno == EAGAIN);
    Require(sceVideoArbitrationInitialize(&validParam) == alreadyInitialized);
    Require(sceVideoArbitrationEnable(1, &callbackTarget) == invalidArgument);
    Require(sceVideoArbitrationEnable(std::uint64_t{0x100000000ull}, &callbackTarget) == invalidArgument);
    Require(sceVideoArbitrationEnable(0, nullptr) == invalidArgument);
    Require(sceVideoArbitrationEnable(1, nullptr) == invalidArgument);
    Require(sceVideoArbitrationEnable(0, &callbackTarget) == 0);
    Require(sceVideoArbitrationEnable(0, &otherCallbackTarget) == 0);
    Require(sceVideoArbitrationAcceptEvent(0) == alreadyInitialized);
    Require(sceVideoArbitrationAcceptEvent(1) == alreadyInitialized);
    Require(sceVideoArbitrationAcceptEvent(0xFFFFFFFFu) == alreadyInitialized);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    return 0;
}
