#include "prx/libSceFiber/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "prx/libSceSaveData/include/Api.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

constexpr std::uint32_t MountReadWrite = 2;
constexpr std::uint32_t MountCreate2 = 32;
constexpr std::size_t SmallestGuestFiberStackBytes = 64u << 10;

alignas(16) std::uint8_t g_stack[256u << 10];
alignas(8) std::uint8_t g_fiberStorage[256];

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "savedata commit stack check failed: %s\n", what);
    std::exit(1);
}

void WritePayload(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << std::string(200000, 'p');
    file.close();
    Require(static_cast<bool>(file), "writes the payload");
}

void APS5_VABI CommitEntry(std::uint64_t, std::uint64_t) {
    const SaveDataCommitParam commit{};
    const auto result = sceSaveDataCommit(&commit);
    Require(sceFiberReturnToThread(static_cast<std::uint32_t>(result), nullptr) == 0, "the fiber returns");
}

}

int main() {
    const auto previous = std::filesystem::current_path();
    const auto root = previous / "savedata-commit-stack";
    std::filesystem::remove_all(root);
    std::filesystem::create_directory(root);
    std::filesystem::current_path(root);
    WritePayload("_sd/slot/payload");

    Require(sceSaveDataInitialize3(nullptr) == 0, "SaveData initializes");
    SceSaveDataDirName name{};
    std::memcpy(name.data, "slot", sizeof("slot"));
    SaveDataMount3 mount{};
    mount.user_id = 7;
    mount.dir_name = &name;
    mount.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult mounted{};
    Require(sceSaveDataMount3(&mount, &mounted) == 0, "the save mounts");
    const SaveDataPrepareParam prepare{};
    Require(sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0, "the save prepares");

    auto* const fiber = reinterpret_cast<FiberObject*>(g_fiberStorage);
    Require(sceFiberStartContextSizeCheck(0) == 0, "the stack check starts");
    Require(_sceFiberInitializeImpl_nid_postfix(fiber, "commit", CommitEntry, 0, g_stack, sizeof(g_stack), nullptr, 0) == 0, "the fiber initializes");
    std::uint64_t result = 1;
    Require(sceFiberRun_nid_postfix(fiber, 0, &result) == 0, "the fiber runs");
    Require(result == 0, "the save commits");
    FiberInfo info{};
    info.size = sizeof(info);
    Require(sceFiberGetInfo(fiber, &info) == 0, "the fiber reports its stack");
    const std::size_t used = sizeof(g_stack) - static_cast<std::size_t>(info.size_context_margin);
    std::printf("the commit used %zu bytes of stack\n", used);
    Require(used < SmallestGuestFiberStackBytes, "the commit fits the smallest fiber that stays on the guest stack");
    Require(sceFiberFinalize(fiber) == 0, "the fiber finalizes");
    Require(sceFiberStopContextSizeCheck() == 0, "the stack check stops");

    Require(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "the save unmounts");
    Require(sceSaveDataTerminate() == 0, "SaveData terminates");
    std::filesystem::current_path(previous);
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    std::puts("savedata commit stack tests passed");
    return 0;
}
