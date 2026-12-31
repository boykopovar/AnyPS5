#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceHmd2/Hmd2.hpp"
#include "prx/libSceHmd2/include/Api.hpp"

#include <array>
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

namespace {

constexpr std::uint8_t Sentinel = 0xa5;
constexpr std::size_t ReprojectionStatusSize = 0x68;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::abort();
}

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = EIO;
}

class ScopedHostHooks {
public:
    explicit ScopedHostHooks(void (*hook)(std::uintptr_t, std::size_t)) {
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(hook);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(hook);
    }

    ~ScopedHostHooks() {
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }

    ScopedHostHooks(const ScopedHostHooks&) = delete;
    ScopedHostHooks& operator=(const ScopedHostHooks&) = delete;
};

class GuardedPair {
public:
    unsigned char* base = nullptr;
    std::size_t page = 0;

    GuardedPair() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "VirtualAlloc failed");
        DWORD previous = 0;
        Require(VirtualProtect(base + page, page, PAGE_NOACCESS, &previous) != 0, "VirtualProtect guard failed");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "sysconf page size failed");
        page = static_cast<std::size_t>(pageSize);
        void* mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "mmap failed");
        base = static_cast<unsigned char*>(mapping);
        Require(mprotect(base + page, page, PROT_NONE) == 0, "mprotect guard failed");
#endif
    }

    ~GuardedPair() {
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0, "VirtualFree failed");
#else
        Require(munmap(base, page * 2) == 0, "munmap failed");
#endif
    }

    GuardedPair(const GuardedPair&) = delete;
    GuardedPair& operator=(const GuardedPair&) = delete;

    void SetWritable(bool writable) {
#ifdef _WIN32
        DWORD previous = 0;
        const DWORD prot = writable ? PAGE_READWRITE : PAGE_READONLY;
        Require(VirtualProtect(base, page, prot, &previous) != 0, "VirtualProtect toggle failed");
#else
        const int prot = writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
        Require(mprotect(base, page, prot) == 0, "mprotect toggle failed");
#endif
    }

    void FillWritable(std::uint8_t value) {
        SetWritable(true);
        std::memset(base, value, page);
    }

    bool CheckRange(std::size_t offset, std::size_t length, std::uint8_t value) const {
        for (std::size_t i = 0; i < length; ++i) {
            if (base[offset + i] != value) return false;
        }
        return true;
    }
};

template <typename T>
T* AtOffset(GuardedPair& pair, std::size_t offset) {
    return reinterpret_cast<T*>(pair.base + offset);
}

