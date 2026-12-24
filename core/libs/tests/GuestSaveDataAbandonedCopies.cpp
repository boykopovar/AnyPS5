#include "prx/libSceSaveData.native/include/Api.hpp"
#include "prx/libSceSaveData/include/Api.hpp"
#include "SceTypes.hpp"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#endif

namespace {

constexpr std::uint32_t MountReadWrite = 2;
constexpr std::uint32_t MountCreate2 = 32;

int failures = 0;

void Check(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "savedata abandoned copies check failed: %s\n", what.c_str());
    ++failures;
}

void WriteText(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    Check(static_cast<bool>(file), "writes " + path.string());
}

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

bool HoldAsAnotherProcess(const char* path) {
#ifdef _WIN32
    const HANDLE handle = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, 0, nullptr);
    OVERLAPPED range{};
    return handle != INVALID_HANDLE_VALUE && LockFileEx(handle, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &range) != 0;
#else
    const int descriptor = ::open(path, O_CREAT | O_RDWR, 0600);
    return descriptor >= 0 && ::flock(descriptor, LOCK_SH | LOCK_NB) == 0;
#endif
}

}

int main(int argc, char** argv) {
    const std::string owner = argc > 1 ? argv[1] : "";
    if (owner != "killed" && owner != "running") return 2;
    const bool kept = owner == "running";
    const auto previous = std::filesystem::current_path();
    const auto root = previous / ("savedata-abandoned-copies-" + owner);
    std::filesystem::remove_all(root);
    std::filesystem::create_directory(root);
    std::filesystem::current_path(root);

    WriteText("_sd/slot/payload", "saved");
    WriteText("_sd_transaction/1/save/payload", "abandoned");
    WriteText("_sd_transaction/12/prepared/slot/next/payload", "abandoned");
    WriteText("_sd_transaction/kept/payload", "not a working copy");
    if (kept) Check(HoldAsAnotherProcess("_sd_transaction/working.lock"), "another process holds its working copies");

    Check(sceSaveDataInitialize3(nullptr) == 0, "SaveData initializes");
    SceSaveDataDirName name{};
    std::memcpy(name.data, "slot", sizeof("slot"));
    SaveDataMount3 mount{};
    mount.user_id = 7;
    mount.dir_name = &name;
    mount.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult mounted{};
    Check(sceSaveDataMount3(&mount, &mounted) == 0, "the save mounts");
    const SaveDataPrepareParam prepare{};
    Check(sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0, "the save prepares");
    Check((ReadText("_sd_transaction/1/save/payload") == "abandoned") == kept, kept ? "the working copy of a running process stays" : "the working copy of a killed run is removed");
    Check(std::filesystem::exists("_sd_transaction/12") == kept, kept ? "the unpublished commit of a running process stays" : "the unpublished commit of a killed run is removed");
    const SaveDataCommitParam commit{};
    Check(sceSaveDataCommit(&commit) == 0, "the save commits");
    Check(ReadText("_sd/slot/payload") == "saved", "the save keeps its data");
    Check(ReadText("_sd_transaction/kept/payload") == "not a working copy", "another directory stays");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "the save unmounts");
    Check(sceSaveDataTerminate() == 0, "SaveData terminates");

    std::filesystem::current_path(previous);
    if (failures != 0) return 1;
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    std::puts("savedata abandoned copies tests passed");
    return 0;
}
