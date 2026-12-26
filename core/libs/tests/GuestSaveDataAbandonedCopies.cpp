#include "prx/libSceSaveData.native/include/Api.hpp"
#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "SceTypes.hpp"
#include <cstdio>
#include <cstdlib>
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

constexpr char Lease[] = "_sd_transaction/working.lock";

bool HoldAsAnotherProcess(bool alone) {
#ifdef _WIN32
    const HANDLE handle = CreateFileA(Lease, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, 0, nullptr);
    OVERLAPPED range{};
    return handle != INVALID_HANDLE_VALUE && LockFileEx(handle, LOCKFILE_FAIL_IMMEDIATELY | (alone ? LOCKFILE_EXCLUSIVE_LOCK : 0), 0, 1, 0, &range) != 0;
#else
    const int descriptor = ::open(Lease, O_CREAT | O_RDWR, 0600);
    return descriptor >= 0 && ::flock(descriptor, (alone ? LOCK_EX : LOCK_SH) | LOCK_NB) == 0;
#endif
}

SaveDataMountResult Prepare(const std::string& save) {
    Check(sceSaveDataInitialize3(nullptr) == 0, "SaveData initializes");
    SceSaveDataDirName name{};
    std::memcpy(name.data, save.c_str(), save.size() + 1);
    SaveDataMount3 mount{};
    mount.user_id = 7;
    mount.dir_name = &name;
    mount.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult mounted{};
    Check(sceSaveDataMount3(&mount, &mounted) == 0, "the save mounts");
    const SaveDataPrepareParam prepare{};
    Check(sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0, "the save prepares");
    return mounted;
}

void Finish(const SaveDataMountResult& mounted) {
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "the save unmounts");
    Check(sceSaveDataTerminate() == 0, "SaveData terminates");
}

}

int main(int argc, char** argv) {
    const std::string owner = argc > 1 ? argv[1] : "";
    if (owner == "later") {
        Finish(Prepare("later"));
        return failures != 0;
    }
    if (owner != "killed" && owner != "running" && owner != "unknown") return 2;
    const bool kept = owner != "killed";
    const auto program = std::filesystem::absolute(argv[0]);
    const auto previous = std::filesystem::current_path();
    const auto root = previous / ("savedata-abandoned-copies-" + owner);
    std::filesystem::remove_all(root);
    std::filesystem::create_directory(root);
    std::filesystem::current_path(root);

    WriteText("_sd/slot/payload", "saved");
    WriteText("_sd_transaction/1/save/payload", "abandoned");
    WriteText("_sd_transaction/12/prepared/slot/next/payload", "abandoned");
    WriteText("_sd_transaction/kept/payload", "not a working copy");
    if (owner == "running") Check(HoldAsAnotherProcess(false), "another process holds its working copies");
    if (owner == "unknown") std::filesystem::create_directory(Lease);
#ifdef _WIN32
    std::filesystem::create_directory(L"_sd_transaction/0\xD800");
#endif

    const auto mounted = Prepare("slot");
    const auto payload = ResolveDiskPath_nid_no_patch(mounted.mount_point.data) / "payload";
    WriteText(payload, "changed");
    Check((ReadText("_sd_transaction/1/save/payload") == "abandoned") == kept, kept ? "a working copy that may be in use stays" : "the working copy of a killed run is removed");
    Check(std::filesystem::exists("_sd_transaction/12") == kept, kept ? "an unpublished commit that may be in use stays" : "the unpublished commit of a killed run is removed");
    if (owner == "killed") Check(!HoldAsAnotherProcess(true) && HoldAsAnotherProcess(false), "this process shares the hold on its working copies");
    if (owner == "unknown") {
        std::filesystem::remove(Lease);
        Check(std::system(("\"" + program.string() + "\" later").c_str()) == 0, "a later run saves");
        Check(!std::filesystem::exists("_sd_transaction/12"), "the later run removes the copies of a killed run");
        Check(ReadText(payload) == "changed", "the later run leaves the copy of a running process");
    }
    const SaveDataCommitParam commit{};
    Check(sceSaveDataCommit(&commit) == 0, "the save commits");
    Check(ReadText("_sd/slot/payload") == "changed", "the save has the committed data");
    Check(ReadText("_sd_transaction/kept/payload") == "not a working copy", "another directory stays");
    Finish(mounted);

    std::filesystem::current_path(previous);
    if (failures != 0) return 1;
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    std::puts("savedata abandoned copies tests passed");
    return 0;
}