void TestDeviceInformationBounds(GuardedPair& pair) {
    ScopedHostHooks hooks(ClobberErrno);
    const std::array<std::size_t, 3> offsets{
        pair.page - 1,
        pair.page - 14,
        pair.page - sizeof(Hmd2::DeviceInformation) + 1,
    };

    for (const std::size_t offset : offsets) {
        pair.FillWritable(Sentinel);
        errno = ENOENT;
        Require(sceHmd2GetDeviceInformation(AtOffset<Hmd2::DeviceInformation>(pair, offset)) == Hmd2::ParameterNull,
                "GetDeviceInformation straddling");
        Require(errno == ENOENT, "GetDeviceInformation straddling errno");
        Require(pair.CheckRange(offset, pair.page - offset, Sentinel),
                "GetDeviceInformation straddling untouched");
    }

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    errno = ENOENT;
    Require(sceHmd2GetDeviceInformation(AtOffset<Hmd2::DeviceInformation>(pair, 0)) == Hmd2::ParameterNull,
            "GetDeviceInformation read-only");
    Require(errno == ENOENT, "GetDeviceInformation read-only errno");
    Require(pair.CheckRange(0, sizeof(Hmd2::DeviceInformation), Sentinel),
            "GetDeviceInformation read-only untouched");
    pair.SetWritable(true);

    Hmd2::DeviceInformation info{};
    std::memset(&info, Sentinel, sizeof(info));
    errno = ENOENT;
    Require(sceHmd2GetDeviceInformation(&info) == Hmd2::NotInitialized, "GetDeviceInformation valid pre-init");
    Require(errno == ENOENT, "GetDeviceInformation valid pre-init errno");
    const Hmd2::DeviceInformation cleared{};
    Require(std::memcmp(&info, &cleared, sizeof(info)) == 0, "GetDeviceInformation zeroed");

    for (const std::size_t offset : {pair.page - 1, pair.page - sizeof(Hmd2::DeviceInformation) + 1}) {
        pair.FillWritable(Sentinel);
        errno = ERANGE;
        Require(sceHmd2GetDeviceInformationByHandle(0, AtOffset<Hmd2::DeviceInformation>(pair, offset)) == Hmd2::ParameterNull,
                "GetDeviceInformationByHandle(0) straddling");
        Require(errno == ERANGE, "GetDeviceInformationByHandle(0) straddling errno");
        Require(pair.CheckRange(offset, pair.page - offset, Sentinel),
                "GetDeviceInformationByHandle(0) straddling untouched");
    }

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    errno = ERANGE;
    Require(sceHmd2GetDeviceInformationByHandle(0, AtOffset<Hmd2::DeviceInformation>(pair, 0)) == Hmd2::ParameterNull,
            "GetDeviceInformationByHandle(0) read-only");
    Require(errno == ERANGE, "GetDeviceInformationByHandle(0) read-only errno");
    Require(pair.CheckRange(0, sizeof(Hmd2::DeviceInformation), Sentinel),
            "GetDeviceInformationByHandle(0) read-only untouched");
    pair.SetWritable(true);

    std::memset(&info, Sentinel, sizeof(info));
    errno = ERANGE;
    Require(sceHmd2GetDeviceInformationByHandle(0, &info) == Hmd2::NotInitialized,
            "GetDeviceInformationByHandle(0) valid");
    Require(errno == ERANGE, "GetDeviceInformationByHandle(0) valid errno");
    Require(std::memcmp(&info, &cleared, sizeof(info)) == 0, "GetDeviceInformationByHandle(0) zeroed");

    pair.FillWritable(Sentinel);
    Require(sceHmd2GetDeviceInformationByHandle(1, AtOffset<Hmd2::DeviceInformation>(pair, pair.page - 1)) == Hmd2::InvalidHandle,
            "GetDeviceInformationByHandle(1) straddling");
    Require(pair.CheckRange(pair.page - 1, 1, Sentinel), "GetDeviceInformationByHandle(1) straddling untouched");

    std::memset(&info, Sentinel, sizeof(info));
    Hmd2::DeviceInformation before = info;
    Require(sceHmd2GetDeviceInformationByHandle(1, &info) == Hmd2::InvalidHandle,
            "GetDeviceInformationByHandle(1) valid");
    Require(std::memcmp(&info, &before, sizeof(info)) == 0, "GetDeviceInformationByHandle(1) untouched");
}

