#include "ProcessParametersFixture.hpp"
#include "prx/libSceAppContent/include/Api.hpp"
#include "SceTypes.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrParameter = static_cast<int>(0x80D90002u);
constexpr int kErrNotMounted = static_cast<int>(0x80D90004u);
constexpr int kErrNotFound = static_cast<int>(0x80D90005u);
constexpr int kErrDrmNoEntitlement = static_cast<int>(0x80D90007u);
constexpr int kErrGetStoreCountry = static_cast<int>(0x80D91000u);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "AppContent bounds check failed at line %u\n", location.line());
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
    T* Straddle(std::size_t width = sizeof(T), std::size_t overlap = 1) const {
        return reinterpret_cast<T*>(base + pageSize - width + overlap);
    }

    char* BytesFromEnd(std::size_t bytesBeforeGuard) const {
        return reinterpret_cast<char*>(base + pageSize - bytesBeforeGuard);
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();
    std::uint8_t fill = kSentinel;

    explicit ReadOnlyPage(std::uint8_t byteFill = kSentinel) : fill(byteFill) {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, fill, pageSize);
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    bool IsIntact(std::size_t bytes) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != fill) return false;
        }
        return true;
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

struct TempWorkDir {
    std::filesystem::path original;
    std::filesystem::path tempDir;

