#include "prx/libc/include/Api.hpp"
#include "prx/libSceAppContent/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <array>
#include <atomic>
#include <stdexcept>
#include <string>
#include <thread>
#ifndef _WIN32
#include <sys/mman.h>
#endif
#include "ProcessParametersFixture.hpp"

static constexpr int ErrorParameter = static_cast<int>(0x80D90002);
static constexpr int ErrorNotFound = static_cast<int>(0x80D90005);
static constexpr int ErrorDrmNoEntitlement = static_cast<int>(0x80D90007);
static constexpr int ErrorBusy = static_cast<int>(0x80D90003);
static constexpr int ErrorNotMounted = static_cast<int>(0x80D90004);
static constexpr int ErrorGetStoreCountry = static_cast<int>(0x80D91000);
static void Require(bool value) { if (!value) std::abort(); }

static void QuerySpaceWhileFilesChange(const AppContentMountPoint& mount, const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory / "kept");
    { std::ofstream file(directory / "kept" / "data.bin"); file << std::string(64 * 1024, 'k'); }
    std::atomic<bool> stop = false;
    std::atomic<unsigned> rounds = 0;
    std::thread writer([&] {
        while (!stop) {
            for (int index = 0; index < 8; ++index) {
                const auto folder = directory / ("part" + std::to_string(index));
                std::error_code error;
                std::filesystem::create_directory(folder, error);
                { std::ofstream file(folder / "chunk.tmp"); file << "chunk"; }
                { std::ofstream file(directory / ("chunk" + std::to_string(index))); file << "chunk"; }
                std::filesystem::remove(directory / ("chunk" + std::to_string(index)), error);
                std::filesystem::create_directory(directory / ("chunk" + std::to_string(index)), error);
                std::filesystem::remove(directory / ("chunk" + std::to_string(index)), error);
                std::filesystem::remove(folder / "chunk.tmp", error);
                std::filesystem::remove(folder, error);
            }
            ++rounds;
        }
    });
    while (rounds == 0) std::this_thread::yield();
    const unsigned firstRound = rounds;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    for (unsigned queries = 0; queries < 20 || rounds < firstRound + 10 || std::chrono::steady_clock::now() < deadline; ++queries) {
        std::size_t available = 0;
        Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0);
        Require(available <= 2048 - 64 && available >= 2048 - 64 - 16);
    }
    stop = true;
    writer.join();
    Require(sceAppContentDownloadDataFormat(&mount) == 0);
}

