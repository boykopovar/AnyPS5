#include "prx/libSceNpTrophy2/include/Api.hpp"
#include "prx/libSceNpTrophy2/include/NpTrophy2Constants.hpp"
#include "prx/libSceNpTrophy2/include/NpTrophy2Types.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "NpTrophy2 bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T));
    }

    template <typename T>
    T* CrossingGuard(std::size_t spillBytes = 1) const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T) + spillBytes);
    }

    void FillWritable(unsigned char byte = 0xA5) const {
        std::memset(base, byte, pageSize);
    }

    bool WritableIsFilled(unsigned char byte = 0xA5) const {
        for (std::size_t i = 0; i < pageSize; ++i) {
            if (static_cast<unsigned char>(base[i]) != byte) return false;
        }
        return true;
    }
};

struct ReadOnlySpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    ReadOnlySpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        std::memset(region, 0x5A, pageSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(region, pageSize, PAGE_READONLY, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        std::memset(region, 0x5A, pageSize);
        Require(mprotect(region, pageSize, PROT_READ) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~ReadOnlySpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlySpan(const ReadOnlySpan&) = delete;
    ReadOnlySpan& operator=(const ReadOnlySpan&) = delete;

    template <typename T>
    T* As() const {
        return reinterpret_cast<T*>(base);
    }
};

template <typename Call>
bool ThrowsInvalidArgumentPreservingErrno(Call call) {
    errno = 71;
    try {
        call();
    } catch (const std::invalid_argument&) {
        return errno == 71;
    }
    return false;
}

void TestContextAndHandleBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    guard.FillWritable();
    int* exactCtx = guard.ExactEnd<int>();
    Require(sceNpTrophy2CreateContext(exactCtx, 1, 0, 0) == SCE_NP_TROPHY2_OK);
    const int createdCtx = *exactCtx;
    Require(createdCtx >= NP_TROPHY2_CONTEXT_DEFAULT);
    Require(sceNpTrophy2DestroyContext(createdCtx) == SCE_NP_TROPHY2_OK);

    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2CreateContext(guard.CrossingGuard<int>(), 1, 0, 0);
    }));
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2CreateContext(ro.As<int>(), 1, 0, 0);
    }));

    guard.FillWritable();
    int* exactHandle = guard.ExactEnd<int>();
    Require(sceNpTrophy2CreateHandle(exactHandle) == SCE_NP_TROPHY2_OK);
    Require(*exactHandle == NP_TROPHY2_HANDLE_DEFAULT);
    Require(sceNpTrophy2DestroyHandle(*exactHandle) == SCE_NP_TROPHY2_OK);

    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2CreateHandle(guard.CrossingGuard<int>());
    }));
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2CreateHandle(ro.As<int>());
    }));
}

void TestGameInfoBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    guard.FillWritable();
    auto* exactDetails = guard.ExactEnd<NpTrophy2GameDetails>();
    Require(sceNpTrophy2GetGameInfo(1, 1, exactDetails, nullptr) == SCE_NP_TROPHY2_OK);
    Require(exactDetails->num_trophies != 0);

    guard.FillWritable();
    auto* exactData = guard.ExactEnd<NpTrophy2GameData>();
    Require(sceNpTrophy2GetGameInfo(1, 1, nullptr, exactData) == SCE_NP_TROPHY2_OK);
    Require(exactData->progress_percentage <= 100);

    guard.FillWritable();
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGameInfo(1, 1, guard.CrossingGuard<NpTrophy2GameDetails>(), nullptr);
    }));
    Require(guard.WritableIsFilled());
    NpTrophy2GameDetails scratchDetails{};
    std::memset(&scratchDetails, 0xA5, sizeof(scratchDetails));
    const NpTrophy2GameDetails untouchedDetails = scratchDetails;
    guard.FillWritable();
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGameInfo(1, 1, &scratchDetails, guard.CrossingGuard<NpTrophy2GameData>());
    }));
    Require(std::memcmp(&scratchDetails, &untouchedDetails, sizeof(scratchDetails)) == 0);
    Require(guard.WritableIsFilled());
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGameInfo(1, 1, &scratchDetails, ro.As<NpTrophy2GameData>());
    }));
    Require(std::memcmp(&scratchDetails, &untouchedDetails, sizeof(scratchDetails)) == 0);
    NpTrophy2GameData scratchData{};
    std::memset(&scratchData, 0xA5, sizeof(scratchData));
    const NpTrophy2GameData untouchedData = scratchData;
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGameInfo(1, 1, ro.As<NpTrophy2GameDetails>(), &scratchData);
    }));
    Require(std::memcmp(&scratchData, &untouchedData, sizeof(scratchData)) == 0);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGameInfo(1, 1, ro.As<NpTrophy2GameDetails>(), nullptr);
    }));
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGameInfo(1, 1, nullptr, ro.As<NpTrophy2GameData>());
    }));
}

void TestGroupInfoBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    guard.FillWritable();
    auto* exactDetails = guard.ExactEnd<NpTrophy2GroupDetails>();
    Require(sceNpTrophy2GetGroupInfo(1, 1, 2, exactDetails, nullptr) == SCE_NP_TROPHY2_OK);
    Require(exactDetails->group_id == 2);

    guard.FillWritable();
    auto* exactData = guard.ExactEnd<NpTrophy2GroupData>();
    Require(sceNpTrophy2GetGroupInfo(1, 1, 2, nullptr, exactData) == SCE_NP_TROPHY2_OK);
    Require(exactData->group_id == 2);

    guard.FillWritable();
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfo(1, 1, 2, guard.CrossingGuard<NpTrophy2GroupDetails>(), nullptr);
    }));
    Require(guard.WritableIsFilled());
    NpTrophy2GroupDetails scratchDetails{};
    std::memset(&scratchDetails, 0xA5, sizeof(scratchDetails));
    const NpTrophy2GroupDetails untouchedDetails = scratchDetails;
    guard.FillWritable();
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfo(1, 1, 2, &scratchDetails, guard.CrossingGuard<NpTrophy2GroupData>());
    }));
    Require(std::memcmp(&scratchDetails, &untouchedDetails, sizeof(scratchDetails)) == 0);
    Require(guard.WritableIsFilled());
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfo(1, 1, 2, &scratchDetails, ro.As<NpTrophy2GroupData>());
    }));
    Require(std::memcmp(&scratchDetails, &untouchedDetails, sizeof(scratchDetails)) == 0);
    NpTrophy2GroupData scratchData{};
    std::memset(&scratchData, 0xA5, sizeof(scratchData));
    const NpTrophy2GroupData untouchedData = scratchData;
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfo(1, 1, 2, ro.As<NpTrophy2GroupDetails>(), &scratchData);
    }));
    Require(std::memcmp(&scratchData, &untouchedData, sizeof(scratchData)) == 0);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfo(1, 1, 2, nullptr, guard.CrossingGuard<NpTrophy2GroupData>());
    }));
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfo(1, 1, 2, ro.As<NpTrophy2GroupDetails>(), nullptr);
    }));

    guard.FillWritable();
    std::uint32_t* exactCount = guard.ExactEnd<std::uint32_t>();
    Require(sceNpTrophy2GetGroupInfoArray(1, 1, 0, 1, nullptr, nullptr, exactCount) == SCE_NP_TROPHY2_OK);
    Require(*exactCount == 1);

    std::uint32_t count = 77;
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfoArray(1, 1, 0, 1, guard.CrossingGuard<NpTrophy2GroupDetails>(), nullptr, &count);
    }));
    Require(count == 77);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfoArray(1, 1, 0, 1, nullptr, guard.CrossingGuard<NpTrophy2GroupData>(), &count);
    }));
    Require(count == 77);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfoArray(1, 1, 0, 1, nullptr, nullptr, guard.CrossingGuard<std::uint32_t>());
    }));
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupInfoArray(1, 1, 0, 1, nullptr, nullptr, ro.As<std::uint32_t>());
    }));
}

void TestTrophyInfoBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    guard.FillWritable();
    auto* exactDetails = guard.ExactEnd<NpTrophy2Details>();
    Require(sceNpTrophy2GetTrophyInfo(1, 1, 3, exactDetails, nullptr) == SCE_NP_TROPHY2_OK);
    Require(exactDetails->trophy_id == 3);

    guard.FillWritable();
    auto* exactData = guard.ExactEnd<NpTrophy2Data>();
    Require(sceNpTrophy2GetTrophyInfo(1, 1, 3, nullptr, exactData) == SCE_NP_TROPHY2_OK);
    Require(exactData->trophy_id == 3);

    guard.FillWritable();
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfo(1, 1, 3, guard.CrossingGuard<NpTrophy2Details>(), nullptr);
    }));
    Require(guard.WritableIsFilled());
    NpTrophy2Details scratchDetails{};
    std::memset(&scratchDetails, 0xA5, sizeof(scratchDetails));
    const NpTrophy2Details untouchedDetails = scratchDetails;
    guard.FillWritable();
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfo(1, 1, 3, &scratchDetails, guard.CrossingGuard<NpTrophy2Data>());
    }));
    Require(std::memcmp(&scratchDetails, &untouchedDetails, sizeof(scratchDetails)) == 0);
    Require(guard.WritableIsFilled());
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfo(1, 1, 3, &scratchDetails, ro.As<NpTrophy2Data>());
    }));
    Require(std::memcmp(&scratchDetails, &untouchedDetails, sizeof(scratchDetails)) == 0);
    NpTrophy2Data scratchData{};
    std::memset(&scratchData, 0xA5, sizeof(scratchData));
    const NpTrophy2Data untouchedData = scratchData;
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfo(1, 1, 3, ro.As<NpTrophy2Details>(), &scratchData);
    }));
    Require(std::memcmp(&scratchData, &untouchedData, sizeof(scratchData)) == 0);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfo(1, 1, 3, nullptr, guard.CrossingGuard<NpTrophy2Data>());
    }));
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfo(1, 1, 3, nullptr, ro.As<NpTrophy2Data>());
    }));

    guard.FillWritable();
    std::uint32_t* exactCount = guard.ExactEnd<std::uint32_t>();
    Require(sceNpTrophy2GetTrophyInfoArray(1, 1, 0, 1, nullptr, nullptr, exactCount) == SCE_NP_TROPHY2_OK);
    Require(*exactCount == 1);

    std::uint32_t count = 88;
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfoArray(1, 1, 0, 1, guard.CrossingGuard<NpTrophy2Details>(), nullptr, &count);
    }));
    Require(count == 88);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfoArray(1, 1, 0, 1, nullptr, guard.CrossingGuard<NpTrophy2Data>(), &count);
    }));
    Require(count == 88);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfoArray(1, 1, 0, 1, nullptr, nullptr, guard.CrossingGuard<std::uint32_t>());
    }));
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyInfoArray(1, 1, 0, 1, ro.As<NpTrophy2Details>(), nullptr, &count);
    }));
}

void TestIconSizeBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    guard.FillWritable();
    std::size_t* exactSize = guard.ExactEnd<std::size_t>();
    *exactSize = 999;
    Require(sceNpTrophy2GetRewardIcon(1, 1, 1, nullptr, exactSize) == SCE_NP_TROPHY2_ERROR_ICON_FILE_NOT_FOUND);
    Require(*exactSize == 0);

    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetRewardIcon(1, 1, 1, nullptr, guard.CrossingGuard<std::size_t>());
    }));
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetRewardIcon(1, 1, 1, nullptr, ro.As<std::size_t>());
    }));

    guard.FillWritable();
    *exactSize = 999;
    Require(sceNpTrophy2GetGameIcon(1, 1, nullptr, exactSize) == SCE_NP_TROPHY2_ERROR_ICON_FILE_NOT_FOUND);
    Require(*exactSize == 0);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGameIcon(1, 1, nullptr, guard.CrossingGuard<std::size_t>());
    }));

    guard.FillWritable();
    *exactSize = 999;
    Require(sceNpTrophy2GetGroupIcon(1, 1, 0, nullptr, exactSize) == SCE_NP_TROPHY2_ERROR_ICON_FILE_NOT_FOUND);
    Require(*exactSize == 0);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetGroupIcon(1, 1, 0, nullptr, ro.As<std::size_t>());
    }));

    guard.FillWritable();
    *exactSize = 999;
    Require(sceNpTrophy2GetTrophyIcon(1, 1, 0, nullptr, exactSize) == SCE_NP_TROPHY2_ERROR_ICON_FILE_NOT_FOUND);
    Require(*exactSize == 0);
    Require(ThrowsInvalidArgumentPreservingErrno([&] {
        sceNpTrophy2GetTrophyIcon(1, 1, 0, nullptr, guard.CrossingGuard<std::size_t>());
    }));
}

}

int main() {
    GuardSpan guard;
    ReadOnlySpan ro;
    TestContextAndHandleBounds(guard, ro);
    TestGameInfoBounds(guard, ro);
    TestGroupInfoBounds(guard, ro);
    TestTrophyInfoBounds(guard, ro);
    TestIconSizeBounds(guard, ro);
    return 0;
}
