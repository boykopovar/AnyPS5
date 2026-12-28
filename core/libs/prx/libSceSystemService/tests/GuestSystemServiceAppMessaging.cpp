#include "prx/libSceSystemService/include/SystemService.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libSceSystemService AppMessaging check failed at line %u\n", location.line());
    std::abort();
}

std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

const std::size_t PageSize = HostPageSize();

void* AllocateWritableThenReadOnlyPages() {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, 2 * PageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    DWORD previous = 0;
    if (pages != nullptr && !VirtualProtect(static_cast<std::uint8_t*>(pages) + PageSize, PageSize, PAGE_READONLY, &previous)) {
        VirtualFree(pages, 0, MEM_RELEASE);
        return nullptr;
    }
    return pages;
#else
    void* pages = mmap(nullptr, 2 * PageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (pages == MAP_FAILED) return nullptr;
    if (mprotect(static_cast<std::uint8_t*>(pages) + PageSize, PageSize, PROT_READ) != 0) {
        munmap(pages, 2 * PageSize);
        return nullptr;
    }
    return pages;
#endif
}

void FreePages(void* pages) {
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, 2 * PageSize);
#endif
}

}

int main() {
    AppMessagingMessage message{};
    Require(sceAppMessagingTryReceiveMsg(&message) == static_cast<int>(0x80C50005));
    Require(sceAppMessagingReceiveMsg(nullptr) == static_cast<int>(0x80C50004));
    Require(sceAppMessagingTryReceiveMsg(nullptr) == static_cast<int>(0x80C50004));

    const char text[] = "abc";
    Require(sceAppMessagingSendMsg(42, 7, text, 3, 0) == 0);
    Require(sceAppMessagingSendMsg(1, 1, nullptr, 0, 0) == 0);
    Require(sceAppMessagingSendMsgToShellCore(9, nullptr, 0, 0) == 0);
    Require(sceAppMessagingSendMsgToShellUI(10, text, 3, 0) == 0);
    Require(sceAppMessagingTryReceiveMsg(&message) == static_cast<int>(0x80C50005));

    Require(sceAppMessagingSendMsg(1, 1, nullptr, 1, 0) == static_cast<int>(0x80C50001));
    Require(sceAppMessagingSendMsg(1, 1, text, sizeof(AppMessagingMessage::payload) + 1, 0) == static_cast<int>(0x80C50001));
    Require(sceAppMessagingSendMsgToShellCore(1, nullptr, sizeof(AppMessagingMessage::payload) + 1, 0) == static_cast<int>(0x80C50001));
    Require(sceAppMessagingSendMsgToShellUI(1, nullptr, sizeof(AppMessagingMessage::payload) + 1, 0) == static_cast<int>(0x80C50001));
    Require(sceAppMessagingTryReceiveMsg(&message) == static_cast<int>(0x80C50005));

    Require(sceAppMessagingSetEventFlag(5, 0x5) == 0);
    Require(sceAppMessagingSetEventFlag(5, 0x2) == 0);
    std::uint64_t flags = 0;
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == 0 && flags == 0x7);
    Require(sceAppMessagingTryGetEventFlag(0x2, &flags, 1) == 0 && flags == 0x2);
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == 0 && flags == 0x5);
    Require(sceAppMessagingClearEventFlag(5, 0x1) == 0);
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == 0 && flags == 0x4);
    Require(sceAppMessagingTryGetEventFlag(0xf, nullptr, 0) == static_cast<int>(0x80C50004));

    auto* pages = static_cast<std::uint8_t*>(AllocateWritableThenReadOnlyPages());
    Require(pages != nullptr);
    std::memset(pages, 0xA5, PageSize);
    std::vector<std::uint8_t> before(PageSize);
    std::memcpy(before.data(), pages, PageSize);
    Require(sceAppMessagingTryGetEventFlag(0xf, reinterpret_cast<std::uint64_t*>(pages + PageSize), 1) == static_cast<int>(0x80C50004));
    Require(sceAppMessagingTryGetEventFlag(0xf, reinterpret_cast<std::uint64_t*>(pages + PageSize - 4), 1) == static_cast<int>(0x80C50004));
    Require(sceAppMessagingTryReceiveMsg(reinterpret_cast<AppMessagingMessage*>(pages + PageSize)) == static_cast<int>(0x80C50004));
    Require(sceAppMessagingTryReceiveMsg(reinterpret_cast<AppMessagingMessage*>(pages + PageSize - 4)) == static_cast<int>(0x80C50004));
    Require(sceAppMessagingReceiveMsg(reinterpret_cast<AppMessagingMessage*>(pages + PageSize)) == static_cast<int>(0x80C50004));
    Require(std::memcmp(before.data(), pages, PageSize) == 0);
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == 0 && flags == 0x4);
    FreePages(pages);

    Require(sceSystemServiceChangeMemoryClockToMultiMediaMode() == 0);
    Require(sceSystemServiceChangeMemoryClockToMultiMediaMode() == 0);
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == 0 && flags == 0x4);

    std::puts("libSceSystemService AppMessaging tests passed");
}