void TestReprojectionBounds(GuardedPair& pair) {
    alignas(Hmd2::ReprojectionBufferAlign) static std::array<std::uint8_t, Hmd2::ReprojectionBufferSize> work{};
    static std::array<std::uint8_t, 64> display{};
    Hmd2::ReprojectionInitializeParameter validParam{};
    validParam.workMemory = work.data();
    validParam.displayMemory = display.data();

    ScopedHostHooks hooks(ClobberErrno);

    for (const std::size_t offset : {pair.page - 1, pair.page - 36, pair.page - sizeof(Hmd2::ReprojectionInitializeParameter) + 1}) {
        pair.FillWritable(Sentinel);
        std::memcpy(pair.base + offset, &validParam, pair.page - offset);
        errno = ENOENT;
        Require(sceHmd2ReprojectionInitialize(AtOffset<Hmd2::ReprojectionInitializeParameter>(pair, offset), nullptr) == Hmd2::ParameterNull,
                "ReprojectionInitialize straddling");
        Require(errno == ENOENT, "ReprojectionInitialize straddling errno");
        std::array<std::uint8_t, ReprojectionStatusSize> probe{};
        Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(probe.data())) == Hmd2::ReprojectionNotInitialized,
                "ReprojectionInitialize straddling left uninitialized");
    }

    pair.SetWritable(true);
    std::memcpy(pair.base, &validParam, sizeof(validParam));
    pair.SetWritable(false);
    errno = ENOENT;
    Require(sceHmd2ReprojectionInitialize(AtOffset<Hmd2::ReprojectionInitializeParameter>(pair, 0), nullptr) == 0,
            "ReprojectionInitialize read-only input");
    Require(errno == ENOENT, "ReprojectionInitialize read-only input errno");
    pair.SetWritable(true);

    for (const std::size_t offset : {pair.page - 1, pair.page - 0x34, pair.page - 0x67}) {
        pair.FillWritable(Sentinel);
        errno = ERANGE;
        Require(sceHmd2ReprojectionGetStatus(AtOffset<Hmd2::ReprojectionStatus>(pair, offset)) == Hmd2::ParameterNull,
                "ReprojectionGetStatus straddling");
        Require(errno == ERANGE, "ReprojectionGetStatus straddling errno");
        Require(pair.CheckRange(offset, pair.page - offset, Sentinel), "ReprojectionGetStatus straddling untouched");
    }

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    errno = ERANGE;
    Require(sceHmd2ReprojectionGetStatus(AtOffset<Hmd2::ReprojectionStatus>(pair, 0)) == Hmd2::ParameterNull,
            "ReprojectionGetStatus read-only");
    Require(errno == ERANGE, "ReprojectionGetStatus read-only errno");
    Require(pair.CheckRange(0, ReprojectionStatusSize, Sentinel), "ReprojectionGetStatus read-only untouched");
    pair.SetWritable(true);

    std::array<std::uint8_t, ReprojectionStatusSize> statusBytes{};
    errno = ERANGE;
    Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(statusBytes.data())) == 0,
            "ReprojectionGetStatus valid");
    Require(errno == ERANGE, "ReprojectionGetStatus valid errno");
    std::array<std::uint64_t, 4> timestamps{};
    std::memcpy(timestamps.data(), statusBytes.data() + 0x28, sizeof(timestamps));
    Require(timestamps[0] <= timestamps[1] && timestamps[1] <= timestamps[2] &&
                timestamps[2] <= timestamps[3] && timestamps[3] > timestamps[0],
            "ReprojectionGetStatus timestamps monotonic");

    Require(sceHmd2ReprojectionTerminate() == 0, "ReprojectionTerminate");
    pair.FillWritable(Sentinel);
    Require(sceHmd2ReprojectionGetStatus(AtOffset<Hmd2::ReprojectionStatus>(pair, pair.page - 1)) == Hmd2::ReprojectionNotInitialized,
            "ReprojectionGetStatus after terminate straddling");
    Require(pair.CheckRange(pair.page - 1, 1, Sentinel), "ReprojectionGetStatus after terminate untouched");
}

