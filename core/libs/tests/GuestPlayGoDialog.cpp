#include "prx/libScePlayGoDialog/include/Api.hpp"
#include "prx/libScePlayGo/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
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

static void ClobberErrno(std::uintptr_t, std::size_t) { errno = 99; }

static void Require(bool value) { if (!value) std::abort(); }

static void FillOpenParam(PlayGoDialogParam& param, PlayGoDialogProgressBarParam& bar, PlayGoDialogChunkListItem& item, const char* label, const std::uint16_t* chunkIds, std::uint32_t chunkCount) {
    std::memset(&param, 0, sizeof(param));
    std::memset(&bar, 0, sizeof(bar));
    std::memset(&item, 0, sizeof(item));
    param.base.size = sizeof(param.base);
    param.base.magic = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&param)) - 1060003575u;
    param.size = sizeof(param);
    param.handle = 1;
    param.mode = 1;
    param.progBarParam = &bar;
    bar.barType = 0;
    bar.chunkList = &item;
    bar.numberOfEntries = 1;
    item.label = label;
    item.chunkIds = chunkIds;
    item.numberOfEntries = chunkCount;
}

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    constexpr std::int32_t notInitialized = static_cast<std::int32_t>(0x80B80003);
    constexpr std::int32_t alreadyInitialized = static_cast<std::int32_t>(0x80B80004);
    constexpr std::int32_t paramInvalid = static_cast<std::int32_t>(0x80B8000D);
    constexpr std::int32_t notFinished = static_cast<std::int32_t>(0x80B80005u);
    constexpr std::int32_t invalidArgument = static_cast<std::int32_t>(0x80B8000Au);

    PlayGoInitParams playGoInit{};
    Require(scePlayGoInitialize(&playGoInit) == 0);
    int playGoHandle = 0;
    Require(scePlayGoOpen(&playGoHandle, nullptr) == 0);

    PlayGoDialogParam openParam{};
    PlayGoDialogProgressBarParam bar{};
    PlayGoDialogChunkListItem item{};
    const char label[] = "chunk";
    const std::uint16_t chunkIds[] = {0};
    FillOpenParam(openParam, bar, item, label, chunkIds, 1);

    Require(scePlayGoDialogGetStatus() == 0);
    Require(scePlayGoDialogTerminate() == notInitialized);
    Require(scePlayGoDialogClose() == notInitialized);
    Require(scePlayGoDialogOpen(nullptr) == paramInvalid);
    Require(scePlayGoDialogGetResult(nullptr) == paramInvalid);
    Require(scePlayGoDialogGetResult(reinterpret_cast<PlayGoDialogResult*>(0x10)) == paramInvalid);

    Require(scePlayGoDialogOpen(&openParam) == notInitialized);
    Require(scePlayGoDialogOpen(reinterpret_cast<const PlayGoDialogParam*>(0x10)) == notInitialized);

    PlayGoDialogResult early{};
    Require(scePlayGoDialogGetResult(&early) == notInitialized);
    early.reserved[31] = 1;
    Require(scePlayGoDialogGetResult(&early) == invalidArgument);
    Require(scePlayGoDialogInitialize() == 0);
    Require(scePlayGoDialogGetStatus() == 1);
    Require(scePlayGoDialogInitialize() == alreadyInitialized);
    Require(scePlayGoDialogClose() == static_cast<std::int32_t>(0x80B8000Bu));
    Require(scePlayGoDialogOpen(nullptr) == paramInvalid);
    errno = 71;
    Require(scePlayGoDialogOpen(reinterpret_cast<const PlayGoDialogParam*>(0x10)) == paramInvalid);
    Require(errno == 71);
    Require(scePlayGoDialogUpdateStatus() == 1);
    Require(scePlayGoDialogGetResult(nullptr) == paramInvalid);

    PlayGoDialogResult unfinishedResult;
    std::memset(&unfinishedResult, 0x5a, sizeof(unfinishedResult));
    Require(scePlayGoDialogGetResult(&unfinishedResult) == invalidArgument);
    Require(unfinishedResult.errorCode == 0x5a5a5a5a);
    Require(unfinishedResult.result == 0x5a5a5a5a);
    for (const auto byte : unfinishedResult.reserved) Require(byte == 0x5a);

    std::memset(unfinishedResult.reserved, 0, sizeof(unfinishedResult.reserved));
    unfinishedResult.reserved[0] = 1;
    Require(scePlayGoDialogGetResult(&unfinishedResult) == invalidArgument);
    unfinishedResult.reserved[0] = 0;

    Require(scePlayGoDialogGetResult(&unfinishedResult) == notFinished);
    Require(unfinishedResult.errorCode == 0x5a5a5a5a);
    Require(unfinishedResult.result == 0x5a5a5a5a);
    for (const auto byte : unfinishedResult.reserved) Require(byte == 0);
    Require(scePlayGoDialogGetStatus() == 1);

    errno = 71;
    Require(scePlayGoDialogOpen(&openParam) == 0);
    Require(errno == 71);
    Require(scePlayGoDialogGetStatus() == 3);
    Require(scePlayGoDialogUpdateStatus() == 3);
    Require(scePlayGoDialogOpen(nullptr) == paramInvalid);
    errno = 71;
    Require(scePlayGoDialogOpen(reinterpret_cast<const PlayGoDialogParam*>(0x10)) == paramInvalid);
    Require(errno == 71);
    Require(scePlayGoDialogOpen(&openParam) == 0);
    errno = 71;
    Require(scePlayGoDialogGetResult(reinterpret_cast<PlayGoDialogResult*>(0x10)) == paramInvalid);
    Require(errno == 71);

    PlayGoDialogResult result{};
    errno = 71;
    Require(scePlayGoDialogGetResult(&result) == 0);
    Require(errno == 71);
    Require(result.result == 0 && result.errorCode == 0);
    for (const auto byte : result.reserved) Require(byte == 0);

    result.errorCode = 7;
    result.result = 9;
    result.reserved[0] = 1;
    errno = 71;
    Require(scePlayGoDialogGetResult(&result) == invalidArgument);
    Require(errno == 71);
    Require(result.errorCode == 7 && result.result == 9 && result.reserved[0] == 1);
    Require(scePlayGoDialogClose() == static_cast<std::int32_t>(0x80B8000Bu));
    Require(scePlayGoDialogTerminate() == 0);
    Require(scePlayGoDialogGetStatus() == 0);
    Require(scePlayGoDialogTerminate() == notInitialized);
    Require(scePlayGoDialogOpen(nullptr) == paramInvalid);
    Require(scePlayGoDialogOpen(&openParam) == notInitialized);
    Require(scePlayGoDialogGetResult(nullptr) == paramInvalid);
    Require(scePlayGoDialogGetResult(reinterpret_cast<PlayGoDialogResult*>(0x10)) == paramInvalid);
    Require(scePlayGoDialogGetResult(&result) == invalidArgument);
    result.reserved[0] = 0;
    Require(scePlayGoDialogGetResult(&result) == notInitialized);
    Require(scePlayGoDialogClose() == notInitialized);
    Require(scePlayGoDialogUpdateStatus() == 0);
    Require(scePlayGoDialogInitialize() == 0);
    Require(scePlayGoDialogGetStatus() == 1);
    Require(scePlayGoDialogTerminate() == 0);
    Require(scePlayGoDialogGetStatus() == 0);
    Require(scePlayGoDialogTerminate() == notInitialized);

    Require(scePlayGoDialogInitialize() == 0);
    alignas(8) std::uint8_t invalidBytes[104]{};
    Require(scePlayGoDialogOpen(reinterpret_cast<const PlayGoDialogParam*>(invalidBytes)) == invalidArgument);
    Require(scePlayGoDialogGetStatus() == 1);
    Require(scePlayGoDialogUpdateStatus() == 1);

    PlayGoDialogParam nestedBad = openParam;
    nestedBad.base.magic = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&nestedBad)) - 1060003575u;
    nestedBad.progBarParam = reinterpret_cast<const PlayGoDialogProgressBarParam*>(0x10);
    errno = 71;
    Require(scePlayGoDialogOpen(&nestedBad) == paramInvalid);
    Require(errno == 71);
    Require(scePlayGoDialogGetStatus() == 1);

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
    const auto pageSizeRaw = sysconf(_SC_PAGESIZE);
    Require(pageSizeRaw > 0);
    const std::size_t pageSize = static_cast<std::size_t>(pageSizeRaw);
    auto* pages = static_cast<unsigned char*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
    unsigned char* truncated = pages + pageSize - 1;
    truncated[0] = 1;
    errno = 71;
    Require(scePlayGoDialogOpen(reinterpret_cast<const PlayGoDialogParam*>(truncated)) == paramInvalid);
    Require(errno == 71);
    Require(scePlayGoDialogGetStatus() == 1);

    auto* straddled = reinterpret_cast<PlayGoDialogParam*>(pages + pageSize - sizeof(PlayGoDialogParam) + 1);
    std::memset(pages + pageSize - sizeof(PlayGoDialogParam) + 1, 0, sizeof(PlayGoDialogParam) - 1);
    errno = 71;
    Require(scePlayGoDialogOpen(straddled) == paramInvalid);
    Require(errno == 71);
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
    Require(scePlayGoDialogTerminate() == 0);

    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    return 0;
}
