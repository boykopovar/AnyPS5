#include "prx/libSceAppContent/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "ProcessParametersFixture.hpp"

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
#include <initializer_list>
#include <stdexcept>
#include <string>

static void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "AppContent download: %s\n", message);
    std::exit(1);
}

static void CheckBlockSize() {
    constexpr int errorParameter = static_cast<int>(0x80D90002u);
    constexpr int errorNotMounted = static_cast<int>(0x80D90004u);
    size_t blockSize = 12345;
    const AppContentMountPoint invalidMount{"/temp0"};
    const auto* unreadableMount = reinterpret_cast<const AppContentMountPoint*>(std::uintptr_t{0x10});
    auto* unwritableSize = reinterpret_cast<size_t*>(std::uintptr_t{0x10});

    errno = EBUSY;
    Require(sceAppContentDownloadDataGetBlockSize(unreadableMount, &blockSize) == errorParameter, "unreadable block-size mount was accepted");
    Require(errno == EBUSY && blockSize == 12345, "invalid mount changed errno or the block-size output");
    Require(sceAppContentDownloadDataGetBlockSize(&invalidMount, &blockSize) == errorNotMounted, "non-download block-size mount was accepted");
    Require(blockSize == 12345, "non-download mount changed the block-size output");

    for (const char* name : {"/download0", "/download1", "/download2"}) {
        AppContentMountPoint mount{};
        std::memcpy(mount.data, name, std::strlen(name) + 1);
        std::array<size_t, 3> output{12345, 0, 67890};
        errno = EBUSY;
        Require(sceAppContentDownloadDataGetBlockSize(&mount, &output[1]) == 0, "valid block-size query failed");
        Require(errno == EBUSY, "valid block-size query changed errno");
        Require(output[0] == 12345 && output[1] > 0 && output[2] == 67890, "block-size query wrote the wrong range or reported zero");
        Require(std::filesystem::is_directory(ResolvePath_nid_no_patch(name)), "block-size query did not prepare download storage");
        errno = EBUSY;
        Require(sceAppContentDownloadDataGetBlockSize(&mount, unwritableSize) == errorParameter, "unwritable block-size output was accepted");
        Require(errno == EBUSY, "unwritable block-size output changed errno");
    }
}

int main(int argc, char** argv) {
    Require(argc == 2, "expected a quota in MiB");
    const auto quotaMiB = std::stoull(argv[1]);
    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()), "could not install process parameters");
    const std::uint32_t sdkVersion = 0x01500000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    const auto original = std::filesystem::current_path();
    const auto directory = original / ("appcontent-download-test-" + std::to_string(quotaMiB) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(directory), "could not create test directory");
    std::filesystem::current_path(directory);
    std::filesystem::create_directories("app0/sce_sys");
    {
        std::ofstream param("app0/sce_sys/param.json", std::ios::binary);
        param << R"({"titleId":"PPSA00000","localizedParameters":{"en-US":{"titleName":"Example"}},"downloadDataSize":)" << quotaMiB << '}';
        Require(static_cast<bool>(param), "could not write metadata");
    }
    AppContentInitParam init{};
    AppContentBootParam boot{};
    Require(sceAppContentInitialize(&init, &boot) == 0, "could not initialize");
    AppContentMountPoint mount{};
    std::memcpy(mount.data, "/download0", 11);
    std::size_t available = 12345;
    Require(sceAppContentDownloadDataGetAvailableSpaceKb(nullptr, &available) == static_cast<int>(0x80D90002u), "null mount validation changed");
    Require(available == 12345, "invalid query wrote output");
    const auto backing = ResolvePath_nid_no_patch("/download0");
    if (quotaMiB > 18014398509481983ull) {
        const bool existed = std::filesystem::exists(backing);
        bool overflow = false;
        try {
            sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available);
        } catch (const std::overflow_error&) {
            overflow = true;
        }
        Require(overflow, "unrepresentable quota did not throw overflow_error");
        Require(available == 12345, "overflow changed output");
        Require(std::filesystem::exists(backing) == existed, "overflow created storage");
    } else {
        Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0, "valid quota query failed");
        if (quotaMiB == 0) {
            Require(available == 0, "zero quota returned space");
        } else if (quotaMiB == 1) {
            Require(std::filesystem::space(backing).available > 2 * 1024 * 1024, "test needs 2 MiB of host space");
            Require(available == 1024, "empty one-MiB quota is incorrect");
            std::filesystem::create_directory(backing / "nested");
            for (const auto bytes : {0u, 1u, 1023u, 1024u, 1025u}) {
                const auto file = backing / "nested" / std::to_string(bytes);
                { std::ofstream output(file, std::ios::binary); }
                std::filesystem::resize_file(file, bytes);
            }
            Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0 && available == 1019, "per-file KiB rounding is incorrect");
            std::filesystem::resize_file(backing / "nested" / "1025", 1024 * 1024);
            Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0 && available == 0, "over-quota usage did not clamp to zero");
        } else if (quotaMiB == 2) {
            Require(std::filesystem::space(backing).available > 4 * 1024 * 1024, "test needs 4 MiB of host space");
            Require(available == 2048, "empty two-MiB quota is incorrect");
            Require(sceAppContentDownload0Shrink(0) == static_cast<int>(0x80D90002u), "zero-size shrink was accepted");
            Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0 && available == 2048, "zero-size shrink changed the metadata quota");
            Require(sceAppContentDownload0Shrink(3) == 0, "no-op metadata shrink failed");
            Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0 && available == 2048, "no-op shrink changed metadata quota");
            Require(sceAppContentDownload0Shrink(1) == 0, "shrink below metadata quota failed");
            Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0 && available == 1024, "shrink did not lower metadata quota");
            Require(sceAppContentDownload0Expand(3) == 0, "expand after metadata shrink failed");
            Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0 && available == 3072, "expand after metadata shrink is incorrect");
            Require(sceAppContentDownload0Shrink(2) == 0, "shrink after expand failed");
            Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0 && available == 2048, "shrink after expand is incorrect");
            std::filesystem::remove_all(backing);
            Require(sceAppContentDownload0Shrink(1) == 0, "shrink without storage failed");
            Require(!std::filesystem::exists(backing), "shrink created storage");
            Require(sceAppContentDownloadDataGetAvailableSpaceKb(&mount, &available) == 0 && available == 1024, "shrink without storage is incorrect");
        } else {
            Require(available > 0, "largest representable quota returned no space");
        }
    }
    CheckBlockSize();
    std::filesystem::current_path(original);
    std::filesystem::remove_all(directory);
}