void TestReprojectionWorkMemoryBounds(GuardedPair& pair) {
    ScopedHostHooks hooks(ClobberErrno);
    std::array<std::uint8_t, 64> display{};
    Hmd2::ReprojectionInitializeParameter param{};
    param.displayMemory = display.data();

    param.workMemory = reinterpret_cast<void*>(std::uintptr_t{0x10});
    errno = ENOENT;
    Require(sceHmd2ReprojectionInitialize(&param, nullptr) == Hmd2::ParameterNull,
            "ReprojectionInitialize unmapped work memory");
    Require(errno == ENOENT, "ReprojectionInitialize unmapped work memory errno");
    std::array<std::uint8_t, ReprojectionStatusSize> probe{};
    Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(probe.data())) == Hmd2::ReprojectionNotInitialized,
            "ReprojectionInitialize unmapped work memory left uninitialized");

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    param.workMemory = pair.base;
    errno = ENOENT;
    Require(sceHmd2ReprojectionInitialize(&param, nullptr) == Hmd2::ParameterNull,
            "ReprojectionInitialize read-only work memory");
    Require(errno == ENOENT, "ReprojectionInitialize read-only work memory errno");
    Require(pair.CheckRange(0, sizeof(Hmd2::ReprojectionState), Sentinel),
            "ReprojectionInitialize read-only work memory untouched");
    Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(probe.data())) == Hmd2::ReprojectionNotInitialized,
            "ReprojectionInitialize read-only work memory left uninitialized");

    pair.SetWritable(true);
    pair.FillWritable(Sentinel);
    param.workMemory = pair.base;
    param.timingInterval = 2500;
    errno = ENOENT;
    Require(sceHmd2ReprojectionInitialize(&param, nullptr) == 0, "ReprojectionInitialize guarded work memory");
    Require(errno == ENOENT, "ReprojectionInitialize guarded work memory errno");
    Hmd2::ReprojectionState state{};
    std::memcpy(&state, pair.base, sizeof(state));
    Require(state.outputMode == 0 && state.timingUs == 2500, "ReprojectionInitialize guarded work memory state");
    Require(pair.CheckRange(sizeof(Hmd2::ReprojectionState), sizeof(Hmd2::ReprojectionState), Sentinel),
            "ReprojectionInitialize guarded work memory leaves following bytes untouched");

    pair.SetWritable(false);
    errno = ERANGE;
    Require(sceHmd2ReprojectionSetTiming(3000) == Hmd2::ParameterNull, "ReprojectionSetTiming read-only work memory");
    Require(errno == ERANGE, "ReprojectionSetTiming read-only work memory errno");
    std::memcpy(&state, pair.base, sizeof(state));
    Require(state.timingUs == 2500, "ReprojectionSetTiming read-only work memory left timing untouched");

    std::array<std::uint8_t, ReprojectionStatusSize> statusBytes{};
    statusBytes.fill(Sentinel);
    errno = ERANGE;
    Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(statusBytes.data())) == 0,
            "ReprojectionGetStatus read-only work memory");
    Require(errno == ERANGE, "ReprojectionGetStatus read-only work memory errno");
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::memcpy(&first, statusBytes.data() + 0x28, sizeof(first));
    std::memcpy(&second, statusBytes.data() + 0x30, sizeof(second));
    Require(second - first == 2500, "ReprojectionGetStatus read-only work memory timing");

    pair.SetWritable(true);
    Require(sceHmd2ReprojectionSetTiming(3000) == 0, "ReprojectionSetTiming guarded work memory");
    std::memcpy(&state, pair.base, sizeof(state));
    Require(state.timingUs == 3000, "ReprojectionSetTiming guarded work memory updates timing");
    Require(sceHmd2ReprojectionTerminate() == 0, "ReprojectionTerminate guarded work memory");
}

template <typename Fn>
void CheckOutExport(GuardedPair& pair, std::size_t byteSize, const std::array<std::size_t, 2>& offsets,
                    std::int32_t expectedValidRet, const std::uint8_t* expectedBytes, const char* label, Fn fn) {
    for (const std::size_t offset : offsets) {
        pair.FillWritable(Sentinel);
        errno = ENOENT;
        Require(fn(pair.base + offset) == Hmd2::ParameterNull, label);
        Require(errno == ENOENT, label);
        Require(pair.CheckRange(offset, pair.page - offset, Sentinel), label);
    }

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    errno = ENOENT;
    Require(fn(pair.base) == Hmd2::ParameterNull, label);
    Require(errno == ENOENT, label);
    Require(pair.CheckRange(0, byteSize, Sentinel), label);
    pair.SetWritable(true);

    std::array<std::uint8_t, 64> out{};
    out.fill(Sentinel);
    errno = ENOENT;
    Require(fn(out.data()) == expectedValidRet, label);
    Require(errno == ENOENT, label);
    Require(std::memcmp(out.data(), expectedBytes, byteSize) == 0, label);
}