int main() {
    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    std::uint32_t sdkVersion = 0x01500000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    constexpr int notInitialized = static_cast<int>(0x80D90001u);
    Require(sceAppContentAddcontMount(0, nullptr, nullptr) == notInitialized);
    Require(sceAppContentAddcontUnmount(nullptr) == notInitialized);
    Require(sceAppContentGetAddcontInfo(0, nullptr, nullptr) == notInitialized);
    Require(sceAppContentGetAddcontInfoList(0, nullptr, 0, nullptr) == notInitialized);
    Require(sceAppContentGetEntitlementKey(0, nullptr, nullptr) == notInitialized);
    Require(sceAppContentAppParamGetInt(0, nullptr) == notInitialized);
    Require(sceAppContentAppParamGetInt(0, reinterpret_cast<int32_t*>(std::uintptr_t{0x10})) == notInitialized);
    char appParam[8]{};
    Require(sceAppContentAppParamGetString(0, appParam, sizeof(appParam)) == notInitialized);
    Require(sceAppContentDownloadDataGetBlockSize(nullptr, nullptr) == notInitialized);
    Require(sceAppContentGetRegion(nullptr) == notInitialized);
    Require(sceAppContentCheckBundleLicenseOnDisc(0, nullptr) == notInitialized);
    Require(sceAppContentGetPlayableStatus(0, nullptr, nullptr) == notInitialized);
    Require(sceAppContentRequestPatchInstall(nullptr) == notInitialized);
    AppContentMountPoint uninitializedMount{};
    auto* const unwritableMount = reinterpret_cast<AppContentMountPoint*>(std::uintptr_t{0x10});
    Require(sceAppContentTemporaryDataMount(nullptr) == notInitialized);
    Require(sceAppContentTemporaryDataMount(&uninitializedMount) == notInitialized);
    Require(sceAppContentTemporaryDataMount2(0, nullptr) == notInitialized);
    Require(sceAppContentTemporaryDataMount2(1, unwritableMount) == notInitialized);
    Require(sceAppContentTemporaryDataUnmount(nullptr) == notInitialized);
    Require(sceAppContentTemporaryDataFormat(nullptr) == notInitialized);
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(nullptr, nullptr) == notInitialized);
    Require(sceAppContentDownloadDataFormat(nullptr) == notInitialized);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(nullptr, nullptr) == notInitialized);
    Require(sceAppContentDownload0Expand(1024) == notInitialized);
    Require(sceAppContentDownload0Shrink(1024) == notInitialized);
    Require(sceAppContentDownload0Shrink(0) == notInitialized);
    Require(sceAppContentDownload1Expand(1024) == notInitialized);
    Require(sceAppContentDownload1Shrink(1024) == notInitialized);
    Require(sceAppContentDownload1Shrink(0) == notInitialized);
    Require(sceAppContentDownload2Shrink(1024) == notInitialized);
    Require(sceAppContentDownload2Shrink(0) == notInitialized);
    Require(sceAppContentDownload2Expand(1024) == notInitialized);
    Require(sceAppContentAddcontDelete(0, nullptr) == notInitialized);
    Require(sceAppContentAddcontEnqueueDownload(0, nullptr) == notInitialized);
    Require(sceAppContentGetAddcontDownloadProgress(0, nullptr, nullptr) == notInitialized);
    Require(sceAppContentAddcontEnqueueDownloadByEntitlemetId(nullptr) == notInitialized);
    Require(sceAppContentAddcontEnqueueDownloadSp(0, nullptr) == notInitialized);
    Require(sceAppContentAddcontMountByEntitlemetId(nullptr, nullptr) == notInitialized);
    Require(sceAppContentAddcontShrink(0, nullptr) == notInitialized);
    Require(sceAppContentGetAddcontInfoByEntitlementId(nullptr, nullptr) == notInitialized);
    Require(sceAppContentGetAddcontInfoListByIroTag(0, nullptr, 0, nullptr) == notInitialized);
    std::uint32_t pftFlag = 0x5a5a5a5a;
    Require(sceAppContentGetPftFlag(&pftFlag) == notInitialized);
    Require(pftFlag == 0x5a5a5a5a);
    Require(sceAppContentGetDownloadedStoreCountry(0, nullptr, nullptr) == notInitialized);
    const std::array<std::uint8_t, 16> mdid{};
    unsigned char matchByte = 0x5a;
    auto* const matches = reinterpret_cast<bool*>(&matchByte);
    Require(sceAppContentUnknown_SWVxsi_ZBlw(nullptr, nullptr) == notInitialized);
    Require(sceAppContentUnknown_SWVxsi_ZBlw(mdid.data(), matches) == notInitialized);
    Require(matchByte == 0x5a);
    const auto original = std::filesystem::current_path();
    const auto directory = original / ("appcontent-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(directory));
    std::filesystem::current_path(directory);
    std::filesystem::create_directories("app0/sce_sys");
    {
        std::ofstream param("app0/sce_sys/param.json", std::ios::binary);
        param << R"({"titleId":"PPSA00000","localizedParameters":{"en-US":{"titleName":"Example"}},"downloadDataSize":0,)"
              R"("userDefinedParam1":23566,"userDefinedParam2":-7,"userDefinedParam3":0,"userDefinedParam4":2147483647})";
        Require(static_cast<bool>(param));
    }
    AppContentInitParam init{};
    AppContentBootParam boot{};
    Require(sceAppContentInitialize(nullptr, &boot) == ErrorParameter);
    Require(sceAppContentInitialize(&init, nullptr) == ErrorParameter);
    errno = 71;
    Require(sceAppContentInitialize(reinterpret_cast<const AppContentInitParam*>(std::uintptr_t{0x10}), &boot) == ErrorParameter);
    Require(errno == 71);
    errno = 71;
    Require(sceAppContentInitialize(&init, reinterpret_cast<AppContentBootParam*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == 71);
    init.reserved[31] = 1;
    Require(sceAppContentInitialize(&init, &boot) == ErrorParameter);
    init.reserved[31] = 0;
    boot.reserved1[3] = 1;
    Require(sceAppContentInitialize(&init, &boot) == ErrorParameter);
    boot.reserved1[3] = 0;
    boot.reserved2[31] = 1;
    Require(sceAppContentInitialize(&init, &boot) == ErrorParameter);
    boot.reserved2[31] = 0;
    boot.attr = 0xffffffffu;
    Require(sceAppContentInitialize(&init, &boot) == 0);
    Require(boot.attr == 0);
    Require(sceAppContentInitialize(nullptr, nullptr) == ErrorBusy);
    sdkVersion = 0x01400000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    Require(sceAppContentInitialize(nullptr, &boot) == 0);
    Require(sceAppContentInitialize(reinterpret_cast<const AppContentInitParam*>(std::uintptr_t{0x10}), &boot) == 0);
#ifndef _WIN32
    void* legacyWriteOnlyPage = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(legacyWriteOnlyPage != MAP_FAILED);
    Require(mprotect(legacyWriteOnlyPage, 4096, PROT_WRITE) == 0);
    auto* const legacyWriteOnlyBoot = static_cast<AppContentBootParam*>(legacyWriteOnlyPage);
    Require(sceAppContentInitialize(nullptr, legacyWriteOnlyBoot) == 0);
    Require(mprotect(legacyWriteOnlyPage, 4096, PROT_READ | PROT_WRITE) == 0);
    Require(legacyWriteOnlyBoot->attr == 0);
    munmap(legacyWriteOnlyPage, 4096);
#endif
    AppContentMountPoint download{};
    std::memcpy(download.data, "/download0", 11);
    const auto reachesService = [](auto call) {
        try {
            call();
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    Require(sceAppContentAppParamGetString(0, nullptr, sizeof(appParam)) == ErrorParameter);
    Require(reachesService([&] { sceAppContentAppParamGetString(0, appParam, sizeof(appParam)); }));
    size_t blockSize = 12345;
    Require(sceAppContentDownloadDataGetBlockSize(nullptr, &blockSize) == ErrorParameter);
    Require(sceAppContentDownloadDataGetBlockSize(&download, nullptr) == ErrorParameter);
    Require(blockSize == 12345);
    blockSize = 0;
    Require(sceAppContentDownloadDataGetBlockSize(&download, &blockSize) == 0);
    Require(blockSize > 0);
    std::uint32_t region = 0;
    Require(sceAppContentGetRegion(nullptr) == ErrorParameter);
    Require(reachesService([&] { sceAppContentGetRegion(&region); }));
    Require(sceAppContentUnknown_SWVxsi_ZBlw(nullptr, matches) == ErrorParameter);
    Require(sceAppContentUnknown_SWVxsi_ZBlw(mdid.data(), nullptr) == ErrorParameter);
    Require(sceAppContentUnknown_SWVxsi_ZBlw(nullptr, nullptr) == ErrorParameter);
    Require(matchByte == 0x5a);
    matchByte = 0;
    Require(sceAppContentUnknown_SWVxsi_ZBlw(mdid.data(), matches) == 0);
    Require(matchByte == 1);
    matchByte = 0;
    errno = EBUSY;
    Require(sceAppContentUnknown_SWVxsi_ZBlw(reinterpret_cast<const void*>(std::uintptr_t{0x10}), matches) == ErrorParameter);
    Require(errno == EBUSY && matchByte == 0);
    Require(sceAppContentUnknown_SWVxsi_ZBlw(mdid.data(), reinterpret_cast<bool*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(matchByte == 0);
    const std::string longest(255, 'a');
    const std::string tooLong(256, 'a');
    Require(sceAppContentRequestPatchInstall(nullptr) == ErrorParameter);
    Require(sceAppContentRequestPatchInstall(tooLong.c_str()) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentRequestPatchInstall(reinterpret_cast<const char*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    Require(reachesService([&] { sceAppContentRequestPatchInstall(longest.c_str()); }));
    size_t availableKb = 12345;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, &availableKb) == 0);
    Require(availableKb == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, nullptr) == ErrorParameter);
    availableKb = 12345;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(nullptr, &availableKb) == ErrorParameter);
    Require(availableKb == 12345);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(nullptr, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(reinterpret_cast<const AppContentMountPoint*>(std::uintptr_t{0x10}), &availableKb) == ErrorParameter);
    Require(availableKb == 12345 && errno == EBUSY);
    errno = EBUSY;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, reinterpret_cast<size_t*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    AppContentMountPoint invalidMount{};
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&invalidMount, &availableKb) == ErrorNotMounted);
    Require(availableKb == 12345);
    const auto downloadData = ResolvePath_nid_no_patch("/download0");
    Require(sceAppContentDownloadDataFormat(&download) == 0);
    Require(std::filesystem::is_directory(downloadData) && std::filesystem::is_empty(downloadData));
    std::filesystem::create_directory(downloadData / "cache");
    { std::ofstream file(downloadData / "cache" / "old.bin"); file << "downloaded"; }
    { std::ofstream file(downloadData / "index.dat"); file << "downloaded"; }
    Require(sceAppContentDownloadDataFormat(nullptr) == ErrorParameter);
    Require(sceAppContentDownloadDataFormat(&invalidMount) == ErrorNotMounted);
    Require(sceAppContentDownloadDataFormat(reinterpret_cast<const AppContentMountPoint*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(std::filesystem::exists(downloadData / "index.dat"));
    Require(sceAppContentDownloadDataFormat(&download) == 0);
    Require(std::filesystem::is_directory(downloadData) && std::filesystem::is_empty(downloadData));
    AppContentMountPoint download2Mount{};
    std::memcpy(download2Mount.data, "/download2", 11);
    const auto download2Data = ResolvePath_nid_no_patch("/download2");
    std::filesystem::create_directories(download2Data);
    { std::ofstream file(downloadData / "preserve.bin"); file << "download0"; }
    { std::ofstream file(download2Data / "old.bin"); file << "download2"; }
    Require(sceAppContentDownloadDataFormat(&download2Mount) == 0);
    Require(std::filesystem::is_directory(download2Data) && std::filesystem::is_empty(download2Data));
    Require(std::filesystem::exists(downloadData / "preserve.bin"));
    Require(sceAppContentDownload2Expand(0) == ErrorParameter);
    Require(sceAppContentDownload2Expand(2 * 1024 * 1024) == 0);
    Require(std::filesystem::is_directory(download2Data));
    size_t download2Space = 0;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download2Mount, &download2Space) == 0);
    Require(download2Space == 2048);
    Require(sceAppContentDownload2Expand(1024 * 1024) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download2Mount, &download2Space) == 0);
    Require(download2Space == 2048);
    QuerySpaceWhileFilesChange(download2Mount, download2Data);
    Require(sceAppContentDownload2Shrink(0) == ErrorParameter);
    Require(sceAppContentDownload2Shrink(3 * 1024 * 1024) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download2Mount, &download2Space) == 0);
    Require(download2Space == 2048);
    Require(sceAppContentDownload2Shrink(1024 * 1024) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download2Mount, &download2Space) == 0);
    Require(download2Space == 1024);
    AppContentMountPoint download1Mount{};
    std::memcpy(download1Mount.data, "/download1", 11);
    const auto download1Data = ResolvePath_nid_no_patch("/download1");
    std::filesystem::create_directories(download1Data);
    { std::ofstream file(download1Data / "old.bin"); file << "download1"; }
    Require(sceAppContentDownloadDataFormat(&download1Mount) == 0);
    Require(std::filesystem::is_directory(download1Data) && std::filesystem::is_empty(download1Data));
    Require(sceAppContentDownload1Expand(0) == ErrorParameter);
    Require(sceAppContentDownload1Expand(2 * 1024 * 1024) == 0);
    Require(std::filesystem::is_directory(download1Data));
    size_t download1Space = 12345;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download1Mount, &download1Space) == 0);
    Require(download1Space == 2048);
    Require(sceAppContentDownload1Expand(1024 * 1024) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download1Mount, &download1Space) == 0);
    Require(download1Space == 2048);
    errno = EBUSY;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download1Mount, reinterpret_cast<size_t*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    { std::ofstream file(download1Data / "used.bin", std::ios::binary); file << std::string(1024, 'x'); }
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download1Mount, &download1Space) == 0);
    Require(download1Space == 2047);
    Require(sceAppContentDownload1Shrink(0) == ErrorParameter);
    Require(sceAppContentDownload1Shrink(3 * 1024 * 1024) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download1Mount, &download1Space) == 0);
    Require(download1Space == 2047);
    Require(sceAppContentDownload1Shrink(1024 * 1024) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download1Mount, &download1Space) == 0);
    Require(download1Space == 1023);
    Require(std::filesystem::exists(downloadData / "preserve.bin"));
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, &availableKb) == 0);
    Require(availableKb == 0);
    Require(reachesService([&] { sceAppContentDownload0Expand(0); }));
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, &availableKb) == 0);
    Require(availableKb == 0);
    Require(sceAppContentDownload0Expand(2) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, &availableKb) == 0);
    Require(availableKb == 2047);
    Require(sceAppContentDownload0Expand(1) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, &availableKb) == 0);
    Require(availableKb == 2047);
    Require(std::filesystem::exists(downloadData / "preserve.bin"));
    Require(sceAppContentDownload0Shrink(0) == ErrorParameter);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, &availableKb) == 0);
    Require(availableKb == 2047);
    Require(sceAppContentDownload0Shrink(3) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, &availableKb) == 0);
    Require(availableKb == 2047);
    Require(sceAppContentDownload0Shrink(1) == 0);
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(&download, &availableKb) == 0);
    Require(availableKb == 1023);
    Require(std::filesystem::exists(downloadData / "preserve.bin"));

    const int32_t expectedParams[] = {3, 23566, -7, 0, 2147483647};
    for (uint32_t id = 0; id < 5; ++id) {
        errno = EBUSY;
        Require(sceAppContentAppParamGetInt(id, reinterpret_cast<int32_t*>(std::uintptr_t{0x10})) == ErrorParameter);
        Require(errno == EBUSY);
        std::array<int32_t, 3> values{0x5a5a5a5a, 0x5a5a5a5a, 0x5a5a5a5a};
        errno = EBUSY;
        Require(sceAppContentAppParamGetInt(id, &values[1]) == 0);
        Require(values[0] == 0x5a5a5a5a && values[1] == expectedParams[id] && values[2] == 0x5a5a5a5a);
        Require(errno == EBUSY);
    }
    int32_t paramValue = 0x5a5a5a5a;
    Require(sceAppContentAppParamGetInt(5, &paramValue) == ErrorParameter);
    Require(paramValue == 0x5a5a5a5a);
    Require(sceAppContentAppParamGetInt(0, nullptr) == ErrorParameter);
    Require(sceAppContentAppParamGetInt(5, reinterpret_cast<int32_t*>(std::uintptr_t{0x10})) == ErrorParameter);

    NpUnifiedEntitlementLabel label{};
    std::memcpy(&label, "ADDCONT000000001", 16);
    AppContentMountPoint mountPoint{};
    std::memset(&mountPoint, 0x5a, sizeof(mountPoint));
    const AppContentMountPoint untouched = mountPoint;
    Require(sceAppContentAddcontMount(0, &label, &mountPoint) == ErrorNotFound);
    Require(std::memcmp(&mountPoint, &untouched, sizeof(mountPoint)) == 0);
    Require(sceAppContentAddcontMount(0, nullptr, &mountPoint) == ErrorParameter);
    Require(sceAppContentAddcontMount(0, &label, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentAddcontMount(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10}), &mountPoint) == ErrorParameter);
    Require(std::memcmp(&mountPoint, &untouched, sizeof(mountPoint)) == 0 && errno == EBUSY);
    std::memcpy(mountPoint.data, "/addcont0", 10);
    Require(sceAppContentAddcontUnmount(&mountPoint) == ErrorNotFound);
    Require(sceAppContentAddcontUnmount(nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentAddcontUnmount(reinterpret_cast<const AppContentMountPoint*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    Require(sceAppContentAddcontEnqueueDownload(0, &label) == ErrorNotFound);
    Require(sceAppContentAddcontEnqueueDownload(7, &label) == ErrorNotFound);
    errno = EBUSY;
    Require(sceAppContentAddcontEnqueueDownload(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    Require(sceAppContentAddcontDelete(0, &label) == ErrorNotFound);
    Require(sceAppContentAddcontDelete(7, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentAddcontDelete(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    unsigned char progress[64];
    std::memset(progress, 0x5a, sizeof(progress));
    unsigned char progressBefore[sizeof(progress)];
    std::memcpy(progressBefore, progress, sizeof(progress));
    Require(sceAppContentGetAddcontDownloadProgress(0, &label, progress) == ErrorNotFound);
    Require(sceAppContentGetAddcontDownloadProgress(7, &label, progress) == ErrorNotFound);
    Require(sceAppContentGetAddcontDownloadProgress(0, nullptr, progress) == ErrorParameter);
    Require(sceAppContentGetAddcontDownloadProgress(0, &label, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentGetAddcontDownloadProgress(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10}), progress) == ErrorParameter);
    Require(errno == EBUSY);
    Require(std::memcmp(progress, progressBefore, sizeof(progress)) == 0);
    Require(sceAppContentAddcontEnqueueDownload(0, nullptr) == ErrorParameter);
    Require(sceAppContentAddcontMount(0, &label, &mountPoint) == ErrorNotFound);

    std::filesystem::create_directory(directory / "temp0");
    { std::ofstream file(directory / "temp0" / "old.txt"); file << "previous run"; }
    Require(sceAppContentInitialize(nullptr, &boot) == 0);
    Require(access_nid_postfix("/temp0/old.txt", 0) == -1);
    Require(sceAppContentTemporaryDataUnmount(nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentTemporaryDataUnmount(reinterpret_cast<const AppContentMountPoint*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    Require(sceAppContentTemporaryDataUnmount(&mountPoint) == ErrorNotMounted);
    Require(sceAppContentTemporaryDataMount2(0, nullptr) == ErrorParameter);
    Require(sceAppContentTemporaryDataMount2(2, unwritableMount) == ErrorParameter);
    Require(sceAppContentTemporaryDataMount2(1, unwritableMount) == ErrorParameter);
    Require(std::filesystem::exists(directory / "temp0" / "old.txt"));
    Require(access_nid_postfix("/temp0/old.txt", 0) == -1);
    Require(sceAppContentTemporaryDataUnmount(&mountPoint) == ErrorNotMounted);
    std::memset(&mountPoint, 0x5a, sizeof(mountPoint));
    Require(sceAppContentTemporaryDataMount2(2, &mountPoint) == ErrorParameter);
    Require(std::memcmp(&mountPoint, &untouched, sizeof(mountPoint)) == 0);
    Require(sceAppContentTemporaryDataMount2(0, &mountPoint) == 0);
    Require(std::strcmp(mountPoint.data, "/temp0") == 0);
    const auto backing = ResolvePath_nid_no_patch("/temp0");
    Require(std::filesystem::exists(backing / "old.txt"));
    { std::ofstream file(backing / "keep.txt"); file << "retained"; }
    { std::ofstream file(directory / "temp01"); file << "unrelated"; }
    AppContentMountPoint second = untouched;
    Require(sceAppContentTemporaryDataMount2(1, &second) == ErrorBusy);
    Require(sceAppContentTemporaryDataMount2(1, unwritableMount) == ErrorBusy);
    Require(std::memcmp(&second, &untouched, sizeof(second)) == 0);
    Require(std::filesystem::exists(backing / "keep.txt"));
    Require(sceAppContentTemporaryDataUnmount(&second) == ErrorNotMounted);
    Require(access_nid_postfix("/temp0/keep.txt", 0) == 0);
    size_t available = 0;
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(&mountPoint, &available) == 0 && available > 0);
    Require(sceAppContentTemporaryDataUnmount(&mountPoint) == 0);
    Require(std::filesystem::exists(backing / "keep.txt"));
    Require(access_nid_postfix("/temp0/keep.txt", 0) == -1 && *__error_nid_postfix() == 2);
    Require(access_nid_postfix("/temp0", 0) == -1 && *__error_nid_postfix() == 2);
    Require(access_nid_postfix("/temp01", 0) == 0);
    Require(sceAppContentTemporaryDataUnmount(&mountPoint) == ErrorNotMounted);
    available = 123;
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(&mountPoint, &available) == ErrorNotMounted && available == 123);
    Require(sceAppContentTemporaryDataFormat(&mountPoint) == ErrorNotMounted);
    Require(sceAppContentTemporaryDataMount2(0, &mountPoint) == 0);
    Require(access_nid_postfix("/temp0/keep.txt", 0) == 0);
    errno = 71;
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(reinterpret_cast<const AppContentMountPoint*>(std::uintptr_t{0x10}), &available) == ErrorParameter);
    Require(errno == 71);
    errno = 71;
    Require(sceAppContentTemporaryDataGetAvailableSpaceKb(&mountPoint, reinterpret_cast<size_t*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == 71);
    Require(sceAppContentTemporaryDataFormat(nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentTemporaryDataFormat(reinterpret_cast<const AppContentMountPoint*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    Require(sceAppContentTemporaryDataFormat(&mountPoint) == 0);
    Require(std::filesystem::is_empty(backing));
    { std::ofstream file(backing / "remove.txt"); file << "format"; }
    Require(sceAppContentTemporaryDataUnmount(&mountPoint) == 0);
    Require(sceAppContentTemporaryDataMount2(1, &mountPoint) == 0);
    Require(std::filesystem::is_empty(backing));
    Require(sceAppContentTemporaryDataUnmount(&mountPoint) == 0);
    Require(sceAppContentTemporaryDataMount(nullptr) == ErrorParameter);
    { std::ofstream file(backing / "remove.txt"); file << "format"; }
    std::memset(&mountPoint, 0x5a, sizeof(mountPoint));
    Require(sceAppContentTemporaryDataMount(&mountPoint) == 0);
    Require(std::strcmp(mountPoint.data, "/temp0") == 0);
    Require(std::filesystem::is_empty(backing));
    Require(sceAppContentTemporaryDataMount(&second) == ErrorBusy);
    Require(sceAppContentTemporaryDataMount2(0, &second) == ErrorBusy);
    Require(sceAppContentTemporaryDataUnmount(&mountPoint) == 0);
    Require(sceAppContentTemporaryDataMount(&mountPoint) == 0);
    Require(sceAppContentTemporaryDataUnmount(&mountPoint) == 0);
    unsigned char info[24];
    std::memset(info, 0x5a, sizeof(info));
    unsigned char untouchedInfo[24];
    std::memcpy(untouchedInfo, info, sizeof(info));
    Require(sceAppContentGetAddcontInfo(0, &label, reinterpret_cast<AppContentAddcontInfo*>(info)) == ErrorDrmNoEntitlement);
    Require(std::memcmp(info, untouchedInfo, sizeof(info)) == 0);
    Require(sceAppContentGetAddcontInfo(0, nullptr, reinterpret_cast<AppContentAddcontInfo*>(info)) == ErrorParameter);
    Require(sceAppContentGetAddcontInfo(0, &label, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentGetAddcontInfo(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10}), reinterpret_cast<AppContentAddcontInfo*>(info)) == ErrorParameter);
    Require(std::memcmp(info, untouchedInfo, sizeof(info)) == 0 && errno == EBUSY);
    const char entitlementId[] = "UP0000-PPSA00000_00-ADDCONT000000001";
    Require(sceAppContentAddcontEnqueueDownloadByEntitlemetId(entitlementId) == ErrorNotFound);
    Require(sceAppContentAddcontEnqueueDownloadByEntitlemetId(nullptr) == ErrorParameter);
    Require(sceAppContentAddcontEnqueueDownloadSp(0, &label) == ErrorNotFound);
    Require(sceAppContentAddcontEnqueueDownloadSp(7, &label) == ErrorNotFound);
    Require(sceAppContentAddcontEnqueueDownloadSp(0, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentAddcontEnqueueDownloadSp(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    Require(sceAppContentAddcontShrink(0, &label) == ErrorNotFound);
    Require(sceAppContentAddcontShrink(7, &label) == ErrorNotFound);
    Require(sceAppContentAddcontShrink(0, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentAddcontShrink(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    std::memset(&mountPoint, 0x5a, sizeof(mountPoint));
    Require(sceAppContentAddcontMountByEntitlemetId(entitlementId, &mountPoint) == ErrorNotFound);
    Require(std::memcmp(&mountPoint, &untouched, sizeof(mountPoint)) == 0);
    Require(sceAppContentAddcontMountByEntitlemetId(nullptr, &mountPoint) == ErrorParameter);
    Require(sceAppContentAddcontMountByEntitlemetId(entitlementId, nullptr) == ErrorParameter);
    Require(std::memcmp(&mountPoint, &untouched, sizeof(mountPoint)) == 0);
    Require(sceAppContentGetAddcontInfoByEntitlementId(entitlementId, reinterpret_cast<AppContentAddcontInfo*>(info)) == ErrorDrmNoEntitlement);
    Require(std::memcmp(info, untouchedInfo, sizeof(info)) == 0);
    Require(sceAppContentGetAddcontInfoByEntitlementId(nullptr, reinterpret_cast<AppContentAddcontInfo*>(info)) == ErrorParameter);
    Require(sceAppContentGetAddcontInfoByEntitlementId(entitlementId, nullptr) == ErrorParameter);
    Require(std::memcmp(info, untouchedInfo, sizeof(info)) == 0);
    Require(sceAppContentGetPftFlag(&pftFlag) == 0);
    Require(pftFlag == 0);
    Require(sceAppContentGetPftFlag(nullptr) == ErrorParameter);
    errno = 71;
    Require(sceAppContentGetPftFlag(reinterpret_cast<uint32_t*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == 71);
    AppContentEntitlementKey key;
    std::memset(&key, 0x5a, sizeof(key));
    const AppContentEntitlementKey untouchedKey = key;
    for (const std::uint32_t serviceLabel : {0u, 7u, 8u, 0xffffffffu}) {
        Require(sceAppContentGetEntitlementKey(serviceLabel, &label, &key) == ErrorDrmNoEntitlement);
        Require(std::memcmp(&key, &untouchedKey, sizeof(key)) == 0);
    }
    Require(sceAppContentGetEntitlementKey(0, nullptr, &key) == ErrorParameter);
    Require(std::memcmp(&key, &untouchedKey, sizeof(key)) == 0);
    Require(sceAppContentGetEntitlementKey(0, &label, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentGetEntitlementKey(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10}), &key) == ErrorParameter);
    Require(std::memcmp(&key, &untouchedKey, sizeof(key)) == 0 && errno == EBUSY);
    unsigned char country[24];
    std::memset(country, 0x5a, sizeof(country));
    unsigned char untouchedCountry[sizeof(country)];
    std::memcpy(untouchedCountry, country, sizeof(country));
    Require(sceAppContentGetDownloadedStoreCountry(0, nullptr, country) == ErrorParameter);
    Require(sceAppContentGetDownloadedStoreCountry(0, &label, nullptr) == ErrorParameter);
    Require(sceAppContentGetDownloadedStoreCountry(0, &label, country) == ErrorGetStoreCountry);
    Require(sceAppContentGetDownloadedStoreCountry(7, &label, country) == ErrorGetStoreCountry);
    errno = EBUSY;
    Require(sceAppContentGetDownloadedStoreCountry(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10}), country) == ErrorParameter);
    Require(errno == EBUSY);
    Require(std::memcmp(country, untouchedCountry, sizeof(country)) == 0);

    Require(sceAppContentCheckBundleLicenseOnDisc(0, &label) == ErrorNotFound);
    Require(sceAppContentCheckBundleLicenseOnDisc(0, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentCheckBundleLicenseOnDisc(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    uint32_t playableStatus = 0x5a5a5a5a;
    Require(sceAppContentGetPlayableStatus(0, &label, &playableStatus) == ErrorNotFound);
    Require(sceAppContentGetPlayableStatus(0, nullptr, &playableStatus) == ErrorParameter);
    Require(sceAppContentGetPlayableStatus(0, &label, nullptr) == ErrorParameter);
    errno = EBUSY;
    Require(sceAppContentGetPlayableStatus(0, reinterpret_cast<const NpUnifiedEntitlementLabel*>(std::uintptr_t{0x10}), &playableStatus) == ErrorParameter);
    Require(errno == EBUSY);

    for (const std::uint32_t version : {0x014fffffu, 0x01500000u, 0x034fffffu, 0x03500000u}) {
        std::memcpy(process.data() + 16, &version, sizeof(version));
        for (char& padding : label.padding) {
            padding = 1;
            const int earlyError = version >= 0x01500000 ? ErrorParameter : ErrorNotFound;
            const int infoError = version >= 0x01500000 ? ErrorParameter : ErrorDrmNoEntitlement;
            const int lateError = version >= 0x03500000 ? ErrorParameter : ErrorNotFound;
            const int countryError = version >= 0x01500000 ? ErrorParameter : ErrorGetStoreCountry;
            Require(sceAppContentAddcontMount(0, &label, &mountPoint) == earlyError);
            Require(sceAppContentGetDownloadedStoreCountry(0, &label, info) == countryError);
            Require(std::memcmp(info, untouchedInfo, sizeof(info)) == 0);
            Require(sceAppContentGetAddcontInfo(0, &label, reinterpret_cast<AppContentAddcontInfo*>(info)) == infoError);
            Require(sceAppContentGetEntitlementKey(0, &label, &key) == infoError);
            Require(std::memcmp(&key, &untouchedKey, sizeof(key)) == 0);
            Require(sceAppContentAddcontEnqueueDownload(0, &label) == earlyError);
            Require(sceAppContentAddcontDelete(0, &label) == lateError);
            Require(sceAppContentGetAddcontDownloadProgress(0, &label, progress) == lateError);
            if (version >= 0x03500000) {
                Require(sceAppContentAddcontEnqueueDownloadSp(0, &label) == ErrorParameter);
                Require(sceAppContentAddcontShrink(0, &label) == ErrorParameter);
            }
            Require(std::memcmp(info, untouchedInfo, sizeof(info)) == 0);
            Require(std::memcmp(progress, progressBefore, sizeof(progress)) == 0);
            padding = 0;
        }
    }

    uint32_t hitNum = 0x5a5a5a5a;
    Require(sceAppContentGetAddcontInfoList(0, nullptr, 0, &hitNum) == 0);
    Require(hitNum == 0);
    hitNum = 0x5a5a5a5a;
    Require(sceAppContentGetAddcontInfoList(0, reinterpret_cast<AppContentAddcontInfo*>(info), 0, &hitNum) == 0);
    Require(hitNum == 0);
    hitNum = 0x5a5a5a5a;
    Require(sceAppContentGetAddcontInfoList(0, nullptr, 1, &hitNum) == 0);
    Require(hitNum == 0);
    hitNum = 0x5a5a5a5a;
    Require(sceAppContentGetAddcontInfoList(0, reinterpret_cast<AppContentAddcontInfo*>(info), 1, &hitNum) == 0);
    Require(hitNum == 0);
    Require(std::memcmp(info, untouchedInfo, sizeof(info)) == 0);
    hitNum = 0x5a5a5a5a;
    Require(sceAppContentGetAddcontInfoList(0, reinterpret_cast<AppContentAddcontInfo*>(0x10), 1, &hitNum) == 0);
    Require(hitNum == 0);
    Require(sceAppContentGetAddcontInfoList(0, reinterpret_cast<AppContentAddcontInfo*>(info), 1, nullptr) == ErrorParameter);
    Require(sceAppContentGetAddcontInfoList(0, nullptr, 0, nullptr) == ErrorParameter);
    Require(sceAppContentGetAddcontInfoList(0, reinterpret_cast<AppContentAddcontInfo*>(info), 0, nullptr) == ErrorParameter);
    Require(sceAppContentGetAddcontInfoList(0, nullptr, 1, nullptr) == ErrorParameter);
    hitNum = 0x5a5a5a5a;
    Require(sceAppContentGetAddcontInfoListByIroTag(1, nullptr, 0, &hitNum) == 0);
    Require(hitNum == 0);
    hitNum = 0x5a5a5a5a;
    Require(sceAppContentGetAddcontInfoListByIroTag(1, reinterpret_cast<AppContentAddcontInfo*>(info), 1, &hitNum) == 0);
    Require(hitNum == 0);
    Require(sceAppContentGetAddcontInfoListByIroTag(1, reinterpret_cast<AppContentAddcontInfo*>(info), 1, nullptr) == 0);
    Require(std::memcmp(info, untouchedInfo, sizeof(info)) == 0);
    Require(sceAppContentGetAddcontInfoListByIroTag(1, nullptr, 0, nullptr) == ErrorParameter);
    Require(sceAppContentGetAddcontInfoListByIroTag(1, reinterpret_cast<AppContentAddcontInfo*>(info), 0, nullptr) == ErrorParameter);
    Require(sceAppContentGetAddcontInfoListByIroTag(1, nullptr, 1, nullptr) == ErrorParameter);
    errno = 71;
    Require(sceAppContentGetAddcontInfoListByIroTag(1, nullptr, 0, reinterpret_cast<uint32_t*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == 71);
    std::filesystem::current_path(original);
    std::filesystem::remove_all(directory);
}
