#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "SceTypes.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <system_error>

namespace {

constexpr std::uint32_t MountReadWrite = 2;
constexpr std::uint32_t MountCreate2 = 32;
constexpr int SaveDataErrorNotInitialized = -2137063423;
constexpr int SaveDataErrorParameter = -2137063424;
constexpr int SaveDataErrorNotMounted = -2137063420;
constexpr int SaveDataErrorNotFound = -2137063416;

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

void TestUninitializedState() {
    SaveDataMountPoint point{};
    std::memcpy(point.data, "uninit", sizeof("uninit"));
    SaveDataMountInfo info{};
    Require(sceSaveDataGetMountInfo(&point, &info) == SaveDataErrorNotInitialized);
    Require(sceSaveDataUmount2(0, &point) == SaveDataErrorNotInitialized);
}

void TestUnterminatedDirName() {
    SaveDataMountResult mountResult{};
    SceSaveDataDirName unterminatedDir{};
    std::memset(unterminatedDir.data, 'a', sizeof(unterminatedDir.data));
    SaveDataMount3 unterminatedMount{};
    unterminatedMount.dir_name = &unterminatedDir;
    unterminatedMount.mount_mode = MountReadWrite | MountCreate2;
    Require(sceSaveDataMount3(&unterminatedMount, &mountResult) == SaveDataErrorParameter);
}

void TestMountLifecycleAndStateVerification() {
    const auto savePath = std::filesystem::path("_sd") / "mount_audit";
    std::filesystem::remove_all(savePath);

    SceSaveDataDirName dirName{};
    std::memcpy(dirName.data, "mount_audit", sizeof("mount_audit"));

    SaveDataMount3 mount{};
    mount.dir_name = &dirName;
    mount.mount_mode = MountReadWrite | MountCreate2;

    SaveDataMountResult result{};
    const int mountStatus = sceSaveDataMount3(&mount, &result);
    Require(mountStatus == 0);
    Require(result.mount_status == 1u);

    SaveDataMountInfo info{};
    Require(sceSaveDataGetMountInfo(&result.mount_point, &info) == 0);
    Require(info.blocks >= 48);

    SceSaveDataDirName nonExistentDir{};
    std::memcpy(nonExistentDir.data, "absent_mount", sizeof("absent_mount"));
    SaveDataMount3 absentMount{};
    absentMount.dir_name = &nonExistentDir;
    absentMount.mount_mode = MountReadWrite;
    SaveDataMountResult absentResult{};
    Require(sceSaveDataMount3(&absentMount, &absentResult) == SaveDataErrorNotFound);

    Require(sceSaveDataUmount2(0, &result.mount_point) == 0);

    Require(sceSaveDataGetMountInfo(&result.mount_point, &info) == SaveDataErrorNotMounted);
    Require(sceSaveDataUmount2(0, &result.mount_point) == SaveDataErrorNotMounted);

    std::filesystem::remove_all(savePath);
}

void TestIsMountedBeforeInit() {
    std::uint32_t val = 0xdead;
    Require(sceSaveDataIsMounted(0, &val) == SaveDataErrorNotInitialized);
}

void TestIsMountedNothingMounted() {
    std::uint32_t val = 0xdead;
    Require(sceSaveDataIsMounted(0, &val) == 0);
    Require(val == 0);
}

void TestIsMountedMountAndUnmount() {
    SceSaveDataDirName dirName{};
    std::memcpy(dirName.data, "is_mounted", sizeof("is_mounted"));

    SaveDataMount3 mount{};
    mount.dir_name = &dirName;
    mount.mount_mode = MountReadWrite | MountCreate2;

    SaveDataMountResult result{};
    Require(sceSaveDataMount3(&mount, &result) == 0);

    std::uint32_t val = 0;
    Require(sceSaveDataIsMounted(0, &val) == 0);
    Require(val == 1);

    Require(sceSaveDataUmount2(0, &result.mount_point) == 0);

    val = 0xdead;
    Require(sceSaveDataIsMounted(0, &val) == 0);
    Require(val == 0);

    std::filesystem::remove_all(std::filesystem::path("_sd") / "is_mounted");
}

} // namespace

int main() {
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-savedata-mount-bounds-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);

    TestUninitializedState();
    TestIsMountedBeforeInit();
    Require(sceSaveDataInitialize3(nullptr) == 0);
    TestUnterminatedDirName();
    TestMountLifecycleAndStateVerification();
    TestIsMountedNothingMounted();
    TestIsMountedMountAndUnmount();
    Require(sceSaveDataTerminate() == 0);

    std::filesystem::current_path(previous);
    std::error_code error;
    std::filesystem::remove_all(root, error);
    return 0;
}