void TestCopyGuestOutExports(GuardedPair& pair) {
    ScopedHostHooks hooks(ClobberErrno);

    const std::array<std::uint8_t, 5> expectedTwo{0x02, 0x00, 0x00, 0x00, 0x00};
    CheckOutExport(pair, 5, {pair.page - 1, pair.page - 4}, 0, expectedTwo.data(), "Hmd2WriteStateTwo",
                   [](void* p) { return Hmd2WriteStateTwo(p); });

    std::uint64_t validSecondary = Sentinel;
    for (const std::size_t offset : {pair.page - 1, pair.page - 7}) {
        pair.FillWritable(Sentinel);
        validSecondary = 0x5a5a5a5a5a5a5a5aull;
        errno = ERANGE;
        Require(Hmd2WriteSize0x2000Align0x100(AtOffset<std::uint64_t>(pair, offset), &validSecondary) == Hmd2::ParameterNull,
                "Hmd2WriteSize a0 straddling");
        Require(errno == ERANGE, "Hmd2WriteSize a0 straddling errno");
        Require(pair.CheckRange(offset, pair.page - offset, Sentinel), "Hmd2WriteSize a0 straddling untouched");
        Require(validSecondary == 0x5a5a5a5a5a5a5a5aull, "Hmd2WriteSize a1 untouched on a0 failure");
    }

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    validSecondary = 0x5a5a5a5a5a5a5a5aull;
    errno = ERANGE;
    Require(Hmd2WriteSize0x2000Align0x100(AtOffset<std::uint64_t>(pair, 0), &validSecondary) == Hmd2::ParameterNull,
            "Hmd2WriteSize a0 read-only");
    Require(errno == ERANGE, "Hmd2WriteSize a0 read-only errno");
    Require(pair.CheckRange(0, sizeof(std::uint64_t), Sentinel), "Hmd2WriteSize a0 read-only untouched");
    Require(validSecondary == 0x5a5a5a5a5a5a5a5aull, "Hmd2WriteSize a1 untouched on a0 read-only");
    pair.SetWritable(true);

    std::uint64_t validPrimary = 0;
    for (const std::size_t offset : {pair.page - 1, pair.page - 7}) {
        pair.FillWritable(Sentinel);
        validPrimary = 0;
        errno = ERANGE;
        Require(Hmd2WriteSize0x2000Align0x100(&validPrimary, AtOffset<std::uint64_t>(pair, offset)) == Hmd2::ParameterNull,
                "Hmd2WriteSize a1 straddling");
        Require(errno == ERANGE, "Hmd2WriteSize a1 straddling errno");
        Require(pair.CheckRange(offset, pair.page - offset, Sentinel), "Hmd2WriteSize a1 straddling untouched");
    }

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    validPrimary = 0;
    errno = ERANGE;
    Require(Hmd2WriteSize0x2000Align0x100(&validPrimary, AtOffset<std::uint64_t>(pair, 0)) == Hmd2::ParameterNull,
            "Hmd2WriteSize a1 read-only");
    Require(errno == ERANGE, "Hmd2WriteSize a1 read-only errno");
    Require(pair.CheckRange(0, sizeof(std::uint64_t), Sentinel), "Hmd2WriteSize a1 read-only untouched");
    pair.SetWritable(true);

    validPrimary = 0;
    validSecondary = 0;
    errno = ERANGE;
    Require(Hmd2WriteSize0x2000Align0x100(&validPrimary, &validSecondary) == 0, "Hmd2WriteSize valid");
    Require(errno == ERANGE, "Hmd2WriteSize valid errno");
    Require(validPrimary == 0x2000 && validSecondary == 0x100, "Hmd2WriteSize valid outputs");

    const std::array<std::uint8_t, 16> expectedFour{
        0xe1, 0xf0, 0x74, 0x3c, 0xd8, 0xf0, 0x74, 0x3c, 0x1f, 0xf1, 0x74, 0x3c, 0xd8, 0xf0, 0x74, 0x3c,
    };
    CheckOutExport(pair, 16, {pair.page - 1, pair.page - 15}, 0, expectedFour.data(), "Hmd2WriteFourConstants",
                   [](void* p) { return Hmd2WriteFourConstants(p); });

    const std::array<std::uint8_t, 24> expectedSix{
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x3f,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x3f,
    };
    CheckOutExport(pair, 24, {pair.page - 1, pair.page - 23}, Hmd2::InvalidHandle, expectedSix.data(),
                   "Hmd2WriteSixHalvesThenInvalidHandle",
                   [](void* p) { return Hmd2WriteSixHalvesThenInvalidHandle(0, p); });

    const std::array<std::uint8_t, 48> expectedTwelve{
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f,
        0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    CheckOutExport(pair, 48, {pair.page - 1, pair.page - 47}, Hmd2::InvalidHandle, expectedTwelve.data(),
                   "Hmd2WriteTwelveHalvesThenInvalidHandle",
                   [](void* p) { return Hmd2WriteTwelveHalvesThenInvalidHandle(0, p); });
}

}

int main() {
    GuardedPair pair;
    TestDeviceInformationBounds(pair);
    TestReprojectionBounds(pair);
    TestReprojectionWorkMemoryBounds(pair);
    TestCopyGuestOutExports(pair);
    return 0;
}