    TempWorkDir() {
        original = std::filesystem::current_path();
        tempDir = original / ("appcontent-bounds-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Require(std::filesystem::create_directories(tempDir));
        const std::filesystem::path entitlementsPath = tempDir / "entitlements.ini";
        {
            std::ofstream file(entitlementsPath);
            Require(file.good());
        }
#ifdef _WIN32
        Require(_wputenv_s(L"ANYPS5_ENTITLEMENTS", entitlementsPath.c_str()) == 0);
#else
        Require(setenv("ANYPS5_ENTITLEMENTS", entitlementsPath.c_str(), 1) == 0);
#endif
        std::filesystem::current_path(tempDir);
    }

    ~TempWorkDir() {
#ifdef _WIN32
        _wputenv_s(L"ANYPS5_ENTITLEMENTS", L"");
#else
        unsetenv("ANYPS5_ENTITLEMENTS");
#endif
        std::error_code ec;
        std::filesystem::current_path(original, ec);
        std::filesystem::remove_all(tempDir, ec);
    }

    TempWorkDir(const TempWorkDir&) = delete;
    TempWorkDir& operator=(const TempWorkDir&) = delete;
};

void CheckInitBounds(const GuardSpan& span, const ReadOnlyPage& roZero) {
    auto* exactInit = span.ExactEnd<AppContentInitParam>();
    std::memset(exactInit, 0, sizeof(AppContentInitParam));
    AppContentBootParam validBoot{};

    Require(sceAppContentInitialize(span.Straddle<AppContentInitParam>(), &validBoot) == kErrParameter);
    Require(sceAppContentInitialize(exactInit, span.Straddle<AppContentBootParam>()) == kErrParameter);
    Require(sceAppContentInitialize(exactInit, reinterpret_cast<AppContentBootParam*>(roZero.base)) == kErrParameter);
    Require(roZero.IsIntact(sizeof(AppContentBootParam)));

    auto* exactBoot = span.ExactEnd<AppContentBootParam>();
    std::memset(exactBoot, 0, sizeof(AppContentBootParam));
    Require(sceAppContentInitialize(exactInit, exactBoot) == 0);
}

void CheckScalarAndListOutputs(const GuardSpan& span, const ReadOnlyPage& ro) {
    std::uint32_t* exactU32 = span.ExactEnd<std::uint32_t>();
    *exactU32 = 99u;
    Require(sceAppContentGetGameTrialsFlag(exactU32) == 0);
    Require(*exactU32 == 0u);
    Require(sceAppContentGetGameTrialsFlag(span.Straddle<std::uint32_t>()) == kErrParameter);
    Require(sceAppContentGetGameTrialsFlag(reinterpret_cast<std::uint32_t*>(ro.base)) == kErrParameter);
    Require(ro.IsIntact(sizeof(std::uint32_t)));

    *exactU32 = 99u;
    errno = EDOM;
    Require(sceAppContentGetPftFlag(exactU32) == 0);
    Require(errno == EDOM && *exactU32 == 0u);
    Require(sceAppContentGetPftFlag(span.Straddle<std::uint32_t>()) == kErrParameter);
    Require(sceAppContentGetPftFlag(reinterpret_cast<std::uint32_t*>(ro.base)) == kErrParameter);
    Require(ro.IsIntact(sizeof(std::uint32_t)));

    std::int32_t* exactI32 = span.ExactEnd<std::int32_t>();
    *exactI32 = -1;
    Require(sceAppContentAppParamGetInt(0u, exactI32) == 0);
    Require(*exactI32 == 3);
    Require(sceAppContentAppParamGetInt(0u, span.Straddle<std::int32_t>()) == kErrParameter);
    Require(sceAppContentAppParamGetInt(0u, reinterpret_cast<std::int32_t*>(ro.base)) == kErrParameter);
    Require(ro.IsIntact(sizeof(std::int32_t)));

    *exactU32 = 99u;
    Require(sceAppContentGetAddcontInfoList(0u, nullptr, 0u, exactU32) == 0);
    Require(*exactU32 == 0u);
    Require(sceAppContentGetAddcontInfoList(0u, nullptr, 0u, span.Straddle<std::uint32_t>()) == kErrParameter);
    Require(sceAppContentGetAddcontInfoList(0u, nullptr, 0u, reinterpret_cast<std::uint32_t*>(ro.base)) == kErrParameter);
    Require(ro.IsIntact(sizeof(std::uint32_t)));

    *exactU32 = 99u;
    Require(sceAppContentGetAddcontInfoListByIroTag(0u, nullptr, 0u, exactU32) == 0);
    Require(*exactU32 == 0u);
    Require(sceAppContentGetAddcontInfoListByIroTag(0u, nullptr, 0u, span.Straddle<std::uint32_t>()) == kErrParameter);
    Require(sceAppContentGetAddcontInfoListByIroTag(0u, nullptr, 0u, reinterpret_cast<std::uint32_t*>(ro.base)) == kErrParameter);
    Require(ro.IsIntact(sizeof(std::uint32_t)));
}

void CheckLabelAndMountBounds(const GuardSpan& span, const ReadOnlyPage& ro) {
    auto* exactLabel = span.ExactEnd<NpUnifiedEntitlementLabel>();
    std::memset(exactLabel, 0, sizeof(NpUnifiedEntitlementLabel));
    std::uint32_t status = 0;
    AppContentMountPoint outMount{};
    AppContentAddcontInfo info{};
    std::array<char, 8> storeCountry{};
    AppContentEntitlementKey key{};

    Require(sceAppContentGetPlayableStatus(0u, span.Straddle<NpUnifiedEntitlementLabel>(), &status) == kErrParameter);
    Require(sceAppContentGetPlayableStatus(0u, exactLabel, &status) == kErrNotFound);

    Require(sceAppContentCheckBundleLicenseOnDisc(0u, span.Straddle<NpUnifiedEntitlementLabel>()) == kErrParameter);
    Require(sceAppContentCheckBundleLicenseOnDisc(0u, exactLabel) == kErrNotFound);

    Require(sceAppContentAddcontMount(0u, span.Straddle<NpUnifiedEntitlementLabel>(), &outMount) == kErrParameter);
    Require(sceAppContentAddcontMount(0u, exactLabel, &outMount) == kErrNotFound);

    Require(sceAppContentGetAddcontInfo(0u, span.Straddle<NpUnifiedEntitlementLabel>(), &info) == kErrParameter);
    Require(sceAppContentGetAddcontInfo(0u, exactLabel, &info) == kErrDrmNoEntitlement);

    Require(sceAppContentGetDownloadedStoreCountry(0u, span.Straddle<NpUnifiedEntitlementLabel>(), storeCountry.data()) == kErrParameter);
    Require(sceAppContentGetDownloadedStoreCountry(0u, exactLabel, storeCountry.data()) == kErrGetStoreCountry);

    Require(sceAppContentGetEntitlementKey(0u, span.Straddle<NpUnifiedEntitlementLabel>(), &key) == kErrParameter);
    Require(sceAppContentGetEntitlementKey(0u, exactLabel, &key) == kErrDrmNoEntitlement);

    Require(sceAppContentAddcontUnmount(span.Straddle<AppContentMountPoint>()) == kErrParameter);
    Require(sceAppContentDownloadDataFormat(span.Straddle<AppContentMountPoint>()) == kErrParameter);
    Require(sceAppContentTemporaryDataFormat(span.Straddle<AppContentMountPoint>()) == kErrParameter);
    Require(sceAppContentTemporaryDataUnmount(span.Straddle<AppContentMountPoint>()) == kErrParameter);

    auto* exactMount = span.ExactEnd<AppContentMountPoint>();
    std::memset(exactMount, 0, sizeof(AppContentMountPoint));
    std::memcpy(exactMount->data, "/none", 6);
    Require(sceAppContentAddcontUnmount(exactMount) == kErrNotFound);
    Require(sceAppContentDownloadDataFormat(exactMount) == kErrNotMounted);
    Require(sceAppContentTemporaryDataFormat(exactMount) == kErrNotMounted);
    Require(sceAppContentTemporaryDataUnmount(exactMount) == kErrNotMounted);

    std::size_t* exactSpace = span.ExactEnd<std::size_t>();
    *exactSpace = 12345u;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(span.Straddle<AppContentMountPoint>(), exactSpace) == kErrParameter);

