#include "prx/libSceVisionManager/libSceVisionManager.hpp"
#include "prx/libSceVisionManager/include/InventoryExports.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <sys/mman.h>
#include <unistd.h>
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool value) {
    if (!value) std::abort();
}

template <typename Callable>
bool Throws(Callable&& callable) {
    try {
        callable();
    } catch (const std::exception&) {
        return true;
    }
    return false;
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

std::uintptr_t g_firstAddr = 0;
std::uintptr_t g_secondAddr = 0;
std::uintptr_t g_thirdAddr = 0;
std::uintptr_t g_outputAddr = 0;
std::size_t g_firstHits = 0;
std::size_t g_secondHits = 0;
std::size_t g_thirdHits = 0;
std::size_t g_outputHits = 0;

void VisionHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_firstAddr && bytes == sizeof(std::uint32_t)) ++g_firstHits;
    if (address == g_secondAddr && bytes == sizeof(std::uint32_t)) ++g_secondHits;
    if (address == g_thirdAddr && bytes == sizeof(std::uint32_t)) ++g_thirdHits;
    if (address == g_outputAddr && bytes == sizeof(std::uint32_t) * 8) ++g_outputHits;
    errno = EIO;
}

} // namespace

int main() {
    constexpr int notOpen = static_cast<int>(0x80E70025u);
    for (int call = 0; call < 2; ++call) {
        Require(sceVisionManagerRequestCalibrateHmd() == notOpen);
        Require(sceVisionManagerRequestCalibrateStereoCamera() == notOpen);
        Require(sceVisionManagerRequestCalibrateTrackingLed() == notOpen);
        Require(sceVisionManagerRequestClose() == notOpen);
        Require(sceVisionManagerRequestRecogUtility() == notOpen);
    }
    constexpr int invalidArg = static_cast<int>(0x80E70000u);
    std::uint64_t version = 0;
    Require(sceVisionManagerGetLibraryVersion(&version) == 0 && version == 0x1020000214072421ull);
    errno = 71;
    Require(sceVisionManagerGetLibraryVersion(reinterpret_cast<std::uint64_t*>(static_cast<std::uintptr_t>(0x10))) == invalidArg && errno == 71);
    std::uint32_t count = 0;
    Require(sceVisionManagerGetNumOfRegisterUserDataSlot(version, &count) == 0 && count == 30);
    errno = 71;
    Require(sceVisionManagerGetNumOfRegisterUserDataSlot(version, reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(0x10))) == invalidArg && errno == 71);
    unsigned char userDataBlock[64] = {};
    std::uint64_t dataSize = 0;
    Require(sceVisionManagerGetRegisterUserDataSize(version, &dataSize) == 0 && dataSize == 0x79e0);
    Require(sceVisionManagerGetRegisterUserDataSize(0x1017000014043000ull, &dataSize) == 0 && dataSize == 0x2200);
    errno = 71;
    Require(sceVisionManagerGetRegisterUserDataSize(0, &dataSize) == invalidArg && errno == 71);
    errno = 71;
    Require(Faults([&] { sceVisionManagerGetRegisterUserDataSize(version, reinterpret_cast<std::uint64_t*>(static_cast<std::uintptr_t>(0x10))); }, "sceVisionManagerGetRegisterUserDataSize") && errno == 71);
    errno = 71;
    Require(Faults([&] { sceVisionManagerGetRegisterUserDataSize(0x1017000014043000ull, nullptr); }, "sceVisionManagerGetRegisterUserDataSize") && errno == 71);
    errno = 71;
    Require(sceVisionManagerGetRegisterUserDataSize(0, nullptr) == invalidArg && errno == 71);
    Require(sceVisionManagerGenerateRegisterUserDataInitialize(nullptr, 0x100000) == invalidArg);
    Require(sceVisionManagerGenerateRegisterUserDataInitialize(userDataBlock, 0xfffff) == invalidArg);
    Require(Throws([&] { sceVisionManagerGenerateRegisterUserDataInitialize(userDataBlock, 0x100000); }));
    int ctx = 1;
    errno = 71;
    Require(sceVisionManagerRequestFindPad(&ctx, reinterpret_cast<const std::int32_t*>(static_cast<std::uintptr_t>(0x10))) == invalidArg && errno == 71);
    errno = 71;
    Require(sceVisionManagerRequestFindPadCorrespondRegion(&ctx, reinterpret_cast<const std::int32_t*>(static_cast<std::uintptr_t>(0x10)), 1, &ctx) == invalidArg && errno == 71);
    errno = 71;
    Require(sceVisionManagerRequestPadTracking(&ctx, reinterpret_cast<const std::int32_t*>(static_cast<std::uintptr_t>(0x10))) == invalidArg && errno == 71);
    unsigned char block[64] = {};
    Require(sceVisionManagerApplyCalibrateHmdResult(nullptr) == invalidArg);
    Require(sceVisionManagerGenerateRegisterUserData(nullptr, block) == invalidArg);
    Require(sceVisionManagerGenerateRegisterUserData(block, nullptr) == invalidArg);
    Require(sceVisionManagerGetCalibrateTrackingLedNecessity(nullptr, block) == invalidArg);
    Require(sceVisionManagerGetCalibrateTrackingLedNecessity(block, nullptr) == invalidArg);
    Require(sceVisionManagerGetHitCountOfRegisterUserData(nullptr, block, 0, block) == invalidArg);
    Require(sceVisionManagerGetHitCountOfRegisterUserData(block, nullptr, 0, block) == invalidArg);
    Require(sceVisionManagerGetHitCountOfRegisterUserData(block, block, 0, nullptr) == invalidArg);
    Require(sceVisionManagerGetRegisterUserDataVersion(nullptr, block, block) == invalidArg);
    Require(sceVisionManagerGetRegisterUserDataVersion(block, nullptr, block) == invalidArg);
    Require(sceVisionManagerGetRegisterUserDataVersion(block, block, nullptr) == invalidArg);
    Require(sceVisionManagerGetResultOfCalibrateStereoCamera(nullptr, block) == invalidArg);
    Require(sceVisionManagerGetResultOfCalibrateStereoCamera(block, nullptr) == invalidArg);
    Require(sceVisionManagerGetResultOfFindFace(nullptr, block, block, block) == invalidArg);
    Require(sceVisionManagerGetResultOfFindFace(block, nullptr, block, block) == invalidArg);
    Require(sceVisionManagerGetResultOfFindFace(block, block, nullptr, block) == invalidArg);
    Require(sceVisionManagerGetResultOfFindFace(block, block, block, nullptr) == invalidArg);
    Require(sceVisionManagerRequestInitializeRegisterUserData(nullptr) == invalidArg);
    Require(sceVisionManagerRequestOpen(nullptr) == invalidArg);
    Require(sceVisionManagerSetCallbackForUpdateCalibrateHmdResult(nullptr) == invalidArg);
    Require(sceVisionManagerSetCallbackForUpdateCalibrateStereoCameraResult(nullptr) == invalidArg);
    Require(sceVisionManagerSetCallbackForUpdateCalibrateTrackingLedResult(nullptr) == invalidArg);
    Require(sceVisionManagerSetCallbackForUpdateRunningStatus(nullptr, block) == invalidArg);
    Require(sceVisionManagerSetCallbackForUpdateRunningStatus(block, nullptr) == invalidArg);
    std::uint32_t first = 0xdeadbeef;
    std::uint32_t second = 0;
    std::uint32_t third = 0;
    Require(sceVisionManagerGetWorkingMemorySize(&first, &second, &third) == 0);
    Require(first == 0 && second == 0x1600000 && third == 0x4200000);
    first = 0x12345678;
    errno = 71;
    second = 0x12345678;
    Require(Faults([&] { sceVisionManagerGetWorkingMemorySize(&first, &second, reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(0x10))); }, "sceVisionManagerGetWorkingMemorySize"));
    Require(errno == 71);
    Require(first == 0 && second == 0x1600000);

    {
#ifdef _WIN32
        const std::size_t pageSize = 4096;
        void* mapping = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(mapping != nullptr);
#else
        const long configuredPageSize = sysconf(_SC_PAGESIZE);
        const std::size_t pageSize = static_cast<std::size_t>(configuredPageSize > 0 ? configuredPageSize : 4096);
        void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
#endif
        auto* base = static_cast<char*>(mapping);
        auto* mappedFirst = reinterpret_cast<std::uint32_t*>(base);
        auto* mappedSecond = reinterpret_cast<std::uint32_t*>(base + 64);
        auto* mappedThird = reinterpret_cast<std::uint32_t*>(base + 128);
        auto* mappedInput = reinterpret_cast<std::uint32_t*>(base + 192);
        auto* mappedOutput = reinterpret_cast<std::uint32_t*>(base + 256);
        *mappedFirst = 0x11111111u;
        *mappedSecond = 0x22222222u;
        *mappedThird = 0x33333333u;
        mappedInput[0] = 35;
        mappedInput[1] = 12;
        g_firstAddr = reinterpret_cast<std::uintptr_t>(mappedFirst);
        g_secondAddr = reinterpret_cast<std::uintptr_t>(mappedSecond);
        g_thirdAddr = reinterpret_cast<std::uintptr_t>(mappedThird);
        g_outputAddr = reinterpret_cast<std::uintptr_t>(mappedOutput);
        g_firstHits = 0;
        g_secondHits = 0;
        g_thirdHits = 0;
        g_outputHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&VisionHostWriteHook);
        errno = 71;
        Require(Faults([&] { sceVisionManagerGetWorkingMemorySize(mappedFirst, mappedSecond, reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(0x10))); }, "sceVisionManagerGetWorkingMemorySize"));
        Require(errno == 71);
        Require(g_firstHits == 1 && g_secondHits == 1 && g_thirdHits == 0);
        Require(*mappedFirst == 0 && *mappedSecond == 0x1600000 && *mappedThird == 0x33333333u);
        g_firstHits = 0;
        g_secondHits = 0;
        g_thirdHits = 0;
        errno = 71;
        Require(sceVisionManagerGetWorkingMemorySize(mappedFirst, mappedSecond, mappedThird) == 0);
        Require(errno == 71);
        Require(g_firstHits == 1 && g_secondHits == 1 && g_thirdHits == 1);
        Require(*mappedFirst == 0 && *mappedSecond == 0x1600000 && *mappedThird == 0x4200000);
        errno = 71;
        Require(libSceVisionManagerUnknown__minus_R5dI6KjYpY_nid_no_patch(reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(0x10)), mappedOutput) == invalidArg);
        Require(errno == 71);
        Require(g_outputHits == 1);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
#ifndef _WIN32
        if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(mapping, pageSize);
            if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize)) {
                const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
                *mappedFirst = 1;
                *mappedSecond = 2;
                *mappedThird = 3;
                mappedOutput[0] = 0;
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
                Require(sceVisionManagerGetWorkingMemorySize(mappedFirst, mappedSecond, mappedThird) == 0);
                Require(*mappedFirst == 0 && *mappedSecond == 0x1600000 && *mappedThird == 0x4200000);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
                Require(libSceVisionManagerUnknown__minus_R5dI6KjYpY_nid_no_patch(mappedInput, mappedOutput) == 0);
                Require(mappedOutput[0] == 10);
            }
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(mapping, pageSize);
        }
        munmap(mapping, pageSize);
#else
        VirtualFree(mapping, 0, MEM_RELEASE);
#endif
    }
    return 0;
}