    AppContentMountPoint downloadMount{};
    std::memcpy(downloadMount.data, "/download1", 11);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&downloadMount, span.Straddle<std::size_t>()) == kErrParameter);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&downloadMount, reinterpret_cast<std::size_t*>(ro.base)) == kErrParameter);
    Require(ro.IsIntact(sizeof(std::size_t)));
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&downloadMount, exactSpace) == 0);
    Require(*exactSpace == 0u);

    Require(sceAppContentTemporaryDataMount2(1u, span.Straddle<AppContentMountPoint>()) == kErrParameter);
    Require(sceAppContentTemporaryDataMount2(1u, reinterpret_cast<AppContentMountPoint*>(ro.base)) == kErrParameter);
    Require(ro.IsIntact(sizeof(AppContentMountPoint)));
    std::memset(exactMount, 0, sizeof(AppContentMountPoint));
    Require(sceAppContentTemporaryDataMount2(1u, exactMount) == 0);
    Require(std::strncmp(exactMount->data, "/temp0", sizeof(exactMount->data)) == 0);

    const AppContentMountPoint tempMount = *exactMount;
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(span.Straddle<AppContentMountPoint>(), exactSpace) == kErrParameter);
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(&tempMount, span.Straddle<std::size_t>()) == kErrParameter);
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(&tempMount, reinterpret_cast<std::size_t*>(ro.base)) == kErrParameter);
    Require(ro.IsIntact(sizeof(std::size_t)));
    *exactSpace = 0u;
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(&tempMount, exactSpace) == 0);
    Require(sceAppContentTemporaryDataUnmount(&tempMount) == 0);

    char* unterminated = span.BytesFromEnd(4);
    std::memcpy(unterminated, "PPSA", 4);
    Require(sceAppContentRequestPatchInstall(unterminated) == kErrParameter);
}

}

int main() {
    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    const std::uint32_t sdkVersion = 0x01500000u;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));

    TempWorkDir workDir;
    GuardSpan span;
    ReadOnlyPage ro(kSentinel);
    ReadOnlyPage roZero(0u);

    CheckInitBounds(span, roZero);
    CheckScalarAndListOutputs(span, ro);
    CheckLabelAndMountBounds(span, ro);

    return 0;
}
